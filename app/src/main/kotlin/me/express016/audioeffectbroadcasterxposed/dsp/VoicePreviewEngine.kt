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
 * Hardened against rapid start/stop races, stale threads, and blocking UI-thread stop().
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
    private val workerThread = AtomicReference<Thread?>(null)
    private val activeRecorder = AtomicReference<AudioRecord?>(null)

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
            val type = d.type
            type == AudioDeviceInfo.TYPE_WIRED_HEADSET ||
                type == AudioDeviceInfo.TYPE_WIRED_HEADPHONES ||
                type == AudioDeviceInfo.TYPE_BLUETOOTH_A2DP ||
                type == AudioDeviceInfo.TYPE_BLUETOOTH_SCO ||
                type == AudioDeviceInfo.TYPE_USB_HEADSET ||
                (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S &&
                    type == AudioDeviceInfo.TYPE_BLE_HEADSET)
        }
    }

    private fun isActive(myGen: Int): Boolean = running && generation.get() == myGen

    @SuppressLint("MissingPermission")
    fun start(config: VoiceConfig) {
        val myGen: Int
        val prevThread: Thread?
        synchronized(lifecycleLock) {
            if (running) return
            prevThread = workerThread.get()
            myGen = generation.incrementAndGet()
            latestConfig.set(config.copy(enabled = true))
            configDirty.set(true)
            running = true
            _error.value = null
            _isRunning.value = true
        }

        val t = thread(start = false, name = "VoiceForgePreview-$myGen", priority = Thread.MAX_PRIORITY) {
            try { prevThread?.join(800) } catch (_: Throwable) {}
            if (!isActive(myGen)) return@thread

            var recorder: AudioRecord? = null
            var player: AudioTrack? = null
            var nativeHandle = 0L

            try {
                var chosenRate = 0
                var minRec = -1
                for (sr in intArrayOf(48000, 44100, 16000)) {
                    if (!isActive(myGen)) return@thread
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
                    if (!isActive(myGen)) {
                        try { candidate?.release() } catch (_: Throwable) {}
                        return@thread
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
                if (!isActive(myGen)) return@thread
                if (recorder == null || chosenRate <= 0 || minRec <= 0) {
                    _error.value = "الميكروفون مشغول بتطبيق آخر أو تعذر تهيئته"
                    return@thread
                }
                activeRecorder.set(recorder)

                val minPlay = AudioTrack.getMinBufferSize(
                    chosenRate, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT
                ).coerceAtLeast(1024)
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
                if (!isActive(myGen)) return@thread
                player = trackBuilder.build()
                if (player.state != AudioTrack.STATE_INITIALIZED) {
                    if (isActive(myGen)) _error.value = "تعذر تشغيل مخرج الصوت للمعاينة"
                    return@thread
                }

                if (!isActive(myGen)) return@thread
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

                if (!isActive(myGen)) return@thread
                recorder.startRecording()
                player.play()

                while (isActive(myGen)) {
                    if (configDirty.getAndSet(false)) {
                        val cfg = latestConfig.get()
                        if (useNative && nativeHandle != 0L) {
                            useNative = NativeDsp.nativeSetConfigBytes(nativeHandle, cfg.toPacketBytes())
                        }
                        kotlinDsp.setConfig(cfg)
                    }

                    val read = recorder.read(frameBuf, 0, frameBuf.size)
                    if (read < 0) {
                        if (isActive(myGen)) _error.value = "انقطعت قراءة الميكروفون (رمز $read)"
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
                if (isActive(myGen)) {
                    _error.value = "خطأ في المعاينة: ${t.message ?: "غير معروف"}"
                }
            } finally {
                activeRecorder.compareAndSet(recorder, null)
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
                        workerThread.set(null)
                    }
                }
            }
        }
        synchronized(lifecycleLock) {
            if (generation.get() == myGen) {
                workerThread.set(t)
                t.start()
            }
        }
    }

    fun stop() {
        val rec: AudioRecord?
        synchronized(lifecycleLock) {
            generation.incrementAndGet()
            running = false
            rec = activeRecorder.getAndSet(null)
            _level.value = 0f
            _isRunning.value = false
        }
        if (rec != null) {
            thread(isDaemon = true, name = "VoiceForgePreviewStop") {
                try { rec.stop() } catch (_: Throwable) {}
            }
        }
    }
}
