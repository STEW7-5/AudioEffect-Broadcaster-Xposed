#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <algorithm>
#include <android/dlext.h>
#include <android/log.h>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <dlfcn.h>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <string>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#include "dsp_engine.h"
#include "plt_hook.h"
#include "voice_config.h"
#include "zygisk.hpp"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "VoiceForgeZygisk", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,  "VoiceForgeZygisk", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "VoiceForgeZygisk", __VA_ARGS__)

#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001U
#endif
#ifndef MFD_ALLOW_SEALING
#define MFD_ALLOW_SEALING 0x0002U
#endif
#ifndef F_ADD_SEALS
#define F_ADD_SEALS 1033
#define F_SEAL_SHRINK 0x0002
#define F_SEAL_GROW 0x0004
#endif
#ifndef MSG_CMSG_CLOEXEC
#define MSG_CMSG_CLOEXEC 0x40000000
#endif

using voiceforge::VoiceConfigPacket;
using voiceforge::VoiceDspEngine;
using voiceforge::isConfigValid;
using voiceforge::kFlagEnabled;
using voiceforge::kFlagMuteMic;
using voiceforge::kFlagZeroLeak;
using voiceforge::makeDefaultConfig;

namespace {

// -----------------------------------------------------------------------------
// Shared-Memory Live Config (sealed memfd + O_RDONLY fd + __atomic seqlock)
// No C++ non-trivial object lifetime UB in mmap'd memory.
// -----------------------------------------------------------------------------
struct alignas(64) SharedConfigPage {
    uint32_t seq;              // even = stable, odd = writer active
    uint32_t magic;            // 0x56465348 "VFSH"
    VoiceConfigPacket packet;  // 148 bytes, #pragma pack(1)
};
static_assert(sizeof(SharedConfigPage) == 192, "SharedConfigPage ABI mismatch");
static_assert(offsetof(SharedConfigPage, packet) == 8, "SharedConfigPage packet offset mismatch");

constexpr uint32_t kSharedMagic = 0x56465348u;
constexpr size_t kSharedPageSize = 4096u;

constexpr const char* kConfigPathRoot  = "/data/adb/voiceforge/config.bin";
constexpr const char* kTargetsPathRoot = "/data/adb/voiceforge/targets.txt";

// -----------------------------------------------------------------------------
// Minimal ABI-compatible AAudio declarations (API 26..36, dynamically resolved)
// -----------------------------------------------------------------------------
struct AAudioStream;
struct AAudioStreamBuilder;
using aaudio_result_t = int32_t;
using aaudio_direction_t = int32_t;
using aaudio_format_t = int32_t;
using aaudio_data_callback_result_t = int32_t;

constexpr aaudio_direction_t AAUDIO_DIRECTION_INPUT = 1;
constexpr aaudio_format_t AAUDIO_FORMAT_PCM_I16        = 1;
constexpr aaudio_format_t AAUDIO_FORMAT_PCM_FLOAT      = 2;
constexpr aaudio_format_t AAUDIO_FORMAT_PCM_I24_PACKED = 3;
constexpr aaudio_format_t AAUDIO_FORMAT_PCM_I32        = 4;
constexpr aaudio_result_t AAUDIO_ERROR_DISCONNECTED    = -899;

// Android AudioFormat Java constants (for AudioRecord JNI hooks)
constexpr jint ENCODING_PCM_16BIT = 2;
constexpr jint ENCODING_PCM_8BIT  = 3;
constexpr jint ENCODING_PCM_FLOAT = 4;

using AAudioStream_dataCallback = aaudio_data_callback_result_t (*)(
    AAudioStream* stream, void* userData, void* audioData, int32_t numFrames
);

using Fn_AAudio_read = aaudio_result_t (*)(AAudioStream*, void*, int32_t, int64_t);
using Fn_AAudio_close = aaudio_result_t (*)(AAudioStream*);
using Fn_AAudio_getSampleRate = int32_t (*)(AAudioStream*);
using Fn_AAudio_getChannelCount = int32_t (*)(AAudioStream*);
using Fn_AAudio_getFormat = aaudio_format_t (*)(AAudioStream*);
using Fn_AAudio_getDirection = aaudio_direction_t (*)(AAudioStream*);
using Fn_AAudioBuilder_setDataCallback = void (*)(AAudioStreamBuilder*, AAudioStream_dataCallback, void*);
using Fn_slCreateEngine = SLresult (*)(
    SLObjectItf*, SLuint32, const SLEngineOption*, SLuint32, const SLInterfaceID*, const SLboolean*
);
using Fn_dlsym = void* (*)(void*, const char*);
using Fn_loader_dlsym = void* (*)(void*, const char*, const void*);
using Fn_loader_dlopen = void* (*)(const char*, int, const void*);
using Fn_loader_android_dlopen_ext = void* (*)(const char*, int, const void*, const void*);
using Fn_dlopen = void* (*)(const char*, int);
using Fn_android_dlopen_ext = void* (*)(const char*, int, const void*);

// Original Java AudioRecord JNI functions
using Fn_AR_readByte  = jint (*)(JNIEnv*, jobject, jbyteArray, jint, jint, jboolean);
using Fn_AR_readShort = jint (*)(JNIEnv*, jobject, jshortArray, jint, jint, jboolean);
using Fn_AR_readFloat = jint (*)(JNIEnv*, jobject, jfloatArray, jint, jint, jboolean);
using Fn_AR_readBuf   = jint (*)(JNIEnv*, jobject, jobject, jint, jboolean);
using Fn_AR_release   = void (*)(JNIEnv*, jobject);

Fn_AR_readByte  orig_AR_readByte  = nullptr;
Fn_AR_readShort orig_AR_readShort = nullptr;
Fn_AR_readFloat orig_AR_readFloat = nullptr;
Fn_AR_readBuf   orig_AR_readBuf   = nullptr;
Fn_AR_release   orig_AR_release   = nullptr;
Fn_AR_release   orig_AR_finalize  = nullptr;

// Thread-safe cached JNI methodIDs
std::mutex g_jniCacheMutex;
jclass    g_systemClass        = nullptr;
jmethodID g_midIdentityHash    = nullptr;
jmethodID g_midGetSampleRate   = nullptr;
jmethodID g_midGetChannelCount = nullptr;
jmethodID g_midGetAudioFormat  = nullptr;

// -----------------------------------------------------------------------------
// Global Target State (lives inside target app process after fork)
// -----------------------------------------------------------------------------
struct StreamInfo {
    std::mutex lock;
    VoiceDspEngine dsp;
    int sampleRate = 48000;
    int channels = 1;
    int actualChannels = 1;
    aaudio_format_t format = AAUDIO_FORMAT_PCM_I16;
    aaudio_direction_t direction = -1;
    uint32_t lastSeq = 0;
    uint32_t lastFlags = 0;
    bool closing = false;
};

struct JavaRecordSession {
    std::mutex lock;
    VoiceDspEngine dsp;
    int sampleRate = 48000;
    int channels = 1;
    jint encoding = ENCODING_PCM_16BIT;
    uint32_t lastSeq = 0;
    uint32_t lastFlags = 0;
};

struct JavaRecordEntry {
    jweak weak = nullptr;
    std::shared_ptr<JavaRecordSession> session;
};

struct CallbackWrapper {
    AAudioStream_dataCallback realCb = nullptr;
    void* realUserData = nullptr;
};

struct SlQueuedBuf {
    void* data = nullptr;
    SLuint32 sizeBytes = 0;
};

struct SlRecorderState {
    std::mutex lock;
    VoiceDspEngine dsp;
    int sampleRate = 48000;
    int channels = 1;
    int actualChannels = 1;
    int bitsPerSample = 16;
    bool isFloat = false;
    uint32_t lastSeq = 0;
    uint32_t lastFlags = 0;
    slAndroidSimpleBufferQueueCallback realCb = nullptr;
    void* realCtx = nullptr;
    std::deque<SlQueuedBuf> queue;
    SLAndroidSimpleBufferQueueItf_ patchedVtable{};
    const SLAndroidSimpleBufferQueueItf_* origVtable = nullptr;
};

VoiceConfigPacket g_configSlots[2] = {makeDefaultConfig(), makeDefaultConfig()};
std::atomic<int> g_activeConfigIdx{0};
SharedConfigPage* g_sharedCfg = nullptr; // PROT_READ mapping from sealed O_RDONLY memfd

std::mutex g_stateMutex;
std::mutex g_hookMutex;
std::mutex g_liveReloadMutex;

std::string g_packageName;
std::vector<std::string> g_cachePaths;
time_t g_lastLiveSec = 0;
long g_lastLiveNsec = 0;
ino_t g_lastLiveIno = 0;
std::atomic<uint64_t> g_lastCheckMs{0};
bool g_hooksInstalled = false;

std::unordered_map<AAudioStream*, std::shared_ptr<StreamInfo>> g_streams;
std::unordered_map<jint, std::vector<JavaRecordEntry>> g_javaRecords;
std::vector<std::unique_ptr<CallbackWrapper>> g_callbackWrappers;
std::unordered_map<SLObjectItf, std::shared_ptr<SlRecorderState>> g_slRecorderObjs;
std::unordered_map<SLAndroidSimpleBufferQueueItf, std::shared_ptr<SlRecorderState>> g_slQueues;

SLObjectItf_ g_origEngineObjVtable{};
std::atomic<bool> g_engineObjPatched{false};
SLEngineItf_ g_origEngineVtable{};
std::atomic<bool> g_enginePatched{false};
SLObjectItf_ g_origRecorderObjVtable{};
std::atomic<bool> g_recorderObjPatched{false};

std::atomic<Fn_AAudio_read> orig_AAudio_read{nullptr};
std::atomic<Fn_AAudio_close> orig_AAudio_close{nullptr};
std::atomic<Fn_AAudio_getSampleRate> orig_AAudio_getSampleRate{nullptr};
std::atomic<Fn_AAudio_getChannelCount> orig_AAudio_getChannelCount{nullptr};
std::atomic<Fn_AAudio_getFormat> orig_AAudio_getFormat{nullptr};
std::atomic<Fn_AAudio_getDirection> orig_AAudio_getDirection{nullptr};
std::atomic<Fn_AAudioBuilder_setDataCallback> orig_AAudioBuilder_setDataCallback{nullptr};
std::atomic<Fn_slCreateEngine> orig_slCreateEngine{nullptr};
std::atomic<Fn_dlsym> orig_dlsym{nullptr};
std::atomic<Fn_loader_dlsym> loader_dlsym{nullptr};
std::atomic<Fn_dlopen> orig_dlopen{nullptr};
std::atomic<Fn_android_dlopen_ext> orig_android_dlopen_ext{nullptr};
std::atomic<Fn_loader_dlopen> loader_dlopen{nullptr};
std::atomic<Fn_loader_android_dlopen_ext> loader_android_dlopen_ext{nullptr};
std::atomic<void*> g_aaudioLibHandle{nullptr};
std::atomic<void*> g_openslLibHandle{nullptr};

inline void publishActiveConfig(const VoiceConfigPacket& pkt) {
    int nextIdx = 1 - (g_activeConfigIdx.load(std::memory_order_relaxed) & 1);
    g_configSlots[nextIdx] = pkt;
    g_activeConfigIdx.store(nextIdx, std::memory_order_release);
}

// Lock-free, syscall-free word-atomic seqlock read from sealed shared memfd RAM page
inline VoiceConfigPacket readActiveConfig() {
    SharedConfigPage* sh = g_sharedCfg;
    if (sh != nullptr) {
        static_assert(sizeof(VoiceConfigPacket) % sizeof(uint32_t) == 0, "packet size must be multiple of 4");
        constexpr size_t kWords = sizeof(VoiceConfigPacket) / sizeof(uint32_t);
        for (int tries = 0; tries < 4; ++tries) {
            uint32_t s1 = __atomic_load_n(&sh->seq, __ATOMIC_ACQUIRE);
            if ((s1 & 1u) != 0u) continue;
            uint32_t mg = __atomic_load_n(&sh->magic, __ATOMIC_RELAXED);
            VoiceConfigPacket copy{};
            auto* dst = reinterpret_cast<uint32_t*>(&copy);
            const auto* src = reinterpret_cast<const uint32_t*>(&sh->packet);
            for (size_t i = 0; i < kWords; ++i) {
                dst[i] = __atomic_load_n(&src[i], __ATOMIC_RELAXED);
            }
            std::atomic_thread_fence(std::memory_order_acquire);
            uint32_t s2 = __atomic_load_n(&sh->seq, __ATOMIC_RELAXED);
            if (s1 == s2 && mg == kSharedMagic && isConfigValid(copy)) {
                return copy;
            }
        }
    }
    int idx = g_activeConfigIdx.load(std::memory_order_acquire);
    return g_configSlots[idx & 1];
}

template <typename T>
inline bool isAligned(const void* ptr) {
    return (reinterpret_cast<uintptr_t>(ptr) & (alignof(T) - 1u)) == 0u;
}

template <typename T, typename ProcessFn>
inline void processUnalignedChunked(uint8_t* ptr, int frames, int channels, ProcessFn&& fn) {
    if (!ptr || frames <= 0 || channels <= 0) return;
    constexpr size_t kChunkSamples = 512;
    alignas(16) T stackBuf[kChunkSamples];
    const size_t maxFrames = std::max<size_t>(1, kChunkSamples / static_cast<size_t>(channels));
    const size_t frameBytes = static_cast<size_t>(channels) * sizeof(T);
    int rem = frames;
    uint8_t* cur = ptr;
    while (rem > 0) {
        int batch = static_cast<int>(std::min<size_t>(static_cast<size_t>(rem), maxFrames));
        size_t bytes = static_cast<size_t>(batch) * frameBytes;
        std::memcpy(stackBuf, cur, bytes);
        fn(stackBuf, batch, channels);
        std::memcpy(cur, stackBuf, bytes);
        cur += bytes;
        rem -= batch;
    }
}

inline void zeroTrailingBytes(uint8_t* base, size_t totalBytes, size_t processedBytes, uint8_t fill) {
    if (processedBytes < totalBytes) {
        std::memset(base + processedBytes, fill, totalBytes - processedBytes);
    }
}

// Clears internal dlerror() side effects without unnecessary heap allocation
struct DlErrorGuard {
    ~DlErrorGuard() { (void)dlerror(); }
};

int queryActualPageProt(uintptr_t pageStart) {
    FILE* fp = std::fopen("/proc/self/maps", "r");
    if (!fp) return -1;
    char line[512];
    int found = -1;
    while (std::fgets(line, sizeof(line), fp)) {
        unsigned long long s = 0, e = 0;
        char perms[8] = {};
        if (std::sscanf(line, "%llx-%llx %4s", &s, &e, perms) == 3) {
            if (pageStart >= static_cast<uintptr_t>(s) && pageStart < static_cast<uintptr_t>(e)) {
                int p = 0;
                if (perms[0] == 'r') p |= PROT_READ;
                if (perms[1] == 'w') p |= PROT_WRITE;
                if (perms[2] == 'x') p |= PROT_EXEC;
                found = p;
                break;
            }
        }
    }
    std::fclose(fp);
    return found;
}

struct PageProtGuard {
    static constexpr size_t kMaxPages = 4;
    uintptr_t starts[kMaxPages]{};
    int origProts[kMaxPages]{};
    size_t count = 0;
    size_t pageSize = 4096;
    bool ok = false;

    PageProtGuard(const void* addr, size_t len) {
        long ps = sysconf(_SC_PAGESIZE);
        pageSize = (ps > 0) ? static_cast<size_t>(ps) : 4096u;
        uintptr_t mask = static_cast<uintptr_t>(pageSize) - 1u;
        uintptr_t start = reinterpret_cast<uintptr_t>(addr) & ~mask;
        uintptr_t end = (reinterpret_cast<uintptr_t>(addr) + len + mask) & ~mask;
        for (uintptr_t p = start; p < end; p += pageSize) {
            if (count >= kMaxPages) return;
            int cur = queryActualPageProt(p);
            starts[count] = p;
            origProts[count] = cur;
            if (cur >= 0 && (cur & PROT_WRITE) == 0) {
                if (mprotect(reinterpret_cast<void*>(p), pageSize, PROT_READ | PROT_WRITE) != 0) {
                    restore();
                    return;
                }
            }
            ++count;
        }
        ok = true;
    }

    void restore() {
        for (size_t i = 0; i < count; ++i) {
            if (origProts[i] >= 0 && (origProts[i] & PROT_WRITE) == 0) {
                (void)mprotect(reinterpret_cast<void*>(starts[i]), pageSize, origProts[i]);
            }
        }
        count = 0;
    }

    ~PageProtGuard() { restore(); }
};

void resolveLoaderSymbolsOnce() {
    static std::once_flag once;
    std::call_once(once, []() {
        DlErrorGuard guard;
        void* libdl = dlopen("libdl.so", RTLD_NOLOAD);
        auto getSym = [libdl](const char* name) -> void* {
            void* p = libdl ? dlsym(libdl, name) : nullptr;
            return p ? p : dlsym(RTLD_DEFAULT, name);
        };
        auto ld0 = reinterpret_cast<Fn_loader_dlsym>(getSym("__loader_dlsym"));
        auto ld1 = reinterpret_cast<Fn_loader_dlopen>(getSym("__loader_dlopen"));
        auto ld2 = reinterpret_cast<Fn_loader_android_dlopen_ext>(getSym("__loader_android_dlopen_ext"));
        if (ld0) loader_dlsym.store(ld0, std::memory_order_release);
        if (ld1) loader_dlopen.store(ld1, std::memory_order_release);
        if (ld2) loader_android_dlopen_ext.store(ld2, std::memory_order_release);
    });
}

// Never force-loads libaaudio.so at startup — uses RTLD_NOLOAD only!
void resolveAAudioSymbols() {
    if (orig_AAudio_read.load(std::memory_order_acquire) &&
        orig_AAudio_close.load(std::memory_order_acquire) &&
        orig_AAudio_getSampleRate.load(std::memory_order_acquire) &&
        orig_AAudio_getChannelCount.load(std::memory_order_acquire) &&
        orig_AAudio_getFormat.load(std::memory_order_acquire) &&
        orig_AAudio_getDirection.load(std::memory_order_acquire) &&
        orig_AAudioBuilder_setDataCallback.load(std::memory_order_acquire)) {
        return;
    }

    DlErrorGuard guard;
    auto ldOpen = loader_dlopen.load(std::memory_order_acquire);
    auto rawOpen = orig_dlopen.load(std::memory_order_acquire);
    void* lib = ldOpen ? ldOpen("libaaudio.so", RTLD_NOW | RTLD_NOLOAD, __builtin_extract_return_addr(__builtin_return_address(0)))
                       : (rawOpen ? rawOpen("libaaudio.so", RTLD_NOW | RTLD_NOLOAD) : nullptr);
    if (!lib) return;
    g_aaudioLibHandle.store(lib, std::memory_order_release);

    auto ldSym = loader_dlsym.load(std::memory_order_acquire);
    auto rawSym = orig_dlsym.load(std::memory_order_acquire);
    auto sym = [&](void* h, const char* name) -> void* {
        if (ldSym) {
            return ldSym(h, name, __builtin_extract_return_addr(__builtin_return_address(0)));
        }
        return rawSym ? rawSym(h, name) : nullptr;
    };

    if (!orig_AAudio_read.load())
        orig_AAudio_read.store(reinterpret_cast<Fn_AAudio_read>(sym(lib, "AAudioStream_read")), std::memory_order_release);
    if (!orig_AAudio_close.load())
        orig_AAudio_close.store(reinterpret_cast<Fn_AAudio_close>(sym(lib, "AAudioStream_close")), std::memory_order_release);
    if (!orig_AAudio_getSampleRate.load())
        orig_AAudio_getSampleRate.store(reinterpret_cast<Fn_AAudio_getSampleRate>(sym(lib, "AAudioStream_getSampleRate")), std::memory_order_release);
    if (!orig_AAudio_getChannelCount.load())
        orig_AAudio_getChannelCount.store(reinterpret_cast<Fn_AAudio_getChannelCount>(sym(lib, "AAudioStream_getChannelCount")), std::memory_order_release);
    if (!orig_AAudio_getFormat.load())
        orig_AAudio_getFormat.store(reinterpret_cast<Fn_AAudio_getFormat>(sym(lib, "AAudioStream_getFormat")), std::memory_order_release);
    if (!orig_AAudio_getDirection.load())
        orig_AAudio_getDirection.store(reinterpret_cast<Fn_AAudio_getDirection>(sym(lib, "AAudioStream_getDirection")), std::memory_order_release);
    if (!orig_AAudioBuilder_setDataCallback.load())
        orig_AAudioBuilder_setDataCallback.store(
            reinterpret_cast<Fn_AAudioBuilder_setDataCallback>(sym(lib, "AAudioStreamBuilder_setDataCallback")),
            std::memory_order_release);
}

void refreshOpenSLHandle() {
    if (g_openslLibHandle.load(std::memory_order_acquire)) return;
    DlErrorGuard guard;
    auto ldOpen = loader_dlopen.load(std::memory_order_acquire);
    auto rawOpen = orig_dlopen.load(std::memory_order_acquire);
    void* lib = ldOpen ? ldOpen("libOpenSLES.so", RTLD_NOW | RTLD_NOLOAD, __builtin_extract_return_addr(__builtin_return_address(0)))
                       : (rawOpen ? rawOpen("libOpenSLES.so", RTLD_NOW | RTLD_NOLOAD) : nullptr);
    if (lib) g_openslLibHandle.store(lib, std::memory_order_release);
}

uint64_t monotonicMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ull + static_cast<uint64_t>(ts.tv_nsec) / 1000000ull;
}

void maybeReloadLiveConfigFallback() {
    if (g_sharedCfg != nullptr) return;
    uint64_t now = monotonicMs();
    uint64_t prev = g_lastCheckMs.load(std::memory_order_relaxed);
    if (now - prev < 150ull) return;
    if (!g_lastCheckMs.compare_exchange_strong(prev, now, std::memory_order_acq_rel)) return;

    std::unique_lock<std::mutex> lock(g_liveReloadMutex, std::try_to_lock);
    if (!lock.owns_lock()) return;

    for (const auto& path : g_cachePaths) {
        int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) continue;
        struct stat st{};
        if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
            st.st_size != static_cast<off_t>(sizeof(VoiceConfigPacket))) {
            close(fd);
            continue;
        }
        if (st.st_mtim.tv_sec == g_lastLiveSec &&
            st.st_mtim.tv_nsec == g_lastLiveNsec &&
            st.st_ino == g_lastLiveIno) {
            close(fd);
            return;
        }
        VoiceConfigPacket pkt{};
        ssize_t n = read(fd, &pkt, sizeof(pkt));
        close(fd);
        if (n == static_cast<ssize_t>(sizeof(pkt)) && isConfigValid(pkt)) {
            publishActiveConfig(pkt);
            g_lastLiveSec = st.st_mtim.tv_sec;
            g_lastLiveNsec = st.st_mtim.tv_nsec;
            g_lastLiveIno = st.st_ino;
        }
        return;
    }
}

// -----------------------------------------------------------------------------
// Pure-Zygisk Java android.media.AudioRecord JNI Hooks (jweak + synchronized)
// -----------------------------------------------------------------------------
bool ensureSystemHashCache(JNIEnv* env) {
    if (env->ExceptionCheck()) return false;
    std::lock_guard<std::mutex> lock(g_jniCacheMutex);
    if (g_midIdentityHash && g_systemClass) return true;

    jclass localSys = env->FindClass("java/lang/System");
    if (env->ExceptionCheck() || !localSys) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    jmethodID mid = env->GetStaticMethodID(localSys, "identityHashCode", "(Ljava/lang/Object;)I");
    if (env->ExceptionCheck() || !mid) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(localSys);
        return false;
    }
    jclass globalSys = static_cast<jclass>(env->NewGlobalRef(localSys));
    env->DeleteLocalRef(localSys);
    if (!globalSys) return false;
    g_systemClass = globalSys;
    g_midIdentityHash = mid;
    return true;
}

bool ensureAudioRecordGetterCache(JNIEnv* env, jobject thiz) {
    if (env->ExceptionCheck()) return false;
    std::lock_guard<std::mutex> lock(g_jniCacheMutex);
    if (g_midGetSampleRate && g_midGetChannelCount && g_midGetAudioFormat) return true;

    jclass arCls = env->GetObjectClass(thiz);
    if (env->ExceptionCheck() || !arCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    jmethodID mSr  = env->GetMethodID(arCls, "getSampleRate", "()I");
    jmethodID mCh  = env->GetMethodID(arCls, "getChannelCount", "()I");
    jmethodID mFmt = env->GetMethodID(arCls, "getAudioFormat", "()I");
    env->DeleteLocalRef(arCls);
    if (env->ExceptionCheck() || !mSr || !mCh || !mFmt) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    g_midGetSampleRate = mSr;
    g_midGetChannelCount = mCh;
    g_midGetAudioFormat = mFmt;
    return true;
}

bool getRecordKey(JNIEnv* env, jobject thiz, jint& keyOut) {
    keyOut = 0;
    if (!thiz || env->ExceptionCheck()) return false;
    if (!ensureSystemHashCache(env)) return false;
    jint key = env->CallStaticIntMethod(g_systemClass, g_midIdentityHash, thiz);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    keyOut = key;
    return true;
}

void pruneDeadJavaRecordsLocked(JNIEnv* env) {
    for (auto mapIt = g_javaRecords.begin(); mapIt != g_javaRecords.end(); ) {
        auto& vec = mapIt->second;
        for (auto it = vec.begin(); it != vec.end(); ) {
            if (!it->weak || env->IsSameObject(it->weak, nullptr) == JNI_TRUE) {
                if (it->weak) env->DeleteWeakGlobalRef(it->weak);
                it = vec.erase(it);
            } else {
                ++it;
            }
        }
        if (vec.empty()) mapIt = g_javaRecords.erase(mapIt);
        else ++mapIt;
    }
}

std::shared_ptr<JavaRecordSession> getOrCreateJavaSession(JNIEnv* env, jobject thiz) {
    jint key = 0;
    if (!getRecordKey(env, thiz, key)) return nullptr;

    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_javaRecords.find(key);
        if (it != g_javaRecords.end()) {
            for (auto& entry : it->second) {
                if (entry.weak && env->IsSameObject(entry.weak, thiz) == JNI_TRUE) {
                    return entry.session;
                }
            }
        }
    }

    if (!ensureAudioRecordGetterCache(env, thiz)) return nullptr;
    jint sr  = env->CallIntMethod(thiz, g_midGetSampleRate);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    jint ch  = env->CallIntMethod(thiz, g_midGetChannelCount);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    jint enc = env->CallIntMethod(thiz, g_midGetAudioFormat);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }

    auto sess = std::make_shared<JavaRecordSession>();
    sess->sampleRate = (sr >= 8000 && sr <= 192000) ? sr : 48000;
    sess->channels   = (ch >= 1 && ch <= 8) ? ch : 1;
    sess->encoding   = enc;

    VoiceConfigPacket cfg = readActiveConfig();
    sess->dsp.prepare(sess->sampleRate, sess->channels);
    sess->dsp.setConfig(cfg);
    sess->lastSeq = cfg.sequence;
    sess->lastFlags = cfg.flags;

    jweak weak = env->NewWeakGlobalRef(thiz);
    if (!weak) return nullptr;

    std::lock_guard<std::mutex> lock(g_stateMutex);
    // Periodically sweep GC'd AudioRecord instances to prevent memory leaks
    if (g_javaRecords.size() > 16) pruneDeadJavaRecordsLocked(env);
    auto& bucket = g_javaRecords[key];
    for (auto& entry : bucket) {
        if (entry.weak && env->IsSameObject(entry.weak, thiz) == JNI_TRUE) {
            env->DeleteWeakGlobalRef(weak);
            return entry.session;
        }
    }
    bucket.push_back(JavaRecordEntry{weak, sess});
    return sess;
}

void removeJavaSession(JNIEnv* env, jobject thiz) {
    jint key = 0;
    if (!getRecordKey(env, thiz, key)) return;
    std::lock_guard<std::mutex> lock(g_stateMutex);
    auto mapIt = g_javaRecords.find(key);
    if (mapIt == g_javaRecords.end()) return;
    auto& vec = mapIt->second;
    for (auto it = vec.begin(); it != vec.end(); ) {
        if (!it->weak || env->IsSameObject(it->weak, thiz) == JNI_TRUE ||
            env->IsSameObject(it->weak, nullptr) == JNI_TRUE) {
            if (it->weak) env->DeleteWeakGlobalRef(it->weak);
            it = vec.erase(it);
        } else {
            ++it;
        }
    }
    if (vec.empty()) g_javaRecords.erase(mapIt);
}

inline void syncJavaSessionConfig(JavaRecordSession* sess, const VoiceConfigPacket& cfg) {
    if (sess->lastSeq != cfg.sequence || sess->lastFlags != cfg.flags) {
        sess->dsp.setConfig(cfg);
        sess->lastSeq = cfg.sequence;
        sess->lastFlags = cfg.flags;
    }
}

void processPcmBytes(VoiceDspEngine& dsp, uint8_t* bp, size_t sizeBytes, int channels, jint encoding, bool hardMute, bool zeroLeak) {
    const uint8_t silence = (encoding == ENCODING_PCM_8BIT) ? 128 : 0;
    if (hardMute) {
        std::memset(bp, silence, sizeBytes);
        return;
    }
    if (encoding == ENCODING_PCM_16BIT) {
        int frames = static_cast<int>((sizeBytes / 2u) / static_cast<size_t>(channels));
        if (frames > 0) {
            if (isAligned<int16_t>(bp)) {
                dsp.processPcm16(reinterpret_cast<int16_t*>(bp), frames, channels);
            } else {
                processUnalignedChunked<int16_t>(bp, frames, channels,
                    [&dsp](int16_t* b, int f, int c) { dsp.processPcm16(b, f, c); });
            }
            if (zeroLeak) zeroTrailingBytes(bp, sizeBytes, static_cast<size_t>(frames) * channels * 2u, 0);
        } else if (zeroLeak) {
            std::memset(bp, 0, sizeBytes);
        }
    } else if (encoding == ENCODING_PCM_FLOAT) {
        int frames = static_cast<int>((sizeBytes / 4u) / static_cast<size_t>(channels));
        if (frames > 0) {
            if (isAligned<float>(bp)) {
                dsp.processFloat32(reinterpret_cast<float*>(bp), frames, channels);
            } else {
                processUnalignedChunked<float>(bp, frames, channels,
                    [&dsp](float* b, int f, int c) { dsp.processFloat32(b, f, c); });
            }
            if (zeroLeak) zeroTrailingBytes(bp, sizeBytes, static_cast<size_t>(frames) * channels * 4u, 0);
        } else if (zeroLeak) {
            std::memset(bp, 0, sizeBytes);
        }
    } else if (encoding == ENCODING_PCM_8BIT) {
        int frames = static_cast<int>(sizeBytes / static_cast<size_t>(channels));
        if (frames > 0) {
            dsp.processPcm8(bp, frames, channels);
            if (zeroLeak) zeroTrailingBytes(bp, sizeBytes, static_cast<size_t>(frames) * channels, 128);
        } else if (zeroLeak) {
            std::memset(bp, 128, sizeBytes);
        }
    } else if (zeroLeak) {
        std::memset(bp, 0, sizeBytes);
    }
}

jint hooked_AR_readByte(
    JNIEnv* env, jobject thiz, jbyteArray audioData,
    jint offsetInBytes, jint sizeInBytes, jboolean isBlocking
) {
    if (!orig_AR_readByte) return -3;
    jint read = orig_AR_readByte(env, thiz, audioData, offsetInBytes, sizeInBytes, isBlocking);
    if (read <= 0 || env->ExceptionCheck() || !audioData || offsetInBytes < 0) return read;

    maybeReloadLiveConfigFallback();
    VoiceConfigPacket cfg = readActiveConfig();
    bool enabled  = (cfg.flags & kFlagEnabled) != 0;
    bool hardMute = (cfg.flags & kFlagMuteMic) != 0;
    bool zeroLeak = (cfg.flags & kFlagZeroLeak) != 0;
    if (!enabled && !hardMute) return read;

    jsize len = env->GetArrayLength(audioData);
    if (env->ExceptionCheck() || static_cast<jlong>(offsetInBytes) + read > len) {
        return (zeroLeak || hardMute) ? -3 : read;
    }

    auto sess = getOrCreateJavaSession(env, thiz);
    if (!sess) {
        return (zeroLeak || hardMute) ? -3 : read;
    }

    jbyte* ptr = env->GetByteArrayElements(audioData, nullptr);
    if (env->ExceptionCheck() || !ptr) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return (zeroLeak || hardMute) ? -3 : read;
    }

    uint8_t* bp = reinterpret_cast<uint8_t*>(ptr + offsetInBytes);
    {
        std::lock_guard<std::mutex> lock(sess->lock);
        syncJavaSessionConfig(sess.get(), cfg);
        processPcmBytes(sess->dsp, bp, static_cast<size_t>(read), sess->channels,
                        sess->encoding, hardMute, zeroLeak);
    }
    env->ReleaseByteArrayElements(audioData, ptr, 0);
    return read;
}

jint hooked_AR_readShort(
    JNIEnv* env, jobject thiz, jshortArray audioData,
    jint offsetInShorts, jint sizeInShorts, jboolean isBlocking
) {
    if (!orig_AR_readShort) return -3;
    jint read = orig_AR_readShort(env, thiz, audioData, offsetInShorts, sizeInShorts, isBlocking);
    if (read <= 0 || env->ExceptionCheck() || !audioData || offsetInShorts < 0) return read;

    maybeReloadLiveConfigFallback();
    VoiceConfigPacket cfg = readActiveConfig();
    bool enabled  = (cfg.flags & kFlagEnabled) != 0;
    bool hardMute = (cfg.flags & kFlagMuteMic) != 0;
    bool zeroLeak = (cfg.flags & kFlagZeroLeak) != 0;
    if (!enabled && !hardMute) return read;

    jsize len = env->GetArrayLength(audioData);
    if (env->ExceptionCheck() || static_cast<jlong>(offsetInShorts) + read > len) {
        return (zeroLeak || hardMute) ? -3 : read;
    }
    auto sess = getOrCreateJavaSession(env, thiz);
    if (!sess) return (zeroLeak || hardMute) ? -3 : read;

    jshort* ptr = env->GetShortArrayElements(audioData, nullptr);
    if (env->ExceptionCheck() || !ptr) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return (zeroLeak || hardMute) ? -3 : read;
    }
    {
        std::lock_guard<std::mutex> lock(sess->lock);
        syncJavaSessionConfig(sess.get(), cfg);
        int frames = read / sess->channels;
        if (hardMute || (zeroLeak && sess->encoding != ENCODING_PCM_16BIT)) {
            std::memset(ptr + offsetInShorts, 0, static_cast<size_t>(read) * sizeof(jshort));
        } else if (frames > 0) {
            sess->dsp.processPcm16(reinterpret_cast<int16_t*>(ptr + offsetInShorts), frames, sess->channels);
            if (zeroLeak) {
                size_t used = static_cast<size_t>(frames) * sess->channels;
                if (used < static_cast<size_t>(read)) {
                    std::memset(ptr + offsetInShorts + used, 0, (static_cast<size_t>(read) - used) * sizeof(jshort));
                }
            }
        } else if (zeroLeak) {
            std::memset(ptr + offsetInShorts, 0, static_cast<size_t>(read) * sizeof(jshort));
        }
    }
    env->ReleaseShortArrayElements(audioData, ptr, 0);
    return read;
}

jint hooked_AR_readFloat(
    JNIEnv* env, jobject thiz, jfloatArray audioData,
    jint offsetInFloats, jint sizeInFloats, jboolean isBlocking
) {
    if (!orig_AR_readFloat) return -3;
    jint read = orig_AR_readFloat(env, thiz, audioData, offsetInFloats, sizeInFloats, isBlocking);
    if (read <= 0 || env->ExceptionCheck() || !audioData || offsetInFloats < 0) return read;

    maybeReloadLiveConfigFallback();
    VoiceConfigPacket cfg = readActiveConfig();
    bool enabled  = (cfg.flags & kFlagEnabled) != 0;
    bool hardMute = (cfg.flags & kFlagMuteMic) != 0;
    bool zeroLeak = (cfg.flags & kFlagZeroLeak) != 0;
    if (!enabled && !hardMute) return read;

    jsize len = env->GetArrayLength(audioData);
    if (env->ExceptionCheck() || static_cast<jlong>(offsetInFloats) + read > len) {
        return (zeroLeak || hardMute) ? -3 : read;
    }
    auto sess = getOrCreateJavaSession(env, thiz);
    if (!sess) return (zeroLeak || hardMute) ? -3 : read;

    jfloat* ptr = env->GetFloatArrayElements(audioData, nullptr);
    if (env->ExceptionCheck() || !ptr) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return (zeroLeak || hardMute) ? -3 : read;
    }
    {
        std::lock_guard<std::mutex> lock(sess->lock);
        syncJavaSessionConfig(sess.get(), cfg);
        int frames = read / sess->channels;
        if (hardMute || (zeroLeak && sess->encoding != ENCODING_PCM_FLOAT)) {
            std::memset(ptr + offsetInFloats, 0, static_cast<size_t>(read) * sizeof(jfloat));
        } else if (frames > 0) {
            sess->dsp.processFloat32(ptr + offsetInFloats, frames, sess->channels);
            if (zeroLeak) {
                size_t used = static_cast<size_t>(frames) * sess->channels;
                if (used < static_cast<size_t>(read)) {
                    std::memset(ptr + offsetInFloats + used, 0, (static_cast<size_t>(read) - used) * sizeof(jfloat));
                }
            }
        } else if (zeroLeak) {
            std::memset(ptr + offsetInFloats, 0, static_cast<size_t>(read) * sizeof(jfloat));
        }
    }
    env->ReleaseFloatArrayElements(audioData, ptr, 0);
    return read;
}

jint hooked_AR_readBuf(
    JNIEnv* env, jobject thiz, jobject audioBuffer,
    jint sizeInBytes, jboolean isBlocking
) {
    if (!orig_AR_readBuf) return -3;
    jint read = orig_AR_readBuf(env, thiz, audioBuffer, sizeInBytes, isBlocking);
    if (read <= 0 || env->ExceptionCheck() || !audioBuffer) return read;

    maybeReloadLiveConfigFallback();
    VoiceConfigPacket cfg = readActiveConfig();
    bool enabled  = (cfg.flags & kFlagEnabled) != 0;
    bool hardMute = (cfg.flags & kFlagMuteMic) != 0;
    bool zeroLeak = (cfg.flags & kFlagZeroLeak) != 0;
    if (!enabled && !hardMute) return read;

    auto* base = static_cast<uint8_t*>(env->GetDirectBufferAddress(audioBuffer));
    jlong cap = env->GetDirectBufferCapacity(audioBuffer);
    if (env->ExceptionCheck() || !base || cap <= 0 || read > cap) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return (zeroLeak || hardMute) ? -3 : read;
    }

    auto sess = getOrCreateJavaSession(env, thiz);
    if (!sess) return (zeroLeak || hardMute) ? -3 : read;

    std::lock_guard<std::mutex> lock(sess->lock);
    syncJavaSessionConfig(sess.get(), cfg);
    processPcmBytes(sess->dsp, base, static_cast<size_t>(read), sess->channels,
                    sess->encoding, hardMute, zeroLeak);
    return read;
}

void hooked_AR_release(JNIEnv* env, jobject thiz) {
    if (!env->ExceptionCheck()) removeJavaSession(env, thiz);
    if (orig_AR_release) orig_AR_release(env, thiz);
}

void hooked_AR_finalize(JNIEnv* env, jobject thiz) {
    if (!env->ExceptionCheck()) removeJavaSession(env, thiz);
    if (orig_AR_finalize) orig_AR_finalize(env, thiz);
}

void installJavaAudioRecordHooks(zygisk::Api* api, JNIEnv* env) {
    JNINativeMethod methods[] = {
        {"native_read_in_byte_array",    "([BIIZ)I",                 reinterpret_cast<void*>(hooked_AR_readByte)},
        {"native_read_in_short_array",   "([SIIZ)I",                 reinterpret_cast<void*>(hooked_AR_readShort)},
        {"native_read_in_float_array",   "([FIIZ)I",                 reinterpret_cast<void*>(hooked_AR_readFloat)},
        {"native_read_in_direct_buffer", "(Ljava/lang/Object;IZ)I",  reinterpret_cast<void*>(hooked_AR_readBuf)},
        {"native_release",               "()V",                      reinterpret_cast<void*>(hooked_AR_release)},
    };
    api->hookJniNativeMethods(env, "android/media/AudioRecord", methods, 5);
    orig_AR_readByte  = reinterpret_cast<Fn_AR_readByte>(methods[0].fnPtr);
    orig_AR_readShort = reinterpret_cast<Fn_AR_readShort>(methods[1].fnPtr);
    orig_AR_readFloat = reinterpret_cast<Fn_AR_readFloat>(methods[2].fnPtr);
    orig_AR_readBuf   = reinterpret_cast<Fn_AR_readBuf>(methods[3].fnPtr);
    orig_AR_release   = reinterpret_cast<Fn_AR_release>(methods[4].fnPtr);

    // Hook native_finalize separately so core 5 hooks still succeed if removed in future Android
    JNINativeMethod fin[] = {
        {"native_finalize", "()V", reinterpret_cast<void*>(hooked_AR_finalize)},
    };
    api->hookJniNativeMethods(env, "android/media/AudioRecord", fin, 1);
    orig_AR_finalize = reinterpret_cast<Fn_AR_release>(fin[0].fnPtr);

    LOGI("Hooked Java AudioRecord JNI in %s (byte=%d short=%d float=%d buf=%d rel=%d fin=%d)",
         g_packageName.c_str(),
         orig_AR_readByte != nullptr, orig_AR_readShort != nullptr,
         orig_AR_readFloat != nullptr, orig_AR_readBuf != nullptr,
         orig_AR_release != nullptr, orig_AR_finalize != nullptr);
}

// -----------------------------------------------------------------------------
// AAudio Hooks
// -----------------------------------------------------------------------------
size_t bytesPerAAudioSample(aaudio_format_t format) {
    switch (format) {
        case AAUDIO_FORMAT_PCM_FLOAT:      return 4u;
        case AAUDIO_FORMAT_PCM_I32:        return 4u;
        case AAUDIO_FORMAT_PCM_I24_PACKED: return 3u;
        case AAUDIO_FORMAT_PCM_I16:        return 2u;
        default:                           return 0u; // Unknown — never guess larger size!
    }
}

void zeroAudioBuffer(void* audioData, int32_t numFrames, int actualChannels, aaudio_format_t format) {
    size_t bps = bytesPerAAudioSample(format);
    if (!audioData || numFrames <= 0 || actualChannels <= 0 || bps == 0u) return;
    std::memset(audioData, 0,
                static_cast<size_t>(numFrames) * static_cast<size_t>(actualChannels) * bps);
}

std::shared_ptr<StreamInfo> getOrCreateStreamInfo(AAudioStream* stream) {
    auto getDir = orig_AAudio_getDirection.load(std::memory_order_acquire);
    aaudio_direction_t dir = getDir ? getDir(stream) : -1;
    if (dir != AAUDIO_DIRECTION_INPUT) return nullptr;

    auto getSr  = orig_AAudio_getSampleRate.load(std::memory_order_acquire);
    auto getCh  = orig_AAudio_getChannelCount.load(std::memory_order_acquire);
    auto getFmt = orig_AAudio_getFormat.load(std::memory_order_acquire);
    int rawSr = getSr ? getSr(stream) : 48000;
    int rawCh = getCh ? getCh(stream) : 1;
    int sr = (rawSr >= 8000 && rawSr <= 192000) ? rawSr : 48000;
    int actualCh = (rawCh >= 1 && rawCh <= 32) ? rawCh : 1;
    aaudio_format_t fmt = getFmt ? getFmt(stream) : AAUDIO_FORMAT_PCM_I16;

    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_streams.find(stream);
        if (it != g_streams.end()) {
            auto& existing = it->second;
            // Detect reused AAudioStream* pointer with different parameters
            if (existing->sampleRate == sr && existing->actualChannels == actualCh && existing->format == fmt) {
                return existing;
            }
            g_streams.erase(it);
        }
    }

    auto info = std::make_shared<StreamInfo>();
    info->direction = dir;
    info->sampleRate = sr;
    info->actualChannels = actualCh;
    info->channels = (actualCh <= 8) ? actualCh : 8;
    info->format = fmt;

    VoiceConfigPacket cfg = readActiveConfig();
    info->dsp.prepare(info->sampleRate, info->channels);
    info->dsp.setConfig(cfg);
    info->lastSeq = cfg.sequence;
    info->lastFlags = cfg.flags;

    std::lock_guard<std::mutex> lock(g_stateMutex);
    auto [it, inserted] = g_streams.emplace(stream, info);
    return it->second;
}

bool processCaptureBuffer(AAudioStream* stream, void* audioData, int32_t numFrames) {
    if (!stream || !audioData || numFrames <= 0) return true;

    auto getDir = orig_AAudio_getDirection.load(std::memory_order_acquire);
    if (getDir && getDir(stream) != AAUDIO_DIRECTION_INPUT) return true;

    maybeReloadLiveConfigFallback();
    const VoiceConfigPacket cfg = readActiveConfig();
    const bool enabled  = (cfg.flags & kFlagEnabled) != 0;
    const bool hardMute = (cfg.flags & kFlagMuteMic) != 0;
    const bool zeroLeak = (cfg.flags & kFlagZeroLeak) != 0;
    if (!enabled && !hardMute) return true;

    auto info = getOrCreateStreamInfo(stream);
    if (!info) return !(zeroLeak || hardMute);

    std::lock_guard<std::mutex> sLock(info->lock);
    if (info->closing || info->direction != AAUDIO_DIRECTION_INPUT) return true;

    if (hardMute) {
        zeroAudioBuffer(audioData, numFrames, info->actualChannels, info->format);
        return true;
    }
    if (info->lastSeq != cfg.sequence || info->lastFlags != cfg.flags) {
        info->dsp.setConfig(cfg);
        info->lastSeq = cfg.sequence;
        info->lastFlags = cfg.flags;
    }

    auto* bp = static_cast<uint8_t*>(audioData);
    if (info->format == AAUDIO_FORMAT_PCM_FLOAT) {
        if (isAligned<float>(bp)) {
            info->dsp.processFloat32(reinterpret_cast<float*>(bp), numFrames, info->actualChannels);
        } else {
            processUnalignedChunked<float>(bp, numFrames, info->actualChannels,
                [&info](float* b, int f, int c) { info->dsp.processFloat32(b, f, c); });
        }
    } else if (info->format == AAUDIO_FORMAT_PCM_I16) {
        if (isAligned<int16_t>(bp)) {
            info->dsp.processPcm16(reinterpret_cast<int16_t*>(bp), numFrames, info->actualChannels);
        } else {
            processUnalignedChunked<int16_t>(bp, numFrames, info->actualChannels,
                [&info](int16_t* b, int f, int c) { info->dsp.processPcm16(b, f, c); });
        }
    } else if (zeroLeak) {
        zeroAudioBuffer(audioData, numFrames, info->actualChannels, info->format);
        if (bytesPerAAudioSample(info->format) == 0u) return false;
    }
    return true;
}

aaudio_result_t hooked_AAudioStream_read(
    AAudioStream* stream, void* buffer, int32_t numFrames, int64_t timeoutNanoseconds
) {
    auto fn = orig_AAudio_read.load(std::memory_order_acquire);
    if (!fn) {
        resolveAAudioSymbols();
        fn = orig_AAudio_read.load(std::memory_order_acquire);
    }
    if (!fn) return AAUDIO_ERROR_DISCONNECTED;

    aaudio_result_t framesRead = fn(stream, buffer, numFrames, timeoutNanoseconds);
    if (framesRead > 0 && buffer != nullptr) {
        if (!processCaptureBuffer(stream, buffer, framesRead)) {
            return AAUDIO_ERROR_DISCONNECTED;
        }
    }
    return framesRead;
}

aaudio_data_callback_result_t proxy_AAudioDataCallback(
    AAudioStream* stream, void* userData, void* audioData, int32_t numFrames
) {
    auto* wrap = static_cast<CallbackWrapper*>(userData);
    if (!wrap || !wrap->realCb) return 1;
    if (audioData && numFrames > 0) {
        if (!processCaptureBuffer(stream, audioData, numFrames)) {
            return 1; // Stop callback stream rather than leaking raw audio
        }
    }
    return wrap->realCb(stream, wrap->realUserData, audioData, numFrames);
}

void hooked_AAudioStreamBuilder_setDataCallback(
    AAudioStreamBuilder* builder, AAudioStream_dataCallback callback, void* userData
) {
    auto fn = orig_AAudioBuilder_setDataCallback.load(std::memory_order_acquire);
    if (!fn) {
        resolveAAudioSymbols();
        fn = orig_AAudioBuilder_setDataCallback.load(std::memory_order_acquire);
    }
    if (!fn) return;
    if (!callback) {
        fn(builder, nullptr, userData);
        return;
    }

    CallbackWrapper* wrap = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        for (auto& existing : g_callbackWrappers) {
            if (existing->realCb == callback && existing->realUserData == userData) {
                wrap = existing.get();
                break;
            }
        }
        if (!wrap) {
            g_callbackWrappers.push_back(std::make_unique<CallbackWrapper>(CallbackWrapper{callback, userData}));
            wrap = g_callbackWrappers.back().get();
        }
    }
    fn(builder, proxy_AAudioDataCallback, wrap);
}

aaudio_result_t hooked_AAudioStream_close(AAudioStream* stream) {
    std::shared_ptr<StreamInfo> info;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_streams.find(stream);
        if (it != g_streams.end()) {
            info = it->second;
            g_streams.erase(it);
        }
    }
    if (info) {
        std::lock_guard<std::mutex> sLock(info->lock);
        info->closing = true;
    }
    auto fn = orig_AAudio_close.load(std::memory_order_acquire);
    return fn ? fn(stream) : 0;
}

// -----------------------------------------------------------------------------
// OpenSL ES Recorder Capture Hooks (shared_ptr + per-state lock, zero UAF!)
// -----------------------------------------------------------------------------
void proxy_SlRecorderCallback(SLAndroidSimpleBufferQueueItf bq, void* context) {
    std::shared_ptr<SlRecorderState> st;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slQueues.find(bq);
        if (it != g_slQueues.end()) st = it->second;
    }
    if (!st) return;

    maybeReloadLiveConfigFallback();
    const VoiceConfigPacket cfg = readActiveConfig();
    slAndroidSimpleBufferQueueCallback realCb = nullptr;
    void* realCtx = nullptr;

    {
        std::lock_guard<std::mutex> sLock(st->lock);
        realCb = st->realCb;
        realCtx = (st->realCtx != nullptr) ? st->realCtx : context;

        if (!st->queue.empty()) {
            SlQueuedBuf buf = st->queue.front();
            st->queue.pop_front();
            const bool enabled  = (cfg.flags & kFlagEnabled) != 0;
            const bool hardMute = (cfg.flags & kFlagMuteMic) != 0;
            const bool zeroLeak = (cfg.flags & kFlagZeroLeak) != 0;
            if (buf.data && buf.sizeBytes > 0 && (enabled || hardMute)) {
                auto* bp = static_cast<uint8_t*>(buf.data);
                const uint8_t silence = (!st->isFloat && st->bitsPerSample == 8) ? 128 : 0;
                if (hardMute) {
                    std::memset(bp, silence, buf.sizeBytes);
                } else {
                    if (st->lastSeq != cfg.sequence || st->lastFlags != cfg.flags) {
                        st->dsp.setConfig(cfg);
                        st->lastSeq = cfg.sequence;
                        st->lastFlags = cfg.flags;
                    }
                    if (st->isFloat && buf.sizeBytes >= 4u) {
                        int frames = static_cast<int>(buf.sizeBytes / (4u * static_cast<size_t>(st->actualChannels)));
                        if (frames > 0) {
                            if (isAligned<float>(bp)) {
                                st->dsp.processFloat32(reinterpret_cast<float*>(bp), frames, st->actualChannels);
                            } else {
                                processUnalignedChunked<float>(bp, frames, st->actualChannels,
                                    [&st](float* b, int f, int c) { st->dsp.processFloat32(b, f, c); });
                            }
                            if (zeroLeak) zeroTrailingBytes(bp, buf.sizeBytes, static_cast<size_t>(frames) * st->actualChannels * 4u, 0);
                        } else if (zeroLeak) {
                            std::memset(bp, 0, buf.sizeBytes);
                        }
                    } else if (st->bitsPerSample == 16 && buf.sizeBytes >= 2u) {
                        int frames = static_cast<int>(buf.sizeBytes / (2u * static_cast<size_t>(st->actualChannels)));
                        if (frames > 0) {
                            if (isAligned<int16_t>(bp)) {
                                st->dsp.processPcm16(reinterpret_cast<int16_t*>(bp), frames, st->actualChannels);
                            } else {
                                processUnalignedChunked<int16_t>(bp, frames, st->actualChannels,
                                    [&st](int16_t* b, int f, int c) { st->dsp.processPcm16(b, f, c); });
                            }
                            if (zeroLeak) zeroTrailingBytes(bp, buf.sizeBytes, static_cast<size_t>(frames) * st->actualChannels * 2u, 0);
                        } else if (zeroLeak) {
                            std::memset(bp, 0, buf.sizeBytes);
                        }
                    } else if (st->bitsPerSample == 8) {
                        int frames = static_cast<int>(buf.sizeBytes / static_cast<size_t>(st->actualChannels));
                        if (frames > 0) {
                            st->dsp.processPcm8(bp, frames, st->actualChannels);
                            if (zeroLeak) zeroTrailingBytes(bp, buf.sizeBytes, static_cast<size_t>(frames) * st->actualChannels, 128);
                        } else if (zeroLeak) {
                            std::memset(bp, 128, buf.sizeBytes);
                        }
                    } else if (zeroLeak) {
                        std::memset(bp, 0, buf.sizeBytes);
                    }
                }
            }
        }
    }
    if (realCb) realCb(bq, realCtx);
}

SLresult hooked_SlEnqueue(SLAndroidSimpleBufferQueueItf self, const void* pBuffer, SLuint32 size) {
    std::shared_ptr<SlRecorderState> st;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slQueues.find(self);
        if (it != g_slQueues.end()) st = it->second;
    }
    if (!st || !st->origVtable || !st->origVtable->Enqueue) return SL_RESULT_INTERNAL_ERROR;

    SlQueuedBuf pushed{const_cast<void*>(pBuffer), size};
    {
        std::lock_guard<std::mutex> sLock(st->lock);
        st->queue.push_back(pushed);
    }

    SLresult res = st->origVtable->Enqueue(self, pBuffer, size);
    if (res != SL_RESULT_SUCCESS) {
        std::lock_guard<std::mutex> sLock(st->lock);
        for (auto it = st->queue.rbegin(); it != st->queue.rend(); ++it) {
            if (it->data == pushed.data && it->sizeBytes == pushed.sizeBytes) {
                st->queue.erase(std::next(it).base());
                break;
            }
        }
    }
    return res;
}

SLresult hooked_SlRegisterCallback(
    SLAndroidSimpleBufferQueueItf self, slAndroidSimpleBufferQueueCallback callback, void* pContext
) {
    std::shared_ptr<SlRecorderState> st;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slQueues.find(self);
        if (it != g_slQueues.end()) st = it->second;
    }
    if (!st || !st->origVtable || !st->origVtable->RegisterCallback) return SL_RESULT_INTERNAL_ERROR;
    {
        std::lock_guard<std::mutex> sLock(st->lock);
        st->realCb = callback;
        st->realCtx = pContext;
    }
    return st->origVtable->RegisterCallback(self, proxy_SlRecorderCallback, pContext);
}

SLresult hooked_SlClear(SLAndroidSimpleBufferQueueItf self) {
    std::shared_ptr<SlRecorderState> st;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slQueues.find(self);
        if (it != g_slQueues.end()) st = it->second;
    }
    if (!st || !st->origVtable || !st->origVtable->Clear) return SL_RESULT_INTERNAL_ERROR;
    {
        std::lock_guard<std::mutex> sLock(st->lock);
        st->queue.clear();
    }
    return st->origVtable->Clear(self);
}

void hooked_SlRecorderDestroy(SLObjectItf self) {
    void (*origDestroy)(SLObjectItf) = nullptr;
    std::shared_ptr<SlRecorderState> kept;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        origDestroy = g_origRecorderObjVtable.Destroy;
        auto it = g_slRecorderObjs.find(self);
        if (it != g_slRecorderObjs.end()) {
            kept = it->second;
            g_slRecorderObjs.erase(it);
            for (auto qit = g_slQueues.begin(); qit != g_slQueues.end(); ) {
                if (qit->second == kept) qit = g_slQueues.erase(qit);
                else ++qit;
            }
        }
    }
    if (origDestroy) origDestroy(self);
}

SLresult hooked_SlRecorderGetInterface(SLObjectItf self, const SLInterfaceID iid, void* pInterface) {
    SLresult (*origGetItf)(SLObjectItf, const SLInterfaceID, void*) = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        origGetItf = g_origRecorderObjVtable.GetInterface;
    }
    if (!origGetItf) return SL_RESULT_INTERNAL_ERROR;

    SLresult res = origGetItf(self, iid, pInterface);
    if (res == SL_RESULT_SUCCESS && pInterface && iid &&
        std::memcmp(iid, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, sizeof(*iid)) == 0) {
        auto* outItf = reinterpret_cast<SLAndroidSimpleBufferQueueItf*>(pInterface);
        SLAndroidSimpleBufferQueueItf bq = *outItf;
        if (bq && *bq) {
            std::lock_guard<std::mutex> lock(g_stateMutex);
            auto it = g_slRecorderObjs.find(self);
            if (it != g_slRecorderObjs.end() && g_slQueues.find(bq) == g_slQueues.end()) {
                std::shared_ptr<SlRecorderState> st = it->second;
                st->origVtable = *bq;
                st->patchedVtable = **bq;
                st->patchedVtable.Enqueue = hooked_SlEnqueue;
                st->patchedVtable.RegisterCallback = hooked_SlRegisterCallback;
                st->patchedVtable.Clear = hooked_SlClear;
                auto* mutableSlot = const_cast<const SLAndroidSimpleBufferQueueItf_**>(bq);
                PageProtGuard guard(mutableSlot, sizeof(void*));
                if (guard.ok) {
                    __atomic_store_n(mutableSlot, &st->patchedVtable, __ATOMIC_RELEASE);
                    g_slQueues[bq] = st;
                }
            }
        }
    }
    return res;
}

SLresult hooked_SlCreateAudioRecorder(
    SLEngineItf self, SLObjectItf* pRecorder, SLDataSource* pAudioSrc, SLDataSink* pAudioSnk,
    SLuint32 numInterfaces, const SLInterfaceID* pInterfaceIds, const SLboolean* pInterfaceRequired
) {
    SLresult (*origCreate)(
        SLEngineItf, SLObjectItf*, SLDataSource*, SLDataSink*,
        SLuint32, const SLInterfaceID*, const SLboolean*) = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        origCreate = g_origEngineVtable.CreateAudioRecorder;
    }
    if (!origCreate) return SL_RESULT_INTERNAL_ERROR;

    SLresult res = origCreate(
        self, pRecorder, pAudioSrc, pAudioSnk, numInterfaces, pInterfaceIds, pInterfaceRequired);

    if (res == SL_RESULT_SUCCESS && pRecorder && *pRecorder) {
        int sr = 48000, rawCh = 1, bps = 16;
        bool isFloat = false;
        if (pAudioSnk && pAudioSnk->pFormat) {
            auto* baseFmt = static_cast<SLDataFormat_PCM*>(pAudioSnk->pFormat);
            if (baseFmt->formatType == SL_DATAFORMAT_PCM) {
                if (baseFmt->samplesPerSec > 0) sr = static_cast<int>(baseFmt->samplesPerSec / 1000u);
                if (baseFmt->numChannels > 0) rawCh = static_cast<int>(baseFmt->numChannels);
                if (baseFmt->bitsPerSample > 0) bps = static_cast<int>(baseFmt->bitsPerSample);
            } else if (baseFmt->formatType == SL_ANDROID_DATAFORMAT_PCM_EX) {
                auto* exFmt = static_cast<SLAndroidDataFormat_PCM_EX*>(pAudioSnk->pFormat);
                if (exFmt->sampleRate > 0) sr = static_cast<int>(exFmt->sampleRate / 1000u);
                if (exFmt->numChannels > 0) rawCh = static_cast<int>(exFmt->numChannels);
                if (exFmt->bitsPerSample > 0) bps = static_cast<int>(exFmt->bitsPerSample);
                isFloat = (exFmt->representation == SL_ANDROID_PCM_REPRESENTATION_FLOAT);
            }
        }
        auto st = std::make_shared<SlRecorderState>();
        st->sampleRate = (sr >= 8000 && sr <= 192000) ? sr : 48000;
        st->actualChannels = (rawCh >= 1 && rawCh <= 32) ? rawCh : 1;
        st->channels = (st->actualChannels <= 8) ? st->actualChannels : 8;
        st->bitsPerSample = bps;
        st->isFloat = isFloat;

        VoiceConfigPacket cfg = readActiveConfig();
        st->dsp.prepare(st->sampleRate, st->channels);
        st->dsp.setConfig(cfg);
        st->lastSeq = cfg.sequence;
        st->lastFlags = cfg.flags;

        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_slRecorderObjs[*pRecorder] = st;

        if (!g_recorderObjPatched.load(std::memory_order_acquire) && **pRecorder) {
            auto* vtbl = const_cast<SLObjectItf_*>(**pRecorder);
            SLObjectItf_ snapshot = *vtbl;
            PageProtGuard guard(vtbl, sizeof(SLObjectItf_));
            if (guard.ok) {
                g_origRecorderObjVtable = snapshot;
                if (vtbl->GetInterface != hooked_SlRecorderGetInterface)
                    __atomic_store_n(&vtbl->GetInterface, hooked_SlRecorderGetInterface, __ATOMIC_RELEASE);
                if (vtbl->Destroy != hooked_SlRecorderDestroy)
                    __atomic_store_n(&vtbl->Destroy, hooked_SlRecorderDestroy, __ATOMIC_RELEASE);
                g_recorderObjPatched.store(true, std::memory_order_release);
            }
        }
    }
    return res;
}

SLresult hooked_SlEngineGetInterface(SLObjectItf self, const SLInterfaceID iid, void* pInterface) {
    SLresult (*origGetItf)(SLObjectItf, const SLInterfaceID, void*) = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        origGetItf = g_origEngineObjVtable.GetInterface;
    }
    if (!origGetItf) return SL_RESULT_INTERNAL_ERROR;

    SLresult res = origGetItf(self, iid, pInterface);
    if (res == SL_RESULT_SUCCESS && pInterface && iid &&
        std::memcmp(iid, SL_IID_ENGINE, sizeof(*iid)) == 0) {
        auto* out = reinterpret_cast<SLEngineItf*>(pInterface);
        if (out && *out && **out) {
            std::lock_guard<std::mutex> lock(g_stateMutex);
            if (!g_enginePatched.load(std::memory_order_acquire)) {
                auto* vtbl = const_cast<SLEngineItf_*>(**out);
                SLEngineItf_ snapshot = *vtbl;
                PageProtGuard guard(vtbl, sizeof(SLEngineItf_));
                if (guard.ok) {
                    g_origEngineVtable = snapshot;
                    __atomic_store_n(&vtbl->CreateAudioRecorder, hooked_SlCreateAudioRecorder, __ATOMIC_RELEASE);
                    g_enginePatched.store(true, std::memory_order_release);
                }
            }
        }
    }
    return res;
}

SLresult hooked_slCreateEngine(
    SLObjectItf* pEngine, SLuint32 numOptions, const SLEngineOption* pEngineOptions,
    SLuint32 numInterfaces, const SLInterfaceID* pInterfaceIds, const SLboolean* pInterfaceRequired
) {
    auto fn = orig_slCreateEngine.load(std::memory_order_acquire);
    if (!fn) {
        refreshOpenSLHandle();
        void* lib = g_openslLibHandle.load(std::memory_order_acquire);
        if (lib) {
            DlErrorGuard guard;
            auto ldSym = loader_dlsym.load(std::memory_order_acquire);
            void* p = ldSym ? ldSym(lib, "slCreateEngine", __builtin_extract_return_addr(__builtin_return_address(0))) : nullptr;
            if (p) {
                fn = reinterpret_cast<Fn_slCreateEngine>(p);
                orig_slCreateEngine.store(fn, std::memory_order_release);
            }
        }
    }
    if (!fn) return SL_RESULT_FEATURE_UNSUPPORTED;

    SLresult res = fn(pEngine, numOptions, pEngineOptions, numInterfaces, pInterfaceIds, pInterfaceRequired);
    if (res == SL_RESULT_SUCCESS && pEngine && *pEngine && **pEngine) {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        if (!g_engineObjPatched.load(std::memory_order_acquire)) {
            auto* vtbl = const_cast<SLObjectItf_*>(**pEngine);
            SLObjectItf_ snapshot = *vtbl;
            PageProtGuard guard(vtbl, sizeof(SLObjectItf_));
            if (guard.ok) {
                g_origEngineObjVtable = snapshot;
                __atomic_store_n(&vtbl->GetInterface, hooked_SlEngineGetInterface, __ATOMIC_RELEASE);
                g_engineObjPatched.store(true, std::memory_order_release);
            }
        }
    }
    return res;
}

// -----------------------------------------------------------------------------
// Linker-namespace-safe loader hooks (ONLY installed when __loader_* exist, API 26+)
// -----------------------------------------------------------------------------
__attribute__((noinline))
void* hooked_dlsym(void* handle, const char* symbol) {
    const void* caller = __builtin_extract_return_addr(__builtin_return_address(0));
    auto ld = loader_dlsym.load(std::memory_order_acquire);
    void* real = ld ? ld(handle, symbol, caller) : orig_dlsym.load(std::memory_order_acquire)(handle, symbol);
    if (!real || !symbol) return real;

    bool isAAudio = (handle == nullptr || handle == RTLD_DEFAULT || handle == RTLD_NEXT ||
                     handle == g_aaudioLibHandle.load(std::memory_order_acquire));
    bool isOpenSL = (handle == nullptr || handle == RTLD_DEFAULT || handle == RTLD_NEXT ||
                     handle == g_openslLibHandle.load(std::memory_order_acquire));
    if (isAAudio) {
        if (std::strcmp(symbol, "AAudioStream_read") == 0) {
            if (!orig_AAudio_read.load(std::memory_order_acquire))
                orig_AAudio_read.store(reinterpret_cast<Fn_AAudio_read>(real), std::memory_order_release);
            resolveAAudioSymbols();
            return reinterpret_cast<void*>(hooked_AAudioStream_read);
        }
        if (std::strcmp(symbol, "AAudioStreamBuilder_setDataCallback") == 0) {
            if (!orig_AAudioBuilder_setDataCallback.load(std::memory_order_acquire))
                orig_AAudioBuilder_setDataCallback.store(reinterpret_cast<Fn_AAudioBuilder_setDataCallback>(real), std::memory_order_release);
            resolveAAudioSymbols();
            return reinterpret_cast<void*>(hooked_AAudioStreamBuilder_setDataCallback);
        }
        if (std::strcmp(symbol, "AAudioStream_close") == 0) {
            if (!orig_AAudio_close.load(std::memory_order_acquire))
                orig_AAudio_close.store(reinterpret_cast<Fn_AAudio_close>(real), std::memory_order_release);
            resolveAAudioSymbols();
            return reinterpret_cast<void*>(hooked_AAudioStream_close);
        }
    }
    if (isOpenSL && std::strcmp(symbol, "slCreateEngine") == 0) {
        if (!orig_slCreateEngine.load(std::memory_order_acquire))
            orig_slCreateEngine.store(reinterpret_cast<Fn_slCreateEngine>(real), std::memory_order_release);
        refreshOpenSLHandle();
        return reinterpret_cast<void*>(hooked_slCreateEngine);
    }
    return real;
}

void* hooked_dlopen(const char* filename, int flags);
void* hooked_android_dlopen_ext(const char* filename, int flags, const void* extinfo);

void installAudioHooksLocked() {
    resolveLoaderSymbolsOnce();
    resolveAAudioSymbols();
    refreshOpenSLHandle();

    // Pre-populate fallbacks BEFORE patching PLT slots to eliminate nullptr race
    if (!orig_dlsym.load(std::memory_order_acquire))
        orig_dlsym.store(&dlsym, std::memory_order_release);
    if (!orig_dlopen.load(std::memory_order_acquire))
        orig_dlopen.store(&dlopen, std::memory_order_release);
    if (!orig_android_dlopen_ext.load(std::memory_order_acquire))
        orig_android_dlopen_ext.store(reinterpret_cast<Fn_android_dlopen_ext>(&android_dlopen_ext), std::memory_order_release);

    void* dummyRead = reinterpret_cast<void*>(orig_AAudio_read.load(std::memory_order_acquire));
    void* dummyCb = reinterpret_cast<void*>(orig_AAudioBuilder_setDataCallback.load(std::memory_order_acquire));
    void* dummyClose = reinterpret_cast<void*>(orig_AAudio_close.load(std::memory_order_acquire));
    void* dummySl = reinterpret_cast<void*>(orig_slCreateEngine.load(std::memory_order_acquire));
    void* dummySym = reinterpret_cast<void*>(orig_dlsym.load(std::memory_order_acquire));
    void* dummyDlopen = reinterpret_cast<void*>(orig_dlopen.load(std::memory_order_acquire));
    void* dummyDlopenExt = reinterpret_cast<void*>(orig_android_dlopen_ext.load(std::memory_order_acquire));

    std::vector<vf_plt::HookEntry> entries;
    entries.reserve(7);
    entries.push_back({"AAudioStream_read", reinterpret_cast<void*>(hooked_AAudioStream_read), &dummyRead, 0});
    entries.push_back({"AAudioStreamBuilder_setDataCallback", reinterpret_cast<void*>(hooked_AAudioStreamBuilder_setDataCallback), &dummyCb, 0});
    entries.push_back({"AAudioStream_close", reinterpret_cast<void*>(hooked_AAudioStream_close), &dummyClose, 0});
    entries.push_back({"slCreateEngine", reinterpret_cast<void*>(hooked_slCreateEngine), &dummySl, 0});

    // Only hook dlsym/dlopen/android_dlopen_ext on API 26+ where __loader_* exists!
    const bool hasLoaderDlsym = loader_dlsym.load(std::memory_order_acquire) != nullptr;
    const bool hasLoaderDlopen = loader_dlopen.load(std::memory_order_acquire) != nullptr;
    const bool hasLoaderExt = loader_android_dlopen_ext.load(std::memory_order_acquire) != nullptr;
    int idxSym = -1, idxDlopen = -1, idxExt = -1;
    if (hasLoaderDlsym) {
        idxSym = static_cast<int>(entries.size());
        entries.push_back({"dlsym", reinterpret_cast<void*>(hooked_dlsym), &dummySym, 0});
    }
    if (hasLoaderDlopen) {
        idxDlopen = static_cast<int>(entries.size());
        entries.push_back({"dlopen", reinterpret_cast<void*>(hooked_dlopen), &dummyDlopen, 0});
    }
    if (hasLoaderExt) {
        idxExt = static_cast<int>(entries.size());
        entries.push_back({"android_dlopen_ext", reinterpret_cast<void*>(hooked_android_dlopen_ext), &dummyDlopenExt, 0});
    }

    // Single dl_iterate_phdr pass for all symbols!
    int total = vf_plt::hookSymbolsAllLoaded(entries.data(), entries.size(), nullptr, true);

    if (!orig_AAudio_read.load() && dummyRead) orig_AAudio_read.store(reinterpret_cast<Fn_AAudio_read>(dummyRead), std::memory_order_release);
    if (!orig_AAudioBuilder_setDataCallback.load() && dummyCb) orig_AAudioBuilder_setDataCallback.store(reinterpret_cast<Fn_AAudioBuilder_setDataCallback>(dummyCb), std::memory_order_release);
    if (!orig_AAudio_close.load() && dummyClose) orig_AAudio_close.store(reinterpret_cast<Fn_AAudio_close>(dummyClose), std::memory_order_release);
    if (!orig_slCreateEngine.load() && dummySl) orig_slCreateEngine.store(reinterpret_cast<Fn_slCreateEngine>(dummySl), std::memory_order_release);

    if (total > 0) {
        LOGI("Patched app audio PLT slots in %s (read=%d cb=%d close=%d opensl=%d dlsym=%d dlopen=%d ext=%d)",
             g_packageName.c_str(),
             entries[0].patchedCount, entries[1].patchedCount, entries[2].patchedCount, entries[3].patchedCount,
             idxSym >= 0 ? entries[idxSym].patchedCount : 0,
             idxDlopen >= 0 ? entries[idxDlopen].patchedCount : 0,
             idxExt >= 0 ? entries[idxExt].patchedCount : 0);
    }
}

bool isRelevantLibraryLoad(const char* filename) {
    if (!filename || filename[0] == '\0') return false;
    return std::strstr(filename, "/data/") != nullptr ||
           std::strstr(filename, "aaudio") != nullptr ||
           std::strstr(filename, "OpenSL") != nullptr ||
           std::strstr(filename, "webrtc") != nullptr ||
           std::strstr(filename, "audio") != nullptr ||
           std::strstr(filename, "voice") != nullptr ||
           std::strchr(filename, '/') == nullptr;
}

void installAudioHooks() {
    resolveLoaderSymbolsOnce();
    resolveAAudioSymbols();
    refreshOpenSLHandle();
    std::unique_lock<std::mutex> lock(g_hookMutex, std::try_to_lock);
    if (!lock.owns_lock()) return; // avoid AB-BA deadlock with g_dl_mutex
    installAudioHooksLocked();
}

__attribute__((noinline))
void* hooked_dlopen(const char* filename, int flags) {
    thread_local bool inHook = false;
    const void* caller = __builtin_extract_return_addr(__builtin_return_address(0));
    auto ld = loader_dlopen.load(std::memory_order_acquire);
    void* handle = ld ? ld(filename, flags, caller) : orig_dlopen.load(std::memory_order_acquire)(filename, flags);
    if (handle && !inHook && isRelevantLibraryLoad(filename)) {
        DlErrorGuard guard;
        inHook = true;
        installAudioHooks();
        inHook = false;
    }
    return handle;
}

__attribute__((noinline))
void* hooked_android_dlopen_ext(const char* filename, int flags, const void* extinfo) {
    thread_local bool inHook = false;
    const void* caller = __builtin_extract_return_addr(__builtin_return_address(0));
    auto ld = loader_android_dlopen_ext.load(std::memory_order_acquire);
    void* handle = ld ? ld(filename, flags, extinfo, caller)
                      : orig_android_dlopen_ext.load(std::memory_order_acquire)(filename, flags, extinfo);
    if (handle && !inHook && isRelevantLibraryLoad(filename)) {
        DlErrorGuard guard;
        inHook = true;
        installAudioHooks();
        inHook = false;
    }
    return handle;
}

void installAllHooksOnce() {
    std::lock_guard<std::mutex> lock(g_hookMutex);
    if (g_hooksInstalled) return;
    g_hooksInstalled = true;

    installAudioHooksLocked();

    std::thread([]() {
        for (int i = 0; i < 60; ++i) {
            usleep(i < 20 ? 350000 : 1500000);
            installAudioHooks();
        }
    }).detach();
}

// -----------------------------------------------------------------------------
// Socket & sealed memfd SCM_RIGHTS helpers (SIGPIPE-safe!)
// -----------------------------------------------------------------------------
bool isValidPackageName(const std::string& pkg) {
    if (pkg.empty() || pkg.size() > 256) return false;
    for (char c : pkg) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '.' || c == '_';
        if (!ok) return false;
    }
    return true;
}

bool readExact(int fd, void* buf, size_t len) {
    auto* p = static_cast<uint8_t*>(buf);
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, p + got, len - got);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        got += static_cast<size_t>(n);
    }
    return true;
}

bool writeExact(int fd, const void* buf, size_t len) {
    const auto* p = static_cast<const uint8_t*>(buf);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool sendFdWithByte(int sockFd, int fdToSend, uint8_t tag) {
    struct iovec iov{&tag, 1};
    char cmsgBuf[CMSG_SPACE(sizeof(int))] = {};
    struct msghdr msg{};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cmsgBuf;
    msg.msg_controllen = sizeof(cmsgBuf);
    struct cmsghdr* cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(cmsg), &fdToSend, sizeof(int));
    for (;;) {
        ssize_t n = sendmsg(sockFd, &msg, MSG_NOSIGNAL);
        if (n == 1) return true;
        if (n < 0 && errno == EINTR) continue;
        return false;
    }
}

int recvFdWithByte(int sockFd, uint8_t& tagOut) {
    tagOut = 0;
    struct iovec iov{&tagOut, 1};
    char cmsgBuf[CMSG_SPACE(sizeof(int))] = {};
    struct msghdr msg{};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cmsgBuf;
    msg.msg_controllen = sizeof(cmsgBuf);
    ssize_t n = -1;
    errno = 0;
    do {
        n = recvmsg(sockFd, &msg, MSG_CMSG_CLOEXEC);
    } while (n < 0 && errno == EINTR);
    if (n != 1 || (msg.msg_flags & MSG_CTRUNC) != 0) {
        LOGW("recvFdWithByte hdr: n=%zd flags=0x%x clen=%zu errno=%d",
             n, msg.msg_flags, static_cast<size_t>(msg.msg_controllen), errno);
        return -1;
    }

    int foundFd = -1;
    for (struct cmsghdr* cmsg = CMSG_FIRSTHDR(&msg); cmsg != nullptr; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
        if (cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_RIGHTS &&
            cmsg->cmsg_len >= CMSG_LEN(sizeof(int))) {
            size_t fdCount = (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            const auto* fds = reinterpret_cast<const int*>(CMSG_DATA(cmsg));
            for (size_t i = 0; i < fdCount; ++i) {
                if (foundFd < 0) foundFd = fds[i];
                else close(fds[i]);
            }
        }
    }
    if (foundFd < 0) {
        LOGW("recvFdWithByte no SCM_RIGHTS: tag=%u flags=0x%x clen=%zu",
             tagOut, msg.msg_flags, static_cast<size_t>(msg.msg_controllen));
    }
    return foundFd;
}

// -----------------------------------------------------------------------------
// Root Companion State (sealed memfd + separate O_RDONLY fd + mutex seqlock)
// -----------------------------------------------------------------------------
int g_companionMemfdRw = -1;
int g_companionMemfdRo = -1;
SharedConfigPage* g_companionPage = nullptr;
VoiceConfigPacket g_lastCompanionPkt{};
bool g_hasCompanionPkt = false;
bool g_companionMemReady = false;
std::mutex g_companionWriteMutex;
std::mutex g_companionInitMutex;

bool loadRootConfigFile(VoiceConfigPacket& out, time_t* secOut = nullptr, long* nsecOut = nullptr, ino_t* inoOut = nullptr) {
    int fd = open(kConfigPathRoot, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size != static_cast<off_t>(sizeof(VoiceConfigPacket))) {
        close(fd);
        return false;
    }
    if (secOut && nsecOut && inoOut &&
        st.st_mtim.tv_sec == *secOut &&
        st.st_mtim.tv_nsec == *nsecOut &&
        st.st_ino == *inoOut) {
        close(fd);
        return false;
    }
    VoiceConfigPacket loaded{};
    bool ok = readExact(fd, &loaded, sizeof(loaded));
    close(fd);
    if (!ok || !isConfigValid(loaded)) return false;
    if (secOut) *secOut = st.st_mtim.tv_sec;
    if (nsecOut) *nsecOut = st.st_mtim.tv_nsec;
    if (inoOut) *inoOut = st.st_ino;
    out = loaded;
    return true;
}

void companionWritePacket(const VoiceConfigPacket& pkt) {
    if (!isConfigValid(pkt)) return;
    static_assert(sizeof(VoiceConfigPacket) % sizeof(uint32_t) == 0, "packet size must be multiple of 4");
    constexpr size_t kWords = sizeof(VoiceConfigPacket) / sizeof(uint32_t);
    std::lock_guard<std::mutex> lock(g_companionWriteMutex);
    if (!g_companionPage) return;
    if (g_hasCompanionPkt && std::memcmp(&g_lastCompanionPkt, &pkt, sizeof(pkt)) == 0) return;

    uint32_t s = __atomic_load_n(&g_companionPage->seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_companionPage->seq, s + 1u, __ATOMIC_RELEASE);
    std::atomic_thread_fence(std::memory_order_acq_rel);
    __atomic_store_n(&g_companionPage->magic, kSharedMagic, __ATOMIC_RELAXED);
    const auto* src = reinterpret_cast<const uint32_t*>(&pkt);
    auto* dst = reinterpret_cast<uint32_t*>(&g_companionPage->packet);
    for (size_t i = 0; i < kWords; ++i) {
        __atomic_store_n(&dst[i], src[i], __ATOMIC_RELAXED);
    }
    std::atomic_thread_fence(std::memory_order_release);
    __atomic_store_n(&g_companionPage->seq, s + 2u, __ATOMIC_RELEASE);

    g_lastCompanionPkt = pkt;
    g_hasCompanionPkt = true;
}

void ensureCompanionSharedMem() {
    std::lock_guard<std::mutex> initLock(g_companionInitMutex);
    if (g_companionMemReady) return;

    int fd = static_cast<int>(syscall(SYS_memfd_create, "vf_cfg", MFD_CLOEXEC | MFD_ALLOW_SEALING));
    if (fd < 0) {
        LOGW("memfd_create failed: errno=%d", errno);
        return;
    }
    if (ftruncate(fd, static_cast<off_t>(kSharedPageSize)) != 0) {
        LOGW("ftruncate memfd failed: errno=%d", errno);
        close(fd);
        return;
    }
    if (fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW) != 0) {
        LOGW("F_ADD_SEALS failed: errno=%d (refusing to expose unsealed memfd)", errno);
        close(fd);
        return;
    }
    // Reopen as true VFS O_RDONLY fd so untrusted apps can NEVER write or mutate shared config!
    std::string procPath = "/proc/self/fd/" + std::to_string(fd);
    int roFd = open(procPath.c_str(), O_RDONLY | O_CLOEXEC);
    if (roFd < 0) {
        LOGW("open(%s, O_RDONLY) failed: errno=%d", procPath.c_str(), errno);
        close(fd);
        return;
    }

    void* ptr = mmap(nullptr, kSharedPageSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (ptr == MAP_FAILED) {
        LOGW("companion mmap failed: errno=%d", errno);
        close(roFd);
        close(fd);
        return;
    }
    g_companionMemfdRw = fd;
    g_companionMemfdRo = roFd;
    g_companionPage = static_cast<SharedConfigPage*>(ptr);
    __atomic_store_n(&g_companionPage->seq, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_companionPage->magic, kSharedMagic, __ATOMIC_RELAXED);
    g_companionMemReady = true;
    companionWritePacket(makeDefaultConfig());

    // Watcher thread keeps sealed memfd RAM page live-synced with /data/adb/voiceforge/config.bin
    std::thread([]() {
        time_t lastSec = 0;
        long lastNsec = 0;
        ino_t lastIno = 0;
        for (;;) {
            VoiceConfigPacket loaded{};
            if (loadRootConfigFile(loaded, &lastSec, &lastNsec, &lastIno)) {
                companionWritePacket(loaded);
            }
            usleep(200000);
        }
    }).detach();
}

bool isNeverTargetedPackage(const std::string& pkg) {
    // Prevent double-processing VoiceForge's own preview engine & avoid hooking critical OS processes
    return pkg == "me.express016.audioeffectbroadcasterxposed" ||
           pkg == "com.android.systemui" ||
           pkg == "com.android.shell" ||
           pkg == "com.android.phone" ||
           pkg == "me.weishu.kernelsu" ||
           pkg == "com.topjohnwu.magisk" ||
           pkg == "me.bmax.apatch";
}

bool isPackageTargetedByRoot(const std::string& pkg) {
    if (isNeverTargetedPackage(pkg)) return false;
    int fd = open(kTargetsPathRoot, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return false;
    }
    FILE* fp = fdopen(fd, "r");
    if (!fp) { close(fd); return false; }

    char line[512];
    bool matched = false;
    while (std::fgets(line, sizeof(line), fp)) {
        char* s = line;
        while (*s == ' ' || *s == '\t') ++s;
        size_t len = std::strlen(s);
        while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                           s[len - 1] == ' ' || s[len - 1] == '\t')) {
            s[--len] = '\0';
        }
        if (len == 0) continue;
        if (std::strcmp(s, "*") == 0 || pkg == s) {
            matched = true;
            break;
        }
    }
    std::fclose(fp);
    return matched;
}

void companionHandler(int fd) {
    struct timeval tv{2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    uint32_t pkgLen = 0;
    if (!readExact(fd, &pkgLen, sizeof(pkgLen)) || pkgLen == 0 || pkgLen > 256) return;

    std::string pkg(pkgLen, '\0');
    if (!readExact(fd, &pkg[0], pkgLen)) return;
    if (!isValidPackageName(pkg)) return;

    uint8_t targeted = isPackageTargetedByRoot(pkg) ? 1u : 0u;
    if (!writeExact(fd, &targeted, 1)) return;
    if (!targeted) return;

    ensureCompanionSharedMem();

    VoiceConfigPacket pkt = makeDefaultConfig();
    if (loadRootConfigFile(pkt)) {
        companionWritePacket(pkt);
    }

    if (!writeExact(fd, &pkt, sizeof(pkt))) return;

    if (g_companionMemfdRo >= 0) {
        sendFdWithByte(fd, g_companionMemfdRo, 1u);
    } else {
        uint8_t noFd = 0u;
        writeExact(fd, &noFd, 1);
    }
}

// -----------------------------------------------------------------------------
// Zygisk Module Entry (100% Standalone — Zero LSPosed Required!)
// -----------------------------------------------------------------------------
class VoiceForgeModule : public zygisk::ModuleBase {
public:
    void onLoad(zygisk::Api* api, JNIEnv* env) override {
        this->api_ = api;
        this->env_ = env;
    }

    void preServerSpecialize(zygisk::ServerSpecializeArgs*) override {
        api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
    }

    void preAppSpecialize(zygisk::AppSpecializeArgs* args) override {
        if (!args || !args->nice_name || (args->is_child_zygote && *args->is_child_zygote)) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        const char* rawName = env_->GetStringUTFChars(args->nice_name, nullptr);
        if (!rawName) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }
        std::string procName(rawName);
        env_->ReleaseStringUTFChars(args->nice_name, rawName);

        size_t colon = procName.find(':');
        std::string pkg = (colon == std::string::npos) ? procName : procName.substr(0, colon);
        if (!isValidPackageName(pkg)) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        std::string appDataDir;
        if (args->app_data_dir) {
            const char* rawDir = env_->GetStringUTFChars(args->app_data_dir, nullptr);
            if (rawDir) {
                appDataDir = rawDir;
                env_->ReleaseStringUTFChars(args->app_data_dir, rawDir);
            }
        }

        int cfd = api_->connectCompanion();
        if (cfd < 0) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        struct timeval tv{2, 0};
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        uint32_t len = static_cast<uint32_t>(pkg.size());
        bool ok = writeExact(cfd, &len, sizeof(len)) && writeExact(cfd, pkg.data(), len);
        uint8_t targeted = 0;
        if (ok && readExact(cfd, &targeted, 1) && targeted == 1u) {
            VoiceConfigPacket pkt{};
            if (readExact(cfd, &pkt, sizeof(pkt)) && isConfigValid(pkt)) {
                publishActiveConfig(pkt);
                g_packageName = pkg;
                g_cachePaths.clear();
                if (!appDataDir.empty()) {
                    g_cachePaths.push_back(appDataDir + "/cache/vf_live.bin");
                }
                g_cachePaths.push_back("/data/user/0/" + pkg + "/cache/vf_live.bin");
                g_cachePaths.push_back("/data/data/" + pkg + "/cache/vf_live.bin");
                isTargeted_ = true;

                uint8_t tag = 0;
                int memfd = recvFdWithByte(cfd, tag);
                if (memfd >= 0) {
                    if (tag == 1u) {
                        void* mapped = mmap(nullptr, kSharedPageSize, PROT_READ, MAP_SHARED, memfd, 0);
                        if (mapped != MAP_FAILED) {
                            g_sharedCfg = static_cast<SharedConfigPage*>(mapped);
                        } else {
                            LOGW("app mmap(memfd) failed in %s: errno=%d", pkg.c_str(), errno);
                        }
                    }
                    close(memfd);
                } else {
                    LOGW("recvFdWithByte failed in %s (tag=%u errno=%d)", pkg.c_str(), tag, errno);
                }
            }
        }
        close(cfd);

        if (!isTargeted_) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        // Hook Java AudioRecord JNI directly via Zygisk API v5 (zero LSPosed required!)
        installJavaAudioRecordHooks(api_, env_);
    }

    void postAppSpecialize(const zygisk::AppSpecializeArgs*) override {
        if (!isTargeted_) return;
        const VoiceConfigPacket cfg = readActiveConfig();
        LOGI("VoiceForge pure-Zygisk v3.4.0 active in %s (enabled=%d zeroLeak=%d liveMemfd=%d)",
             g_packageName.c_str(),
             (cfg.flags & kFlagEnabled) ? 1 : 0,
             (cfg.flags & kFlagZeroLeak) ? 1 : 0,
             g_sharedCfg != nullptr ? 1 : 0);
        installAllHooksOnce();
    }

private:
    zygisk::Api* api_ = nullptr;
    JNIEnv* env_ = nullptr;
    bool isTargeted_ = false;
};

} // namespace

REGISTER_ZYGISK_MODULE(VoiceForgeModule)
REGISTER_ZYGISK_COMPANION(companionHandler)
