#include <jni.h>
#include <cstdint>
#include <cstring>
#include "dsp_engine.h"

using voiceforge::VoiceConfigPacket;
using voiceforge::VoiceDspEngine;
using voiceforge::isConfigValid;

namespace {
inline VoiceDspEngine* fromHandle(jlong handle) {
    return reinterpret_cast<VoiceDspEngine*>(handle);
}
} // namespace

extern "C" {

JNIEXPORT jlong JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeCreate(
        JNIEnv*, jclass) {
    auto* engine = new VoiceDspEngine();
    return reinterpret_cast<jlong>(engine);
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeDestroy(
        JNIEnv*, jclass, jlong handle) {
    delete fromHandle(handle);
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativePrepare(
        JNIEnv*, jclass, jlong handle, jint sampleRate, jint channels) {
    auto* engine = fromHandle(handle);
    if (engine) {
        engine->prepare(sampleRate, channels);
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
    if (!isConfigValid(pkt)) return JNI_FALSE;

    engine->setConfig(pkt);
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeProcessPcm16(
        JNIEnv* env, jclass, jlong handle, jshortArray data, jint offsetSamples,
        jint sampleCount, jint channels) {
    auto* engine = fromHandle(handle);
    if (!engine || !data || sampleCount <= 0 || channels <= 0) return;

    jboolean isCopy = JNI_FALSE;
    jshort* ptr = env->GetShortArrayElements(data, &isCopy);
    if (!ptr) return;

    int frameCount = sampleCount / channels;
    engine->processPcm16(reinterpret_cast<int16_t*>(ptr + offsetSamples), frameCount, channels);
    env->ReleaseShortArrayElements(data, ptr, 0);
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeProcessPcm16Bytes(
        JNIEnv* env, jclass, jlong handle, jbyteArray data, jint offsetBytes,
        jint sizeBytes, jint channels) {
    auto* engine = fromHandle(handle);
    if (!engine || !data || sizeBytes < 2 || channels <= 0) return;

    jboolean isCopy = JNI_FALSE;
    jbyte* ptr = env->GetByteArrayElements(data, &isCopy);
    if (!ptr) return;

    int sampleCount = sizeBytes / 2;
    int frameCount = sampleCount / channels;
    engine->processPcm16(reinterpret_cast<int16_t*>(ptr + offsetBytes), frameCount, channels);
    env->ReleaseByteArrayElements(data, ptr, 0);
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeProcessFloat(
        JNIEnv* env, jclass, jlong handle, jfloatArray data, jint offsetSamples,
        jint sampleCount, jint channels) {
    auto* engine = fromHandle(handle);
    if (!engine || !data || sampleCount <= 0 || channels <= 0) return;

    jboolean isCopy = JNI_FALSE;
    jfloat* ptr = env->GetFloatArrayElements(data, &isCopy);
    if (!ptr) return;

    int frameCount = sampleCount / channels;
    engine->processFloat32(ptr + offsetSamples, frameCount, channels);
    env->ReleaseFloatArrayElements(data, ptr, 0);
}

JNIEXPORT void JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeProcessDirectBuffer(
        JNIEnv* env, jclass, jlong handle, jobject buffer, jint offsetBytes,
        jint sizeBytes, jint channels, jint encoding) {
    auto* engine = fromHandle(handle);
    if (!engine || !buffer || sizeBytes <= 0 || channels <= 0) return;

    auto* base = static_cast<uint8_t*>(env->GetDirectBufferAddress(buffer));
    if (!base) return;
    jlong cap = env->GetDirectBufferCapacity(buffer);
    if (offsetBytes < 0 || static_cast<jlong>(offsetBytes) + sizeBytes > cap) return;

    uint8_t* ptr = base + offsetBytes;
    // Android AudioFormat constants: ENCODING_PCM_16BIT = 2, ENCODING_PCM_8BIT = 3, ENCODING_PCM_FLOAT = 4
    if (encoding == 4) {
        int frames = (sizeBytes / 4) / channels;
        engine->processFloat32(reinterpret_cast<float*>(ptr), frames, channels);
    } else if (encoding == 3) {
        int frames = sizeBytes / channels;
        engine->processPcm8(ptr, frames, channels);
    } else {
        int frames = (sizeBytes / 2) / channels;
        engine->processPcm16(reinterpret_cast<int16_t*>(ptr), frames, channels);
    }
}

JNIEXPORT jint JNICALL
Java_me_express016_audioeffectbroadcasterxposed_dsp_NativeDsp_nativeGetPacketSize(
        JNIEnv*, jclass) {
    return static_cast<jint>(sizeof(VoiceConfigPacket));
}

} // extern "C"
