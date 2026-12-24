package me.express016.audioeffectbroadcasterxposed.dsp

import android.util.Log
import me.express016.audioeffectbroadcasterxposed.TAG
import java.nio.ByteBuffer

/**
 * JNI bridge to libvoiceforge_dsp.so (shared C++17 DSP engine).
 * Safely handles environments (e.g., hooked app processes without module native lib path)
 * by exposing [isAvailable] and letting callers fall back to [KotlinDspEngine].
 */
object NativeDsp {
    val isAvailable: Boolean by lazy {
        try {
            System.loadLibrary("voiceforge_dsp")
            true
        } catch (t: Throwable) {
            Log.w(TAG, "NativeDsp unavailable in this process, using Kotlin DSP fallback: ${t.message}")
            false
        }
    }

    @JvmStatic
    external fun nativeCreate(): Long

    @JvmStatic
    external fun nativeDestroy(handle: Long)

    @JvmStatic
    external fun nativePrepare(handle: Long, sampleRate: Int, channels: Int)

    @JvmStatic
    external fun nativeSetConfigBytes(handle: Long, configBytes: ByteArray): Boolean

    @JvmStatic
    external fun nativeProcessPcm16(
        handle: Long,
        data: ShortArray,
        offsetSamples: Int,
        sampleCount: Int,
        channels: Int
    )

    @JvmStatic
    external fun nativeProcessPcm16Bytes(
        handle: Long,
        data: ByteArray,
        offsetBytes: Int,
        sizeBytes: Int,
        channels: Int
    )

    @JvmStatic
    external fun nativeProcessFloat(
        handle: Long,
        data: FloatArray,
        offsetSamples: Int,
        sampleCount: Int,
        channels: Int
    )

    @JvmStatic
    external fun nativeProcessDirectBuffer(
        handle: Long,
        buffer: ByteBuffer,
        offsetBytes: Int,
        sizeBytes: Int,
        channels: Int,
        encoding: Int
    )

    @JvmStatic
    external fun nativeGetPacketSize(): Int
}
