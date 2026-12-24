package me.express016.audioeffectbroadcasterxposed.dsp

import android.annotation.SuppressLint
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import kotlin.concurrent.thread
import kotlin.math.sqrt

/**
 * Live local Mic -> VoiceForge DSP -> Speaker/Headset monitor used inside the app UI
 * so users can audition all 14 voices and custom EQ/FX before entering a Google Meet call.
 */
class VoicePreviewEngine {
    private val _isRunning = MutableStateFlow(false)
    val isRunning: StateFlow<Boolean> = _isRunning.asStateFlow()

    private val _level = MutableStateFlow(0f)
    val level: StateFlow<Float> = _level.asStateFlow()

    @Volatile
    private var running = false
    private var worker: Thread? = null
    private var latestConfig: VoiceConfig = VoiceConfig()
    @Volatile
    private var configDirty = true

    fun updateConfig(config: VoiceConfig) {
        latestConfig = config.copy(enabled = true) // Always preview active DSP
        configDirty = true
    }

    @SuppressLint("MissingPermission")
    fun start(config: VoiceConfig) {
        if (running) return
        latestConfig = config.copy(enabled = true)
        configDirty = true
        running = true
        _isRunning.value = true

        worker = thread(name = "VoiceForgePreview", priority = Thread.MAX_PRIORITY) {
            val sampleRate = 48000
            val minRec = AudioRecord.getMinBufferSize(
                sampleRate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT
            ).coerceAtLeast(2048)
            val minPlay = AudioTrack.getMinBufferSize(
                sampleRate, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT
            ).coerceAtLeast(2048)
            val frameBuf = ShortArray(512)

            val nativeHandle = if (NativeDsp.isAvailable) NativeDsp.nativeCreate() else 0L
            val kotlinDsp = KotlinDspEngine()

            if (nativeHandle != 0L) {
                NativeDsp.nativePrepare(nativeHandle, sampleRate, 1)
                NativeDsp.nativeSetConfigBytes(nativeHandle, latestConfig.toPacketBytes())
            } else {
                kotlinDsp.prepare(sampleRate, 1)
                kotlinDsp.setConfig(latestConfig)
            }
            configDirty = false

            var recorder: AudioRecord? = null
            var player: AudioTrack? = null
            try {
                recorder = AudioRecord(
                    MediaRecorder.AudioSource.MIC,
                    sampleRate,
                    AudioFormat.CHANNEL_IN_MONO,
                    AudioFormat.ENCODING_PCM_16BIT,
                    minRec * 2
                )
                player = AudioTrack.Builder()
                    .setAudioAttributes(
                        AudioAttributes.Builder()
                            .setUsage(AudioAttributes.USAGE_MEDIA)
                            .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                            .build()
                    )
                    .setAudioFormat(
                        AudioFormat.Builder()
                            .setSampleRate(sampleRate)
                            .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                            .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                            .build()
                    )
                    .setTransferMode(AudioTrack.MODE_STREAM)
                    .setBufferSizeInBytes(minPlay * 2)
                    .build()

                recorder.startRecording()
                player.play()

                while (running) {
                    if (configDirty) {
                        val cfg = latestConfig
                        if (nativeHandle != 0L) {
                            NativeDsp.nativeSetConfigBytes(nativeHandle, cfg.toPacketBytes())
                        } else {
                            kotlinDsp.setConfig(cfg)
                        }
                        configDirty = false
                    }

                    val read = recorder.read(frameBuf, 0, frameBuf.size)
                    if (read > 0) {
                        if (nativeHandle != 0L) {
                            NativeDsp.nativeProcessPcm16(nativeHandle, frameBuf, 0, read, 1)
                        } else {
                            kotlinDsp.processPcm16(frameBuf, 0, read)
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
            } catch (_: Throwable) {
            } finally {
                try { recorder?.stop() } catch (_: Throwable) {}
                try { recorder?.release() } catch (_: Throwable) {}
                try { player?.stop() } catch (_: Throwable) {}
                try { player?.release() } catch (_: Throwable) {}
                if (nativeHandle != 0L) {
                    try { NativeDsp.nativeDestroy(nativeHandle) } catch (_: Throwable) {}
                }
                _level.value = 0f
                _isRunning.value = false
                running = false
            }
        }
    }

    fun stop() {
        running = false
        worker = null
    }
}
