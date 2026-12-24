#include "dsp_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace voiceforge {

namespace {

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kEqFreqs[5] = {60.0f, 250.0f, 1000.0f, 3500.0f, 8000.0f};
constexpr float kEqQs[5]    = {0.8f, 1.0f, 1.0f, 1.0f, 0.8f};

inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : (v > hi ? hi : v);
}

inline float dbToLinear(float db) {
    return std::pow(10.0f, db * 0.05f);
}

inline float readLinear(const std::vector<float>& buf, float index) {
    const int size = static_cast<int>(buf.size());
    if (size <= 0) return 0.0f;
    while (index < 0.0f) index += static_cast<float>(size);
    while (index >= static_cast<float>(size)) index -= static_cast<float>(size);
    int i0 = static_cast<int>(index);
    int i1 = i0 + 1;
    if (i1 >= size) i1 = 0;
    float frac = index - static_cast<float>(i0);
    return buf[i0] + frac * (buf[i1] - buf[i0]);
}

inline float softLimit(float x) {
    if (x > 0.96f || x < -0.96f) {
        return std::tanh(x * 1.04f);
    }
    return x;
}

} // namespace

void BiquadState::setPeaking(float sampleRate, float freq, float q, float gainDb) {
    freq = clampf(freq, 20.0f, sampleRate * 0.45f);
    q = clampf(q, 0.1f, 12.0f);
    float a = std::pow(10.0f, gainDb / 40.0f);
    float w0 = kTwoPi * freq / sampleRate;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float alpha = sinw / (2.0f * q);

    float invA0 = 1.0f / (1.0f + alpha / a);
    b0 = (1.0f + alpha * a) * invA0;
    b1 = (-2.0f * cosw) * invA0;
    b2 = (1.0f - alpha * a) * invA0;
    a1 = (-2.0f * cosw) * invA0;
    a2 = (1.0f - alpha / a) * invA0;
}

void BiquadState::setLowShelf(float sampleRate, float freq, float gainDb) {
    freq = clampf(freq, 20.0f, sampleRate * 0.45f);
    float a = std::pow(10.0f, gainDb / 40.0f);
    float w0 = kTwoPi * freq / sampleRate;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float sqrtA = std::sqrt(a);
    float alpha = sinw * 0.70710678f;

    float a0 = (a + 1.0f) + (a - 1.0f) * cosw + 2.0f * sqrtA * alpha;
    float invA0 = 1.0f / a0;
    b0 = a * ((a + 1.0f) - (a - 1.0f) * cosw + 2.0f * sqrtA * alpha) * invA0;
    b1 = 2.0f * a * ((a - 1.0f) - (a + 1.0f) * cosw) * invA0;
    b2 = a * ((a + 1.0f) - (a - 1.0f) * cosw - 2.0f * sqrtA * alpha) * invA0;
    a1 = -2.0f * ((a - 1.0f) + (a + 1.0f) * cosw) * invA0;
    a2 = ((a + 1.0f) + (a - 1.0f) * cosw - 2.0f * sqrtA * alpha) * invA0;
}

void BiquadState::setHighShelf(float sampleRate, float freq, float gainDb) {
    freq = clampf(freq, 20.0f, sampleRate * 0.45f);
    float a = std::pow(10.0f, gainDb / 40.0f);
    float w0 = kTwoPi * freq / sampleRate;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float sqrtA = std::sqrt(a);
    float alpha = sinw * 0.70710678f;

    float a0 = (a + 1.0f) - (a - 1.0f) * cosw + 2.0f * sqrtA * alpha;
    float invA0 = 1.0f / a0;
    b0 = a * ((a + 1.0f) + (a - 1.0f) * cosw + 2.0f * sqrtA * alpha) * invA0;
    b1 = -2.0f * a * ((a - 1.0f) + (a + 1.0f) * cosw) * invA0;
    b2 = a * ((a + 1.0f) + (a - 1.0f) * cosw - 2.0f * sqrtA * alpha) * invA0;
    a1 = 2.0f * ((a - 1.0f) - (a + 1.0f) * cosw) * invA0;
    a2 = ((a + 1.0f) - (a - 1.0f) * cosw - 2.0f * sqrtA * alpha) * invA0;
}

void BiquadState::setHighPass(float sampleRate, float freq, float q) {
    freq = clampf(freq, 20.0f, sampleRate * 0.45f);
    q = clampf(q, 0.1f, 12.0f);
    float w0 = kTwoPi * freq / sampleRate;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float alpha = sinw / (2.0f * q);

    float invA0 = 1.0f / (1.0f + alpha);
    b0 = ((1.0f + cosw) * 0.5f) * invA0;
    b1 = (-(1.0f + cosw)) * invA0;
    b2 = ((1.0f + cosw) * 0.5f) * invA0;
    a1 = (-2.0f * cosw) * invA0;
    a2 = (1.0f - alpha) * invA0;
}

void BiquadState::setLowPass(float sampleRate, float freq, float q) {
    freq = clampf(freq, 20.0f, sampleRate * 0.45f);
    q = clampf(q, 0.1f, 12.0f);
    float w0 = kTwoPi * freq / sampleRate;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float alpha = sinw / (2.0f * q);

    float invA0 = 1.0f / (1.0f + alpha);
    b0 = ((1.0f - cosw) * 0.5f) * invA0;
    b1 = (1.0f - cosw) * invA0;
    b2 = ((1.0f - cosw) * 0.5f) * invA0;
    a1 = (-2.0f * cosw) * invA0;
    a2 = (1.0f - alpha) * invA0;
}

void BiquadState::setBandPass(float sampleRate, float freq, float q) {
    freq = clampf(freq, 20.0f, sampleRate * 0.45f);
    q = clampf(q, 0.1f, 12.0f);
    float w0 = kTwoPi * freq / sampleRate;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float alpha = sinw / (2.0f * q);

    float invA0 = 1.0f / (1.0f + alpha);
    b0 = alpha * invA0;
    b1 = 0.0f;
    b2 = -alpha * invA0;
    a1 = (-2.0f * cosw) * invA0;
    a2 = (1.0f - alpha) * invA0;
}

void VoiceDspEngine::ChannelState::resetStates() {
    rumbleHp.reset();
    deRaspDetect.reset();
    deRaspCut.reset();
    deEssDetect.reset();
    hissLowPass.reset();
    warmthShelf.reset();
    for (auto& b : eq) b.reset();
    formantLow.reset();
    formantHigh.reset();
    bpHighPass.reset();
    bpLowPass.reset();
    whisperHp.reset();
    std::fill(pitchBuf.begin(), pitchBuf.end(), 0.0f);
    std::fill(echoBuf.begin(), echoBuf.end(), 0.0f);
    std::fill(chorusBuf.begin(), chorusBuf.end(), 0.0f);
    pitchWriteIdx = 0;
    pitchPhase = 0.0f;
    echoWriteIdx = 0;
    chorusWriteIdx = 0;
    lastSample = 0.0f;
    subOctaveSign = 1.0f;
    subOctaveLp = 0.0f;
    holdSample = 0.0f;
    holdCounter = 0;
    env = 0.0f;
    raspEnv = 0.0f;
    sibEnv = 0.0f;
    compGain = 1.0f;
    deRaspGain = 1.0f;
    deEssGain = 1.0f;
    robotPhase = 0.0f;
    chorusPhase = 0.0f;
    tremoloPhase = 0.0f;
}

VoiceDspEngine::VoiceDspEngine() : config_(makeDefaultConfig()) {
    prepare(48000, 1);
}

void VoiceDspEngine::prepare(int sampleRate, int channels) {
    sampleRate = (sampleRate >= 8000 && sampleRate <= 192000) ? sampleRate : 48000;
    channels = (channels >= 1) ? std::min(channels, kMaxChannels) : 1;

    if (prepared_ && sampleRate_ == sampleRate && channels_ == channels) {
        return;
    }

    sampleRate_ = sampleRate;
    channels_ = channels;

    // Larger ~110ms ring buffer supports silky 3-head 60ms Hann window pitch shifting
    const int pitchSize = std::max(2048, (sampleRate_ * 110) / 1000);
    const int echoSize = std::max(2048, (sampleRate_ * 550) / 1000);
    const int chorusSize = std::max(512, (sampleRate_ * 45) / 1000);

    for (int ch = 0; ch < kMaxChannels; ++ch) {
        chState_[ch].pitchBuf.assign(pitchSize, 0.0f);
        chState_[ch].echoBuf.assign(echoSize, 0.0f);
        chState_[ch].chorusBuf.assign(chorusSize, 0.0f);
        chState_[ch].resetStates();
    }

    prepared_ = true;
    filtersDirty_ = true;
    updateFilters();
}

void VoiceDspEngine::setConfig(const VoiceConfigPacket& config) {
    if (!isConfigValid(config)) {
        config_.flags |= kFlagZeroLeak;
        return;
    }
    config_ = config;
    filtersDirty_ = true;
}

void VoiceDspEngine::updateFilters() {
    if (!filtersDirty_ || !prepared_) return;
    const float sr = static_cast<float>(sampleRate_);
    const float raspAmt = clampf(config_.deRaspAmount, 0.0f, 1.0f);
    const float hissAmt = clampf(config_.hissCutAmount, 0.0f, 1.0f);
    const float liftAmt = clampf(config_.softLiftAmount, 0.0f, 1.0f);

    for (int ch = 0; ch < kMaxChannels; ++ch) {
        ChannelState& s = chState_[ch];

        // 1. Clean high-pass rumble cut (removes mic thumps, breath pops & mud)
        s.rumbleHp.setHighPass(sr, 85.0f + liftAmt * 30.0f, 0.707f);

        // 2. De-Rasp (فلترة النبحة والخشونة الحلقية ~2.1kHz)
        s.deRaspDetect.setBandPass(sr, 2200.0f, 1.6f);
        s.deRaspCut.setPeaking(sr, 2100.0f, 1.8f, -raspAmt * 6.5f);

        // 3. De-Esser detector (فلتر الشخيخ والصفير "س/ش/خ" ~6.2kHz)
        s.deEssDetect.setBandPass(sr, 6200.0f, 1.2f);

        // 4. Anti-fizz / hiss low-pass ceiling (smooths digital grit down from 15kHz -> 7.2kHz)
        float ceilingHz = 15500.0f - hissAmt * 7800.0f;
        ceilingHz = clampf(ceilingHz, 5200.0f, sr * 0.45f);
        s.hissLowPass.setLowPass(sr, ceilingHz, 0.72f);

        // 5. Gentle warmth body compensation when Soft Lift raises voice
        s.warmthShelf.setPeaking(sr, 260.0f, 0.85f, liftAmt * 2.2f);

        // 6. 5-band parametric EQ
        s.eq[0].setLowShelf(sr, kEqFreqs[0], config_.eqBandsDb[0]);
        for (int i = 1; i < kEqBands - 1; ++i) {
            s.eq[i].setPeaking(sr, kEqFreqs[i], kEqQs[i], config_.eqBandsDb[i]);
        }
        s.eq[4].setHighShelf(sr, kEqFreqs[4], config_.eqBandsDb[4]);

        // 7. Formant tilt shelves
        float fm = clampf(config_.formantShift, -1.0f, 1.0f) + liftAmt * 0.25f;
        fm = clampf(fm, -1.0f, 1.0f);
        s.formantLow.setPeaking(sr, 360.0f, 0.85f, -fm * 7.5f);
        s.formantHigh.setPeaking(sr, 2900.0f, 1.0f, fm * 6.5f);

        // 8. Bandpass for Radio / Telephone / Megaphone
        float lo = clampf(config_.bandpassLowHz, 60.0f, 3000.0f);
        float hi = clampf(config_.bandpassHighHz, lo + 200.0f, sr * 0.45f);
        s.bpHighPass.setHighPass(sr, lo, 0.85f);
        s.bpLowPass.setLowPass(sr, hi, 0.85f);

        // 9. High-pass for whisper
        s.whisperHp.setHighPass(sr, 1150.0f, 0.7f);
    }

    filtersDirty_ = false;
}

float VoiceDspEngine::nextNoise() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return (static_cast<float>(x & 0xFFFFu) / 32768.0f) - 1.0f;
}

float VoiceDspEngine::processSample(int ch, float in) {
    ChannelState& s = chState_[ch];
    const float sr = static_cast<float>(sampleRate_);
    const bool polish = (config_.flags & kFlagVocalPolish) != 0;

    // 1. Rumble High-Pass (when Vocal Polish enabled)
    float x = polish ? s.rumbleHp.process(in) : in;

    // 2. Envelope follower
    float absIn = std::fabs(x);
    float envCoeff = (absIn > s.env) ? 0.08f : 0.002f;
    s.env += envCoeff * (absIn - s.env);

    // 3. Noise gate
    if (config_.noiseGateDb > -79.5f) {
        float thresh = dbToLinear(config_.noiseGateDb);
        float target = (s.env >= thresh) ? 1.0f : 0.0f;
        gateGain_ += ((target > gateGain_) ? 0.05f : 0.003f) * (target - gateGain_);
        x *= gateGain_;
    }

    // 4. Silky 3-Head Hann-Windowed Pitch Shifter (Pitch + Gentle Soft Lift!)
    //    Adding a 3rd overlapped tap removes metallic flutter / warble / rasp!
    const float totalSemitones = clampf(
        config_.pitchSemitones + clampf(config_.softLiftAmount, 0.0f, 1.0f) * 3.5f,
        -12.0f, 12.0f
    );
    if (std::fabs(totalSemitones) > 0.04f && !s.pitchBuf.empty()) {
        const int bufSize = static_cast<int>(s.pitchBuf.size());
        // Slightly shorter grain for crisp consonants, longer (~58ms) for gentle human voice lift
        const int grainMs = (std::fabs(totalSemitones) <= 4.5f) ? 58 : 44;
        const float grainLen = static_cast<float>(
            std::min(bufSize - 64, std::max(768, (sampleRate_ * grainMs) / 1000))
        );
        const float pitchRatio = std::pow(2.0f, totalSemitones / 12.0f);
        const float phaseStep = (1.0f - pitchRatio) / grainLen;

        s.pitchBuf[s.pitchWriteIdx] = x;

        float ph1 = s.pitchPhase;
        float ph2 = ph1 + (1.0f / 3.0f);
        if (ph2 >= 1.0f) ph2 -= 1.0f;
        float ph3 = ph1 + (2.0f / 3.0f);
        if (ph3 >= 1.0f) ph3 -= 1.0f;

        // 3-head raised-cosine Hann window sum == 1.5 identically -> divide by 1.5 for constant gain!
        float w1 = 0.5f * (1.0f - std::cos(kTwoPi * ph1));
        float w2 = 0.5f * (1.0f - std::cos(kTwoPi * ph2));
        float w3 = 0.5f * (1.0f - std::cos(kTwoPi * ph3));

        float y1 = readLinear(s.pitchBuf, static_cast<float>(s.pitchWriteIdx) - (ph1 * grainLen + 4.0f));
        float y2 = readLinear(s.pitchBuf, static_cast<float>(s.pitchWriteIdx) - (ph2 * grainLen + 4.0f));
        float y3 = readLinear(s.pitchBuf, static_cast<float>(s.pitchWriteIdx) - (ph3 * grainLen + 4.0f));

        x = (y1 * w1 + y2 * w2 + y3 * w3) * 0.6666667f;

        s.pitchPhase += phaseStep;
        if (s.pitchPhase >= 1.0f) s.pitchPhase -= 1.0f;
        if (s.pitchPhase < 0.0f) s.pitchPhase += 1.0f;
        if (++s.pitchWriteIdx >= bufSize) s.pitchWriteIdx = 0;
    }

    // 5. Sub-octave synth blend (Demon / Monster)
    if ((config_.flags & kFlagSubOctave) != 0 && config_.subOctaveMix > 0.01f) {
        if (s.lastSample <= 0.0f && x > 0.0f) {
            s.subOctaveSign = -s.subOctaveSign;
        }
        s.lastSample = x;
        float subRaw = s.subOctaveSign * s.env * 1.4f;
        s.subOctaveLp += 0.08f * (subRaw - s.subOctaveLp);
        float mix = clampf(config_.subOctaveMix, 0.0f, 1.0f);
        x = x * (1.0f - mix * 0.4f) + s.subOctaveLp * mix;
    }

    // 6. Whisper breath carrier
    if ((config_.flags & kFlagWhisper) != 0 && config_.whisperMix > 0.01f) {
        float breath = s.whisperHp.process(nextNoise()) * (s.env * 4.5f);
        float mix = clampf(config_.whisperMix, 0.0f, 1.0f);
        x = x * (1.0f - mix) + breath * mix;
    }

    // 7. Gentle warmth restoration + Formant tilt
    if (config_.softLiftAmount > 0.02f) {
        x = s.warmthShelf.process(x);
    }
    if (std::fabs(config_.formantShift) > 0.02f || config_.softLiftAmount > 0.02f) {
        x = s.formantLow.process(x);
        x = s.formantHigh.process(x);
    }

    // 8. 5-Band Parametric EQ
    for (int i = 0; i < kEqBands; ++i) {
        if (std::fabs(config_.eqBandsDb[i]) > 0.05f) {
            x = s.eq[i].process(x);
        }
    }

    // 9. Ring modulator (Robot / Alien)
    if (config_.robotFreqHz > 5.0f && config_.robotMix > 0.01f) {
        float mod = std::sin(kTwoPi * s.robotPhase);
        s.robotPhase += config_.robotFreqHz / sr;
        if (s.robotPhase >= 1.0f) s.robotPhase -= 1.0f;
        float mix = clampf(config_.robotMix, 0.0f, 1.0f);
        x = x * (1.0f - mix) + (x * mod * 1.25f) * mix;
    }

    // 10. Tremolo LFO
    if (config_.tremoloRateHz > 0.2f && config_.tremoloDepth > 0.01f) {
        float lfo = 0.5f * (1.0f + std::sin(kTwoPi * s.tremoloPhase));
        s.tremoloPhase += config_.tremoloRateHz / sr;
        if (s.tremoloPhase >= 1.0f) s.tremoloPhase -= 1.0f;
        float depth = clampf(config_.tremoloDepth, 0.0f, 1.0f);
        x *= (1.0f - depth * (1.0f - lfo));
    }

    // 11. Soft saturation / drive
    if (config_.drive > 0.01f) {
        float d = 1.0f + clampf(config_.drive, 0.0f, 1.0f) * 8.0f;
        x = std::tanh(x * d) / std::tanh(d);
    }

    // 12. Bitcrusher / Lo-Fi
    if (config_.bitcrushBits < 15.5f || config_.bitcrushDownsample > 1.5f) {
        int ds = std::max(1, static_cast<int>(config_.bitcrushDownsample));
        if (s.holdCounter++ >= ds) {
            s.holdCounter = 0;
            float bits = clampf(config_.bitcrushBits, 3.0f, 16.0f);
            float steps = std::pow(2.0f, bits - 1.0f);
            s.holdSample = std::round(x * steps) / steps;
        }
        x = s.holdSample;
    }

    // 13. Bandpass filter (Radio / Telephone / Megaphone)
    if ((config_.flags & kFlagBandpass) != 0) {
        x = s.bpHighPass.process(x);
        x = s.bpLowPass.process(x);
    }

    // 14. DE-RASP (فلترة النبحة والخشونة الحلقية ~2.2kHz — static + dynamic ducking)
    const float deRaspAmt = clampf(config_.deRaspAmount, 0.0f, 1.0f);
    if (deRaspAmt > 0.02f && (config_.flags & kFlagBandpass) == 0) {
        float raspBand = s.deRaspDetect.process(x);
        float absRasp = std::fabs(raspBand);
        s.raspEnv += ((absRasp > s.raspEnv) ? 0.06f : 0.004f) * (absRasp - s.raspEnv);
        // Duck proportionally when throat harshness spikes above normal voice body
        float ratio = (s.env > 0.008f) ? (s.raspEnv / s.env) : 0.0f;
        float targetGain = 1.0f;
        if (ratio > 0.28f) {
            targetGain = clampf(1.0f - (ratio - 0.28f) * deRaspAmt * 1.6f, 0.42f, 1.0f);
        }
        s.deRaspGain += ((targetGain < s.deRaspGain) ? 0.08f : 0.008f) * (targetGain - s.deRaspGain);
        x = s.deRaspCut.process(x);
        x = x - raspBand * (1.0f - s.deRaspGain) * 0.65f;
    }

    // 15. DE-ESSER / ANTI-HISS (فلتر الشخيخ والصفير "س/ش/خ" ~6.2kHz)
    const float deEssAmt = clampf(config_.deEssAmount, 0.0f, 1.0f);
    if (deEssAmt > 0.02f && (config_.flags & kFlagWhisper) == 0) {
        float sibBand = s.deEssDetect.process(x);
        float absSib = std::fabs(sibBand);
        s.sibEnv += ((absSib > s.sibEnv) ? 0.14f : 0.008f) * (absSib - s.sibEnv);
        float ratio = (s.env > 0.005f) ? (s.sibEnv / s.env) : 0.0f;
        float targetGain = 1.0f;
        if (ratio > 0.20f) {
            targetGain = clampf(1.0f - (ratio - 0.20f) * deEssAmt * 2.1f, 0.20f, 1.0f);
        }
        s.deEssGain += ((targetGain < s.deEssGain) ? 0.18f : 0.015f) * (targetGain - s.deEssGain);
        x = x - sibBand * (1.0f - s.deEssGain);
    }

    // 16. Anti-fizz / hiss low-pass ceiling
    if (config_.hissCutAmount > 0.03f && (config_.flags & kFlagWhisper) == 0) {
        x = s.hissLowPass.process(x);
    }

    // 17. Chorus / Alien doubler
    if (config_.chorusDepthMs > 0.2f && config_.chorusMix > 0.01f && !s.chorusBuf.empty()) {
        const int cSize = static_cast<int>(s.chorusBuf.size());
        s.chorusBuf[s.chorusWriteIdx] = x;

        float lfo = 0.5f * (1.0f + std::sin(kTwoPi * s.chorusPhase));
        s.chorusPhase += clampf(config_.chorusRateHz, 0.1f, 12.0f) / sr;
        if (s.chorusPhase >= 1.0f) s.chorusPhase -= 1.0f;

        float delaySamples = (4.0f + lfo * clampf(config_.chorusDepthMs, 0.5f, 18.0f)) * sr * 0.001f;
        delaySamples = clampf(delaySamples, 1.0f, static_cast<float>(cSize - 2));
        float wet = readLinear(s.chorusBuf, static_cast<float>(s.chorusWriteIdx) - delaySamples);
        float mix = clampf(config_.chorusMix, 0.0f, 1.0f);
        x = x * (1.0f - mix * 0.5f) + wet * mix * 0.7f;

        if (++s.chorusWriteIdx >= cSize) s.chorusWriteIdx = 0;
    }

    // 18. Echo / Cave Delay
    if (config_.echoDelayMs > 10.0f && config_.echoMix > 0.01f && !s.echoBuf.empty()) {
        const int eSize = static_cast<int>(s.echoBuf.size());
        float delaySamples = clampf(config_.echoDelayMs * sr * 0.001f, 16.0f, static_cast<float>(eSize - 2));
        float delayed = readLinear(s.echoBuf, static_cast<float>(s.echoWriteIdx) - delaySamples);
        float fb = clampf(config_.echoFeedback, 0.0f, 0.78f);
        s.echoBuf[s.echoWriteIdx] = softLimit(x + delayed * fb);
        float mix = clampf(config_.echoMix, 0.0f, 1.0f);
        x = x * (1.0f - mix * 0.25f) + delayed * mix;
        if (++s.echoWriteIdx >= eSize) s.echoWriteIdx = 0;
    }

    // 19. Subtle Vocal Compressor (gives polished, shaped broadcast presence!)
    if (polish) {
        float peak = std::fabs(x);
        float targetComp = (peak > 0.35f) ? (0.35f + (peak - 0.35f) * 0.42f) / peak : 1.0f;
        s.compGain += ((targetComp < s.compGain) ? 0.09f : 0.005f) * (targetComp - s.compGain);
        x *= s.compGain * 1.18f;
    }

    // 20. Output gain + warm soft limiter
    x *= dbToLinear(clampf(config_.gainDb, -18.0f, 18.0f));
    return clampf(softLimit(x), -1.0f, 1.0f);
}

void VoiceDspEngine::processFloat32(float* buffer, int frameCount, int channels) {
    if (!buffer || frameCount <= 0 || channels <= 0) return;

    if ((config_.flags & kFlagMuteMic) != 0) {
        std::memset(buffer, 0, static_cast<size_t>(frameCount) * channels * sizeof(float));
        return;
    }
    if ((config_.flags & kFlagEnabled) == 0) return;

    if (!prepared_) prepare(sampleRate_, channels);
    updateFilters();

    const float wet = clampf(config_.wetMix, 0.0f, 1.0f);
    const float dry = 1.0f - wet;

    for (int f = 0; f < frameCount; ++f) {
        for (int c = 0; c < channels; ++c) {
            int idx = f * channels + c;
            int stCh = (c < kMaxChannels) ? c : (kMaxChannels - 1);
            float in = buffer[idx];
            if (!std::isfinite(in)) in = 0.0f;
            float out = processSample(stCh, in);
            if (!std::isfinite(out)) out = 0.0f;
            buffer[idx] = out * wet + in * dry;
        }
    }
}

void VoiceDspEngine::processPcm16(int16_t* buffer, int frameCount, int channels) {
    if (!buffer || frameCount <= 0 || channels <= 0) return;

    if ((config_.flags & kFlagMuteMic) != 0) {
        std::memset(buffer, 0, static_cast<size_t>(frameCount) * channels * sizeof(int16_t));
        return;
    }
    if ((config_.flags & kFlagEnabled) == 0) return;

    if (!prepared_) prepare(sampleRate_, channels);
    updateFilters();

    const float wet = clampf(config_.wetMix, 0.0f, 1.0f);
    const float dry = 1.0f - wet;
    constexpr float kInv32768 = 1.0f / 32768.0f;

    for (int f = 0; f < frameCount; ++f) {
        for (int c = 0; c < channels; ++c) {
            int idx = f * channels + c;
            int stCh = (c < kMaxChannels) ? c : (kMaxChannels - 1);
            float in = static_cast<float>(buffer[idx]) * kInv32768;
            float out = processSample(stCh, in);
            if (!std::isfinite(out)) out = 0.0f;
            float mixed = clampf(out * wet + in * dry, -1.0f, 1.0f);
            buffer[idx] = static_cast<int16_t>(std::lrintf(mixed * 32767.0f));
        }
    }
}

void VoiceDspEngine::processPcm8(uint8_t* buffer, int frameCount, int channels) {
    if (!buffer || frameCount <= 0 || channels <= 0) return;

    if ((config_.flags & kFlagMuteMic) != 0) {
        std::memset(buffer, 128, static_cast<size_t>(frameCount) * channels);
        return;
    }
    if ((config_.flags & kFlagEnabled) == 0) return;

    if (!prepared_) prepare(sampleRate_, channels);
    updateFilters();

    const float wet = clampf(config_.wetMix, 0.0f, 1.0f);
    const float dry = 1.0f - wet;

    for (int f = 0; f < frameCount; ++f) {
        for (int c = 0; c < channels; ++c) {
            int idx = f * channels + c;
            int stCh = (c < kMaxChannels) ? c : (kMaxChannels - 1);
            float in = (static_cast<float>(buffer[idx]) - 128.0f) / 128.0f;
            float out = processSample(stCh, in);
            if (!std::isfinite(out)) out = 0.0f;
            float mixed = clampf(out * wet + in * dry, -1.0f, 1.0f);
            buffer[idx] = static_cast<uint8_t>(clampf(std::lrintf(mixed * 127.0f + 128.0f), 0.0f, 255.0f));
        }
    }
}

void VoiceDspEngine::applyPreset(VoiceConfigPacket& p, PresetId preset) {
    uint32_t keepFlags = p.flags & (kFlagEnabled | kFlagZeroLeak | kFlagMuteMic);
    p.flags = keepFlags | kFlagVocalPolish;
    p.presetId = static_cast<uint32_t>(preset);
    p.pitchSemitones = 0.0f;
    p.formantShift = 0.0f;
    for (float& b : p.eqBandsDb) b = 0.0f;
    p.robotFreqHz = 0.0f;
    p.robotMix = 0.0f;
    p.echoDelayMs = 0.0f;
    p.echoFeedback = 0.0f;
    p.echoMix = 0.0f;
    p.chorusDepthMs = 0.0f;
    p.chorusRateHz = 1.5f;
    p.chorusMix = 0.0f;
    p.tremoloRateHz = 0.0f;
    p.tremoloDepth = 0.0f;
    p.drive = 0.0f;
    p.bitcrushBits = 16.0f;
    p.bitcrushDownsample = 1.0f;
    p.bandpassLowHz = 300.0f;
    p.bandpassHighHz = 3400.0f;
    p.whisperMix = 0.0f;
    p.subOctaveMix = 0.0f;
    p.gainDb = 0.0f;
    p.wetMix = 1.0f;
    p.softLiftAmount = 0.0f;
    p.deRaspAmount = 0.35f;
    p.deEssAmount = 0.40f;
    p.hissCutAmount = 0.25f;

    switch (preset) {
        case PresetId::NORMAL:
            p.deRaspAmount = 0.25f;
            p.deEssAmount = 0.30f;
            p.hissCutAmount = 0.20f;
            break;
        case PresetId::SOFT_LIFT:
            // ترفيع صوت ناعم وطبيعي مع فلترة قوية للنبحة والشخيخ
            p.softLiftAmount = 0.52f; // ~ +1.8 st silky lift
            p.formantShift = 0.20f;
            p.eqBandsDb[0] = -2.0f;
            p.eqBandsDb[1] = 1.2f;
            p.eqBandsDb[3] = 1.5f;
            p.eqBandsDb[4] = -1.5f;
            p.deRaspAmount = 0.78f;
            p.deEssAmount = 0.82f;
            p.hissCutAmount = 0.58f;
            p.gainDb = 1.2f;
            break;
        case PresetId::BRIGHT_CLEAN:
            p.softLiftAmount = 0.85f; // ~ +3.0 st crisp clear voice
            p.formantShift = 0.35f;
            p.eqBandsDb[0] = -3.0f;
            p.eqBandsDb[1] = 0.8f;
            p.eqBandsDb[3] = 2.0f;
            p.eqBandsDb[4] = -1.0f;
            p.deRaspAmount = 0.80f;
            p.deEssAmount = 0.85f;
            p.hissCutAmount = 0.52f;
            p.gainDb = 1.5f;
            break;
        case PresetId::FEMALE:
            p.pitchSemitones = 3.8f;
            p.softLiftAmount = 0.22f; // smooth blend total ~ +4.55 st
            p.formantShift = 0.55f;
            p.eqBandsDb[0] = -4.0f;
            p.eqBandsDb[1] = -0.8f;
            p.eqBandsDb[3] = 2.2f;
            p.eqBandsDb[4] = -0.5f;
            p.deRaspAmount = 0.82f;
            p.deEssAmount = 0.88f;
            p.hissCutAmount = 0.60f;
            p.gainDb = 1.5f;
            break;
        case PresetId::BROADCAST:
            p.pitchSemitones = -1.2f;
            p.formantShift = -0.25f;
            p.eqBandsDb[0] = 3.5f;
            p.eqBandsDb[1] = 2.5f;
            p.eqBandsDb[2] = -1.0f;
            p.eqBandsDb[3] = 2.0f;
            p.eqBandsDb[4] = 1.0f;
            p.deRaspAmount = 0.60f;
            p.deEssAmount = 0.72f;
            p.hissCutAmount = 0.35f;
            p.gainDb = 1.2f;
            break;
        case PresetId::DEEP:
            p.pitchSemitones = -4.2f;
            p.formantShift = -0.55f;
            p.eqBandsDb[0] = 4.0f;
            p.eqBandsDb[1] = 3.2f;
            p.eqBandsDb[4] = -2.0f;
            p.deRaspAmount = 0.45f;
            p.deEssAmount = 0.55f;
            p.hissCutAmount = 0.40f;
            p.gainDb = 1.5f;
            break;
        case PresetId::YOUTHFUL:
            p.pitchSemitones = 1.5f;
            p.softLiftAmount = 0.35f;
            p.formantShift = 0.32f;
            p.eqBandsDb[0] = -2.5f;
            p.eqBandsDb[3] = 1.8f;
            p.deRaspAmount = 0.72f;
            p.deEssAmount = 0.78f;
            p.hissCutAmount = 0.50f;
            p.gainDb = 1.0f;
            break;
        case PresetId::CHIPMUNK:
            p.pitchSemitones = 8.2f;
            p.formantShift = 0.75f;
            p.eqBandsDb[0] = -4.5f;
            p.eqBandsDb[3] = 2.8f;
            p.deRaspAmount = 0.65f;
            p.deEssAmount = 0.75f;
            p.hissCutAmount = 0.55f;
            p.gainDb = 1.5f;
            break;
        case PresetId::HELIUM:
            p.pitchSemitones = 11.0f;
            p.formantShift = 0.88f;
            p.eqBandsDb[0] = -6.0f;
            p.eqBandsDb[3] = 3.2f;
            p.deRaspAmount = 0.60f;
            p.deEssAmount = 0.78f;
            p.hissCutAmount = 0.55f;
            p.gainDb = 2.0f;
            break;
        case PresetId::ROBOT:
            p.pitchSemitones = -1.0f;
            p.robotFreqHz = 85.0f;
            p.robotMix = 0.85f;
            p.bitcrushBits = 9.0f;
            p.eqBandsDb[2] = 3.0f;
            p.deRaspAmount = 0.15f;
            p.deEssAmount = 0.20f;
            p.hissCutAmount = 0.25f;
            p.gainDb = 2.0f;
            break;
        case PresetId::DEMON:
            p.pitchSemitones = -6.5f;
            p.formantShift = -0.8f;
            p.flags |= kFlagSubOctave;
            p.subOctaveMix = 0.45f;
            p.drive = 0.25f;
            p.echoDelayMs = 130.0f;
            p.echoFeedback = 0.35f;
            p.echoMix = 0.32f;
            p.eqBandsDb[0] = 5.0f;
            p.eqBandsDb[1] = 3.0f;
            p.deRaspAmount = 0.25f;
            p.deEssAmount = 0.45f;
            p.gainDb = 1.0f;
            break;
        case PresetId::ALIEN:
            p.pitchSemitones = 2.0f;
            p.robotFreqHz = 145.0f;
            p.robotMix = 0.55f;
            p.chorusDepthMs = 9.0f;
            p.chorusRateHz = 3.2f;
            p.chorusMix = 0.65f;
            p.tremoloRateHz = 6.5f;
            p.tremoloDepth = 0.35f;
            p.deEssAmount = 0.30f;
            p.gainDb = 2.0f;
            break;
        case PresetId::WHISPER:
            p.flags |= kFlagWhisper;
            p.whisperMix = 0.88f;
            p.eqBandsDb[0] = -8.0f;
            p.eqBandsDb[1] = -4.0f;
            p.eqBandsDb[3] = 4.0f;
            p.eqBandsDb[4] = 3.5f;
            p.deRaspAmount = 0.35f;
            p.deEssAmount = 0.15f;
            p.hissCutAmount = 0.20f;
            p.gainDb = 3.0f;
            break;
        case PresetId::RADIO:
            p.flags |= kFlagBandpass;
            p.bandpassLowHz = 420.0f;
            p.bandpassHighHz = 2800.0f;
            p.drive = 0.40f;
            p.bitcrushBits = 11.0f;
            p.eqBandsDb[2] = 4.0f;
            p.gainDb = 2.8f;
            break;
        case PresetId::TELEPHONE:
            p.flags |= kFlagBandpass;
            p.bandpassLowHz = 320.0f;
            p.bandpassHighHz = 3200.0f;
            p.drive = 0.16f;
            p.gainDb = 2.5f;
            break;
        case PresetId::MEGAPHONE:
            p.flags |= kFlagBandpass;
            p.bandpassLowHz = 550.0f;
            p.bandpassHighHz = 3800.0f;
            p.drive = 0.58f;
            p.echoDelayMs = 95.0f;
            p.echoFeedback = 0.22f;
            p.echoMix = 0.2f;
            p.eqBandsDb[2] = 5.0f;
            p.gainDb = 2.0f;
            break;
        case PresetId::CAVE:
            p.pitchSemitones = -1.5f;
            p.echoDelayMs = 260.0f;
            p.echoFeedback = 0.58f;
            p.echoMix = 0.48f;
            p.eqBandsDb[1] = 2.0f;
            p.eqBandsDb[4] = -2.5f;
            p.deEssAmount = 0.55f;
            break;
        case PresetId::EIGHT_BIT:
            p.bitcrushBits = 5.5f;
            p.bitcrushDownsample = 4.0f;
            p.drive = 0.2f;
            p.eqBandsDb[2] = 2.5f;
            p.deRaspAmount = 0.0f;
            p.deEssAmount = 0.0f;
            p.hissCutAmount = 0.0f;
            p.gainDb = 2.0f;
            break;
        case PresetId::CUSTOM:
            break;
    }

    finalizeConfig(p);
}

} // namespace voiceforge
