#include <jni.h>
#include <cstdint>
#include <cstring>
#include <vector>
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
    if (!isConfigValid(pkt)) return JNI_FALSE;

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
    if (!ptr) return;

    try {
        engine->processPcm16(reinterpret_cast<int16_t*>(ptr + offsetSamples), frameCount, channels);
    } catch (...) {
        if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
            std::memset(ptr + offsetSamples, 0, static_cast<size_t>(frameCount) * channels * sizeof(int16_t));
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
    if (!ptr) return;

    uint8_t* bytePtr = reinterpret_cast<uint8_t*>(ptr + offsetBytes);
    const size_t usedBytes = static_cast<size_t>(frameCount) * channels * sizeof(int16_t);
    try {
        if (isAligned<int16_t>(bytePtr)) {
            engine->processPcm16(reinterpret_cast<int16_t*>(bytePtr), frameCount, channels);
        } else {
            std::vector<int16_t> tmp(static_cast<size_t>(frameCount) * channels);
            std::memcpy(tmp.data(), bytePtr, usedBytes);
            engine->processPcm16(tmp.data(), frameCount, channels);
            std::memcpy(bytePtr, tmp.data(), usedBytes);
        }
    } catch (...) {
        if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
            std::memset(bytePtr, 0, usedBytes);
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
    if (!ptr) return;

    try {
        engine->processFloat32(ptr + offsetSamples, frameCount, channels);
    } catch (...) {
        if ((engine->getConfig().flags & kFlagZeroLeak) != 0) {
            std::memset(ptr + offsetSamples, 0, static_cast<size_t>(frameCount) * channels * sizeof(float));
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
        // Android AudioFormat constants: PCM_16BIT=2, PCM_8BIT=3, PCM_FLOAT=4
        if (encoding == 4) {
            int frames = (sizeBytes / 4) / channels;
            if (frames <= 0) return;
            const size_t usedBytes = static_cast<size_t>(frames) * channels * sizeof(float);
            if (isAligned<float>(ptr)) {
                engine->processFloat32(reinterpret_cast<float*>(ptr), frames, channels);
            } else {
                std::vector<float> tmp(static_cast<size_t>(frames) * channels);
                std::memcpy(tmp.data(), ptr, usedBytes);
                engine->processFloat32(tmp.data(), frames, channels);
                std::memcpy(ptr, tmp.data(), usedBytes);
            }
        } else if (encoding == 3) {
            int frames = sizeBytes / channels;
            if (frames <= 0) return;
            engine->processPcm8(ptr, frames, channels);
        } else if (encoding == 2) {
            int frames = (sizeBytes / 2) / channels;
            if (frames <= 0) return;
            const size_t usedBytes = static_cast<size_t>(frames) * channels * sizeof(int16_t);
            if (isAligned<int16_t>(ptr)) {
                engine->processPcm16(reinterpret_cast<int16_t*>(ptr), frames, channels);
            } else {
                std::vector<int16_t> tmp(static_cast<size_t>(frames) * channels);
                std::memcpy(tmp.data(), ptr, usedBytes);
                engine->processPcm16(tmp.data(), frames, channels);
                std::memcpy(ptr, tmp.data(), usedBytes);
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
