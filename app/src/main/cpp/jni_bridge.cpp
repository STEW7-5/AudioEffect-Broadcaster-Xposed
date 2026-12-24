#include <jni.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include "dsp_engine.h"

using voiceforge::VoiceConfigPacket;
using voiceforge::VoiceDspEngine;
using voiceforge::isConfigValid;
using voiceforge::kFlagMuteMic;
using voiceforge::kFlagZeroLeak;

namespace {

inline VoiceDspEngine* fromHandle(jlong handle) {
    return reinterpret_cast<VoiceDspEngine*>(handle);
}

template <typename T>
inline bool isAligned(const void* ptr) {
    return (reinterpret_cast<uintptr_t>(ptr) & (alignof(T) - 1u)) == 0u;
}

template <typename T, typename ProcessFn>
inline void processUnalignedChunked(uint8_t* ptr, int frames, int channels, ProcessFn&& fn) {
    constexpr size_t kChunkSamples = 512;
    if (!ptr || frames <= 0 || channels <= 0 || static_cast<size_t>(channels) > kChunkSamples) {
        return;
    }
    alignas(16) T stackBuf[kChunkSamples];
    const size_t maxFramesPerChunk = kChunkSamples / static_cast<size_t>(channels);
    const size_t frameBytes = static_cast<size_t>(channels) * sizeof(T);
    int remaining = frames;
    uint8_t* cur = ptr;
    while (remaining > 0) {
        int batch = static_cast<int>(std::min<size_t>(static_cast<size_t>(remaining), maxFramesPerChunk));
        size_t bytes = static_cast<size_t>(batch) * frameBytes;
        std::memcpy(stackBuf, cur, bytes);
        fn(stackBuf, batch, channels);
        std::memcpy(cur, stackBuf, bytes);
        cur += bytes;
        remaining -= batch;
    }
}

constexpr jint kMaxSupportedChannels = 8;

// Note: Caller (Kotlin VoicePreviewEngine) serializes access per native handle.
} // namespace

extern "C" {

JNIEXPORT jlong JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeCreate(
        JNIEnv*, jclass) {
    try {
        auto* engine = new VoiceDspEngine();
        return reinterpret_cast<jlong>(engine);
    } catch (...) {
        return 0;
    }
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeDestroy(
        JNIEnv*, jclass, jlong handle) {
    if (handle == 0) return;
    try {
        delete fromHandle(handle);
    } catch (...) {
    }
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativePrepare(
        JNIEnv*, jclass, jlong handle, jint sampleRate, jint channels) {
    auto* engine = fromHandle(handle);
    if (!engine) return;
    try {
        engine->prepare(sampleRate, channels);
    } catch (...) {
    }
}

JNIEXPORT jboolean JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeSetConfigBytes(
        JNIEnv* env, jclass, jlong handle, jbyteArray configBytes) {
    auto* engine = fromHandle(handle);
    if (!engine || !configBytes) return JNI_FALSE;

    jsize len = env->GetArrayLength(configBytes);
    if (len != static_cast<jsize>(sizeof(VoiceConfigPacket))) return JNI_FALSE;

    VoiceConfigPacket pkt{};
    env->GetByteArrayRegion(configBytes, 0, len, reinterpret_cast<jbyte*>(&pkt));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return JNI_FALSE;
    }
    if (!isConfigValid(pkt)) {
        try { engine->setConfig(pkt); } catch (...) {} // fail-closed mute!
        return JNI_FALSE;
    }

    try {
        engine->setConfig(pkt);
        return JNI_TRUE;
    } catch (...) {
        return JNI_FALSE;
    }
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeProcessPcm16(
        JNIEnv* env, jclass, jlong handle, jshortArray data, jint offsetSamples,
        jint sampleCount, jint channels) {
    auto* engine = fromHandle(handle);
    if (!engine || !data || offsetSamples < 0 || sampleCount <= 0 || channels <= 0) return;

    jsize len = env->GetArrayLength(data);
    if (static_cast<jlong>(offsetSamples) + sampleCount > len) return;
    int frameCount = sampleCount / channels;
    if (frameCount <= 0) return;

    jshort* ptr = env->GetShortArrayElements(data, nullptr);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    if (!ptr) return;

    try {
        if (channels > kMaxSupportedChannels) {
            if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
                std::memset(ptr + offsetSamples, 0, static_cast<size_t>(sampleCount) * sizeof(int16_t));
            }
        } else {
            engine->processPcm16(reinterpret_cast<int16_t*>(ptr + offsetSamples), frameCount, channels);
            if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
                int used = frameCount * channels;
                if (used < sampleCount) {
                    std::memset(ptr + offsetSamples + used, 0, static_cast<size_t>(sampleCount - used) * sizeof(int16_t));
                }
            }
        }
    } catch (...) {
        if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
            std::memset(ptr + offsetSamples, 0, static_cast<size_t>(sampleCount) * sizeof(int16_t));
        }
    }
    env->ReleaseShortArrayElements(data, ptr, 0);
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeProcessPcm16Bytes(
        JNIEnv* env, jclass, jlong handle, jbyteArray data, jint offsetBytes,
        jint sizeBytes, jint channels) {
    auto* engine = fromHandle(handle);
    if (!engine || !data || offsetBytes < 0 || sizeBytes < 2 || channels <= 0) return;

    jsize len = env->GetArrayLength(data);
    if (static_cast<jlong>(offsetBytes) + sizeBytes > len) return;
    int frameCount = (sizeBytes / 2) / channels;
    if (frameCount <= 0) return;

    jbyte* ptr = env->GetByteArrayElements(data, nullptr);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    if (!ptr) return;

    uint8_t* bytePtr = reinterpret_cast<uint8_t*>(ptr + offsetBytes);
    try {
        if (channels > kMaxSupportedChannels) {
            if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
                std::memset(bytePtr, 0, static_cast<size_t>(sizeBytes));
            }
        } else if (isAligned<int16_t>(bytePtr)) {
            engine->processPcm16(reinterpret_cast<int16_t*>(bytePtr), frameCount, channels);
            if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
                size_t used = static_cast<size_t>(frameCount) * channels * sizeof(int16_t);
                if (used < static_cast<size_t>(sizeBytes)) {
                    std::memset(bytePtr + used, 0, static_cast<size_t>(sizeBytes) - used);
                }
            }
        } else {
            processUnalignedChunked<int16_t>(bytePtr, frameCount, channels,
                [engine](int16_t* b, int f, int c) { engine->processPcm16(b, f, c); });
            if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
                size_t used = static_cast<size_t>(frameCount) * channels * sizeof(int16_t);
                if (used < static_cast<size_t>(sizeBytes)) {
                    std::memset(bytePtr + used, 0, static_cast<size_t>(sizeBytes) - used);
                }
            }
        }
    } catch (...) {
        if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
            std::memset(bytePtr, 0, static_cast<size_t>(sizeBytes));
        }
    }
    env->ReleaseByteArrayElements(data, ptr, 0);
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeProcessFloat(
        JNIEnv* env, jclass, jlong handle, jfloatArray data, jint offsetSamples,
        jint sampleCount, jint channels) {
    auto* engine = fromHandle(handle);
    if (!engine || !data || offsetSamples < 0 || sampleCount <= 0 || channels <= 0) return;

    jsize len = env->GetArrayLength(data);
    if (static_cast<jlong>(offsetSamples) + sampleCount > len) return;
    int frameCount = sampleCount / channels;
    if (frameCount <= 0) return;

    jfloat* ptr = env->GetFloatArrayElements(data, nullptr);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    if (!ptr) return;

    try {
        if (channels > kMaxSupportedChannels) {
            if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
                std::memset(ptr + offsetSamples, 0, static_cast<size_t>(sampleCount) * sizeof(float));
            }
        } else {
            engine->processFloat32(ptr + offsetSamples, frameCount, channels);
            if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
                int used = frameCount * channels;
                if (used < sampleCount) {
                    std::memset(ptr + offsetSamples + used, 0, static_cast<size_t>(sampleCount - used) * sizeof(float));
                }
            }
        }
    } catch (...) {
        if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
            std::memset(ptr + offsetSamples, 0, static_cast<size_t>(sampleCount) * sizeof(float));
        }
    }
    env->ReleaseFloatArrayElements(data, ptr, 0);
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeProcessDirectBuffer(
        JNIEnv* env, jclass, jlong handle, jobject buffer, jint offsetBytes,
        jint sizeBytes, jint channels, jint encoding) {
    auto* engine = fromHandle(handle);
    if (!engine || !buffer || offsetBytes < 0 || sizeBytes <= 0 || channels <= 0) return;

    auto* base = static_cast<uint8_t*>(env->GetDirectBufferAddress(buffer));
    if (!base) return;
    jlong cap = env->GetDirectBufferCapacity(buffer);
    if (cap <= 0 || static_cast<jlong>(offsetBytes) + sizeBytes > cap) return;

    uint8_t* ptr = base + offsetBytes;
    const bool zeroLeak = (engine->getConfig().flags & kFlagZeroLeak) != 0;

    try {
        if (channels > kMaxSupportedChannels) {
            if (zeroLeak) std::memset(ptr, (encoding == 3) ? 128 : 0, static_cast<size_t>(sizeBytes));
            return;
        }
        // Android AudioFormat constants: PCM_16BIT=2, PCM_8BIT=3, PCM_FLOAT=4
        if (encoding == 4) {
            int frames = (sizeBytes / 4) / channels;
            if (frames <= 0) {
                if (zeroLeak) std::memset(ptr, 0, static_cast<size_t>(sizeBytes));
                return;
            }
            if (isAligned<float>(ptr)) {
                engine->processFloat32(reinterpret_cast<float*>(ptr), frames, channels);
            } else {
                processUnalignedChunked<float>(ptr, frames, channels,
                    [engine](float* b, int f, int c) { engine->processFloat32(b, f, c); });
            }
            if (zeroLeak) {
                size_t used = static_cast<size_t>(frames) * channels * sizeof(float);
                if (used < static_cast<size_t>(sizeBytes)) {
                    std::memset(ptr + used, 0, static_cast<size_t>(sizeBytes) - used);
                }
            }
        } else if (encoding == 3) {
            int frames = sizeBytes / channels;
            if (frames <= 0) {
                if (zeroLeak) std::memset(ptr, 128, static_cast<size_t>(sizeBytes));
                return;
            }
            engine->processPcm8(ptr, frames, channels);
            if (zeroLeak) {
                size_t used = static_cast<size_t>(frames) * channels;
                if (used < static_cast<size_t>(sizeBytes)) {
                    std::memset(ptr + used, 128, static_cast<size_t>(sizeBytes) - used);
                }
            }
        } else if (encoding == 2) {
            int frames = (sizeBytes / 2) / channels;
            if (frames <= 0) {
                if (zeroLeak) std::memset(ptr, 0, static_cast<size_t>(sizeBytes));
                return;
            }
            if (isAligned<int16_t>(ptr)) {
                engine->processPcm16(reinterpret_cast<int16_t*>(ptr), frames, channels);
            } else {
                processUnalignedChunked<int16_t>(ptr, frames, channels,
                    [engine](int16_t* b, int f, int c) { engine->processPcm16(b, f, c); });
            }
            if (zeroLeak) {
                size_t used = static_cast<size_t>(frames) * channels * sizeof(int16_t);
                if (used < static_cast<size_t>(sizeBytes)) {
                    std::memset(ptr + used, 0, static_cast<size_t>(sizeBytes) - used);
                }
            }
        } else if (zeroLeak) {
            std::memset(ptr, 0, static_cast<size_t>(sizeBytes));
        }
    } catch (...) {
        if (zeroLeak) {
            std::memset(ptr, (encoding == 3) ? 128 : 0, static_cast<size_t>(sizeBytes));
        }
    }
}

JNIEXPORT jint JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeGetPacketSize(
        JNIEnv*, jclass) {
    return static_cast<jint>(sizeof(VoiceConfigPacket));
}

} // extern "C"
