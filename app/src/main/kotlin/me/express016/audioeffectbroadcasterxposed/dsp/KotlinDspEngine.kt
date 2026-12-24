package me.express016.audioeffectbroadcasterxposed.dsp

import android.media.AudioFormat
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import java.nio.ByteBuffer
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.floor
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt
import kotlin.math.tanh

private fun clampFinite(v: Float, lo: Float, hi: Float): Float {
    if (!v.isFinite()) return lo
    return when {
        v < lo -> lo
        v > hi -> hi
        else -> v
    }
}

private class KtBiquad {
    var b0 = 1f; var b1 = 0f; var b2 = 0f
    var a1 = 0f; var a2 = 0f
    var z1 = 0f; var z2 = 0f

    fun reset() { z1 = 0f; z2 = 0f }

    fun process(x: Float): Float {
        val y = b0 * x + z1
        z1 = b1 * x - a1 * y + z2
        z2 = b2 * x - a2 * y
        if (abs(z1) < 1e-18f) z1 = 0f
        if (abs(z2) < 1e-18f) z2 = 0f
        return y
    }

    fun setPeaking(sr: Float, freq: Float, q: Float, gainDb: Float) {
        val f = clampFinite(freq, 20f, sr * 0.45f)
        val qq = clampFinite(q, 0.1f, 12f)
        val g = clampFinite(gainDb, -24f, 24f)
        val a = 10f.pow(g / 40f)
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

    fun setLowShelf(sr: Float, freq: Float, gainDb: Float) {
        val f = clampFinite(freq, 20f, sr * 0.45f)
        val g = clampFinite(gainDb, -24f, 24f)
        val a = 10f.pow(g / 40f)
        val w0 = (2.0 * PI * f / sr).toFloat()
        val cosw = cos(w0)
        val sinw = sin(w0)
        val sqrtA = sqrt(a)
        val alpha = sinw * 0.70710678f
        val invA0 = 1f / ((a + 1f) + (a - 1f) * cosw + 2f * sqrtA * alpha)
        b0 = a * ((a + 1f) - (a - 1f) * cosw + 2f * sqrtA * alpha) * invA0
        b1 = 2f * a * ((a - 1f) - (a + 1f) * cosw) * invA0
        b2 = a * ((a + 1f) - (a - 1f) * cosw - 2f * sqrtA * alpha) * invA0
        a1 = -2f * ((a - 1f) + (a + 1f) * cosw) * invA0
        a2 = ((a + 1f) + (a - 1f) * cosw - 2f * sqrtA * alpha) * invA0
    }

    fun setHighShelf(sr: Float, freq: Float, gainDb: Float) {
        val f = clampFinite(freq, 20f, sr * 0.45f)
        val g = clampFinite(gainDb, -24f, 24f)
        val a = 10f.pow(g / 40f)
        val w0 = (2.0 * PI * f / sr).toFloat()
        val cosw = cos(w0)
        val sinw = sin(w0)
        val sqrtA = sqrt(a)
        val alpha = sinw * 0.70710678f
        val invA0 = 1f / ((a + 1f) - (a - 1f) * cosw + 2f * sqrtA * alpha)
        b0 = a * ((a + 1f) + (a - 1f) * cosw + 2f * sqrtA * alpha) * invA0
        b1 = -2f * a * ((a - 1f) + (a + 1f) * cosw) * invA0
        b2 = a * ((a + 1f) + (a - 1f) * cosw - 2f * sqrtA * alpha) * invA0
        a1 = 2f * ((a - 1f) - (a + 1f) * cosw) * invA0
        a2 = ((a + 1f) - (a - 1f) * cosw - 2f * sqrtA * alpha) * invA0
    }

    fun setHighPass(sr: Float, freq: Float, q: Float) {
        val f = clampFinite(freq, 20f, sr * 0.45f)
        val qq = clampFinite(q, 0.1f, 12f)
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
        val f = clampFinite(freq, 20f, sr * 0.45f)
        val qq = clampFinite(q, 0.1f, 12f)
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
        val f = clampFinite(freq, 20f, sr * 0.45f)
        val qq = clampFinite(q, 0.1f, 12f)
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

private class KtChannelState(pitchSize: Int, echoSize: Int, chorusSize: Int) {
    val rumbleHp = KtBiquad()
    val prePitchLp = KtBiquad()
    val deRaspDetect = KtBiquad()
    val deRaspCut = KtBiquad()
    val deEssDetect = KtBiquad()
    val hissNotch9k = KtBiquad()
    val hissLowPass = KtBiquad()
    val warmthShelf = KtBiquad()
    val formantLow = KtBiquad()
    val formantHigh = KtBiquad()
    val bpHp = KtBiquad()
    val bpLp = KtBiquad()
    val whisperHp = KtBiquad()
    val eq = Array(5) { KtBiquad() }

    var pitchBuf = FloatArray(pitchSize)
    var pitchWriteIdx = 0
    var pitchPhase = 0f

    var echoBuf = FloatArray(echoSize)
    var echoWriteIdx = 0

    var chorusBuf = FloatArray(chorusSize)
    var chorusWriteIdx = 0

    var robotPhase = 0f
    var chorusPhase = 0f
    var tremPhase = 0f
    var env = 0f
    var pitchEnv = 0f
    var postEnv = 0f
    var raspEnv = 0f
    var sibEnv = 0f
    var gateGain = 1f
    var deRaspGain = 1f
    var deEssGain = 1f
    var compGain = 1f
    var holdSample = 0f
    var holdCounter = 0
    var subSign = 1f
    var subLp = 0f
    var prevSample = 0f

    fun resize(pitchSize: Int, echoSize: Int, chorusSize: Int) {
        pitchBuf = FloatArray(pitchSize)
        echoBuf = FloatArray(echoSize)
        chorusBuf = FloatArray(chorusSize)
        reset()
    }

    fun reset() {
        rumbleHp.reset(); prePitchLp.reset(); deRaspDetect.reset(); deRaspCut.reset()
        deEssDetect.reset(); hissNotch9k.reset(); hissLowPass.reset(); warmthShelf.reset()
        formantLow.reset(); formantHigh.reset(); bpHp.reset(); bpLp.reset()
        whisperHp.reset(); eq.forEach { it.reset() }
        pitchBuf.fill(0f); echoBuf.fill(0f); chorusBuf.fill(0f)
        pitchWriteIdx = 0; pitchPhase = 0f
        echoWriteIdx = 0; chorusWriteIdx = 0
        robotPhase = 0f; chorusPhase = 0f; tremPhase = 0f
        env = 0f; pitchEnv = 0f; postEnv = 0f; raspEnv = 0f; sibEnv = 0f
        gateGain = 1f; deRaspGain = 1f; deEssGain = 1f; compGain = 1f
        holdSample = 0f; holdCounter = 0
        subSign = 1f; subLp = 0f; prevSample = 0f
    }
}

/**
 * Pure-Kotlin real-time stereo/multichannel DSP engine with full parity to native/dsp_engine.cpp v2:
 *  - Per-channel isolated filter/delay/envelope states (zero stereo crosstalk!)
 *  - Silky 3-head cubic-interpolated 40ms Hann pitch shifter + dry latency alignment
 *  - C1-continuous soft-knee limiter (zero step cliff crackling!)
 *  - Sample-rate scaled dynamics for 16kHz (Meet/WebRTC) through 48kHz+
 *  - Full 5-Band EQ, Chorus, Whisper HP, Sub-Octave LP, De-Rasp, De-Esser & Nyquist-safe Hiss Cut
 */
class KotlinDspEngine {
    private var sampleRate = 48000
    private var channels = 1
    private var config = VoiceConfig()
    private var filtersDirty = true
    private var chStates: Array<KtChannelState> = arrayOf(KtChannelState(4560, 26400, 2160))

    // Sample-rate scaled time constants
    private var envAtk = 0.004f; private var envRel = 0.0003f
    private var gateAtk = 0.005f; private var gateRel = 0.0003f
    private var raspAtk = 0.005f; private var raspRel = 0.0005f
    private var deRaspAtk = 0.007f; private var deRaspRel = 0.0003f
    private var sibAtk = 0.014f; private var sibRel = 0.0007f
    private var deEssAtk = 0.017f; private var deEssRel = 0.0005f
    private var compAtk = 0.003f; private var compRel = 0.0002f
    private var subLpAlpha = 0.03f
    private var rng = 0x51A7F321
    private var lastAlignedDry = 0f

    init {
        updateTimeConstants()
        updateFilters()
    }

    private fun timeCoeff(sr: Float, ms: Float): Float {
        return 1f - exp(-1f / (sr.coerceAtLeast(1f) * ms.coerceAtLeast(0.05f) * 0.001f))
    }

    private fun updateTimeConstants() {
        val sr = sampleRate.toFloat()
        envAtk = timeCoeff(sr, 5f); envRel = timeCoeff(sr, 60f)
        gateAtk = timeCoeff(sr, 4f); gateRel = timeCoeff(sr, 80f)
        raspAtk = timeCoeff(sr, 4f); raspRel = timeCoeff(sr, 45f)
        deRaspAtk = timeCoeff(sr, 3f); deRaspRel = timeCoeff(sr, 60f)
        sibAtk = timeCoeff(sr, 1.5f); sibRel = timeCoeff(sr, 30f)
        deEssAtk = timeCoeff(sr, 1.2f); deEssRel = timeCoeff(sr, 45f)
        compAtk = timeCoeff(sr, 8f); compRel = timeCoeff(sr, 120f)
        subLpAlpha = (1f - exp(-(2.0 * PI * 220.0 / sr).toFloat())).coerceIn(0.001f, 0.5f)
    }

    fun prepare(sampleRate: Int, channels: Int) {
        val sr = sampleRate.coerceIn(8000, 192000)
        val ch = channels.coerceIn(1, 8)
        if (this.sampleRate == sr && this.channels == ch && chStates.size == ch) return
        this.sampleRate = sr
        this.channels = ch
        val pSz = ((sr * 95) / 1000).coerceAtLeast(512)
        val eSz = ((sr * 550) / 1000).coerceAtLeast(2048)
        val cSz = ((sr * 45) / 1000).coerceAtLeast(512)
        chStates = Array(ch) { KtChannelState(pSz, eSz, cSz) }
        updateTimeConstants()
        filtersDirty = true
        updateFilters()
    }

    fun setConfig(cfg: VoiceConfig) {
        if (!VoiceConfig.isValidPacket(cfg.toPacketBytes())) {
            // Fail-closed: mute rather than keeping stale/corrupt non-finite config active
            config = config.copy(enabled = false, zeroLeak = true, muteMic = true)
            return
        }
        config = cfg
        filtersDirty = true
    }

    private fun updateFilters() {
        if (!filtersDirty) return
        val sr = sampleRate.toFloat()
        val lift = clampFinite(config.softLiftAmount, 0f, 1f)
        val rasp = clampFinite(config.deRaspAmount, 0f, 1f)
        val hiss = clampFinite(config.hissCutAmount, 0f, 1f)

        val maxCeil = (sr * 0.45f).coerceAtMost(15500f)
        val minCeil = (sr * 0.30f).coerceAtMost(6200f)
        val ceiling = clampFinite(maxCeil - hiss * (maxCeil - minCeil), 2800f, sr * 0.45f)
        val totalSemi = clampFinite(config.pitchSemitones + lift * 3.5f, -24f, 24f)
        val pitchRatio = 2f.pow(totalSemi / 12f)
        val preLpHz = clampFinite((sr * 0.46f) / pitchRatio.coerceAtLeast(1f), 2400f, sr * 0.44f)
        val sibFreq = (sr * 0.32f).coerceAtMost(6200f)
        val eqFreqs = floatArrayOf(60f, 250f, 1000f, 3500f, 8000f)
        val eqQs = floatArrayOf(0.8f, 1.0f, 1.0f, 1.0f, 0.8f)

        val fm = clampFinite(config.formantShift + lift * 0.20f, -1f, 1f)
        var rumbleHz = 85f + lift * 30f
        if (totalSemi > 8f) {
            rumbleHz += clampFinite((totalSemi - 8f) * 14f, 0f, 180f)
        }

        for (s in chStates) {
            s.rumbleHp.setHighPass(sr, clampFinite(rumbleHz, 80f, 320f), 0.707f)
            s.prePitchLp.setLowPass(sr, preLpHz, 0.707f)
            s.deRaspCut.setPeaking(sr, 2100f, 1.6f, -rasp * 3.0f)
            s.deRaspDetect.setBandPass(sr, 2200f, 1.6f)
            s.deEssDetect.setBandPass(sr, sibFreq, 2.0f)
            s.hissNotch9k.setPeaking(sr, 9400f, 2.2f, -hiss * 12.0f)
            s.hissLowPass.setLowPass(sr, ceiling, 0.72f)
            s.warmthShelf.setPeaking(sr, 280f, 0.85f, lift * 1.4f)

            s.formantLow.setPeaking(sr, 340f, 0.80f, -fm * 8.5f)
            s.formantHigh.setPeaking(sr, (sr * 0.36f).coerceAtMost(2750f), 0.95f, fm * 5.6f)

            val lo = clampFinite(config.bandpassLowHz, 60f, 3000f)
            val hi = clampFinite(config.bandpassHighHz, lo + 200f, sr * 0.45f)
            s.bpHp.setHighPass(sr, lo, 0.85f)
            s.bpLp.setLowPass(sr, hi, 0.85f)
            s.whisperHp.setHighPass(sr, (sr * 0.32f).coerceAtMost(1150f), 0.7f)

            s.eq[0].setLowShelf(sr, eqFreqs[0], config.eqBandsDb.getOrElse(0) { 0f })
            for (i in 1..3) {
                s.eq[i].setPeaking(sr, (sr * 0.38f).coerceAtMost(eqFreqs[i]), eqQs[i], config.eqBandsDb.getOrElse(i) { 0f })
            }
            s.eq[4].setHighShelf(sr, (sr * 0.38f).coerceAtMost(eqFreqs[4]), config.eqBandsDb.getOrElse(4) { 0f })
        }

        filtersDirty = false
    }

    private fun softLimit(x: Float): Float {
        if (!x.isFinite()) return 0f
        val thresh = 0.85f
        val head = 0.15f
        if (x > thresh) return thresh + head * tanh(((x - thresh) / head).toDouble()).toFloat()
        if (x < -thresh) return -thresh + head * tanh(((x + thresh) / head).toDouble()).toFloat()
        return x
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

    private fun readCubic(buf: FloatArray, index: Float): Float {
        val size = buf.size
        if (size <= 4) return readLinear(buf, index)
        var idx = index
        while (idx < 0f) idx += size
        while (idx >= size) idx -= size
        val i1 = idx.toInt()
        val t = idx - i1
        val i0 = if (i1 == 0) size - 1 else i1 - 1
        val i2 = if (i1 + 1 >= size) i1 + 1 - size else i1 + 1
        val i3 = if (i1 + 2 >= size) i1 + 2 - size else i1 + 2
        val y0 = buf[i0]; val y1 = buf[i1]; val y2 = buf[i2]; val y3 = buf[i3]
        val c1 = 0.5f * (y2 - y0)
        val c2 = y0 - 2.5f * y1 + 2f * y2 - 0.5f * y3
        val c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2)
        return ((c3 * t + c2) * t + c1) * t + y1
    }

    private fun nextNoise(): Float {
        var x = rng
        x = x xor (x shl 13)
        x = x xor (x ushr 17)
        x = x xor (x shl 5)
        rng = x
        return ((x and 0xFFFF) / 32768f) - 1f
    }

    private fun processSample(chIdx: Int, rawInput: Float): Float {
        val s = chStates[chIdx]
        val safeIn = if (rawInput.isFinite()) rawInput else 0f
        val polish = config.vocalPolishEnabled
        var x = if (polish) s.rumbleHp.process(safeIn) else safeIn
        val sr = sampleRate.toFloat()

        // 0b. Pre-pitch 9.4kHz hiss notch (>=24kHz) so mic self-noise peak is cut BEFORE pitch-shifting
        if (config.hissCutAmount > 0.03f && sampleRate >= 24000 && !config.whisperEnabled) {
            x = s.hissNotch9k.process(x)
        }

        // 1. Pre-FX envelope (noise gate)
        val a = abs(x)
        s.env += (if (a > s.env) envAtk else envRel) * (a - s.env)
        if (s.env < 1e-18f) s.env = 0f

        // 2. Per-channel Noise Gate
        if (config.noiseGateDb > -79.5f) {
            val thresh = 10f.pow(clampFinite(config.noiseGateDb, -80f, 0f) * 0.05f)
            val target = if (s.env >= thresh) 1f else 0f
            s.gateGain += (if (target > s.gateGain) gateAtk else gateRel) * (target - s.gateGain)
            if (s.gateGain < 1e-18f) s.gateGain = 0f
            x *= s.gateGain
        }

        // 3. Smooth 3-head cubic-interpolated Hann pitch shifter (2 FULL OCTAVES: -24..+24 st!)
        var alignedDry = safeIn
        val totalSemi = clampFinite(
            config.pitchSemitones + clampFinite(config.softLiftAmount, 0f, 1f) * 3.5f,
            -24f, 24f
        )
        if (abs(totalSemi) > 0.04f) {
            val grainMs = if (totalSemi >= 15f) 30 else 42
            val grainLen = ((sampleRate * grainMs) / 1000).coerceIn(160, s.pitchBuf.size - 8).toFloat()
            val ratio = 2f.pow(totalSemi / 12f)
            val step = (1f - ratio) / grainLen

            if (sampleRate <= 24000 && ratio > 1.05f) {
                x = s.prePitchLp.process(x)
            }

            s.pitchBuf[s.pitchWriteIdx] = x
            alignedDry = readLinear(s.pitchBuf, s.pitchWriteIdx - (grainLen * 0.5f + 4f))

            val ph1 = s.pitchPhase
            var ph2 = ph1 + 0.33333334f; if (ph2 >= 1f) ph2 -= 1f
            var ph3 = ph1 + 0.6666667f; if (ph3 >= 1f) ph3 -= 1f

            val twoPi = (2.0 * PI).toFloat()
            val w1 = 0.5f * (1f - cos(twoPi * ph1))
            val w2 = 0.5f * (1f - cos(twoPi * ph2))
            val w3 = 0.5f * (1f - cos(twoPi * ph3))

            val y1 = readCubic(s.pitchBuf, s.pitchWriteIdx - (ph1 * grainLen + 4f))
            val y2 = readCubic(s.pitchBuf, s.pitchWriteIdx - (ph2 * grainLen + 4f))
            val y3 = readCubic(s.pitchBuf, s.pitchWriteIdx - (ph3 * grainLen + 4f))
            // 0.88 makeup compensates RMS loss of incoherent 3-head Hann summation
            x = (y1 * w1 + y2 * w2 + y3 * w3) * 0.88f

            s.pitchPhase += step
            if (s.pitchPhase >= 1f) s.pitchPhase -= 1f
            if (s.pitchPhase < 0f) s.pitchPhase += 1f
            if (++s.pitchWriteIdx >= s.pitchBuf.size) s.pitchWriteIdx = 0
        }

        val absPitch = abs(x)
        s.pitchEnv += (if (absPitch > s.pitchEnv) envAtk else envRel) * (absPitch - s.pitchEnv)
        if (s.pitchEnv < 1e-18f) s.pitchEnv = 0f

        // 4. Sub-octave synth blend (with hysteresis + LP filter)
        if (config.subOctaveEnabled && config.subOctaveMix > 0.01f) {
            if (s.prevSample <= 0f && x > 0.002f) s.subSign = -s.subSign
            s.prevSample = x
            val subRaw = s.subSign * s.pitchEnv * 1.4f
            s.subLp += subLpAlpha * (subRaw - s.subLp)
            if (abs(s.subLp) < 1e-18f) s.subLp = 0f
            val mix = clampFinite(config.subOctaveMix, 0f, 1f)
            x = x * (1f - mix * 0.4f) + s.subLp * mix
        }

        // 5. Whisper breath carrier (high-passed!)
        if (config.whisperEnabled && config.whisperMix > 0.01f) {
            val mix = clampFinite(config.whisperMix, 0f, 1f)
            val breath = s.whisperHp.process(nextNoise()) * (s.pitchEnv * 4.5f)
            x = x * (1f - mix) + breath * mix
        }

        // 6. Warmth + Formant + Full 5-Band EQ
        if (config.softLiftAmount > 0.02f) x = s.warmthShelf.process(x)
        if (abs(config.formantShift) > 0.02f || config.softLiftAmount > 0.02f) {
            x = s.formantLow.process(x)
            x = s.formantHigh.process(x)
        }
        for (i in 0..4) {
            if (abs(config.eqBandsDb.getOrElse(i) { 0f }) > 0.05f) {
                x = s.eq[i].process(x)
            }
        }

        // 7. Ring modulator (Robot / Alien)
        if (config.robotFreqHz > 5f && config.robotMix > 0.01f) {
            val modFreq = clampFinite(config.robotFreqHz, 20f, (sr * 0.45f).coerceAtMost(400f))
            val mod = sin((2.0 * PI * s.robotPhase).toFloat())
            s.robotPhase += modFreq / sr
            s.robotPhase -= floor(s.robotPhase)
            val mix = clampFinite(config.robotMix, 0f, 1f)
            x = x * (1f - mix) + (x * mod * 1.25f) * mix
        }

        // 8. Tremolo
        if (config.tremoloRateHz > 0.2f && config.tremoloDepth > 0.01f) {
            val tremFreq = clampFinite(config.tremoloRateHz, 0.2f, 30f)
            val lfo = 0.5f * (1f + sin((2.0 * PI * s.tremPhase).toFloat()))
            s.tremPhase += tremFreq / sr
            s.tremPhase -= floor(s.tremPhase)
            x *= (1f - clampFinite(config.tremoloDepth, 0f, 1f) * (1f - lfo))
        }

        // 9. Soft saturation drive
        if (config.drive > 0.01f) {
            val d = 1f + clampFinite(config.drive, 0f, 1f) * 8f
            x = tanh((x * d).toDouble()).toFloat() / tanh(d.toDouble()).toFloat()
        }

        // 10. Bitcrush / Lo-Fi
        if (config.bitcrushBits < 15.5f || config.bitcrushDownsample > 1.5f) {
            val ds = clampFinite(config.bitcrushDownsample, 1f, 16f).toInt()
            if (++s.holdCounter >= ds) {
                s.holdCounter = 0
                val safeX = if (x.isFinite()) x else 0f
                val steps = 2f.pow(clampFinite(config.bitcrushBits, 3f, 16f) - 1f)
                if (steps.isFinite() && steps > 0f) {
                    s.holdSample = (safeX * steps).roundToInt() / steps
                } else {
                    s.holdSample = 0f
                }
            }
            x = s.holdSample
        }

        // 11. Bandpass (Radio / Phone / Megaphone)
        if (config.bandpassEnabled) {
            x = s.bpHp.process(x)
            x = s.bpLp.process(x)
        }

        // Aligned broadband envelope entering De-Rasp & De-Esser
        val absDyn = abs(x)
        s.postEnv += (if (absDyn > s.postEnv) envAtk else envRel) * (absDyn - s.postEnv)
        if (s.postEnv < 1e-18f) s.postEnv = 0f

        // 12. Phase-aligned Dynamic De-Rasp (فلترة النبحة والخشونة الحلقية)
        val deRaspAmt = clampFinite(config.deRaspAmount, 0f, 1f)
        if (deRaspAmt > 0.02f && !config.bandpassEnabled) {
            x = s.deRaspCut.process(x)
            val rb = s.deRaspDetect.process(x)
            val ar = abs(rb)
            s.raspEnv += (if (ar > s.raspEnv) raspAtk else raspRel) * (ar - s.raspEnv)
            if (s.raspEnv < 1e-18f) s.raspEnv = 0f
            val ratio = s.raspEnv / (s.postEnv + 0.008f)
            val target = if (ratio > 0.28f) (1f - (ratio - 0.28f) * deRaspAmt * 1.5f).coerceIn(0.45f, 1f) else 1f
            s.deRaspGain += (if (target < s.deRaspGain) deRaspAtk else deRaspRel) * (target - s.deRaspGain)
            x -= rb * (1f - s.deRaspGain) * 0.55f
        }

        // 13. Phase-aligned Dynamic De-Esser / Anti-Hiss (skip <=20kHz where hissLowPass handles >5.2kHz)
        val deEssAmt = clampFinite(config.deEssAmount, 0f, 1f)
        if (deEssAmt > 0.02f && sampleRate > 20000 && !config.whisperEnabled) {
            val sb = s.deEssDetect.process(x)
            val asb = abs(sb)
            s.sibEnv += (if (asb > s.sibEnv) sibAtk else sibRel) * (asb - s.sibEnv)
            if (s.sibEnv < 1e-18f) s.sibEnv = 0f
            val ratio = s.sibEnv / (s.postEnv + 0.005f)
            val target = if (ratio > 0.28f) (1f - (ratio - 0.28f) * deEssAmt * 1.8f).coerceIn(0.25f, 1f) else 1f
            s.deEssGain += (if (target < s.deEssGain) deEssAtk else deEssRel) * (target - s.deEssGain)
            x -= sb * (1f - s.deEssGain)
        }

        // 14. Nyquist-scaled Anti-fizz hiss ceiling (9.4kHz notch runs pre-pitch!)
        if (config.hissCutAmount > 0.03f && !config.whisperEnabled) {
            x = s.hissLowPass.process(x)
        }

        // 15. Chorus / Alien doubler
        if (config.chorusDepthMs > 0.2f && config.chorusMix > 0.01f && s.chorusBuf.isNotEmpty()) {
            val cSize = s.chorusBuf.size
            s.chorusBuf[s.chorusWriteIdx] = x
            val lfo = 0.5f * (1f + sin((2.0 * PI * s.chorusPhase).toFloat()))
            s.chorusPhase += clampFinite(config.chorusRateHz, 0.1f, 12f) / sr
            if (s.chorusPhase >= 1f) s.chorusPhase -= 1f
            val delaySamples = clampFinite((4f + lfo * clampFinite(config.chorusDepthMs, 0.5f, 18f)) * sr * 0.001f, 1f, (cSize - 2).toFloat())
            val wet = readLinear(s.chorusBuf, s.chorusWriteIdx - delaySamples)
            val mix = clampFinite(config.chorusMix, 0f, 1f)
            x = x * (1f - mix * 0.5f) + wet * mix * 0.7f
            if (++s.chorusWriteIdx >= cSize) s.chorusWriteIdx = 0
        }

        // 16. Echo / Cave (with soft-knee feedback limiter!)
        if (config.echoDelayMs > 10f && config.echoMix > 0.01f && s.echoBuf.isNotEmpty()) {
            val delaySamples = clampFinite(config.echoDelayMs * sr * 0.001f, 16f, (s.echoBuf.size - 2).toFloat())
            val delayed = readLinear(s.echoBuf, s.echoWriteIdx - delaySamples)
            val fbVal = softLimit(x + delayed * clampFinite(config.echoFeedback, 0f, 0.78f))
            s.echoBuf[s.echoWriteIdx] = if (abs(fbVal) < 1e-18f) 0f else fbVal
            val mix = clampFinite(config.echoMix, 0f, 1f)
            x = x * (1f - mix * 0.25f) + delayed * mix
            if (++s.echoWriteIdx >= s.echoBuf.size) s.echoWriteIdx = 0
        }

        // 17. Smooth vocal compressor (8ms atk / 120ms rel)
        if (polish) {
            val peak = abs(x)
            val targetComp = if (peak > 0.35f) (0.35f + (peak - 0.35f) * 0.45f) / peak else 1f
            s.compGain += (if (targetComp < s.compGain) compAtk else compRel) * (targetComp - s.compGain)
            x *= s.compGain * 1.08f
        }

        val gain = 10f.pow(clampFinite(config.gainDb, -18f, 18f) * 0.05f)
        val out = softLimit(x * gain)
        if (!out.isFinite()) {
            s.reset()
            lastAlignedDry = 0f
            return 0f
        }
        lastAlignedDry = if (alignedDry.isFinite()) alignedDry else 0f
        return clampFinite(out, -1f, 1f)
    }

    fun processPcm16(data: ShortArray, offsetSamples: Int, sampleCount: Int, channels: Int = this.channels) {
        if (sampleCount <= 0 || offsetSamples < 0 || channels <= 0) return
        val end = (offsetSamples.toLong() + sampleCount).coerceAtMost(data.size.toLong()).toInt()
        if (end <= offsetSamples) return
        if (config.muteMic) {
            data.fill(0, offsetSamples, end)
            return
        }
        if (!config.enabled) return
        val useCh = channels.coerceIn(1, 8)
        if (chStates.size < useCh) prepare(sampleRate, useCh)
        updateFilters()
        val wet = config.wetMix.coerceIn(0f, 1f)
        val dry = 1f - wet
        val frames = (end - offsetSamples) / channels
        for (f in 0 until frames) {
            for (c in 0 until channels) {
                val idx = offsetSamples + f * channels + c
                if (c >= useCh) { data[idx] = 0; continue }
                val input = data[idx] / 32768f
                val out = processSample(c, input)
                val rawMixed = out * wet + lastAlignedDry * dry
                val mixed = if (rawMixed.isFinite()) rawMixed.coerceIn(-1f, 1f) else 0f
                data[idx] = (mixed * 32767f).roundToInt().toShort()
            }
        }
    }

    fun processPcm16Bytes(data: ByteArray, offsetBytes: Int, sizeBytes: Int, channels: Int = this.channels) {
        if (offsetBytes < 0 || sizeBytes < 2 || channels <= 0) return
        val end = (offsetBytes.toLong() + sizeBytes).coerceAtMost(data.size.toLong()).toInt()
        if (end - offsetBytes < 2) return
        if (config.muteMic) {
            data.fill(0, offsetBytes, end)
            return
        }
        if (!config.enabled) return
        val useCh = channels.coerceIn(1, 8)
        if (chStates.size < useCh) prepare(sampleRate, useCh)
        updateFilters()
        val wet = config.wetMix.coerceIn(0f, 1f)
        val dry = 1f - wet
        val frames = ((end - offsetBytes) / 2) / channels
        for (f in 0 until frames) {
            for (c in 0 until channels) {
                val i = offsetBytes + (f * channels + c) * 2
                if (c >= useCh) { data[i] = 0; data[i + 1] = 0; continue }
                val lo = data[i].toInt() and 0xFF
                val hi = data[i + 1].toInt() shl 8
                val input = (hi or lo).toShort() / 32768f
                val out = processSample(c, input)
                val rawMixed = out * wet + lastAlignedDry * dry
                val mixed = if (rawMixed.isFinite()) rawMixed.coerceIn(-1f, 1f) else 0f
                val s = (mixed * 32767f).roundToInt()
                data[i] = (s and 0xFF).toByte()
                data[i + 1] = ((s shr 8) and 0xFF).toByte()
            }
        }
    }

    fun processFloat(data: FloatArray, offsetSamples: Int, sampleCount: Int, channels: Int = this.channels) {
        if (sampleCount <= 0 || offsetSamples < 0 || channels <= 0) return
        val end = (offsetSamples.toLong() + sampleCount).coerceAtMost(data.size.toLong()).toInt()
        if (end <= offsetSamples) return
        if (config.muteMic) {
            data.fill(0f, offsetSamples, end)
            return
        }
        if (!config.enabled) return
        val useCh = channels.coerceIn(1, 8)
        if (chStates.size < useCh) prepare(sampleRate, useCh)
        updateFilters()
        val wet = config.wetMix.coerceIn(0f, 1f)
        val dry = 1f - wet
        val frames = (end - offsetSamples) / channels
        for (f in 0 until frames) {
            for (c in 0 until channels) {
                val idx = offsetSamples + f * channels + c
                if (c >= useCh) { data[idx] = 0f; continue }
                val input = data[idx]
                val out = processSample(c, input)
                val mixed = out * wet + lastAlignedDry * dry
                data[idx] = if (mixed.isFinite()) mixed.coerceIn(-1f, 1f) else 0f
            }
        }
    }

    fun processByteBuffer(
        buffer: ByteBuffer,
        offsetBytes: Int,
        sizeBytes: Int,
        encoding: Int,
        channels: Int = this.channels
    ) {
        if (buffer.isReadOnly || offsetBytes < 0 || sizeBytes <= 0 || channels <= 0) return
        val end = (offsetBytes.toLong() + sizeBytes).coerceAtMost(buffer.capacity().toLong()).toInt()
        if (end <= offsetBytes) return
        if (config.muteMic) {
            val fillVal: Byte = if (encoding == AudioFormat.ENCODING_PCM_8BIT) 128.toByte() else 0
            for (i in offsetBytes until end) buffer.put(i, fillVal)
            return
        }
        if (!config.enabled) return
        val useCh = channels.coerceIn(1, 8)
        if (chStates.size < useCh) prepare(sampleRate, useCh)
        updateFilters()
        val wet = config.wetMix.coerceIn(0f, 1f)
        val dry = 1f - wet

        when (encoding) {
            AudioFormat.ENCODING_PCM_FLOAT -> {
                val frames = ((end - offsetBytes) / 4) / channels
                for (f in 0 until frames) {
                    for (c in 0 until channels) {
                        val i = offsetBytes + (f * channels + c) * 4
                        if (c >= useCh) {
                            buffer.put(i, 0); buffer.put(i + 1, 0); buffer.put(i + 2, 0); buffer.put(i + 3, 0)
                            continue
                        }
                        val bits = (buffer.get(i).toInt() and 0xFF) or
                            ((buffer.get(i + 1).toInt() and 0xFF) shl 8) or
                            ((buffer.get(i + 2).toInt() and 0xFF) shl 16) or
                            ((buffer.get(i + 3).toInt() and 0xFF) shl 24)
                        val out = processSample(c, Float.fromBits(bits))
                        val mixed = out * wet + lastAlignedDry * dry
                        val ob = (if (mixed.isFinite()) mixed.coerceIn(-1f, 1f) else 0f).toRawBits()
                        buffer.put(i, (ob and 0xFF).toByte())
                        buffer.put(i + 1, ((ob shr 8) and 0xFF).toByte())
                        buffer.put(i + 2, ((ob shr 16) and 0xFF).toByte())
                        buffer.put(i + 3, ((ob shr 24) and 0xFF).toByte())
                    }
                }
            }
            AudioFormat.ENCODING_PCM_8BIT -> {
                val frames = (end - offsetBytes) / channels
                for (f in 0 until frames) {
                    for (c in 0 until channels) {
                        val i = offsetBytes + f * channels + c
                        if (c >= useCh) { buffer.put(i, 128.toByte()); continue }
                        val input = ((buffer.get(i).toInt() and 0xFF) - 128) / 128f
                        val out = processSample(c, input)
                        val rawMixed = out * wet + lastAlignedDry * dry
                        val mixed = if (rawMixed.isFinite()) rawMixed.coerceIn(-1f, 1f) else 0f
                        val v = (mixed * 127f + 128f).roundToInt().coerceIn(0, 255)
                        buffer.put(i, v.toByte())
                    }
                }
            }
            AudioFormat.ENCODING_PCM_16BIT -> {
                val frames = ((end - offsetBytes) / 2) / channels
                for (f in 0 until frames) {
                    for (c in 0 until channels) {
                        val i = offsetBytes + (f * channels + c) * 2
                        if (c >= useCh) { buffer.put(i, 0); buffer.put(i + 1, 0); continue }
                        val lo = buffer.get(i).toInt() and 0xFF
                        val hi = buffer.get(i + 1).toInt() shl 8
                        val input = (hi or lo).toShort() / 32768f
                        val out = processSample(c, input)
                        val rawMixed = out * wet + lastAlignedDry * dry
                        val mixed = if (rawMixed.isFinite()) rawMixed.coerceIn(-1f, 1f) else 0f
                        val s = (mixed * 32767f).roundToInt()
                        buffer.put(i, (s and 0xFF).toByte())
                        buffer.put(i + 1, ((s shr 8) and 0xFF).toByte())
                    }
                }
            }
            else -> {
                // Unsupported format (24-bit/32-bit packed etc.): fail-closed zero-leak!
                if (config.zeroLeak) {
                    for (i in offsetBytes until end) buffer.put(i, 0)
                }
            }
        }
    }
}
