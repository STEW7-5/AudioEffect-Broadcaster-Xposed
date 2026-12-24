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
import kotlin.math.sqrt
import kotlin.math.tanh

private class KtBiquad {
    var b0 = 1f; var b1 = 0f; var b2 = 0f
    var a1 = 0f; var a2 = 0f
    var z1 = 0f; var z2 = 0f

    fun process(x: Float): Float {
        val y = b0 * x + z1
        z1 = b1 * x - a1 * y + z2
        z2 = b2 * x - a2 * y
        return y
    }

    fun setPeaking(sr: Float, freq: Float, q: Float, gainDb: Float) {
        val f = freq.coerceIn(20f, sr * 0.45f)
        val qq = q.coerceIn(0.1f, 12f)
        val a = 10f.pow(gainDb / 40f)
        val w0 = (2.0 * PI * f / sr).toFloat()
        val cosw = cos(w0)
        val alpha = sin(w0) / (2f * qq)
        val invA0 = 1f / (1f + alpha / a)
        b0 = (1f + alpha * a) * invA0
        b1 = (-2f * cosw) * invA0
        b2 = (1f - alpha * a) * invA0
        a1 = (-2f * cosw) * invA0
        a2 = (1f - alpha / a) * invA0
    }

    fun setHighPass(sr: Float, freq: Float, q: Float) {
        val f = freq.coerceIn(20f, sr * 0.45f)
        val qq = q.coerceIn(0.1f, 12f)
        val w0 = (2.0 * PI * f / sr).toFloat()
        val cosw = cos(w0)
        val alpha = sin(w0) / (2f * qq)
        val invA0 = 1f / (1f + alpha)
        b0 = ((1f + cosw) * 0.5f) * invA0
        b1 = (-(1f + cosw)) * invA0
        b2 = ((1f + cosw) * 0.5f) * invA0
        a1 = (-2f * cosw) * invA0
        a2 = (1f - alpha) * invA0
    }

    fun setLowPass(sr: Float, freq: Float, q: Float) {
        val f = freq.coerceIn(20f, sr * 0.45f)
        val qq = q.coerceIn(0.1f, 12f)
        val w0 = (2.0 * PI * f / sr).toFloat()
        val cosw = cos(w0)
        val alpha = sin(w0) / (2f * qq)
        val invA0 = 1f / (1f + alpha)
        b0 = ((1f - cosw) * 0.5f) * invA0
        b1 = (1f - cosw) * invA0
        b2 = ((1f - cosw) * 0.5f) * invA0
        a1 = (-2f * cosw) * invA0
        a2 = (1f - alpha) * invA0
    }

    fun setBandPass(sr: Float, freq: Float, q: Float) {
        val f = freq.coerceIn(20f, sr * 0.45f)
        val qq = q.coerceIn(0.1f, 12f)
        val w0 = (2.0 * PI * f / sr).toFloat()
        val cosw = cos(w0)
        val alpha = sin(w0) / (2f * qq)
        val invA0 = 1f / (1f + alpha)
        b0 = alpha * invA0
        b1 = 0f
        b2 = -alpha * invA0
        a1 = (-2f * cosw) * invA0
        a2 = (1f - alpha) * invA0
    }
}

/**
 * Pure-Kotlin real-time DSP engine matching native/dsp_engine.cpp v2:
 *  - Silky 3-head Hann-windowed pitch shifter (Pitch + Soft Natural Lift)
 *  - Rumble high-pass + warmth body compensation
 *  - Dynamic De-Rasp filter (فلترة النبحة والخشونة الحلقية ~2.1kHz)
 *  - Dynamic De-Esser / Anti-Hiss (فلتر الشخيخ والصفير ~6.2kHz)
 *  - Anti-fizz low-pass ceiling + subtle broadcast vocal compressor
 */
class KotlinDspEngine {
    private var sampleRate = 48000
    private var channels = 1
    private var config = VoiceConfig()
    private var filtersDirty = true

    private var pitchBuf = FloatArray(5280)
    private var pitchWriteIdx = 0
    private var pitchPhase = 0f

    private var echoBuf = FloatArray(26400)
    private var echoWriteIdx = 0

    // Real biquad polish stages
    private val rumbleHp = KtBiquad()
    private val deRaspDetect = KtBiquad()
    private val deRaspCut = KtBiquad()
    private val deEssDetect = KtBiquad()
    private val hissLowPass = KtBiquad()
    private val warmthShelf = KtBiquad()
    private val formantLow = KtBiquad()
    private val formantHigh = KtBiquad()
    private val bpHp = KtBiquad()
    private val bpLp = KtBiquad()
    private val eqLow = KtBiquad()
    private val eqMid = KtBiquad()
    private val eqHigh = KtBiquad()

    private var robotPhase = 0f
    private var tremPhase = 0f
    private var env = 0f
    private var raspEnv = 0f
    private var sibEnv = 0f
    private var deRaspGain = 1f
    private var deEssGain = 1f
    private var compGain = 1f
    private var gateGain = 1f
    private var holdSample = 0f
    private var holdCounter = 0
    private var subSign = 1f
    private var prevSample = 0f
    private var rng = 0x51A7F321

    fun prepare(sampleRate: Int, channels: Int) {
        val sr = sampleRate.coerceIn(8000, 192000)
        val ch = channels.coerceIn(1, 2)
        if (this.sampleRate == sr && this.channels == ch) return
        this.sampleRate = sr
        this.channels = ch
        pitchBuf = FloatArray(((sr * 110) / 1000).coerceAtLeast(2048))
        echoBuf = FloatArray(((sr * 550) / 1000).coerceAtLeast(2048))
        pitchWriteIdx = 0
        echoWriteIdx = 0
        filtersDirty = true
    }

    fun setConfig(cfg: VoiceConfig) {
        config = cfg
        filtersDirty = true
    }

    private fun updateFilters() {
        if (!filtersDirty) return
        val sr = sampleRate.toFloat()
        val lift = config.softLiftAmount.coerceIn(0f, 1f)
        val rasp = config.deRaspAmount.coerceIn(0f, 1f)
        val hiss = config.hissCutAmount.coerceIn(0f, 1f)

        rumbleHp.setHighPass(sr, 85f + lift * 30f, 0.707f)
        deRaspDetect.setBandPass(sr, 2200f, 1.6f)
        deRaspCut.setPeaking(sr, 2100f, 1.8f, -rasp * 6.5f)
        deEssDetect.setBandPass(sr, 6200f, 1.2f)
        val ceiling = (15500f - hiss * 7800f).coerceIn(5200f, sr * 0.45f)
        hissLowPass.setLowPass(sr, ceiling, 0.72f)
        warmthShelf.setPeaking(sr, 260f, 0.85f, lift * 2.2f)

        val fm = (config.formantShift + lift * 0.25f).coerceIn(-1f, 1f)
        formantLow.setPeaking(sr, 360f, 0.85f, -fm * 7.5f)
        formantHigh.setPeaking(sr, 2900f, 1f, fm * 6.5f)

        val lo = config.bandpassLowHz.coerceIn(60f, 3000f)
        val hi = config.bandpassHighHz.coerceIn(lo + 200f, sr * 0.45f)
        bpHp.setHighPass(sr, lo, 0.85f)
        bpLp.setLowPass(sr, hi, 0.85f)

        val b0 = (config.eqBandsDb.getOrElse(0) { 0f } + config.eqBandsDb.getOrElse(1) { 0f }) * 0.5f
        val b1 = config.eqBandsDb.getOrElse(2) { 0f }
        val b2 = (config.eqBandsDb.getOrElse(3) { 0f } + config.eqBandsDb.getOrElse(4) { 0f }) * 0.5f
        eqLow.setPeaking(sr, 200f, 0.7f, b0)
        eqMid.setPeaking(sr, 1000f, 0.9f, b1)
        eqHigh.setPeaking(sr, 4500f, 0.8f, b2)

        filtersDirty = false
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
        val polish = config.vocalPolishEnabled
        var x = if (input.isFinite()) input else 0f
        if (polish) x = rumbleHp.process(x)
        val sr = sampleRate.toFloat()

        // Envelope
        val a = abs(x)
        env += (if (a > env) 0.08f else 0.002f) * (a - env)

        // Noise gate
        if (config.noiseGateDb > -79.5f) {
            val thresh = 10f.pow(config.noiseGateDb * 0.05f)
            val target = if (env >= thresh) 1f else 0f
            gateGain += (if (target > gateGain) 0.05f else 0.003f) * (target - gateGain)
            x *= gateGain
        }

        // Silky 3-head Hann-windowed pitch shifter (Pitch + Gentle Soft Lift)
        val totalSemi = (config.pitchSemitones + config.softLiftAmount.coerceIn(0f, 1f) * 3.5f)
            .coerceIn(-12f, 12f)
        if (abs(totalSemi) > 0.04f) {
            val grainMs = if (abs(totalSemi) <= 4.5f) 58 else 44
            val grainLen = ((sampleRate * grainMs) / 1000).coerceIn(768, pitchBuf.size - 64).toFloat()
            val ratio = 2f.pow(totalSemi / 12f)
            val step = (1f - ratio) / grainLen

            pitchBuf[pitchWriteIdx] = x
            val ph1 = pitchPhase
            var ph2 = ph1 + 0.33333334f; if (ph2 >= 1f) ph2 -= 1f
            var ph3 = ph1 + 0.6666667f;  if (ph3 >= 1f) ph3 -= 1f

            val twoPi = (2.0 * PI).toFloat()
            val w1 = 0.5f * (1f - cos(twoPi * ph1))
            val w2 = 0.5f * (1f - cos(twoPi * ph2))
            val w3 = 0.5f * (1f - cos(twoPi * ph3))

            val y1 = readLinear(pitchBuf, pitchWriteIdx - (ph1 * grainLen + 4f))
            val y2 = readLinear(pitchBuf, pitchWriteIdx - (ph2 * grainLen + 4f))
            val y3 = readLinear(pitchBuf, pitchWriteIdx - (ph3 * grainLen + 4f))
            x = (y1 * w1 + y2 * w2 + y3 * w3) * 0.6666667f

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
            x = x * (1f - mix) + (nextNoise() * env * 4f) * mix
        }

        // Warmth + Formant + 3-band EQ shaping
        if (config.softLiftAmount > 0.02f) x = warmthShelf.process(x)
        if (abs(config.formantShift) > 0.02f || config.softLiftAmount > 0.02f) {
            x = formantLow.process(x)
            x = formantHigh.process(x)
        }
        x = eqLow.process(x)
        x = eqMid.process(x)
        x = eqHigh.process(x)

        // Ring modulator (Robot / Alien)
        if (config.robotFreqHz > 5f && config.robotMix > 0.01f) {
            val mod = sin((2.0 * PI * robotPhase).toFloat())
            robotPhase += config.robotFreqHz / sr
            if (robotPhase >= 1f) robotPhase -= 1f
            val mix = config.robotMix.coerceIn(0f, 1f)
            x = x * (1f - mix) + (x * mod * 1.25f) * mix
        }

        // Tremolo
        if (config.tremoloRateHz > 0.2f && config.tremoloDepth > 0.01f) {
            val lfo = 0.5f * (1f + sin((2.0 * PI * tremPhase).toFloat()))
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
            x = bpHp.process(x)
            x = bpLp.process(x)
        }

        // Dynamic De-Rasp (فلترة النبحة والخشونة الحلقية)
        val deRaspAmt = config.deRaspAmount.coerceIn(0f, 1f)
        if (deRaspAmt > 0.02f && !config.bandpassEnabled) {
            val rb = deRaspDetect.process(x)
            val ar = abs(rb)
            raspEnv += (if (ar > raspEnv) 0.06f else 0.004f) * (ar - raspEnv)
            val ratio = if (env > 0.008f) raspEnv / env else 0f
            val target = if (ratio > 0.28f) (1f - (ratio - 0.28f) * deRaspAmt * 1.6f).coerceIn(0.42f, 1f) else 1f
            deRaspGain += (if (target < deRaspGain) 0.08f else 0.008f) * (target - deRaspGain)
            x = deRaspCut.process(x) - rb * (1f - deRaspGain) * 0.65f
        }

        // Dynamic De-Esser / Anti-Hiss (فلتر الشخيخ والصفير)
        val deEssAmt = config.deEssAmount.coerceIn(0f, 1f)
        if (deEssAmt > 0.02f && !config.whisperEnabled) {
            val sb = deEssDetect.process(x)
            val asb = abs(sb)
            sibEnv += (if (asb > sibEnv) 0.14f else 0.008f) * (asb - sibEnv)
            val ratio = if (env > 0.005f) sibEnv / env else 0f
            val target = if (ratio > 0.20f) (1f - (ratio - 0.20f) * deEssAmt * 2.1f).coerceIn(0.20f, 1f) else 1f
            deEssGain += (if (target < deEssGain) 0.18f else 0.015f) * (target - deEssGain)
            x -= sb * (1f - deEssGain)
        }

        // Anti-fizz hiss ceiling
        if (config.hissCutAmount > 0.03f && !config.whisperEnabled) {
            x = hissLowPass.process(x)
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

        // Subtle broadcast vocal compressor
        if (polish) {
            val peak = abs(x)
            val targetComp = if (peak > 0.35f) (0.35f + (peak - 0.35f) * 0.42f) / peak else 1f
            compGain += (if (targetComp < compGain) 0.09f else 0.005f) * (targetComp - compGain)
            x *= compGain * 1.18f
        }

        val gain = 10f.pow(config.gainDb.coerceIn(-18f, 18f) * 0.05f)
        x *= gain
        return if (x > 0.96f || x < -0.96f) tanh((x * 1.04f).toDouble()).toFloat() else x
    }

    fun processPcm16(data: ShortArray, offsetSamples: Int, sampleCount: Int) {
        if (sampleCount <= 0) return
        val end = (offsetSamples + sampleCount).coerceAtMost(data.size)
        if (config.muteMic) {
            data.fill(0, offsetSamples.coerceAtLeast(0), end)
            return
        }
        if (!config.enabled) return
        updateFilters()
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
        updateFilters()
        val wet = config.wetMix.coerceIn(0f, 1f)
        val dry = 1f - wet
        var i = start
        while (i + 1 < end) {
            val lo = data[i].toInt() and 0xFF
            val hi = data[i + 1].toInt() shl 8
            val input = (hi or lo).toShort() / 32768f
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
        updateFilters()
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
        updateFilters()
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
