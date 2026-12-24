package me.express016.audioeffectbroadcasterxposed.dsp

import android.annotation.SuppressLint
import android.content.Context
import android.media.AudioAttributes
import android.media.AudioDeviceInfo
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.os.Build
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicReference
import kotlin.concurrent.thread
import kotlin.math.sqrt

/**
 * Live local Mic -> VoiceForge DSP -> Speaker/Headset monitor.
 * Hardened with:
 *  - Atomic lifecycle generation guard (safe rapid start/stop!)
 *  - Sample rate fallback (48k -> 44.1k -> 16k) + STATE_INITIALIZED checks
 *  - Low-latency AudioTrack mode (API 26+ PERFORMANCE_MODE_LOW_LATENCY)
 *  - Headset detection helper to prevent loudspeaker acoustic feedback howl
 *  - Error reporting StateFlow & clean break on negative AudioRecord.read() errors
 */
class VoicePreviewEngine {
    private val _isRunning = MutableStateFlow(false)
    val isRunning: StateFlow<Boolean> = _isRunning.asStateFlow()

    private val _level = MutableStateFlow(0f)
    val level: StateFlow<Float> = _level.asStateFlow()

    private val _error = MutableStateFlow<String?>(null)
    val error: StateFlow<String?> = _error.asStateFlow()

    private val lifecycleLock = Any()
    private val generation = AtomicInteger(0)
    private val latestConfig = AtomicReference(VoiceConfig())
    @Volatile
    private var configDirty = true
    @Volatile
    private var running = false

    fun updateConfig(config: VoiceConfig) {
        latestConfig.set(config.copy(enabled = true))
        configDirty = true
    }

    fun clearError() {
        _error.value = null
    }

    fun hasHeadsetConnected(context: Context): Boolean {
        val am = context.getSystemService(Context.AUDIO_SERVICE) as? AudioManager ?: return false
        val outputs = am.getDevices(AudioManager.GET_DEVICES_OUTPUTS)
        return outputs.any { d ->
            d.type == AudioDeviceInfo.TYPE_WIRED_HEADSET ||
                d.type == AudioDeviceInfo.TYPE_WIRED_HEADPHONES ||
                d.type == AudioDeviceInfo.TYPE_BLUETOOTH_A2DP ||
                d.type == AudioDeviceInfo.TYPE_BLUETOOTH_SCO ||
                d.type == AudioDeviceInfo.TYPE_USB_HEADSET ||
                d.type == AudioDeviceInfo.TYPE_BLE_HEADSET
        }
    }

    @SuppressLint("MissingPermission")
    fun start(config: VoiceConfig) {
        val myGen: Int
        synchronized(lifecycleLock) {
            if (running) return
            myGen = generation.incrementAndGet()
            latestConfig.set(config.copy(enabled = true))
            configDirty = true
            running = true
            _error.value = null
            _isRunning.value = true
        }

        thread(name = "VoiceForgePreview-$myGen", priority = Thread.MAX_PRIORITY) {
            var recorder: AudioRecord? = null
            var player: AudioTrack? = null
            var nativeHandle = 0L

            try {
                // Probe supported capture sample rate cleanly
                var chosenRate = 48000
                var minRec = -1
                for (sr in intArrayOf(48000, 44100, 16000)) {
                    val m = AudioRecord.getMinBufferSize(
                        sr, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT
                    )
                    if (m > 0) {
                        chosenRate = sr
                        minRec = m
                        break
                    }
                }
                if (minRec <= 0) {
                    _error.value = "تعذر تهيئة الميكروفون على هذا الجهاز"
                    return@thread
                }

                val minPlay = AudioTrack.getMinBufferSize(
                    chosenRate, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT
                ).coerceAtLeast(1024)

                val frameBuf = ShortArray(256.coerceAtMost(minRec / 2).coerceAtLeast(160))

                recorder = AudioRecord(
                    MediaRecorder.AudioSource.VOICE_COMMUNICATION,
                    chosenRate,
                    AudioFormat.CHANNEL_IN_MONO,
                    AudioFormat.ENCODING_PCM_16BIT,
                    minRec.coerceAtLeast(frameBuf.size * 4)
                )
                if (recorder.state != AudioRecord.STATE_INITIALIZED) {
                    _error.value = "الميكروفون مشغول بتطبيق آخر أو لا يملك الصلاحية"
                    return@thread
                }

                val attrsBuilder = AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) {
                    @Suppress("DEPRECATION")
                    attrsBuilder.setFlags(AudioAttributes.FLAG_LOW_LATENCY)
                }

                val trackBuilder = AudioTrack.Builder()
                    .setAudioAttributes(attrsBuilder.build())
                    .setAudioFormat(
                        AudioFormat.Builder()
                            .setSampleRate(chosenRate)
                            .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                            .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                            .build()
                    )
                    .setTransferMode(AudioTrack.MODE_STREAM)
                    .setBufferSizeInBytes(minPlay.coerceAtLeast(frameBuf.size * 4))

                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    trackBuilder.setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
                }
                player = trackBuilder.build()
                if (player.state != AudioTrack.STATE_INITIALIZED) {
                    _error.value = "تعذر تشغيل مخرج الصوت للمعاينة"
                    return@thread
                }

                nativeHandle = if (NativeDsp.isAvailable) NativeDsp.nativeCreate() else 0L
                val kotlinDsp = KotlinDspEngine()
                val initCfg = latestConfig.get()
                var useNative = false
                if (nativeHandle != 0L) {
                    NativeDsp.nativePrepare(nativeHandle, chosenRate, 1)
                    useNative = NativeDsp.nativeSetConfigBytes(nativeHandle, initCfg.toPacketBytes())
                }
                kotlinDsp.prepare(chosenRate, 1)
                kotlinDsp.setConfig(initCfg)
                configDirty = false

                recorder.startRecording()
                player.play()

                while (running && generation.get() == myGen) {
                    if (configDirty) {
                        val cfg = latestConfig.get()
                        if (useNative && nativeHandle != 0L) {
                            useNative = NativeDsp.nativeSetConfigBytes(nativeHandle, cfg.toPacketBytes())
                        }
                        kotlinDsp.setConfig(cfg)
                        configDirty = false
                    }

                    val read = recorder.read(frameBuf, 0, frameBuf.size)
                    if (read < 0) {
                        _error.value = "انقطعت قراءة الميكروفون (رمز $read)"
                        break
                    }
                    if (read > 0) {
                        if (useNative && nativeHandle != 0L) {
                            NativeDsp.nativeProcessPcm16(nativeHandle, frameBuf, 0, read, 1)
                        } else {
                            kotlinDsp.processPcm16(frameBuf, 0, read, 1)
                        }

                        var sumSq = 0.0
                        for (i in 0 until read) {
                            val s = frameBuf[i] / 32768.0
                            sumSq += s * s
                        }
                        _level.value = sqrt(sumSq / read).toFloat().coerceIn(0f, 1f)
                        player.write(frameBuf, 0, read)
                    }
                }
            } catch (t: Throwable) {
                _error.value = "خطأ في المعاينة: ${t.message ?: "غير معروف"}"
            } finally {
                try { recorder?.stop() } catch (_: Throwable) {}
                try { recorder?.release() } catch (_: Throwable) {}
                try { player?.stop() } catch (_: Throwable) {}
                try { player?.release() } catch (_: Throwable) {}
                if (nativeHandle != 0L) {
                    try { NativeDsp.nativeDestroy(nativeHandle) } catch (_: Throwable) {}
                }
                synchronized(lifecycleLock) {
                    if (generation.get() == myGen) {
                        _level.value = 0f
                        _isRunning.value = false
                        running = false
                    }
                }
            }
        }
    }

    fun stop() {
        synchronized(lifecycleLock) {
            generation.incrementAndGet()
            running = false
            _level.value = 0f
            _isRunning.value = false
        }
    }
}
