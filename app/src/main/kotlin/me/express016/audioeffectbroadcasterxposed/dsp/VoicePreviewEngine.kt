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
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicReference
import kotlin.concurrent.thread
import kotlin.math.sqrt

/**
 * Live local Mic -> VoiceForge DSP -> Speaker/Headset monitor.
 * Hardened with:
 *  - Atomic lifecycle generation guard + clean join/stop on restart
 *  - Sample rate fallback (48k -> 44.1k -> 16k) with actual STATE_INITIALIZED probe
 *  - AtomicBoolean configDirty (zero dropped updates)
 *  - Low-latency AudioTrack mode (API 26+ PERFORMANCE_MODE_LOW_LATENCY)
 *  - Headset detection helper & suppressed spurious errors on intentional stop()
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
    private val configDirty = AtomicBoolean(true)
    @Volatile
    private var running = false
    @Volatile
    private var workerThread: Thread? = null
    @Volatile
    private var activeRecorder: AudioRecord? = null

    fun updateConfig(config: VoiceConfig) {
        latestConfig.set(config.copy(enabled = true))
        configDirty.set(true)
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
        val prevThread: Thread?
        synchronized(lifecycleLock) {
            if (running) return
            prevThread = workerThread
            myGen = generation.incrementAndGet()
            latestConfig.set(config.copy(enabled = true))
            configDirty.set(true)
            running = true
            _error.value = null
            _isRunning.value = true
        }

        val t = thread(name = "VoiceForgePreview-$myGen", priority = Thread.MAX_PRIORITY) {
            // Wait briefly for any previous session to finish releasing AudioRecord hardware
            try { prevThread?.join(400) } catch (_: Throwable) {}
            if (!running || generation.get() != myGen) return@thread

            var recorder: AudioRecord? = null
            var player: AudioTrack? = null
            var nativeHandle = 0L

            try {
                // Probe supported capture sample rate AND verify actual STATE_INITIALIZED
                var chosenRate = 0
                var minRec = -1
                for (sr in intArrayOf(48000, 44100, 16000)) {
                    val m = AudioRecord.getMinBufferSize(
                        sr, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT
                    )
                    if (m <= 0) continue
                    val candidate = try {
                        AudioRecord(
                            MediaRecorder.AudioSource.MIC,
                            sr,
                            AudioFormat.CHANNEL_IN_MONO,
                            AudioFormat.ENCODING_PCM_16BIT,
                            m.coerceAtLeast(2048)
                        )
                    } catch (_: Throwable) {
                        null
                    }
                    if (candidate != null && candidate.state == AudioRecord.STATE_INITIALIZED) {
                        recorder = candidate
                        chosenRate = sr
                        minRec = m
                        break
                    } else {
                        try { candidate?.release() } catch (_: Throwable) {}
                    }
                }
                if (recorder == null || chosenRate <= 0 || minRec <= 0) {
                    if (running && generation.get() == myGen) {
                        _error.value = "الميكروفون مشغول بتطبيق آخر أو تعذر تهيئته"
                    }
                    return@thread
                }
                activeRecorder = recorder

                val minPlay = AudioTrack.getMinBufferSize(
                    chosenRate, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT
                ).coerceAtLeast(1024)

                // ~10ms buffer balances low latency against underruns on busy devices
                val frameBuf = ShortArray((chosenRate / 100).coerceIn(256, 512))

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
                    if (running && generation.get() == myGen) {
                        _error.value = "تعذر تشغيل مخرج الصوت للمعاينة"
                    }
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
                configDirty.set(false)

                recorder.startRecording()
                player.play()

                while (running && generation.get() == myGen) {
                    if (configDirty.getAndSet(false)) {
                        val cfg = latestConfig.get()
                        if (useNative && nativeHandle != 0L) {
                            useNative = NativeDsp.nativeSetConfigBytes(nativeHandle, cfg.toPacketBytes())
                        }
                        kotlinDsp.setConfig(cfg)
                    }

                    val read = recorder.read(frameBuf, 0, frameBuf.size)
                    if (read < 0) {
                        if (running && generation.get() == myGen) {
                            _error.value = "انقطعت قراءة الميكروفون (رمز $read)"
                        }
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
                if (running && generation.get() == myGen) {
                    _error.value = "خطأ في المعاينة: ${t.message ?: "غير معروف"}"
                }
            } finally {
                if (activeRecorder === recorder) activeRecorder = null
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
                        workerThread = null
                    }
                }
            }
        }
        synchronized(lifecycleLock) {
            if (generation.get() == myGen) workerThread = t
        }
    }

    fun stop() {
        val rec: AudioRecord?
        synchronized(lifecycleLock) {
            generation.incrementAndGet()
            running = false
            rec = activeRecorder
            _level.value = 0f
            _isRunning.value = false
        }
        try { rec?.stop() } catch (_: Throwable) {}
    }
}
