package me.express016.audioeffectbroadcasterxposed.dsp

import android.media.AudioFormat
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import java.nio.ByteBuffer
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.tanh

/**
 * Pure-Kotlin real-time DSP fallback used inside LSPosed-hooked target apps when
 * libvoiceforge_dsp.so is not loadable from the target process linker namespace.
 * Mirrors the core effects of native/dsp_engine.cpp so Java AudioRecord hooks never leak.
 */
class KotlinDspEngine {
    private var sampleRate = 48000
    private var channels = 1
    private var config = VoiceConfig()

    private var pitchBuf = FloatArray(4096)
    private var pitchWriteIdx = 0
    private var pitchPhase = 0f

    private var echoBuf = FloatArray(26400)
    private var echoWriteIdx = 0

    private var robotPhase = 0f
    private var tremPhase = 0f
    private var env = 0f
    private var gateGain = 1f
    private var holdSample = 0f
    private var holdCounter = 0

    // Simple 1-pole filters for bandpass / formant color
    private var bpLpState = 0f
    private var bpHpPrevIn = 0f
    private var bpHpPrevOut = 0f
    private var toneLpState = 0f
    private var subSign = 1f
    private var prevSample = 0f
    private var rng = 0x51A7F321

    fun prepare(sampleRate: Int, channels: Int) {
        val sr = sampleRate.coerceIn(8000, 192000)
        val ch = channels.coerceIn(1, 2)
        if (this.sampleRate == sr && this.channels == ch) return
        this.sampleRate = sr
        this.channels = ch
        pitchBuf = FloatArray(((sr * 85) / 1000).coerceAtLeast(1024))
        echoBuf = FloatArray(((sr * 550) / 1000).coerceAtLeast(2048))
        pitchWriteIdx = 0
        echoWriteIdx = 0
    }

    fun setConfig(cfg: VoiceConfig) {
        config = cfg
    }

    private fun readLinear(buf: FloatArray, index: Float): Float {
        val size = buf.size
        var idx = index
        while (idx < 0f) idx += size
        while (idx >= size) idx -= size
        val i0 = idx.toInt()
        val i1 = if (i0 + 1 >= size) 0 else i0 + 1
        val frac = idx - i0
        return buf[i0] + frac * (buf[i1] - buf[i0])
    }

    private fun nextNoise(): Float {
        var x = rng
        x = x xor (x shl 13)
        x = x xor (x ushr 17)
        x = x xor (x shl 5)
        rng = x
        return ((x and 0xFFFF) / 32768f) - 1f
    }

    private fun processSample(input: Float): Float {
        var x = if (input.isFinite()) input else 0f
        val sr = sampleRate.toFloat()

        // Envelope
        val a = abs(x)
        env += (if (a > env) 0.08f else 0.002f) * (a - env)

        // Noise gate
        if (config.noiseGateDb > -79.5f) {
            val thresh = 10f.pow(config.noiseGateDb * 0.05f)
            val target = if (env >= thresh) 1f else 0f
            gateGain += (if (target > gateGain) 0.05f else 0.004f) * (target - gateGain)
            x *= gateGain
        }

        // Granular dual-head Hann pitch shifter
        val semi = config.pitchSemitones.coerceIn(-12f, 12f)
        if (abs(semi) > 0.05f) {
            val grainLen = ((sampleRate * 40) / 1000).coerceIn(512, pitchBuf.size - 64).toFloat()
            val ratio = 2f.pow(semi / 12f)
            val step = (1f - ratio) / grainLen

            pitchBuf[pitchWriteIdx] = x
            val ph1 = pitchPhase
            var ph2 = ph1 + 0.5f
            if (ph2 >= 1f) ph2 -= 1f

            val w1 = 0.5f * (1f - cos(2.0 * PI * ph1).toFloat())
            val w2 = 0.5f * (1f - cos(2.0 * PI * ph2).toFloat())
            val y1 = readLinear(pitchBuf, pitchWriteIdx - (ph1 * grainLen + 4f))
            val y2 = readLinear(pitchBuf, pitchWriteIdx - (ph2 * grainLen + 4f))
            x = y1 * w1 + y2 * w2

            pitchPhase += step
            if (pitchPhase >= 1f) pitchPhase -= 1f
            if (pitchPhase < 0f) pitchPhase += 1f
            if (++pitchWriteIdx >= pitchBuf.size) pitchWriteIdx = 0
        }

        // Sub-octave blend
        if (config.subOctaveEnabled && config.subOctaveMix > 0.01f) {
            if (prevSample <= 0f && x > 0f) subSign = -subSign
            prevSample = x
            val mix = config.subOctaveMix.coerceIn(0f, 1f)
            x = x * (1f - mix * 0.4f) + (subSign * env * 1.1f) * mix
        }

        // Whisper breath modulation
        if (config.whisperEnabled && config.whisperMix > 0.01f) {
            val mix = config.whisperMix.coerceIn(0f, 1f)
            val breath = nextNoise() * env * 4f
            x = x * (1f - mix) + breath * mix
        }

        // Simple tone tilt for formant/EQ character
        val tilt = (config.formantShift * 0.5f) +
            ((config.eqBandsDb.getOrElse(3) { 0f } + config.eqBandsDb.getOrElse(4) { 0f } -
                config.eqBandsDb.getOrElse(0) { 0f } - config.eqBandsDb.getOrElse(1) { 0f }) / 24f)
        if (abs(tilt) > 0.05f) {
            toneLpState += 0.14f * (x - toneLpState)
            val hi = x - toneLpState
            x = (toneLpState * (1f - tilt * 0.45f) + hi * (1f + tilt * 0.55f))
        }

        // Ring modulator (Robot / Alien)
        if (config.robotFreqHz > 5f && config.robotMix > 0.01f) {
            val mod = sin(2.0 * PI * robotPhase).toFloat()
            robotPhase += config.robotFreqHz / sr
            if (robotPhase >= 1f) robotPhase -= 1f
            val mix = config.robotMix.coerceIn(0f, 1f)
            x = x * (1f - mix) + (x * mod * 1.25f) * mix
        }

        // Tremolo
        if (config.tremoloRateHz > 0.2f && config.tremoloDepth > 0.01f) {
            val lfo = 0.5f * (1f + sin(2.0 * PI * tremPhase).toFloat())
            tremPhase += config.tremoloRateHz / sr
            if (tremPhase >= 1f) tremPhase -= 1f
            x *= (1f - config.tremoloDepth.coerceIn(0f, 1f) * (1f - lfo))
        }

        // Soft saturation drive
        if (config.drive > 0.01f) {
            val d = 1f + config.drive.coerceIn(0f, 1f) * 8f
            x = tanh((x * d).toDouble()).toFloat() / tanh(d.toDouble()).toFloat()
        }

        // Bitcrush / Lo-Fi
        if (config.bitcrushBits < 15.5f || config.bitcrushDownsample > 1.5f) {
            val ds = config.bitcrushDownsample.toInt().coerceAtLeast(1)
            if (holdCounter++ >= ds) {
                holdCounter = 0
                val steps = 2f.pow(config.bitcrushBits.coerceIn(3f, 16f) - 1f)
                holdSample = (x * steps).roundToInt() / steps
            }
            x = holdSample
        }

        // Bandpass (Radio / Phone / Megaphone)
        if (config.bandpassEnabled) {
            val hpAlpha = (sr / (sr + 2f * PI.toFloat() * config.bandpassLowHz.coerceIn(80f, 2000f)))
            val hpOut = hpAlpha * (bpHpPrevOut + x - bpHpPrevIn)
            bpHpPrevIn = x
            bpHpPrevOut = hpOut
            val lpRc = 1f / (2f * PI.toFloat() * config.bandpassHighHz.coerceIn(800f, sr * 0.45f))
            val dt = 1f / sr
            val lpAlpha = dt / (lpRc + dt)
            bpLpState += lpAlpha * (hpOut - bpLpState)
            x = bpLpState * 1.4f
        }

        // Echo / Cave
        if (config.echoDelayMs > 10f && config.echoMix > 0.01f) {
            val delaySamples = (config.echoDelayMs * sr * 0.001f).coerceIn(16f, (echoBuf.size - 2).toFloat())
            val delayed = readLinear(echoBuf, echoWriteIdx - delaySamples)
            echoBuf[echoWriteIdx] = (x + delayed * config.echoFeedback.coerceIn(0f, 0.78f)).coerceIn(-1f, 1f)
            val mix = config.echoMix.coerceIn(0f, 1f)
            x = x * (1f - mix * 0.25f) + delayed * mix
            if (++echoWriteIdx >= echoBuf.size) echoWriteIdx = 0
        }

        val gain = 10f.pow(config.gainDb.coerceIn(-18f, 18f) * 0.05f)
        x *= gain
        return if (x > 0.99f || x < -0.99f) tanh(x.toDouble()).toFloat() else x
    }

    fun processPcm16(data: ShortArray, offsetSamples: Int, sampleCount: Int) {
        if (sampleCount <= 0) return
        val end = (offsetSamples + sampleCount).coerceAtMost(data.size)
        if (config.muteMic) {
            data.fill(0, offsetSamples.coerceAtLeast(0), end)
            return
        }
        if (!config.enabled) return
        val wet = config.wetMix.coerceIn(0f, 1f)
        val dry = 1f - wet
        for (i in offsetSamples.coerceAtLeast(0) until end) {
            val input = data[i] / 32768f
            val out = processSample(input)
            val mixed = (out * wet + input * dry).coerceIn(-1f, 1f)
            data[i] = (mixed * 32767f).roundToInt().toShort()
        }
    }

    fun processPcm16Bytes(data: ByteArray, offsetBytes: Int, sizeBytes: Int) {
        val start = offsetBytes.coerceAtLeast(0)
        val end = (start + sizeBytes).coerceAtMost(data.size)
        if (end - start < 2) return
        if (config.muteMic) {
            data.fill(0, start, end)
            return
        }
        if (!config.enabled) return
        val wet = config.wetMix.coerceIn(0f, 1f)
        val dry = 1f - wet
        var i = start
        while (i + 1 < end) {
            val lo = data[i].toInt() and 0xFF
            val hi = data[i + 1].toInt() shl 8
            val sample = (hi or lo).toShort()
            val input = sample / 32768f
            val out = processSample(input)
            val mixed = (out * wet + input * dry).coerceIn(-1f, 1f)
            val outSample = (mixed * 32767f).roundToInt()
            data[i] = (outSample and 0xFF).toByte()
            data[i + 1] = ((outSample shr 8) and 0xFF).toByte()
            i += 2
        }
    }

    fun processFloat(data: FloatArray, offsetSamples: Int, sampleCount: Int) {
        val start = offsetSamples.coerceAtLeast(0)
        val end = (start + sampleCount).coerceAtMost(data.size)
        if (end <= start) return
        if (config.muteMic) {
            data.fill(0f, start, end)
            return
        }
        if (!config.enabled) return
        val wet = config.wetMix.coerceIn(0f, 1f)
        val dry = 1f - wet
        for (i in start until end) {
            val input = data[i]
            val out = processSample(input)
            data[i] = (out * wet + input * dry).coerceIn(-1f, 1f)
        }
    }

    fun processByteBuffer(buffer: ByteBuffer, offsetBytes: Int, sizeBytes: Int, encoding: Int) {
        if (sizeBytes <= 0) return
        val start = offsetBytes.coerceAtLeast(0)
        val end = (start + sizeBytes).coerceAtMost(buffer.capacity())
        if (end <= start) return
        if (config.muteMic) {
            for (i in start until end) buffer.put(i, 0)
            return
        }
        if (!config.enabled) return
        val wet = config.wetMix.coerceIn(0f, 1f)
        val dry = 1f - wet
        when (encoding) {
            AudioFormat.ENCODING_PCM_FLOAT -> {
                var i = start
                while (i + 3 < end) {
                    val bits = (buffer.get(i).toInt() and 0xFF) or
                        ((buffer.get(i + 1).toInt() and 0xFF) shl 8) or
                        ((buffer.get(i + 2).toInt() and 0xFF) shl 16) or
                        ((buffer.get(i + 3).toInt() and 0xFF) shl 24)
                    val input = Float.fromBits(bits)
                    val out = (processSample(input) * wet + input * dry).coerceIn(-1f, 1f)
                    val ob = out.toRawBits()
                    buffer.put(i, (ob and 0xFF).toByte())
                    buffer.put(i + 1, ((ob shr 8) and 0xFF).toByte())
                    buffer.put(i + 2, ((ob shr 16) and 0xFF).toByte())
                    buffer.put(i + 3, ((ob shr 24) and 0xFF).toByte())
                    i += 4
                }
            }
            AudioFormat.ENCODING_PCM_8BIT -> {
                for (i in start until end) {
                    val input = ((buffer.get(i).toInt() and 0xFF) - 128) / 128f
                    val out = (processSample(input) * wet + input * dry).coerceIn(-1f, 1f)
                    buffer.put(i, (out * 127f + 128f).roundToInt().coerceIn(0, 255).toByte())
                }
            }
            else -> {
                var i = start
                while (i + 1 < end) {
                    val lo = buffer.get(i).toInt() and 0xFF
                    val hi = buffer.get(i + 1).toInt() shl 8
                    val input = (hi or lo).toShort() / 32768f
                    val out = (processSample(input) * wet + input * dry).coerceIn(-1f, 1f)
                    val s = (out * 32767f).roundToInt()
                    buffer.put(i, (s and 0xFF).toByte())
                    buffer.put(i + 1, ((s shr 8) and 0xFF).toByte())
                    i += 2
                }
            }
        }
    }
}
