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

/**
 * Per-AudioRecord DSP processor holder.
 * Prefers [NativeDsp] (C++17 libvoiceforge_dsp.so) when loadable inside the target process,
 * otherwise transparently runs [KotlinDspEngine] so LSPosed-only devices still get full DSP.
 */
private class RecordDspSession(
    private val sampleRate: Int,
    private val channels: Int
) {
    private val nativeHandle: Long = if (NativeDsp.isAvailable) {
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

    private val kotlinEngine = KotlinDspEngine().apply {
        prepare(sampleRate, channels)
    }

    @Volatile
    private var lastSeq: Int = -1

    @Volatile
    private var lastFlags: Int = -1

    private fun syncConfig(cfg: VoiceConfig) {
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
        syncConfig(cfg)
        if (nativeHandle != 0L) {
            NativeDsp.nativeProcessPcm16(nativeHandle, buf, offset, count, channels)
        } else {
            kotlinEngine.processPcm16(buf, offset, count)
        }
    }

    fun processBytesPcm16(buf: ByteArray, offset: Int, sizeBytes: Int, cfg: VoiceConfig) {
        syncConfig(cfg)
        if (nativeHandle != 0L) {
            NativeDsp.nativeProcessPcm16Bytes(nativeHandle, buf, offset, sizeBytes, channels)
        } else {
            kotlinEngine.processPcm16Bytes(buf, offset, sizeBytes)
        }
    }

    fun processFloats(buf: FloatArray, offset: Int, count: Int, cfg: VoiceConfig) {
        syncConfig(cfg)
        if (nativeHandle != 0L) {
            NativeDsp.nativeProcessFloat(nativeHandle, buf, offset, count, channels)
        } else {
            kotlinEngine.processFloat(buf, offset, count)
        }
    }

    fun processByteBuffer(
        buf: ByteBuffer,
        offsetBytes: Int,
        sizeBytes: Int,
        encoding: Int,
        cfg: VoiceConfig
    ) {
        syncConfig(cfg)
        if (nativeHandle != 0L && buf.isDirect) {
            NativeDsp.nativeProcessDirectBuffer(
                nativeHandle, buf, offsetBytes, sizeBytes, channels, encoding
            )
        } else {
            kotlinEngine.processByteBuffer(buf, offsetBytes, sizeBytes, encoding)
        }
    }

    fun release() {
        if (nativeHandle != 0L) {
            try {
                NativeDsp.nativeDestroy(nativeHandle)
            } catch (_: Throwable) {
            }
        }
    }
}

private val sessions = Collections.synchronizedMap(WeakHashMap<AudioRecord, RecordDspSession>())

private fun getSession(record: AudioRecord): RecordDspSession {
    synchronized(sessions) {
        sessions[record]?.let { return it }
        val sr = try { record.sampleRate.coerceIn(8000, 192000) } catch (_: Throwable) { 48000 }
        val ch = try { record.channelCount.coerceIn(1, 2) } catch (_: Throwable) { 1 }
        return RecordDspSession(sr, ch).also { sessions[record] = it }
    }
}

/**
 * Fail-closed zero-leak mute helper: if DSP throws any exception while zeroLeak is active,
 * overwrite the captured audio buffer with silence instead of leaking raw microphone audio.
 */
private fun zeroOutBuffer(arg: Any?, offset: Int, count: Int) {
    try {
        when (arg) {
            is ShortArray -> arg.fill(0, offset.coerceAtLeast(0), (offset + count).coerceAtMost(arg.size))
            is ByteArray -> arg.fill(0, offset.coerceAtLeast(0), (offset + count).coerceAtMost(arg.size))
            is FloatArray -> arg.fill(0f, offset.coerceAtLeast(0), (offset + count).coerceAtMost(arg.size))
            is ByteBuffer -> {
                val end = (offset + count).coerceAtMost(arg.capacity())
                for (i in offset.coerceAtLeast(0) until end) arg.put(i, 0)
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
    val isByteBuffer = firstArg is ByteBuffer
    val offset = if (isByteBuffer) {
        (param.getObjectExtra(EXTRA_BB_START_POS) as? Int) ?: 0
    } else {
        (args.getOrNull(1) as? Int ?: 0)
    }

    try {
        val encoding = try { record.audioFormat } catch (_: Throwable) { AudioFormat.ENCODING_PCM_16BIT }
        val session = getSession(record)

        when (firstArg) {
            is ShortArray -> {
                session.processShorts(firstArg, offset, readResult, cfg)
            }
            is ByteArray -> {
                if (encoding == AudioFormat.ENCODING_PCM_8BIT) {
                    if (cfg.muteMic) {
                        firstArg.fill(
                            128.toByte(),
                            offset.coerceAtLeast(0),
                            (offset + readResult).coerceAtMost(firstArg.size)
                        )
                    } else {
                        session.processByteBuffer(ByteBuffer.wrap(firstArg), offset, readResult, encoding, cfg)
                    }
                } else {
                    session.processBytesPcm16(firstArg, offset, readResult, cfg)
                }
            }
            is FloatArray -> {
                session.processFloats(firstArg, offset, readResult, cfg)
            }
            is ByteBuffer -> {
                // Per official Android AudioRecord.read(ByteBuffer, int) docs:
                // reads write starting at position() and may NOT advance position()!
                // We captured exact pre-read position in beforeHookedMethod.
                session.processByteBuffer(firstArg, offset, readResult, encoding, cfg)
            }
        }
    } catch (t: Throwable) {
        Log.e(TAG, "AudioRecord DSP error in ${HookConfigClient.currentPackageName}: ${t.message}")
        if (cfg.zeroLeak) {
            zeroOutBuffer(firstArg, offset, readResult)
        }
    }
}

private const val EXTRA_BB_START_POS = "vf_bb_start_pos"

fun hookAudioRecord(lpparam: XC_LoadPackage.LoadPackageParam) {
    try {
        val audioRecordCls = XposedHelpers.findClass("android.media.AudioRecord", lpparam.classLoader)

        val readHook = object : XC_MethodHook() {
            override fun beforeHookedMethod(param: MethodHookParam) {
                val bb = param.args?.firstOrNull() as? ByteBuffer ?: return
                param.setObjectExtra(EXTRA_BB_START_POS, bb.position())
            }

            override fun afterHookedMethod(param: MethodHookParam) {
                handleAudioRecordRead(param)
            }
        }

        // Hook ALL AudioRecord.read overloads (API 23..36)
        XposedBridge.hookAllMethods(audioRecordCls, "read", readHook)

        // Ensure config is initialized as soon as recording begins
        XposedBridge.hookAllMethods(audioRecordCls, "startRecording", object : XC_MethodHook() {
            override fun beforeHookedMethod(param: MethodHookParam) {
                HookConfigClient.ensureInitialized()
            }
        })

        // Clean up native DSP handles on release
        XposedHelpers.findAndHookMethod(audioRecordCls, "release", object : XC_MethodHook() {
            override fun beforeHookedMethod(param: MethodHookParam) {
                val record = param.thisObject as? AudioRecord ?: return
                sessions.remove(record)?.release()
            }
        })

        Log.d(TAG, "Hooked AudioRecord mic pipeline for ${lpparam.packageName}")
    } catch (t: Throwable) {
        Log.e(TAG, "hookAudioRecord failed for ${lpparam.packageName}", t)
    }

    // Anti-leak guard for MediaRecorder (which bypasses Java PCM read() buffers)
    try {
        val mediaRecorderCls = XposedHelpers.findClass(MediaRecorder::class.java.name, lpparam.classLoader)
        XposedHelpers.findAndHookMethod(mediaRecorderCls, "start", object : XC_MethodHook() {
            override fun beforeHookedMethod(param: MethodHookParam) {
                HookConfigClient.ensureInitialized()
                if (!HookConfigClient.shouldProcessCurrentApp()) return
                val cfg = HookConfigClient.currentConfig
                if (cfg.enabled && (cfg.blockMediaRecorder || cfg.muteMic)) {
                    Log.w(TAG, "Blocked MediaRecorder.start() in ${lpparam.packageName} to prevent raw mic leak")
                    param.throwable = IllegalStateException("Microphone blocked by VoiceForge zero-leak guard")
                }
            }
        })
    } catch (t: Throwable) {
        Log.w(TAG, "MediaRecorder guard hook skipped: ${t.message}")
    }
}
