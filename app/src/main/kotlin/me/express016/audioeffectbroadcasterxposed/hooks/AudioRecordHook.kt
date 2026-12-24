package me.express016.audioeffectbroadcasterxposed.hooks

import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import android.util.Log
import de.robv.android.xposed.XC_MethodHook
import de.robv.android.xposed.XposedBridge
import de.robv.android.xposed.XposedHelpers
import de.robv.android.xposed.callbacks.XC_LoadPackage
import me.express016.audioeffectbroadcasterxposed.TAG
import me.express016.audioeffectbroadcasterxposed.dsp.KotlinDspEngine
import me.express016.audioeffectbroadcasterxposed.dsp.NativeDsp
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import java.nio.ByteBuffer
import java.util.Collections
import java.util.WeakHashMap
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Thread-safe per-AudioRecord DSP processor holder.
 * Guards NativeDsp handle lifecycle with a lock so release() never triggers use-after-free
 * or double-free while a capture thread is executing read().
 */
private class RecordDspSession(
    private val sampleRate: Int,
    val channels: Int,
    val encoding: Int
) {
    private val lock = Any()
    private var nativeHandle: Long = if (NativeDsp.isAvailable) {
        try {
            NativeDsp.nativeCreate().also { h ->
                if (h != 0L) NativeDsp.nativePrepare(h, sampleRate, channels)
            }
        } catch (_: Throwable) {
            0L
        }
    } else {
        0L
    }

    private var released = false
    private val kotlinEngine = KotlinDspEngine().apply {
        prepare(sampleRate, channels)
    }

    private var lastSeq: Int = -1
    private var lastFlags: Int = -1

    private fun syncConfigLocked(cfg: VoiceConfig) {
        val flags = cfg.flags()
        if (cfg.sequence == lastSeq && flags == lastFlags) return
        lastSeq = cfg.sequence
        lastFlags = flags
        if (nativeHandle != 0L) {
            NativeDsp.nativeSetConfigBytes(nativeHandle, cfg.toPacketBytes())
        }
        kotlinEngine.setConfig(cfg)
    }

    fun processShorts(buf: ShortArray, offset: Int, count: Int, cfg: VoiceConfig) {
        synchronized(lock) {
            if (released) return
            syncConfigLocked(cfg)
            if (nativeHandle != 0L) {
                NativeDsp.nativeProcessPcm16(nativeHandle, buf, offset, count, channels)
            } else {
                kotlinEngine.processPcm16(buf, offset, count, channels)
            }
        }
    }

    fun processBytes(buf: ByteArray, offset: Int, sizeBytes: Int, cfg: VoiceConfig) {
        synchronized(lock) {
            if (released) return
            syncConfigLocked(cfg)
            when (encoding) {
                AudioFormat.ENCODING_PCM_8BIT -> {
                    kotlinEngine.processByteBuffer(ByteBuffer.wrap(buf), offset, sizeBytes, encoding, channels)
                }
                AudioFormat.ENCODING_PCM_FLOAT -> {
                    kotlinEngine.processByteBuffer(ByteBuffer.wrap(buf), offset, sizeBytes, encoding, channels)
                }
                AudioFormat.ENCODING_PCM_16BIT -> {
                    if (nativeHandle != 0L) {
                        NativeDsp.nativeProcessPcm16Bytes(nativeHandle, buf, offset, sizeBytes, channels)
                    } else {
                        kotlinEngine.processPcm16Bytes(buf, offset, sizeBytes, channels)
                    }
                }
                else -> {
                    // Unsupported packed format (24/32-bit int): fail-closed zero-leak!
                    if (cfg.zeroLeak || cfg.muteMic) {
                        val end = (offset.toLong() + sizeBytes).coerceAtMost(buf.size.toLong()).toInt()
                        if (end > offset.coerceAtLeast(0)) buf.fill(0, offset.coerceAtLeast(0), end)
                    }
                }
            }
        }
    }

    fun processFloats(buf: FloatArray, offset: Int, count: Int, cfg: VoiceConfig) {
        synchronized(lock) {
            if (released) return
            syncConfigLocked(cfg)
            if (nativeHandle != 0L) {
                NativeDsp.nativeProcessFloat(nativeHandle, buf, offset, count, channels)
            } else {
                kotlinEngine.processFloat(buf, offset, count, channels)
            }
        }
    }

    fun processByteBuffer(buf: ByteBuffer, sizeBytes: Int, cfg: VoiceConfig) {
        synchronized(lock) {
            if (released) return
            syncConfigLocked(cfg)
            // Per AOSP android_media_AudioRecord_readInDirectBuffer: JNI writes from offset 0!
            if (nativeHandle != 0L && buf.isDirect) {
                NativeDsp.nativeProcessDirectBuffer(
                    nativeHandle, buf, 0, sizeBytes, channels, encoding
                )
            } else {
                kotlinEngine.processByteBuffer(buf, 0, sizeBytes, encoding, channels)
            }
        }
    }

    fun release() {
        val handleToDestroy: Long
        synchronized(lock) {
            released = true
            handleToDestroy = nativeHandle
            nativeHandle = 0L
        }
        if (handleToDestroy != 0L) {
            try {
                NativeDsp.nativeDestroy(handleToDestroy)
            } catch (_: Throwable) {
            }
        }
    }
}

private val hookedOnce = AtomicBoolean(false)
private val sessions = Collections.synchronizedMap(WeakHashMap<AudioRecord, RecordDspSession>())
private val readDepth = object : ThreadLocal<Int>() {
    override fun initialValue(): Int = 0
}

private fun getSession(record: AudioRecord): RecordDspSession {
    synchronized(sessions) {
        sessions[record]?.let { return it }
        val sr = try { record.sampleRate.coerceIn(8000, 192000) } catch (_: Throwable) { 48000 }
        val ch = try { record.channelCount.coerceAtLeast(1) } catch (_: Throwable) { 1 }
        val enc = try { record.audioFormat } catch (_: Throwable) { AudioFormat.ENCODING_PCM_16BIT }
        return RecordDspSession(sr, ch, enc).also { sessions[record] = it }
    }
}

private fun zeroOutBuffer(arg: Any?, offset: Int, count: Int, encoding: Int) {
    try {
        val start = offset.coerceAtLeast(0)
        when (arg) {
            is ShortArray -> {
                val end = (start.toLong() + count).coerceAtMost(arg.size.toLong()).toInt()
                if (end > start) arg.fill(0, start, end)
            }
            is ByteArray -> {
                val fillVal: Byte = if (encoding == AudioFormat.ENCODING_PCM_8BIT) 128.toByte() else 0
                val end = (start.toLong() + count).coerceAtMost(arg.size.toLong()).toInt()
                if (end > start) arg.fill(fillVal, start, end)
            }
            is FloatArray -> {
                val end = (start.toLong() + count).coerceAtMost(arg.size.toLong()).toInt()
                if (end > start) arg.fill(0f, start, end)
            }
            is ByteBuffer -> {
                if (!arg.isReadOnly) {
                    val fillVal: Byte = if (encoding == AudioFormat.ENCODING_PCM_8BIT) 128.toByte() else 0
                    val end = count.coerceAtMost(arg.capacity())
                    for (i in 0 until end) arg.put(i, fillVal)
                }
            }
        }
    } catch (_: Throwable) {
    }
}

private fun handleAudioRecordRead(param: XC_MethodHook.MethodHookParam) {
    val record = param.thisObject as? AudioRecord ?: return
    val readResult = (param.result as? Int) ?: return
    if (readResult <= 0) return

    HookConfigClient.ensureInitialized()
    if (!HookConfigClient.shouldProcessCurrentApp()) return

    val cfg = HookConfigClient.currentConfig
    if (!cfg.enabled && !cfg.muteMic) return

    val args = param.args ?: return
    if (args.isEmpty()) return

    val firstArg = args[0]
    val offset = if (firstArg is ByteBuffer) 0 else (args.getOrNull(1) as? Int ?: 0)
    var enc = AudioFormat.ENCODING_PCM_16BIT

    try {
        val session = getSession(record)
        enc = session.encoding

        when (firstArg) {
            is ShortArray -> session.processShorts(firstArg, offset, readResult, cfg)
            is ByteArray -> session.processBytes(firstArg, offset, readResult, cfg)
            is FloatArray -> session.processFloats(firstArg, offset, readResult, cfg)
            is ByteBuffer -> session.processByteBuffer(firstArg, readResult, cfg)
        }
    } catch (t: Throwable) {
        Log.e(TAG, "AudioRecord DSP error in ${HookConfigClient.currentPackageName}: ${t.message}")
        if (cfg.zeroLeak || cfg.muteMic) {
            zeroOutBuffer(firstArg, offset, readResult, enc)
        }
    }
}

fun hookAudioRecord(lpparam: XC_LoadPackage.LoadPackageParam) {
    // Shared boot ClassLoader: hook AudioRecord & MediaRecorder ONCE per process!
    if (!hookedOnce.compareAndSet(false, true)) return

    try {
        val audioRecordCls = XposedHelpers.findClass("android.media.AudioRecord", lpparam.classLoader)

        val readHook = object : XC_MethodHook() {
            override fun beforeHookedMethod(param: MethodHookParam) {
                readDepth.set((readDepth.get() ?: 0) + 1)
            }

            override fun afterHookedMethod(param: MethodHookParam) {
                val depth = (readDepth.get() ?: 1) - 1
                readDepth.set(depth.coerceAtLeast(0))
                // Re-entrancy guard prevents double-processing if an OEM ROM delegates internally
                if (depth == 0) {
                    handleAudioRecordRead(param)
                }
            }
        }

        // Hook ONLY the 4 terminal read(..., readMode) overloads (API 23..36) — avoids 2x double processing!
        XposedHelpers.findAndHookMethod(
            audioRecordCls, "read",
            ByteArray::class.java, Int::class.javaPrimitiveType,
            Int::class.javaPrimitiveType, Int::class.javaPrimitiveType, readHook
        )
        XposedHelpers.findAndHookMethod(
            audioRecordCls, "read",
            ShortArray::class.java, Int::class.javaPrimitiveType,
            Int::class.javaPrimitiveType, Int::class.javaPrimitiveType, readHook
        )
        XposedHelpers.findAndHookMethod(
            audioRecordCls, "read",
            FloatArray::class.java, Int::class.javaPrimitiveType,
            Int::class.javaPrimitiveType, Int::class.javaPrimitiveType, readHook
        )
        XposedHelpers.findAndHookMethod(
            audioRecordCls, "read",
            ByteBuffer::class.java, Int::class.javaPrimitiveType,
            Int::class.javaPrimitiveType, readHook
        )

        XposedBridge.hookAllMethods(audioRecordCls, "startRecording", object : XC_MethodHook() {
            override fun beforeHookedMethod(param: MethodHookParam) {
                HookConfigClient.ensureInitialized(forceAsyncRefresh = true)
            }
        })

        XposedHelpers.findAndHookMethod(audioRecordCls, "release", object : XC_MethodHook() {
            override fun beforeHookedMethod(param: MethodHookParam) {
                val record = param.thisObject as? AudioRecord ?: return
                sessions.remove(record)?.release()
            }
        })

        Log.d(TAG, "Hooked AudioRecord terminal read overloads once for ${lpparam.packageName}")
    } catch (t: Throwable) {
        Log.e(TAG, "hookAudioRecord failed for ${lpparam.packageName}", t)
    }

    try {
        val mediaRecorderCls = XposedHelpers.findClass(MediaRecorder::class.java.name, lpparam.classLoader)
        XposedHelpers.findAndHookMethod(mediaRecorderCls, "start", object : XC_MethodHook() {
            override fun beforeHookedMethod(param: MethodHookParam) {
                HookConfigClient.ensureInitialized()
                if (!HookConfigClient.shouldProcessCurrentApp()) return
                val cfg = HookConfigClient.currentConfig
                if (cfg.enabled && (cfg.blockMediaRecorder || cfg.muteMic)) {
                    Log.w(TAG, "Blocked MediaRecorder.start() in ${lpparam.packageName} (zero-leak guard)")
                    param.throwable = IllegalStateException("Microphone blocked by VoiceForge zero-leak guard")
                }
            }
        })
    } catch (t: Throwable) {
        Log.w(TAG, "MediaRecorder guard hook skipped: ${t.message}")
    }
}
