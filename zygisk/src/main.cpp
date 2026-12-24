#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <android/log.h>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <dlfcn.h>
#include <memory>
#include <mutex>
#include <string>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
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

using voiceforge::VoiceConfigPacket;
using voiceforge::VoiceDspEngine;
using voiceforge::isConfigValid;
using voiceforge::kFlagEnabled;
using voiceforge::kFlagMuteMic;
using voiceforge::kFlagZeroLeak;
using voiceforge::makeDefaultConfig;

namespace {

// -----------------------------------------------------------------------------
// Minimal ABI-compatible AAudio declarations (API 26..36, dynamically loaded)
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

using AAudioStream_dataCallback = aaudio_data_callback_result_t (*)(
    AAudioStream* stream,
    void* userData,
    void* audioData,
    int32_t numFrames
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

// -----------------------------------------------------------------------------
// Global Target State (lives inside target process after fork)
// -----------------------------------------------------------------------------
constexpr const char* kConfigPathRoot  = "/data/adb/voiceforge/config.bin";
constexpr const char* kTargetsPathRoot = "/data/adb/voiceforge/targets.txt";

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

struct CallbackWrapper {
    AAudioStream_dataCallback realCb = nullptr;
    void* realUserData = nullptr;
};

struct SlQueuedBuf {
    void* data = nullptr;
    SLuint32 sizeBytes = 0;
};

struct SlRecorderState {
    VoiceDspEngine dsp;
    int sampleRate = 48000;
    int channels = 1;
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

// Double-buffered lock-free config slot for real-time audio threads
VoiceConfigPacket g_configSlots[2] = {makeDefaultConfig(), makeDefaultConfig()};
std::atomic<int> g_activeConfigIdx{0};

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
std::vector<CallbackWrapper*> g_callbackWrappers;
std::unordered_map<SLObjectItf, SlRecorderState*> g_slRecorderObjs;
std::unordered_map<SLAndroidSimpleBufferQueueItf, SlRecorderState*> g_slQueues;

// OpenSL ES original vtable snapshots
SLObjectItf_ g_origEngineObjVtable{};
std::atomic<bool> g_engineObjPatched{false};
SLEngineItf_ g_origEngineVtable{};
std::atomic<bool> g_enginePatched{false};
SLObjectItf_ g_origRecorderObjVtable{};
std::atomic<bool> g_recorderObjPatched{false};

// Atomic original function pointers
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

inline VoiceConfigPacket readActiveConfig() {
    int idx = g_activeConfigIdx.load(std::memory_order_acquire);
    return g_configSlots[idx & 1];
}

inline void publishActiveConfig(const VoiceConfigPacket& pkt) {
    int nextIdx = 1 - (g_activeConfigIdx.load(std::memory_order_relaxed) & 1);
    g_configSlots[nextIdx] = pkt;
    g_activeConfigIdx.store(nextIdx, std::memory_order_release);
}

bool makePageWritable(const void* addr, size_t len, bool restoreReadOnly = false) {
    long pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize <= 0) pageSize = 4096;
    uintptr_t mask = static_cast<uintptr_t>(pageSize) - 1u;
    uintptr_t start = reinterpret_cast<uintptr_t>(addr) & ~mask;
    uintptr_t end = (reinterpret_cast<uintptr_t>(addr) + len + mask) & ~mask;
    int prot = restoreReadOnly ? PROT_READ : (PROT_READ | PROT_WRITE);
    return mprotect(reinterpret_cast<void*>(start), end - start, prot) == 0;
}

void resolveLoaderSymbolsOnce() {
    static std::once_flag once;
    std::call_once(once, []() {
        auto ld0 = reinterpret_cast<Fn_loader_dlsym>(dlsym(RTLD_DEFAULT, "__loader_dlsym"));
        auto ld1 = reinterpret_cast<Fn_loader_dlopen>(dlsym(RTLD_DEFAULT, "__loader_dlopen"));
        auto ld2 = reinterpret_cast<Fn_loader_android_dlopen_ext>(
            dlsym(RTLD_DEFAULT, "__loader_android_dlopen_ext"));
        if (ld0) loader_dlsym.store(ld0, std::memory_order_release);
        if (ld1) loader_dlopen.store(ld1, std::memory_order_release);
        if (ld2) loader_android_dlopen_ext.store(ld2, std::memory_order_release);
    });
}

// Safe one-time symbol resolver (NEVER called while holding g_stateMutex or on RT audio path!)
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

    auto sym = [](void* lib, const char* name) -> void* {
        void* p = lib ? dlsym(lib, name) : nullptr;
        return p ? p : dlsym(RTLD_DEFAULT, name);
    };

    // Prefer already-loaded libaaudio.so to avoid linker namespace violations on API 31-36
    void* lib = dlopen("libaaudio.so", RTLD_NOW | RTLD_NOLOAD);
    if (!lib) {
        // Fallback only if API >= 26 exists
        auto rawDlopen = orig_dlopen.load(std::memory_order_acquire);
        if (rawDlopen) lib = rawDlopen("libaaudio.so", RTLD_NOW);
    }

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

uint64_t monotonicMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ull + static_cast<uint64_t>(ts.tv_nsec) / 1000000ull;
}

// Non-blocking try_lock hot-reload using nanosecond mtim + inode (catches rapid mute/preset taps!)
void maybeReloadLiveConfig() {
    uint64_t now = monotonicMs();
    uint64_t prev = g_lastCheckMs.load(std::memory_order_relaxed);
    if (now - prev < 300ull) return;
    if (!g_lastCheckMs.compare_exchange_strong(prev, now, std::memory_order_acq_rel)) return;

    std::unique_lock<std::mutex> lock(g_liveReloadMutex, std::try_to_lock);
    if (!lock.owns_lock()) return;

    for (const auto& path : g_cachePaths) {
        struct stat st{};
        if (stat(path.c_str(), &st) != 0) continue;
        if (st.st_size != static_cast<off_t>(sizeof(VoiceConfigPacket))) continue;

        bool unchanged = (st.st_mtim.tv_sec == g_lastLiveSec &&
                          st.st_mtim.tv_nsec == g_lastLiveNsec &&
                          st.st_ino == g_lastLiveIno);
        if (unchanged) return;

        FILE* fp = std::fopen(path.c_str(), "rb");
        if (!fp) continue;
        VoiceConfigPacket pkt{};
        size_t n = std::fread(&pkt, 1, sizeof(pkt), fp);
        std::fclose(fp);

        if (n == sizeof(pkt) && isConfigValid(pkt)) {
            publishActiveConfig(pkt);
            g_lastLiveSec = st.st_mtim.tv_sec;
            g_lastLiveNsec = st.st_mtim.tv_nsec;
            g_lastLiveIno = st.st_ino;
        }
        return;
    }
}

size_t bytesPerAAudioSample(aaudio_format_t format) {
    switch (format) {
        case AAUDIO_FORMAT_PCM_FLOAT:      return 4u;
        case AAUDIO_FORMAT_PCM_I32:        return 4u;
        case AAUDIO_FORMAT_PCM_I24_PACKED: return 3u;
        case AAUDIO_FORMAT_PCM_I16:        return 2u;
        default:                           return 4u; // conservative safe zero-leak sizing
    }
}

void zeroAudioBuffer(void* audioData, int32_t numFrames, int actualChannels, aaudio_format_t format) {
    if (!audioData || numFrames <= 0 || actualChannels <= 0) return;
    size_t sampleSize = bytesPerAAudioSample(format);
    std::memset(audioData, 0,
                static_cast<size_t>(numFrames) * static_cast<size_t>(actualChannels) * sampleSize);
}

std::shared_ptr<StreamInfo> getOrCreateStreamInfo(AAudioStream* stream) {
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_streams.find(stream);
        if (it != g_streams.end()) return it->second;
    }

    auto getDir = orig_AAudio_getDirection.load(std::memory_order_acquire);
    // Default unknown direction to -1 so we NEVER accidentally mute remote speaker playback!
    aaudio_direction_t dir = getDir ? getDir(stream) : -1;
    if (dir != AAUDIO_DIRECTION_INPUT) {
        return nullptr;
    }

    auto getSr = orig_AAudio_getSampleRate.load(std::memory_order_acquire);
    auto getCh = orig_AAudio_getChannelCount.load(std::memory_order_acquire);
    auto getFmt = orig_AAudio_getFormat.load(std::memory_order_acquire);

    auto info = std::make_shared<StreamInfo>();
    info->direction = dir;
    int rawSr = getSr ? getSr(stream) : 48000;
    int rawCh = getCh ? getCh(stream) : 1;
    info->sampleRate = (rawSr >= 8000 && rawSr <= 192000) ? rawSr : 48000;
    info->actualChannels = (rawCh >= 1 && rawCh <= 32) ? rawCh : 1;
    info->channels = (info->actualChannels <= 8) ? info->actualChannels : 8;
    info->format = getFmt ? getFmt(stream) : AAUDIO_FORMAT_PCM_I16;

    VoiceConfigPacket cfg = readActiveConfig();
    info->dsp.prepare(info->sampleRate, info->channels);
    info->dsp.setConfig(cfg);
    info->lastSeq = cfg.sequence;
    info->lastFlags = cfg.flags;

    std::lock_guard<std::mutex> lock(g_stateMutex);
    auto [it, inserted] = g_streams.emplace(stream, info);
    return it->second;
}

void processCaptureBuffer(AAudioStream* stream, void* audioData, int32_t numFrames) {
    if (!stream || !audioData || numFrames <= 0) return;

    // Fast path: skip playback streams immediately before any allocation/config reload!
    auto getDir = orig_AAudio_getDirection.load(std::memory_order_acquire);
    if (getDir && getDir(stream) != AAUDIO_DIRECTION_INPUT) {
        return;
    }

    maybeReloadLiveConfig();

    const VoiceConfigPacket cfg = readActiveConfig();
    const bool enabled = (cfg.flags & kFlagEnabled) != 0;
    const bool hardMute = (cfg.flags & kFlagMuteMic) != 0;
    const bool zeroLeak = (cfg.flags & kFlagZeroLeak) != 0;
    if (!enabled && !hardMute) return;

    auto info = getOrCreateStreamInfo(stream);
    if (!info) return;

    std::lock_guard<std::mutex> sLock(info->lock);
    if (info->closing || info->direction != AAUDIO_DIRECTION_INPUT) return;

    if (hardMute) {
        zeroAudioBuffer(audioData, numFrames, info->actualChannels, info->format);
        return;
    }

    if (info->lastSeq != cfg.sequence || info->lastFlags != cfg.flags) {
        info->dsp.setConfig(cfg);
        info->lastSeq = cfg.sequence;
        info->lastFlags = cfg.flags;
    }

    if (info->format == AAUDIO_FORMAT_PCM_FLOAT) {
        info->dsp.processFloat32(static_cast<float*>(audioData), numFrames, info->actualChannels);
    } else if (info->format == AAUDIO_FORMAT_PCM_I16) {
        info->dsp.processPcm16(static_cast<int16_t*>(audioData), numFrames, info->actualChannels);
    } else if (zeroLeak) {
        zeroAudioBuffer(audioData, numFrames, info->actualChannels, info->format);
    }
}

// -----------------------------------------------------------------------------
// AAudio Hooks
// -----------------------------------------------------------------------------
aaudio_result_t hooked_AAudioStream_read(
    AAudioStream* stream,
    void* buffer,
    int32_t numFrames,
    int64_t timeoutNanoseconds
) {
    auto fn = orig_AAudio_read.load(std::memory_order_acquire);
    if (!fn) {
        resolveAAudioSymbols();
        fn = orig_AAudio_read.load(std::memory_order_acquire);
    }
    if (!fn) return AAUDIO_ERROR_DISCONNECTED;

    aaudio_result_t framesRead = fn(stream, buffer, numFrames, timeoutNanoseconds);
    if (framesRead > 0 && buffer != nullptr) {
        processCaptureBuffer(stream, buffer, framesRead);
    }
    return framesRead;
}

aaudio_data_callback_result_t proxy_AAudioDataCallback(
    AAudioStream* stream,
    void* userData,
    void* audioData,
    int32_t numFrames
) {
    auto* wrap = static_cast<CallbackWrapper*>(userData);
    if (!wrap || !wrap->realCb) return 1; // AAUDIO_CALLBACK_RESULT_STOP

    if (audioData && numFrames > 0) {
        processCaptureBuffer(stream, audioData, numFrames);
    }
    return wrap->realCb(stream, wrap->realUserData, audioData, numFrames);
}

void hooked_AAudioStreamBuilder_setDataCallback(
    AAudioStreamBuilder* builder,
    AAudioStream_dataCallback callback,
    void* userData
) {
    auto fn = orig_AAudioBuilder_setDataCallback.load(std::memory_order_acquire);
    if (!fn) return;
    if (!callback) {
        fn(builder, nullptr, userData);
        return;
    }

    // Deduplicate wrapper allocation by (callback, userData) pair; never delete early!
    CallbackWrapper* wrap = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        for (auto* existing : g_callbackWrappers) {
            if (existing->realCb == callback && existing->realUserData == userData) {
                wrap = existing;
                break;
            }
        }
        if (!wrap) {
            wrap = new CallbackWrapper{callback, userData};
            g_callbackWrappers.push_back(wrap);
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
// OpenSL ES Recorder Capture Hooks (with Destroy cleanup & Enqueue rollback)
// -----------------------------------------------------------------------------
void proxy_SlRecorderCallback(SLAndroidSimpleBufferQueueItf bq, void* context) {
    slAndroidSimpleBufferQueueCallback realCb = nullptr;
    void* realCtx = nullptr;

    maybeReloadLiveConfig();
    const VoiceConfigPacket cfg = readActiveConfig();

    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slQueues.find(bq);
        if (it != g_slQueues.end()) {
            SlRecorderState* st = it->second;
            realCb = st->realCb;
            realCtx = (st->realCtx != nullptr) ? st->realCtx : context;

            if (!st->queue.empty()) {
                SlQueuedBuf buf = st->queue.front();
                st->queue.pop_front();
                const bool enabled = (cfg.flags & kFlagEnabled) != 0;
                const bool hardMute = (cfg.flags & kFlagMuteMic) != 0;
                const bool zeroLeak = (cfg.flags & kFlagZeroLeak) != 0;
                if (buf.data && buf.sizeBytes > 0 && (enabled || hardMute)) {
                    if (hardMute) {
                        std::memset(buf.data, 0, buf.sizeBytes);
                    } else {
                        if (st->lastSeq != cfg.sequence || st->lastFlags != cfg.flags) {
                            st->dsp.setConfig(cfg);
                            st->lastSeq = cfg.sequence;
                            st->lastFlags = cfg.flags;
                        }
                        if (st->isFloat && buf.sizeBytes >= 4) {
                            int frames = static_cast<int>(buf.sizeBytes / (4 * st->channels));
                            if (frames > 0) st->dsp.processFloat32(static_cast<float*>(buf.data), frames, st->channels);
                        } else if (st->bitsPerSample == 16 && buf.sizeBytes >= 2) {
                            int frames = static_cast<int>(buf.sizeBytes / (2 * st->channels));
                            if (frames > 0) st->dsp.processPcm16(static_cast<int16_t*>(buf.data), frames, st->channels);
                        } else if (st->bitsPerSample == 8) {
                            int frames = static_cast<int>(buf.sizeBytes / st->channels);
                            if (frames > 0) st->dsp.processPcm8(static_cast<uint8_t*>(buf.data), frames, st->channels);
                        } else if (zeroLeak) {
                            std::memset(buf.data, 0, buf.sizeBytes);
                        }
                    }
                }
            }
        }
    }

    if (realCb) realCb(bq, realCtx);
}

SLresult hooked_SlEnqueue(SLAndroidSimpleBufferQueueItf self, const void* pBuffer, SLuint32 size) {
    SlRecorderState* st = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slQueues.find(self);
        if (it != g_slQueues.end()) {
            st = it->second;
            st->queue.push_back(SlQueuedBuf{const_cast<void*>(pBuffer), size});
        }
    }
    if (!st || !st->origVtable || !st->origVtable->Enqueue) {
        return SL_RESULT_INTERNAL_ERROR;
    }

    SLresult res = st->origVtable->Enqueue(self, pBuffer, size);
    if (res != SL_RESULT_SUCCESS) {
        // Rollback queued entry so failed Enqueue never desyncs callback buffer order!
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slQueues.find(self);
        if (it != g_slQueues.end() && !it->second->queue.empty()) {
            auto& q = it->second->queue;
            if (q.back().data == pBuffer && q.back().sizeBytes == size) {
                q.pop_back();
            }
        }
    }
    return res;
}

SLresult hooked_SlRegisterCallback(
    SLAndroidSimpleBufferQueueItf self,
    slAndroidSimpleBufferQueueCallback callback,
    void* pContext
) {
    SlRecorderState* st = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slQueues.find(self);
        if (it != g_slQueues.end()) {
            st = it->second;
            st->realCb = callback;
            st->realCtx = pContext;
        }
    }
    if (st && st->origVtable && st->origVtable->RegisterCallback) {
        return st->origVtable->RegisterCallback(self, proxy_SlRecorderCallback, pContext);
    }
    return SL_RESULT_INTERNAL_ERROR;
}

SLresult hooked_SlClear(SLAndroidSimpleBufferQueueItf self) {
    SlRecorderState* st = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slQueues.find(self);
        if (it != g_slQueues.end()) {
            st = it->second;
            st->queue.clear();
        }
    }
    if (st && st->origVtable && st->origVtable->Clear) {
        return st->origVtable->Clear(self);
    }
    return SL_RESULT_INTERNAL_ERROR;
}

void hooked_SlRecorderDestroy(SLObjectItf self) {
    // Call original Destroy first so OpenSL stops delivering callbacks before freeing state!
    void (*origDestroy)(SLObjectItf) = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        origDestroy = g_origRecorderObjVtable.Destroy;
    }
    if (origDestroy) origDestroy(self);

    SlRecorderState* toDelete = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        auto it = g_slRecorderObjs.find(self);
        if (it != g_slRecorderObjs.end()) {
            toDelete = it->second;
            g_slRecorderObjs.erase(it);
            for (auto qit = g_slQueues.begin(); qit != g_slQueues.end(); ) {
                if (qit->second == toDelete) qit = g_slQueues.erase(qit);
                else ++qit;
            }
        }
    }
    delete toDelete;
}

SLresult hooked_SlRecorderGetInterface(
    SLObjectItf self,
    const SLInterfaceID iid,
    void* pInterface
) {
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
                SlRecorderState* st = it->second;
                st->origVtable = *bq;
                st->patchedVtable = **bq;
                st->patchedVtable.Enqueue = hooked_SlEnqueue;
                st->patchedVtable.RegisterCallback = hooked_SlRegisterCallback;
                st->patchedVtable.Clear = hooked_SlClear;
                auto* mutableSlot = const_cast<const SLAndroidSimpleBufferQueueItf_**>(bq);
                if (makePageWritable(mutableSlot, sizeof(void*), false)) {
                    __atomic_store_n(mutableSlot, &st->patchedVtable, __ATOMIC_RELEASE);
                    g_slQueues[bq] = st;
                    LOGI("Hooked OpenSL ES recorder queue in %s (%dHz %dch %dbit float=%d)",
                         g_packageName.c_str(), st->sampleRate, st->channels,
                         st->bitsPerSample, st->isFloat ? 1 : 0);
                }
            }
        }
    }
    return res;
}

SLresult hooked_SlCreateAudioRecorder(
    SLEngineItf self,
    SLObjectItf* pRecorder,
    SLDataSource* pAudioSrc,
    SLDataSink* pAudioSnk,
    SLuint32 numInterfaces,
    const SLInterfaceID* pInterfaceIds,
    const SLboolean* pInterfaceRequired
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
        int sr = 48000;
        int ch = 1;
        int bps = 16;
        bool isFloat = false;
        if (pAudioSnk && pAudioSnk->pFormat) {
            auto* baseFmt = static_cast<SLDataFormat_PCM*>(pAudioSnk->pFormat);
            if (baseFmt->formatType == SL_DATAFORMAT_PCM) {
                if (baseFmt->samplesPerSec > 0) sr = static_cast<int>(baseFmt->samplesPerSec / 1000u);
                if (baseFmt->numChannels > 0) ch = static_cast<int>(baseFmt->numChannels);
                if (baseFmt->bitsPerSample > 0) bps = static_cast<int>(baseFmt->bitsPerSample);
            } else if (baseFmt->formatType == SL_ANDROID_DATAFORMAT_PCM_EX) {
                auto* exFmt = static_cast<SLAndroidDataFormat_PCM_EX*>(pAudioSnk->pFormat);
                if (exFmt->sampleRate > 0) sr = static_cast<int>(exFmt->sampleRate / 1000u);
                if (exFmt->numChannels > 0) ch = static_cast<int>(exFmt->numChannels);
                if (exFmt->bitsPerSample > 0) bps = static_cast<int>(exFmt->bitsPerSample);
                isFloat = (exFmt->representation == SL_ANDROID_PCM_REPRESENTATION_FLOAT);
            }
        }
        auto* st = new SlRecorderState();
        st->sampleRate = (sr >= 8000 && sr <= 192000) ? sr : 48000;
        st->channels = (ch >= 1 && ch <= 8) ? ch : 1;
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
            // Save original only if page patch succeeds!
            SLObjectItf_ snapshot = *vtbl;
            if (makePageWritable(vtbl, sizeof(SLObjectItf_), false)) {
                g_origRecorderObjVtable = snapshot;
                // Guard against double-patching shared IObject_itf
                if (vtbl->GetInterface != hooked_SlRecorderGetInterface) {
                    vtbl->GetInterface = hooked_SlRecorderGetInterface;
                }
                if (vtbl->Destroy != hooked_SlRecorderDestroy) {
                    vtbl->Destroy = hooked_SlRecorderDestroy;
                }
                makePageWritable(vtbl, sizeof(SLObjectItf_), true);
                g_recorderObjPatched.store(true, std::memory_order_release);
            }
        }
    }
    return res;
}

SLresult hooked_SlEngineGetInterface(
    SLObjectItf self,
    const SLInterfaceID iid,
    void* pInterface
) {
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
                if (makePageWritable(vtbl, sizeof(SLEngineItf_), false)) {
                    g_origEngineVtable = snapshot;
                    vtbl->CreateAudioRecorder = hooked_SlCreateAudioRecorder;
                    makePageWritable(vtbl, sizeof(SLEngineItf_), true);
                    g_enginePatched.store(true, std::memory_order_release);
                    LOGI("Hooked OpenSL ES SLEngineItf::CreateAudioRecorder in %s", g_packageName.c_str());
                }
            }
        }
    }
    return res;
}

SLresult hooked_slCreateEngine(
    SLObjectItf* pEngine,
    SLuint32 numOptions,
    const SLEngineOption* pEngineOptions,
    SLuint32 numInterfaces,
    const SLInterfaceID* pInterfaceIds,
    const SLboolean* pInterfaceRequired
) {
    auto fn = orig_slCreateEngine.load(std::memory_order_acquire);
    if (!fn) {
        void* lib = dlopen("libOpenSLES.so", RTLD_NOW | RTLD_NOLOAD);
        if (lib) {
            fn = reinterpret_cast<Fn_slCreateEngine>(dlsym(lib, "slCreateEngine"));
            if (fn) orig_slCreateEngine.store(fn, std::memory_order_release);
        }
    }
    if (!fn) return SL_RESULT_FEATURE_UNSUPPORTED;

    SLresult res = fn(pEngine, numOptions, pEngineOptions, numInterfaces, pInterfaceIds, pInterfaceRequired);
    if (res == SL_RESULT_SUCCESS && pEngine && *pEngine && **pEngine) {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        if (!g_engineObjPatched.load(std::memory_order_acquire)) {
            auto* vtbl = const_cast<SLObjectItf_*>(**pEngine);
            SLObjectItf_ snapshot = *vtbl;
            if (makePageWritable(vtbl, sizeof(SLObjectItf_), false)) {
                g_origEngineObjVtable = snapshot;
                vtbl->GetInterface = hooked_SlEngineGetInterface;
                makePageWritable(vtbl, sizeof(SLObjectItf_), true);
                g_engineObjPatched.store(true, std::memory_order_release);
            }
        }
    }
    return res;
}

// Intercept dlsym() ONLY inside app libraries, forwarding real caller addr to __loader_dlsym!
__attribute__((noinline))
void* hooked_dlsym(void* handle, const char* symbol) {
    const void* caller = __builtin_return_address(0);
    if (symbol) {
        if (std::strcmp(symbol, "AAudioStream_read") == 0) {
            resolveAAudioSymbols();
            return reinterpret_cast<void*>(hooked_AAudioStream_read);
        }
        if (std::strcmp(symbol, "AAudioStreamBuilder_setDataCallback") == 0) {
            resolveAAudioSymbols();
            return reinterpret_cast<void*>(hooked_AAudioStreamBuilder_setDataCallback);
        }
        if (std::strcmp(symbol, "AAudioStream_close") == 0) {
            resolveAAudioSymbols();
            return reinterpret_cast<void*>(hooked_AAudioStream_close);
        }
        if (std::strcmp(symbol, "slCreateEngine") == 0) {
            return reinterpret_cast<void*>(hooked_slCreateEngine);
        }
    }
    resolveLoaderSymbolsOnce();
    auto ld = loader_dlsym.load(std::memory_order_acquire);
    if (ld) return ld(handle, symbol, caller);
    auto fn = orig_dlsym.load(std::memory_order_acquire);
    return fn ? fn(handle, symbol) : dlsym(handle, symbol);
}

void installAudioHooksLocked() {
    resolveAAudioSymbols();

    void* dummyRead = reinterpret_cast<void*>(orig_AAudio_read.load(std::memory_order_acquire));
    void* dummyCb = reinterpret_cast<void*>(orig_AAudioBuilder_setDataCallback.load(std::memory_order_acquire));
    void* dummyClose = reinterpret_cast<void*>(orig_AAudio_close.load(std::memory_order_acquire));
    void* dummySl = reinterpret_cast<void*>(orig_slCreateEngine.load(std::memory_order_acquire));
    void* dummySym = reinterpret_cast<void*>(orig_dlsym.load(std::memory_order_acquire));

    // Audio API symbols: patch across app & non-core libraries
    int pRead = vf_plt::hookSymbolAllLoaded("AAudioStream_read", reinterpret_cast<void*>(hooked_AAudioStream_read), &dummyRead, nullptr, true);
    int pCb   = vf_plt::hookSymbolAllLoaded("AAudioStreamBuilder_setDataCallback", reinterpret_cast<void*>(hooked_AAudioStreamBuilder_setDataCallback), &dummyCb, nullptr, true);
    int pCl   = vf_plt::hookSymbolAllLoaded("AAudioStream_close", reinterpret_cast<void*>(hooked_AAudioStream_close), &dummyClose, nullptr, true);
    int pSl   = vf_plt::hookSymbolAllLoaded("slCreateEngine", reinterpret_cast<void*>(hooked_slCreateEngine), &dummySl, nullptr, true);
    // CRITICAL: NEVER patch dlsym inside /system, /vendor, /apex, /product (breaks HWUI/Binder/GPU!)
    int pSym  = vf_plt::hookSymbolAllLoaded("dlsym", reinterpret_cast<void*>(hooked_dlsym), &dummySym, nullptr, true);

    if (!orig_AAudio_read.load() && dummyRead) orig_AAudio_read.store(reinterpret_cast<Fn_AAudio_read>(dummyRead), std::memory_order_release);
    if (!orig_AAudioBuilder_setDataCallback.load() && dummyCb) orig_AAudioBuilder_setDataCallback.store(reinterpret_cast<Fn_AAudioBuilder_setDataCallback>(dummyCb), std::memory_order_release);
    if (!orig_AAudio_close.load() && dummyClose) orig_AAudio_close.store(reinterpret_cast<Fn_AAudio_close>(dummyClose), std::memory_order_release);
    if (!orig_slCreateEngine.load() && dummySl) orig_slCreateEngine.store(reinterpret_cast<Fn_slCreateEngine>(dummySl), std::memory_order_release);
    if (!orig_dlsym.load() && dummySym) orig_dlsym.store(reinterpret_cast<Fn_dlsym>(dummySym), std::memory_order_release);

    if (pRead + pCb + pCl + pSl + pSym > 0) {
        LOGI("Patched app audio PLT slots in %s (read=%d cb=%d close=%d opensl=%d dlsym=%d)",
             g_packageName.c_str(), pRead, pCb, pCl, pSl, pSym);
    }
}

void installAudioHooks() {
    std::lock_guard<std::mutex> lock(g_hookMutex);
    installAudioHooksLocked();
}

// Preserve caller return address for Android 7-16 Bionic linker namespace resolution!
__attribute__((noinline))
void* hooked_dlopen(const char* filename, int flags) {
    thread_local bool inHook = false;
    const void* caller = __builtin_return_address(0);
    resolveLoaderSymbolsOnce();

    auto ld = loader_dlopen.load(std::memory_order_acquire);
    auto orig = orig_dlopen.load(std::memory_order_acquire);
    void* handle = ld ? ld(filename, flags, caller) : (orig ? orig(filename, flags) : nullptr);

    if (handle && !inHook) {
        inHook = true;
        installAudioHooks();
        inHook = false;
    }
    return handle;
}

__attribute__((noinline))
void* hooked_android_dlopen_ext(const char* filename, int flags, const void* extinfo) {
    thread_local bool inHook = false;
    const void* caller = __builtin_return_address(0);
    resolveLoaderSymbolsOnce();

    auto ld = loader_android_dlopen_ext.load(std::memory_order_acquire);
    auto orig = orig_android_dlopen_ext.load(std::memory_order_acquire);
    void* handle = ld ? ld(filename, flags, extinfo, caller)
                      : (orig ? orig(filename, flags, extinfo) : nullptr);

    if (handle && !inHook) {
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

    resolveLoaderSymbolsOnce();
    installAudioHooksLocked();

    void* d1 = nullptr;
    void* d2 = nullptr;
    // CRITICAL: appLibsOnly = true so we NEVER touch /system, /vendor, /apex, /product loader slots!
    vf_plt::hookSymbolAllLoaded("dlopen", reinterpret_cast<void*>(hooked_dlopen), &d1, nullptr, true);
    vf_plt::hookSymbolAllLoaded("android_dlopen_ext", reinterpret_cast<void*>(hooked_android_dlopen_ext), &d2, nullptr, true);
    if (d1) orig_dlopen.store(reinterpret_cast<Fn_dlopen>(d1), std::memory_order_release);
    if (d2) orig_android_dlopen_ext.store(reinterpret_cast<Fn_android_dlopen_ext>(d2), std::memory_order_release);

    // Lightweight background watcher: catches app .so libs loaded later via System.loadLibrary (libnativeloader)
    // Strictly scans appLibsOnly — ZERO touch on /system, /vendor, /apex, HWUI, Binder, or GPU drivers!
    std::thread([]() {
        for (int i = 0; i < 60; ++i) {
            usleep(i < 20 ? 350000 : 1500000);
            installAudioHooks();
        }
    }).detach();
}

// -----------------------------------------------------------------------------
// Companion IPC helpers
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
        ssize_t n = write(fd, p + sent, len - sent);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool isPackageTargetedByRoot(const std::string& pkg) {
    FILE* fp = std::fopen(kTargetsPathRoot, "r");
    if (!fp) return false;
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

    VoiceConfigPacket pkt = makeDefaultConfig();
    FILE* fp = std::fopen(kConfigPathRoot, "rb");
    if (fp) {
        VoiceConfigPacket loaded{};
        size_t n = std::fread(&loaded, 1, sizeof(loaded), fp);
        std::fclose(fp);
        if (n == sizeof(loaded) && isConfigValid(loaded)) {
            pkt = loaded;
        }
    }
    writeExact(fd, &pkt, sizeof(pkt));
}

// -----------------------------------------------------------------------------
// Zygisk Module Entry
// -----------------------------------------------------------------------------
class VoiceForgeModule : public zygisk::ModuleBase {
public:
    void onLoad(zygisk::Api* api, JNIEnv* env) override {
        this->api_ = api;
        this->env_ = env;
    }

    void preServerSpecialize(zygisk::ServerSpecializeArgs*) override {
        // Never remain mapped inside system_server
        api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
    }

    void preAppSpecialize(zygisk::AppSpecializeArgs* args) override {
        // Never attach to AppZygote / WebView zygote processes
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

        // Capture exact app_data_dir (supports Work Profiles / Multi-User / Dual Apps!)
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
            }
        }
        close(cfd);

        if (!isTargeted_) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
        }
    }

    void postAppSpecialize(const zygisk::AppSpecializeArgs*) override {
        if (!isTargeted_) return;
        const VoiceConfigPacket cfg = readActiveConfig();
        LOGI("VoiceForge Zygisk active in %s (enabled=%d zeroLeak=%d)",
             g_packageName.c_str(),
             (cfg.flags & kFlagEnabled) ? 1 : 0,
             (cfg.flags & kFlagZeroLeak) ? 1 : 0);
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
