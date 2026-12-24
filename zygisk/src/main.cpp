#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <android/log.h>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <dlfcn.h>
#include <mutex>
#include <string>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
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
// Minimal ABI-compatible AAudio declarations (API 26..36, zero NDK header skew)
// -----------------------------------------------------------------------------
struct AAudioStream;
struct AAudioStreamBuilder;
using aaudio_result_t = int32_t;
using aaudio_direction_t = int32_t;
using aaudio_format_t = int32_t;
using aaudio_data_callback_result_t = int32_t;

constexpr aaudio_direction_t AAUDIO_DIRECTION_INPUT = 1;
constexpr aaudio_format_t AAUDIO_FORMAT_PCM_I16   = 1;
constexpr aaudio_format_t AAUDIO_FORMAT_PCM_FLOAT = 2;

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
using Fn_dlopen = void* (*)(const char*, int);
using Fn_android_dlopen_ext = void* (*)(const char*, int, const void*);

// -----------------------------------------------------------------------------
// Global Target State (lives inside target process after fork)
// -----------------------------------------------------------------------------
constexpr const char* kConfigPathRoot  = "/data/adb/voiceforge/config.bin";
constexpr const char* kTargetsPathRoot = "/data/adb/voiceforge/targets.txt";

struct StreamInfo {
    VoiceDspEngine dsp;
    int sampleRate = 48000;
    int channels = 1;
    aaudio_format_t format = AAUDIO_FORMAT_PCM_I16;
    aaudio_direction_t direction = -1;
    uint32_t lastSeq = 0;
    uint32_t lastFlags = 0;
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
    uint32_t lastSeq = 0;
    uint32_t lastFlags = 0;
    slAndroidSimpleBufferQueueCallback realCb = nullptr;
    void* realCtx = nullptr;
    std::deque<SlQueuedBuf> queue;
    SLAndroidSimpleBufferQueueItf_ patchedVtable{};
    const SLAndroidSimpleBufferQueueItf_* origVtable = nullptr;
};

std::mutex g_mutex;
VoiceConfigPacket g_config = makeDefaultConfig();
std::string g_packageName;
std::string g_cacheConfigPath1;
std::string g_cacheConfigPath2;
time_t g_lastLiveMtime = 0;
uint64_t g_lastCheckMs = 0;
bool g_hooksInstalled = false;

std::unordered_map<AAudioStream*, StreamInfo*> g_streams;
// Retain CallbackWrapper lifetime safely across builder reuse / stream open
std::vector<CallbackWrapper*> g_callbackWrappers;
std::unordered_map<SLObjectItf, SlRecorderState*> g_slRecorderObjs;
std::unordered_map<SLAndroidSimpleBufferQueueItf, SlRecorderState*> g_slQueues;

// OpenSL ES original vtable pointers (saved on first instance)
SLObjectItf_ g_origEngineObjVtable{};
bool g_engineObjPatched = false;
SLEngineItf_ g_origEngineVtable{};
bool g_enginePatched = false;
SLObjectItf_ g_origRecorderObjVtable{};
bool g_recorderObjPatched = false;

// Originals resolved from libaaudio.so / libOpenSLES.so / PLT
Fn_AAudio_read orig_AAudio_read = nullptr;
Fn_AAudio_close orig_AAudio_close = nullptr;
Fn_AAudio_getSampleRate orig_AAudio_getSampleRate = nullptr;
Fn_AAudio_getChannelCount orig_AAudio_getChannelCount = nullptr;
Fn_AAudio_getFormat orig_AAudio_getFormat = nullptr;
Fn_AAudio_getDirection orig_AAudio_getDirection = nullptr;
Fn_AAudioBuilder_setDataCallback orig_AAudioBuilder_setDataCallback = nullptr;
Fn_slCreateEngine orig_slCreateEngine = nullptr;
Fn_dlopen orig_dlopen = nullptr;
Fn_android_dlopen_ext orig_android_dlopen_ext = nullptr;

// Helper to patch a const vtable pointer safely in RW memory
bool makePageWritable(const void* addr, size_t len) {
    long pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize <= 0) pageSize = 4096;
    uintptr_t start = reinterpret_cast<uintptr_t>(addr) & ~(static_cast<uintptr_t>(pageSize) - 1u);
    uintptr_t end = (reinterpret_cast<uintptr_t>(addr) + len + pageSize - 1u) &
                    ~(static_cast<uintptr_t>(pageSize) - 1u);
    return mprotect(reinterpret_cast<void*>(start), end - start, PROT_READ | PROT_WRITE) == 0;
}

void resolveAAudioSymbols() {
    // 1. Try default symbol lookup first (namespace-safe on Android 12-16)
    auto sym = [](const char* name) -> void* {
        void* p = dlsym(RTLD_DEFAULT, name);
        return p;
    };

    // 2. Try already-loaded libaaudio.so without triggering namespace violation
    void* lib = dlopen("libaaudio.so", RTLD_NOW | RTLD_NOLOAD);
    if (!lib) lib = dlopen("libaaudio.so", RTLD_NOW);

    auto getSym = [&](const char* name) -> void* {
        void* p = lib ? dlsym(lib, name) : nullptr;
        return p ? p : sym(name);
    };

    if (!orig_AAudio_read)
        orig_AAudio_read = reinterpret_cast<Fn_AAudio_read>(getSym("AAudioStream_read"));
    if (!orig_AAudio_close)
        orig_AAudio_close = reinterpret_cast<Fn_AAudio_close>(getSym("AAudioStream_close"));
    if (!orig_AAudio_getSampleRate)
        orig_AAudio_getSampleRate = reinterpret_cast<Fn_AAudio_getSampleRate>(getSym("AAudioStream_getSampleRate"));
    if (!orig_AAudio_getChannelCount)
        orig_AAudio_getChannelCount = reinterpret_cast<Fn_AAudio_getChannelCount>(getSym("AAudioStream_getChannelCount"));
    if (!orig_AAudio_getFormat)
        orig_AAudio_getFormat = reinterpret_cast<Fn_AAudio_getFormat>(getSym("AAudioStream_getFormat"));
    if (!orig_AAudio_getDirection)
        orig_AAudio_getDirection = reinterpret_cast<Fn_AAudio_getDirection>(getSym("AAudioStream_getDirection"));
    if (!orig_AAudioBuilder_setDataCallback)
        orig_AAudioBuilder_setDataCallback = reinterpret_cast<Fn_AAudioBuilder_setDataCallback>(
            getSym("AAudioStreamBuilder_setDataCallback"));
}

uint64_t monotonicMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ull + static_cast<uint64_t>(ts.tv_nsec) / 1000000ull;
}

// Non-blocking throttled hot-reload of live config written by HookConfigClient inside target cacheDir
void maybeReloadLiveConfig() {
    uint64_t now = monotonicMs();
    if (now - g_lastCheckMs < 400ull) return;
    g_lastCheckMs = now;

    const char* candidates[2] = {
        g_cacheConfigPath1.empty() ? nullptr : g_cacheConfigPath1.c_str(),
        g_cacheConfigPath2.empty() ? nullptr : g_cacheConfigPath2.c_str()
    };

    for (const char* path : candidates) {
        if (!path) continue;
        struct stat st{};
        if (stat(path, &st) != 0) continue;
        if (st.st_size != static_cast<off_t>(sizeof(VoiceConfigPacket))) continue;
        if (st.st_mtime == g_lastLiveMtime) continue;

        FILE* fp = std::fopen(path, "rb");
        if (!fp) continue;
        VoiceConfigPacket pkt{};
        size_t n = std::fread(&pkt, 1, sizeof(pkt), fp);
        std::fclose(fp);

        if (n == sizeof(pkt) && isConfigValid(pkt)) {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_config = pkt;
            g_lastLiveMtime = st.st_mtime;
        }
        break;
    }
}

void zeroAudioBuffer(void* audioData, int32_t numFrames, int channels, aaudio_format_t format) {
    if (!audioData || numFrames <= 0 || channels <= 0) return;
    size_t sampleSize = (format == AAUDIO_FORMAT_PCM_FLOAT) ? sizeof(float) : sizeof(int16_t);
    std::memset(audioData, 0, static_cast<size_t>(numFrames) * static_cast<size_t>(channels) * sampleSize);
}

StreamInfo* getOrCreateStreamInfo(AAudioStream* stream) {
    auto it = g_streams.find(stream);
    if (it != g_streams.end()) return it->second;

    resolveAAudioSymbols();
    auto* info = new StreamInfo();
    info->sampleRate = orig_AAudio_getSampleRate ? orig_AAudio_getSampleRate(stream) : 48000;
    info->channels   = orig_AAudio_getChannelCount ? orig_AAudio_getChannelCount(stream) : 1;
    info->format     = orig_AAudio_getFormat ? orig_AAudio_getFormat(stream) : AAUDIO_FORMAT_PCM_I16;
    info->direction  = orig_AAudio_getDirection ? orig_AAudio_getDirection(stream) : AAUDIO_DIRECTION_INPUT;

    if (info->sampleRate < 8000 || info->sampleRate > 192000) info->sampleRate = 48000;
    if (info->channels < 1 || info->channels > 8) info->channels = 1;

    info->dsp.prepare(info->sampleRate, info->channels);
    info->dsp.setConfig(g_config);
    info->lastSeq = g_config.sequence;
    info->lastFlags = g_config.flags;

    g_streams[stream] = info;
    return info;
}

void processCaptureBuffer(AAudioStream* stream, void* audioData, int32_t numFrames) {
    if (!stream || !audioData || numFrames <= 0) return;

    maybeReloadLiveConfig();

    std::lock_guard<std::mutex> lock(g_mutex);
    const bool enabled = (g_config.flags & kFlagEnabled) != 0;
    const bool hardMute = (g_config.flags & kFlagMuteMic) != 0;
    const bool zeroLeak = (g_config.flags & kFlagZeroLeak) != 0;

    if (!enabled && !hardMute) return;

    StreamInfo* info = getOrCreateStreamInfo(stream);
    if (info->direction != AAUDIO_DIRECTION_INPUT) return;

    if (hardMute) {
        zeroAudioBuffer(audioData, numFrames, info->channels, info->format);
        return;
    }

    if (info->lastSeq != g_config.sequence || info->lastFlags != g_config.flags) {
        info->dsp.setConfig(g_config);
        info->lastSeq = g_config.sequence;
        info->lastFlags = g_config.flags;
    }

    if (info->format == AAUDIO_FORMAT_PCM_FLOAT) {
        info->dsp.processFloat32(static_cast<float*>(audioData), numFrames, info->channels);
    } else if (info->format == AAUDIO_FORMAT_PCM_I16) {
        info->dsp.processPcm16(static_cast<int16_t*>(audioData), numFrames, info->channels);
    } else if (zeroLeak) {
        zeroAudioBuffer(audioData, numFrames, info->channels, info->format);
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
    if (!orig_AAudio_read) resolveAAudioSymbols();
    if (!orig_AAudio_read) return -899;

    aaudio_result_t framesRead = orig_AAudio_read(stream, buffer, numFrames, timeoutNanoseconds);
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
    if (!orig_AAudioBuilder_setDataCallback) resolveAAudioSymbols();
    if (!orig_AAudioBuilder_setDataCallback) return;

    if (!callback) {
        orig_AAudioBuilder_setDataCallback(builder, nullptr, userData);
        return;
    }

    // Do NOT delete wrappers early — a previously opened AAudioStream may still invoke it!
    auto* wrap = new CallbackWrapper{callback, userData};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_callbackWrappers.push_back(wrap);
    }

    orig_AAudioBuilder_setDataCallback(builder, proxy_AAudioDataCallback, wrap);
}

aaudio_result_t hooked_AAudioStream_close(AAudioStream* stream) {
    if (!orig_AAudio_close) resolveAAudioSymbols();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        auto it = g_streams.find(stream);
        if (it != g_streams.end()) {
            delete it->second;
            g_streams.erase(it);
        }
    }
    return orig_AAudio_close ? orig_AAudio_close(stream) : 0;
}

// -----------------------------------------------------------------------------
// OpenSL ES Recorder Capture Hooks (handles WebRTC / VoIP OpenSL fallback)
// -----------------------------------------------------------------------------
void proxy_SlRecorderCallback(SLAndroidSimpleBufferQueueItf bq, void* context) {
    slAndroidSimpleBufferQueueCallback realCb = nullptr;
    void* realCtx = nullptr;

    maybeReloadLiveConfig();

    {
        std::lock_guard<std::mutex> lock(g_mutex);
        auto it = g_slQueues.find(bq);
        if (it != g_slQueues.end()) {
            SlRecorderState* st = it->second;
            realCb = st->realCb;
            realCtx = (st->realCtx != nullptr) ? st->realCtx : context;

            if (!st->queue.empty()) {
                SlQueuedBuf buf = st->queue.front();
                st->queue.pop_front();
                const bool enabled = (g_config.flags & kFlagEnabled) != 0;
                const bool hardMute = (g_config.flags & kFlagMuteMic) != 0;
                const bool zeroLeak = (g_config.flags & kFlagZeroLeak) != 0;
                if (buf.data && buf.sizeBytes > 0 && (enabled || hardMute)) {
                    if (hardMute) {
                        std::memset(buf.data, 0, buf.sizeBytes);
                    } else {
                        if (st->lastSeq != g_config.sequence || st->lastFlags != g_config.flags) {
                            st->dsp.setConfig(g_config);
                            st->lastSeq = g_config.sequence;
                            st->lastFlags = g_config.flags;
                        }
                        if (st->bitsPerSample == 16 && buf.sizeBytes >= 2) {
                            int frameCount = static_cast<int>(buf.sizeBytes / (2 * st->channels));
                            if (frameCount > 0) {
                                st->dsp.processPcm16(static_cast<int16_t*>(buf.data), frameCount, st->channels);
                            }
                        } else if (st->bitsPerSample == 8) {
                            int frameCount = static_cast<int>(buf.sizeBytes / st->channels);
                            if (frameCount > 0) {
                                st->dsp.processPcm8(static_cast<uint8_t*>(buf.data), frameCount, st->channels);
                            }
                        } else if (zeroLeak) {
                            std::memset(buf.data, 0, buf.sizeBytes);
                        }
                    }
                }
            }
        }
    }

    if (realCb) {
        realCb(bq, realCtx);
    }
}

SLresult hooked_SlEnqueue(SLAndroidSimpleBufferQueueItf self, const void* pBuffer, SLuint32 size) {
    SlRecorderState* st = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        auto it = g_slQueues.find(self);
        if (it != g_slQueues.end()) {
            st = it->second;
            st->queue.push_back(SlQueuedBuf{const_cast<void*>(pBuffer), size});
            if (st->queue.size() > 64) st->queue.pop_front();
        }
    }
    if (st && st->origVtable && st->origVtable->Enqueue) {
        return st->origVtable->Enqueue(self, pBuffer, size);
    }
    return SL_RESULT_INTERNAL_ERROR;
}

SLresult hooked_SlRegisterCallback(
    SLAndroidSimpleBufferQueueItf self,
    slAndroidSimpleBufferQueueCallback callback,
    void* pContext
) {
    SlRecorderState* st = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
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
        std::lock_guard<std::mutex> lock(g_mutex);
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

SLresult hooked_SlRecorderGetInterface(
    SLObjectItf self,
    const SLInterfaceID iid,
    void* pInterface
) {
    SLresult res = g_origRecorderObjVtable.GetInterface(self, iid, pInterface);
    if (res == SL_RESULT_SUCCESS && pInterface && iid &&
        std::memcmp(iid, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, sizeof(*iid)) == 0) {
        auto* outItf = reinterpret_cast<SLAndroidSimpleBufferQueueItf*>(pInterface);
        SLAndroidSimpleBufferQueueItf bq = *outItf;
        if (bq && *bq) {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_slQueues.find(bq) != g_slQueues.end()) {
                return res;
            }
            auto it = g_slRecorderObjs.find(self);
            if (it != g_slRecorderObjs.end()) {
                SlRecorderState* st = it->second;
                st->origVtable = *bq;
                st->patchedVtable = **bq;
                st->patchedVtable.Enqueue = hooked_SlEnqueue;
                st->patchedVtable.RegisterCallback = hooked_SlRegisterCallback;
                st->patchedVtable.Clear = hooked_SlClear;
                auto* mutableSlot = const_cast<const SLAndroidSimpleBufferQueueItf_**>(bq);
                if (makePageWritable(mutableSlot, sizeof(void*))) {
                    *mutableSlot = &st->patchedVtable;
                }
                g_slQueues[bq] = st;
                LOGI("Hooked OpenSL ES recorder queue in %s (%dHz %dch)",
                     g_packageName.c_str(), st->sampleRate, st->channels);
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
    SLresult res = g_origEngineVtable.CreateAudioRecorder(
        self, pRecorder, pAudioSrc, pAudioSnk, numInterfaces, pInterfaceIds, pInterfaceRequired);

    if (res == SL_RESULT_SUCCESS && pRecorder && *pRecorder) {
        int sr = 48000;
        int ch = 1;
        int bps = 16;
        if (pAudioSnk && pAudioSnk->pFormat) {
            auto* fmt = static_cast<SLDataFormat_PCM*>(pAudioSnk->pFormat);
            if (fmt->formatType == SL_DATAFORMAT_PCM) {
                if (fmt->samplesPerSec > 0) sr = static_cast<int>(fmt->samplesPerSec / 1000u);
                if (fmt->numChannels > 0) ch = static_cast<int>(fmt->numChannels);
                if (fmt->bitsPerSample > 0) bps = static_cast<int>(fmt->bitsPerSample);
            }
        }
        auto* st = new SlRecorderState();
        st->sampleRate = (sr >= 8000 && sr <= 192000) ? sr : 48000;
        st->channels = (ch >= 1 && ch <= 2) ? ch : 1;
        st->bitsPerSample = bps;
        st->dsp.prepare(st->sampleRate, st->channels);
        st->dsp.setConfig(g_config);

        std::lock_guard<std::mutex> lock(g_mutex);
        g_slRecorderObjs[*pRecorder] = st;

        if (!g_recorderObjPatched && **pRecorder) {
            auto* vtbl = const_cast<SLObjectItf_*>(**pRecorder);
            g_origRecorderObjVtable = *vtbl;
            if (makePageWritable(vtbl, sizeof(SLObjectItf_))) {
                vtbl->GetInterface = hooked_SlRecorderGetInterface;
                g_recorderObjPatched = true;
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
    SLresult res = g_origEngineObjVtable.GetInterface(self, iid, pInterface);
    if (res == SL_RESULT_SUCCESS && pInterface && iid &&
        std::memcmp(iid, SL_IID_ENGINE, sizeof(*iid)) == 0) {
        auto* out = reinterpret_cast<SLEngineItf*>(pInterface);
        if (out && *out && **out) {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (!g_enginePatched) {
                auto* vtbl = const_cast<SLEngineItf_*>(**out);
                g_origEngineVtable = *vtbl;
                if (makePageWritable(vtbl, sizeof(SLEngineItf_))) {
                    vtbl->CreateAudioRecorder = hooked_SlCreateAudioRecorder;
                    g_enginePatched = true;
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
    if (!orig_slCreateEngine) {
        void* lib = dlopen("libOpenSLES.so", RTLD_NOW | RTLD_NOLOAD);
        if (!lib) lib = dlopen("libOpenSLES.so", RTLD_NOW);
        if (lib) orig_slCreateEngine = reinterpret_cast<Fn_slCreateEngine>(dlsym(lib, "slCreateEngine"));
    }
    if (!orig_slCreateEngine) return SL_RESULT_FEATURE_UNSUPPORTED;

    SLresult res = orig_slCreateEngine(
        pEngine, numOptions, pEngineOptions, numInterfaces, pInterfaceIds, pInterfaceRequired);
    if (res == SL_RESULT_SUCCESS && pEngine && *pEngine && **pEngine) {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_engineObjPatched) {
            auto* vtbl = const_cast<SLObjectItf_*>(**pEngine);
            g_origEngineObjVtable = *vtbl;
            if (makePageWritable(vtbl, sizeof(SLObjectItf_))) {
                vtbl->GetInterface = hooked_SlEngineGetInterface;
                g_engineObjPatched = true;
            }
        }
    }
    return res;
}

void installAudioHooks() {
    resolveAAudioSymbols();

    void* dummyRead = reinterpret_cast<void*>(orig_AAudio_read);
    void* dummyCb = reinterpret_cast<void*>(orig_AAudioBuilder_setDataCallback);
    void* dummyClose = reinterpret_cast<void*>(orig_AAudio_close);
    void* dummySl = reinterpret_cast<void*>(orig_slCreateEngine);

    int pRead = vf_plt::hookSymbolAllLoaded(
        "AAudioStream_read",
        reinterpret_cast<void*>(hooked_AAudioStream_read),
        &dummyRead
    );
    int pCb = vf_plt::hookSymbolAllLoaded(
        "AAudioStreamBuilder_setDataCallback",
        reinterpret_cast<void*>(hooked_AAudioStreamBuilder_setDataCallback),
        &dummyCb
    );
    int pClose = vf_plt::hookSymbolAllLoaded(
        "AAudioStream_close",
        reinterpret_cast<void*>(hooked_AAudioStream_close),
        &dummyClose
    );
    int pSl = vf_plt::hookSymbolAllLoaded(
        "slCreateEngine",
        reinterpret_cast<void*>(hooked_slCreateEngine),
        &dummySl
    );

    if (!orig_AAudio_read && dummyRead) orig_AAudio_read = reinterpret_cast<Fn_AAudio_read>(dummyRead);
    if (!orig_AAudioBuilder_setDataCallback && dummyCb)
        orig_AAudioBuilder_setDataCallback = reinterpret_cast<Fn_AAudioBuilder_setDataCallback>(dummyCb);
    if (!orig_AAudio_close && dummyClose) orig_AAudio_close = reinterpret_cast<Fn_AAudio_close>(dummyClose);
    if (!orig_slCreateEngine && dummySl) orig_slCreateEngine = reinterpret_cast<Fn_slCreateEngine>(dummySl);

    if (pRead + pCb + pClose + pSl > 0) {
        LOGI("Patched audio PLT slots in %s (read=%d cb=%d close=%d opensl=%d)",
             g_packageName.c_str(), pRead, pCb, pClose, pSl);
    }
}

void* hooked_dlopen(const char* filename, int flags) {
    if (!orig_dlopen) orig_dlopen = reinterpret_cast<Fn_dlopen>(dlsym(RTLD_NEXT, "dlopen"));
    void* handle = orig_dlopen ? orig_dlopen(filename, flags) : nullptr;
    if (handle && filename &&
        (std::strstr(filename, "webrtc") || std::strstr(filename, "audio") ||
         std::strstr(filename, "meet") || std::strstr(filename, "tachyon") ||
         std::strstr(filename, "voice") || std::strstr(filename, "aaudio") ||
         std::strstr(filename, "media") || std::strstr(filename, "voip") ||
         std::strstr(filename, "opensl"))) {
        installAudioHooks();
    }
    return handle;
}

void* hooked_android_dlopen_ext(const char* filename, int flags, const void* extinfo) {
    if (!orig_android_dlopen_ext)
        orig_android_dlopen_ext = reinterpret_cast<Fn_android_dlopen_ext>(dlsym(RTLD_NEXT, "android_dlopen_ext"));
    void* handle = orig_android_dlopen_ext ? orig_android_dlopen_ext(filename, flags, extinfo) : nullptr;
    if (handle && filename &&
        (std::strstr(filename, "webrtc") || std::strstr(filename, "audio") ||
         std::strstr(filename, "meet") || std::strstr(filename, "tachyon") ||
         std::strstr(filename, "voice") || std::strstr(filename, "aaudio") ||
         std::strstr(filename, "media") || std::strstr(filename, "voip") ||
         std::strstr(filename, "opensl"))) {
        installAudioHooks();
    }
    return handle;
}

void installAllHooksOnce() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_hooksInstalled) return;
    g_hooksInstalled = true;

    installAudioHooks();

    void* d1 = nullptr;
    void* d2 = nullptr;
    vf_plt::hookSymbolAllLoaded("dlopen", reinterpret_cast<void*>(hooked_dlopen), &d1);
    vf_plt::hookSymbolAllLoaded("android_dlopen_ext", reinterpret_cast<void*>(hooked_android_dlopen_ext), &d2);
    if (!orig_dlopen && d1) orig_dlopen = reinterpret_cast<Fn_dlopen>(d1);
    if (!orig_android_dlopen_ext && d2) orig_android_dlopen_ext = reinterpret_cast<Fn_android_dlopen_ext>(d2);
}

// -----------------------------------------------------------------------------
// Simple socket IO helpers for Zygisk Companion IPC
// -----------------------------------------------------------------------------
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

// -----------------------------------------------------------------------------
// Zygisk Root Companion (runs as root to read /data/adb/voiceforge/*)
// -----------------------------------------------------------------------------
bool isPackageTargetedByRoot(const std::string& pkg) {
    FILE* fp = std::fopen(kTargetsPathRoot, "r");
    if (!fp) return false;
    char line[256];
    bool matched = false;
    while (std::fgets(line, sizeof(line), fp)) {
        size_t len = std::strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' ')) {
            line[--len] = '\0';
        }
        if (len == 0) continue;
        if (std::strcmp(line, "*") == 0 || pkg == line) {
            matched = true;
            break;
        }
    }
    std::fclose(fp);
    return matched;
}

void companionHandler(int fd) {
    uint32_t pkgLen = 0;
    if (!readExact(fd, &pkgLen, sizeof(pkgLen)) || pkgLen == 0 || pkgLen > 256) {
        return;
    }

    std::string pkg(pkgLen, '\0');
    if (!readExact(fd, &pkg[0], pkgLen)) {
        return;
    }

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

    void preAppSpecialize(zygisk::AppSpecializeArgs* args) override {
        if (!args || !args->nice_name) {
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

        int cfd = api_->connectCompanion();
        if (cfd < 0) {
            api_->setOption(zygisk::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        uint32_t len = static_cast<uint32_t>(pkg.size());
        bool ok = writeExact(cfd, &len, sizeof(len)) &&
                  writeExact(cfd, pkg.data(), len);
        uint8_t targeted = 0;
        if (ok && readExact(cfd, &targeted, 1) && targeted == 1u) {
            VoiceConfigPacket pkt{};
            if (readExact(cfd, &pkt, sizeof(pkt)) && isConfigValid(pkt)) {
                g_config = pkt;
                g_packageName = pkg;
                g_cacheConfigPath1 = "/data/user/0/" + pkg + "/cache/vf_live.bin";
                g_cacheConfigPath2 = "/data/data/" + pkg + "/cache/vf_live.bin";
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
        LOGI("VoiceForge Zygisk active in %s (enabled=%d zeroLeak=%d)",
             g_packageName.c_str(),
             (g_config.flags & kFlagEnabled) ? 1 : 0,
             (g_config.flags & kFlagZeroLeak) ? 1 : 0);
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
