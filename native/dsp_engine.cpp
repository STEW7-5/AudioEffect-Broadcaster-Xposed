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
    if (!std::isfinite(v)) return lo;
    return (v < lo) ? lo : (v > hi ? hi : v);
}

inline float dbToLinear(float db) {
    return std::pow(10.0f, db * 0.05f);
}

inline float timeCoeff(float sr, float ms) {
    return 1.0f - std::exp(-1.0f / (std::max(1.0f, sr) * std::max(0.05f, ms) * 0.001f));
}

inline float readLinear(const std::vector<float>& buf, float index) {
    const int size = static_cast<int>(buf.size());
    if (size <= 0) return 0.0f;
    while (index < 0.0f) index += static_cast<float>(size);
    while (index >= static_cast<float>(size)) index -= static_cast<float>(size);
    int i0 = static_cast<int>(index);
    int i1 = (i0 + 1 >= size) ? 0 : (i0 + 1);
    float frac = index - static_cast<float>(i0);
    return buf[i0] + frac * (buf[i1] - buf[i0]);
}

// 4-point Catmull-Rom cubic interpolation for cleaner, fizz-free pitch shifting
inline float readCubic(const std::vector<float>& buf, float index) {
    const int size = static_cast<int>(buf.size());
    if (size <= 4) return readLinear(buf, index);
    while (index < 0.0f) index += static_cast<float>(size);
    while (index >= static_cast<float>(size)) index -= static_cast<float>(size);
    int i1 = static_cast<int>(index);
    float t = index - static_cast<float>(i1);
    int i0 = (i1 == 0) ? (size - 1) : (i1 - 1);
    int i2 = (i1 + 1 >= size) ? (i1 + 1 - size) : (i1 + 1);
    int i3 = (i1 + 2 >= size) ? (i1 + 2 - size) : (i1 + 2);

    float y0 = buf[i0];
    float y1 = buf[i1];
    float y2 = buf[i2];
    float y3 = buf[i3];

    float c0 = y1;
    float c1 = 0.5f * (y2 - y0);
    float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

// C1-continuous soft-knee limiter (zero step discontinuity, eliminates digital crackling!)
inline float softLimit(float x) {
    constexpr float kThresh = 0.85f;
    constexpr float kHead = 0.15f;
    if (!std::isfinite(x)) return 0.0f;
    if (x > kThresh) return kThresh + kHead * std::tanh((x - kThresh) / kHead);
    if (x < -kThresh) return -kThresh + kHead * std::tanh((x + kThresh) / kHead);
    return x;
}

} // namespace

void BiquadState::setPeaking(float sampleRate, float freq, float q, float gainDb) {
    freq = clampf(freq, 20.0f, sampleRate * 0.45f);
    q = clampf(q, 0.1f, 12.0f);
    gainDb = clampf(gainDb, -24.0f, 24.0f);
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
    gainDb = clampf(gainDb, -24.0f, 24.0f);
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
    gainDb = clampf(gainDb, -24.0f, 24.0f);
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
    prePitchLp.reset();
    deRaspDetect.reset();
    deRaspCut.reset();
    deEssDetect.reset();
    hissNotch9k.reset();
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
    pitchEnv = 0.0f;
    postEnv = 0.0f;
    raspEnv = 0.0f;
    sibEnv = 0.0f;
    gateGain = 1.0f;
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

void VoiceDspEngine::updateTimeConstants() {
    const float sr = static_cast<float>(sampleRate_);
    envAtk_     = timeCoeff(sr, 5.0f);
    envRel_     = timeCoeff(sr, 60.0f);
    gateAtk_    = timeCoeff(sr, 4.0f);
    gateRel_    = timeCoeff(sr, 80.0f);
    raspAtk_    = timeCoeff(sr, 4.0f);
    raspRel_    = timeCoeff(sr, 45.0f);
    deRaspAtk_  = timeCoeff(sr, 3.0f);
    deRaspRel_  = timeCoeff(sr, 60.0f);
    sibAtk_     = timeCoeff(sr, 1.5f);
    sibRel_     = timeCoeff(sr, 30.0f);
    deEssAtk_   = timeCoeff(sr, 1.2f);
    deEssRel_   = timeCoeff(sr, 45.0f);
    compAtk_    = timeCoeff(sr, 8.0f);
    compRel_    = timeCoeff(sr, 120.0f);
    subLpAlpha_ = clampf(1.0f - std::exp(-kTwoPi * 220.0f / sr), 0.001f, 0.5f);
}

void VoiceDspEngine::prepare(int sampleRate, int channels) {
    sampleRate = (sampleRate >= 8000 && sampleRate <= 192000) ? sampleRate : 48000;
    channels = (channels >= 1) ? std::min(channels, kMaxChannels) : 1;

    if (prepared_ && sampleRate_ == sampleRate && channels_ == channels &&
        static_cast<int>(chState_.size()) == channels) {
        return;
    }

    sampleRate_ = sampleRate;
    channels_ = channels;
    chState_.resize(static_cast<size_t>(channels_));

    const int pitchSize = std::max(512, (sampleRate_ * 95) / 1000);
    const int echoSize = std::max(2048, (sampleRate_ * 550) / 1000);
    const int chorusSize = std::max(512, (sampleRate_ * 45) / 1000);

    for (auto& st : chState_) {
        st.pitchBuf.assign(pitchSize, 0.0f);
        st.echoBuf.assign(echoSize, 0.0f);
        st.chorusBuf.assign(chorusSize, 0.0f);
        st.resetStates();
    }

    updateTimeConstants();
    prepared_ = true;
    filtersDirty_ = true;
    updateFilters();
}

void VoiceDspEngine::setConfig(const VoiceConfigPacket& config) {
    if (!isConfigValid(config)) {
        // Fail-closed: immediately mute rather than keeping stale/corrupt config active
        config_.flags = (config_.flags & ~kFlagEnabled) | kFlagZeroLeak | kFlagMuteMic;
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

    // Nyquist-safe hiss ceiling preserving 2.5-5kHz air; paired with 9.4kHz notch on >=24kHz
    const float maxCeilHz = std::min(15500.0f, sr * 0.45f);
    const float minCeilHz = std::min(6200.0f, sr * 0.30f);
    const float ceilingHz = clampf(maxCeilHz - hissAmt * (maxCeilHz - minCeilHz), 2800.0f, sr * 0.45f);

    // Anti-alias pre-pitch low-pass when shifting up on narrow/wideband streams (e.g. 16kHz Meet)
    const float totalSemi = clampf(
        config_.pitchSemitones + liftAmt * 3.5f, -24.0f, 24.0f
    );
    const float pitchRatio = std::pow(2.0f, totalSemi / 12.0f);
    const float preLpHz = clampf((sr * 0.46f) / std::max(1.0f, pitchRatio), 2400.0f, sr * 0.44f);

    // De-Esser band center (narrower Q=2.0 avoids fighting boosted 3.5kHz presence)
    const float sibFreqHz = std::min(6200.0f, sr * 0.32f);

    // Stronger chest-bass HPF when shifting strongly upward (removes lingering male rumble!)
    const float fmRaw = clampf(config_.formantShift + liftAmt * 0.20f, -1.0f, 1.0f);
    float rumbleHz = 85.0f + liftAmt * 30.0f;
    if (totalSemi > 8.0f) {
        rumbleHz += clampf((totalSemi - 8.0f) * 14.0f, 0.0f, 180.0f);
    }

    for (auto& s : chState_) {
        s.rumbleHp.setHighPass(sr, clampf(rumbleHz, 80.0f, 320.0f), 0.707f);
        s.prePitchLp.setLowPass(sr, preLpHz, 0.707f);

        // Softer static dip (-3.0 dB max) so dynamic ducking tames spikes without hollowing speech
        s.deRaspCut.setPeaking(sr, 2100.0f, 1.6f, -raspAmt * 3.0f);
        s.deRaspDetect.setBandPass(sr, 2200.0f, 1.6f);

        s.deEssDetect.setBandPass(sr, sibFreqHz, 2.0f);
        s.hissNotch9k.setPeaking(sr, 9400.0f, 2.2f, -hissAmt * 12.0f);
        s.hissLowPass.setLowPass(sr, ceilingHz, 0.72f);

        // Gentle warmth body compensation when Soft Lift raises voice
        s.warmthShelf.setPeaking(sr, 280.0f, 0.85f, liftAmt * 1.4f);

        // 5-band parametric EQ (clamped safely below Nyquist at 16kHz)
        s.eq[0].setLowShelf(sr, kEqFreqs[0], config_.eqBandsDb[0]);
        for (int i = 1; i < kEqBands - 1; ++i) {
            s.eq[i].setPeaking(sr, std::min(kEqFreqs[i], sr * 0.38f), kEqQs[i], config_.eqBandsDb[i]);
        }
        s.eq[4].setHighShelf(sr, std::min(kEqFreqs[4], sr * 0.38f), config_.eqBandsDb[4]);

        // Stronger vocal-tract formant tilt so female/chipmunk timbre transforms unmistakably
        s.formantLow.setPeaking(sr, 340.0f, 0.80f, -fmRaw * 8.5f);
        s.formantHigh.setPeaking(sr, std::min(2750.0f, sr * 0.36f), 0.95f, fmRaw * 5.6f);

        // Bandpass for Radio / Telephone / Megaphone
        float lo = clampf(config_.bandpassLowHz, 60.0f, 3000.0f);
        float hi = clampf(config_.bandpassHighHz, lo + 200.0f, sr * 0.45f);
        s.bpHighPass.setHighPass(sr, lo, 0.85f);
        s.bpLowPass.setLowPass(sr, hi, 0.85f);

        // High-pass for whisper
        s.whisperHp.setHighPass(sr, std::min(1150.0f, sr * 0.32f), 0.7f);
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

float VoiceDspEngine::processSample(int ch, float in, float& alignedDryOut) {
    ChannelState& s = chState_[ch];
    const float sr = static_cast<float>(sampleRate_);
    const bool polish = (config_.flags & kFlagVocalPolish) != 0;

    // 1. Rumble High-Pass
    float x = polish ? s.rumbleHp.process(in) : in;

    // 1b. Pre-pitch 9.4kHz hiss notch (>=24kHz) so mic self-noise peak is cut BEFORE pitch-shifting
    if (config_.hissCutAmount > 0.03f && sampleRate_ >= 24000 && (config_.flags & kFlagWhisper) == 0) {
        x = s.hissNotch9k.process(x);
    }

    // 2. Pre-FX envelope (for noise gate)
    float absIn = std::fabs(x);
    s.env += ((absIn > s.env) ? envAtk_ : envRel_) * (absIn - s.env);
    if (s.env < 1e-18f) s.env = 0.0f;

    // 3. Per-channel Noise Gate
    if (config_.noiseGateDb > -79.5f) {
        float thresh = dbToLinear(clampf(config_.noiseGateDb, -80.0f, 0.0f));
        float target = (s.env >= thresh) ? 1.0f : 0.0f;
        s.gateGain += ((target > s.gateGain) ? gateAtk_ : gateRel_) * (target - s.gateGain);
        if (s.gateGain < 1e-18f) s.gateGain = 0.0f;
        x *= s.gateGain;
    }

    // 4. Smooth 3-Head Cubic-Interpolated Hann Pitch Shifter (2 FULL OCTAVES: -24..+24 st!)
    alignedDryOut = in;
    const float totalSemitones = clampf(
        config_.pitchSemitones + clampf(config_.softLiftAmount, 0.0f, 1.0f) * 3.5f,
        -24.0f, 24.0f
    );
    if (std::fabs(totalSemitones) > 0.04f && !s.pitchBuf.empty()) {
        const int bufSize = static_cast<int>(s.pitchBuf.size());
        // Smooth 42ms grain for natural female; snappy 30ms grain for cartoon Chipmunk/Helium!
        const int grainMs = (totalSemitones >= 15.0f) ? 30 : 42;
        const float grainLen = static_cast<float>(
            std::min(bufSize - 8, std::max(160, (sampleRate_ * grainMs) / 1000))
        );
        const float pitchRatio = std::pow(2.0f, totalSemitones / 12.0f);
        const float phaseStep = (1.0f - pitchRatio) / grainLen;

        // Prevent aliasing fold-down on wideband (16kHz) upward pitch shifts
        if (sampleRate_ <= 24000 && pitchRatio > 1.05f) {
            x = s.prePitchLp.process(x);
        }

        s.pitchBuf[s.pitchWriteIdx] = x;

        // Time-align dry path with shifter's center latency (+4 cubic offset) to prevent comb-filtering
        alignedDryOut = readLinear(s.pitchBuf, static_cast<float>(s.pitchWriteIdx) - (grainLen * 0.5f + 4.0f));

        float ph1 = s.pitchPhase;
        float ph2 = ph1 + (1.0f / 3.0f);
        if (ph2 >= 1.0f) ph2 -= 1.0f;
        float ph3 = ph1 + (2.0f / 3.0f);
        if (ph3 >= 1.0f) ph3 -= 1.0f;

        float w1 = 0.5f * (1.0f - std::cos(kTwoPi * ph1));
        float w2 = 0.5f * (1.0f - std::cos(kTwoPi * ph2));
        float w3 = 0.5f * (1.0f - std::cos(kTwoPi * ph3));

        float y1 = readCubic(s.pitchBuf, static_cast<float>(s.pitchWriteIdx) - (ph1 * grainLen + 4.0f));
        float y2 = readCubic(s.pitchBuf, static_cast<float>(s.pitchWriteIdx) - (ph2 * grainLen + 4.0f));
        float y3 = readCubic(s.pitchBuf, static_cast<float>(s.pitchWriteIdx) - (ph3 * grainLen + 4.0f));

        // 0.88 makeup compensates RMS loss of incoherent 3-head Hann summation
        x = (y1 * w1 + y2 * w2 + y3 * w3) * 0.88f;

        s.pitchPhase += phaseStep;
        if (s.pitchPhase >= 1.0f) s.pitchPhase -= 1.0f;
        if (s.pitchPhase < 0.0f) s.pitchPhase += 1.0f;
        if (++s.pitchWriteIdx >= bufSize) s.pitchWriteIdx = 0;
    }

    // Post-pitch envelope (strictly for Sub-Octave & Whisper — separate from De-Rasp/De-Esser!)
    float absPitch = std::fabs(x);
    s.pitchEnv += ((absPitch > s.pitchEnv) ? envAtk_ : envRel_) * (absPitch - s.pitchEnv);
    if (s.pitchEnv < 1e-18f) s.pitchEnv = 0.0f;

    // 5. Sub-octave synth blend (with hysteresis so silence noise doesn't flip sign)
    if ((config_.flags & kFlagSubOctave) != 0 && config_.subOctaveMix > 0.01f) {
        if (s.lastSample <= 0.0f && x > 0.002f) {
            s.subOctaveSign = -s.subOctaveSign;
        }
        s.lastSample = x;
        float subRaw = s.subOctaveSign * s.pitchEnv * 1.4f;
        s.subOctaveLp += subLpAlpha_ * (subRaw - s.subOctaveLp);
        if (std::fabs(s.subOctaveLp) < 1e-18f) s.subOctaveLp = 0.0f;
        float mix = clampf(config_.subOctaveMix, 0.0f, 1.0f);
        x = x * (1.0f - mix * 0.4f) + s.subOctaveLp * mix;
    }

    // 6. Whisper breath carrier
    if ((config_.flags & kFlagWhisper) != 0 && config_.whisperMix > 0.01f) {
        float breath = s.whisperHp.process(nextNoise()) * (s.pitchEnv * 4.5f);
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
        float modFreq = clampf(config_.robotFreqHz, 20.0f, std::min(400.0f, sr * 0.45f));
        float mod = std::sin(kTwoPi * s.robotPhase);
        s.robotPhase += modFreq / sr;
        s.robotPhase -= std::floor(s.robotPhase);
        float mix = clampf(config_.robotMix, 0.0f, 1.0f);
        x = x * (1.0f - mix) + (x * mod * 1.25f) * mix;
    }

    // 10. Tremolo LFO
    if (config_.tremoloRateHz > 0.2f && config_.tremoloDepth > 0.01f) {
        float tremFreq = clampf(config_.tremoloRateHz, 0.2f, 30.0f);
        float lfo = 0.5f * (1.0f + std::sin(kTwoPi * s.tremoloPhase));
        s.tremoloPhase += tremFreq / sr;
        s.tremoloPhase -= std::floor(s.tremoloPhase);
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
        int ds = static_cast<int>(clampf(config_.bitcrushDownsample, 1.0f, 16.0f));
        if (++s.holdCounter >= ds) {
            s.holdCounter = 0;
            float bits = clampf(config_.bitcrushBits, 3.0f, 16.0f);
            float steps = std::pow(2.0f, bits - 1.0f);
            if (std::isfinite(x) && std::isfinite(steps) && steps > 0.0f) {
                s.holdSample = std::round(x * steps) / steps;
            } else {
                s.holdSample = 0.0f;
            }
        }
        x = s.holdSample;
    }

    // 13. Bandpass filter (Radio / Telephone / Megaphone)
    if ((config_.flags & kFlagBandpass) != 0) {
        x = s.bpHighPass.process(x);
        x = s.bpLowPass.process(x);
    }

    // Update aligned broadband envelope entering De-Rasp & De-Esser
    float absDyn = std::fabs(x);
    s.postEnv += ((absDyn > s.postEnv) ? envAtk_ : envRel_) * (absDyn - s.postEnv);
    if (s.postEnv < 1e-18f) s.postEnv = 0.0f;

    // 14. Phase-aligned DE-RASP (فلترة النبحة والخشونة الحلقية ~2.1-2.2kHz)
    const float deRaspAmt = clampf(config_.deRaspAmount, 0.0f, 1.0f);
    if (deRaspAmt > 0.02f && (config_.flags & kFlagBandpass) == 0) {
        x = s.deRaspCut.process(x);
        float raspBand = s.deRaspDetect.process(x); // phase-aligned with x!
        float absRasp = std::fabs(raspBand);
        s.raspEnv += ((absRasp > s.raspEnv) ? raspAtk_ : raspRel_) * (absRasp - s.raspEnv);
        if (s.raspEnv < 1e-18f) s.raspEnv = 0.0f;
        float ratio = s.raspEnv / (s.postEnv + 0.008f);
        float targetGain = 1.0f;
        if (ratio > 0.28f) {
            targetGain = clampf(1.0f - (ratio - 0.28f) * deRaspAmt * 1.5f, 0.45f, 1.0f);
        }
        s.deRaspGain += ((targetGain < s.deRaspGain) ? deRaspAtk_ : deRaspRel_) * (targetGain - s.deRaspGain);
        x -= raspBand * (1.0f - s.deRaspGain) * 0.55f;
    }

    // 15. Phase-aligned Dynamic DE-ESSER / ANTI-HISS (فلتر الشخيخ والصفير "س/ش/خ")
    // Skip at <=20kHz where hissLowPass already cleans >5.2kHz without fighting speech presence
    const float deEssAmt = clampf(config_.deEssAmount, 0.0f, 1.0f);
    if (deEssAmt > 0.02f && sampleRate_ > 20000 && (config_.flags & kFlagWhisper) == 0) {
        float sibBand = s.deEssDetect.process(x);
        float absSib = std::fabs(sibBand);
        s.sibEnv += ((absSib > s.sibEnv) ? sibAtk_ : sibRel_) * (absSib - s.sibEnv);
        if (s.sibEnv < 1e-18f) s.sibEnv = 0.0f;
        float ratio = s.sibEnv / (s.postEnv + 0.005f);
        float targetGain = 1.0f;
        if (ratio > 0.28f) {
            targetGain = clampf(1.0f - (ratio - 0.28f) * deEssAmt * 1.8f, 0.25f, 1.0f);
        }
        s.deEssGain += ((targetGain < s.deEssGain) ? deEssAtk_ : deEssRel_) * (targetGain - s.deEssGain);
        x -= sibBand * (1.0f - s.deEssGain);
    }

    // 16. Anti-fizz / hiss low-pass ceiling (Nyquist-scaled; 9.4kHz notch runs pre-pitch!)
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
        float fbVal = softLimit(x + delayed * fb);
        s.echoBuf[s.echoWriteIdx] = (std::fabs(fbVal) < 1e-18f) ? 0.0f : fbVal;
        float mix = clampf(config_.echoMix, 0.0f, 1.0f);
        x = x * (1.0f - mix * 0.25f) + delayed * mix;
        if (++s.echoWriteIdx >= eSize) s.echoWriteIdx = 0;
    }

    // 19. Smooth Vocal Compressor (sample-rate scaled 8ms atk / 120ms rel, zero pumping!)
    if (polish) {
        float peak = std::fabs(x);
        float targetComp = (peak > 0.35f) ? (0.35f + (peak - 0.35f) * 0.45f) / peak : 1.0f;
        s.compGain += ((targetComp < s.compGain) ? compAtk_ : compRel_) * (targetComp - s.compGain);
        x *= s.compGain * 1.08f;
    }

    // 20. Output gain + C1-continuous warm soft limiter
    x *= dbToLinear(clampf(config_.gainDb, -18.0f, 18.0f));
    float out = softLimit(x);
    if (!std::isfinite(out)) {
        s.resetStates();
        alignedDryOut = 0.0f;
        return 0.0f;
    }
    return clampf(out, -1.0f, 1.0f);
}

void VoiceDspEngine::processFloat32(float* buffer, int frameCount, int channels) {
    if (!buffer || frameCount <= 0 || channels <= 0) return;

    if ((config_.flags & kFlagMuteMic) != 0) {
        std::memset(buffer, 0, static_cast<size_t>(frameCount) * channels * sizeof(float));
        return;
    }
    if ((config_.flags & kFlagEnabled) == 0) return;

    const int useCh = std::min(channels, kMaxChannels);
    if (!prepared_ || static_cast<int>(chState_.size()) < useCh) {
        prepare(sampleRate_, useCh);
    }
    updateFilters();

    const float wet = clampf(config_.wetMix, 0.0f, 1.0f);
    const float dry = 1.0f - wet;

    for (int f = 0; f < frameCount; ++f) {
        for (int c = 0; c < channels; ++c) {
            int idx = f * channels + c;
            if (c >= useCh) {
                buffer[idx] = 0.0f; // fail-closed for unsupported extra channels
                continue;
            }
            float in = buffer[idx];
            if (!std::isfinite(in)) in = 0.0f;
            float alignedDry = in;
            float out = processSample(c, in, alignedDry);
            float mixed = out * wet + alignedDry * dry;
            buffer[idx] = std::isfinite(mixed) ? clampf(mixed, -1.0f, 1.0f) : 0.0f;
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

    const int useCh = std::min(channels, kMaxChannels);
    if (!prepared_ || static_cast<int>(chState_.size()) < useCh) {
        prepare(sampleRate_, useCh);
    }
    updateFilters();

    const float wet = clampf(config_.wetMix, 0.0f, 1.0f);
    const float dry = 1.0f - wet;
    constexpr float kInv32768 = 1.0f / 32768.0f;

    for (int f = 0; f < frameCount; ++f) {
        for (int c = 0; c < channels; ++c) {
            int idx = f * channels + c;
            if (c >= useCh) {
                buffer[idx] = 0;
                continue;
            }
            float in = static_cast<float>(buffer[idx]) * kInv32768;
            float alignedDry = in;
            float out = processSample(c, in, alignedDry);
            float rawMixed = out * wet + alignedDry * dry;
            float mixed = std::isfinite(rawMixed) ? clampf(rawMixed, -1.0f, 1.0f) : 0.0f;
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

    const int useCh = std::min(channels, kMaxChannels);
    if (!prepared_ || static_cast<int>(chState_.size()) < useCh) {
        prepare(sampleRate_, useCh);
    }
    updateFilters();

    const float wet = clampf(config_.wetMix, 0.0f, 1.0f);
    const float dry = 1.0f - wet;

    for (int f = 0; f < frameCount; ++f) {
        for (int c = 0; c < channels; ++c) {
            int idx = f * channels + c;
            if (c >= useCh) {
                buffer[idx] = 128;
                continue;
            }
            float in = (static_cast<float>(buffer[idx]) - 128.0f) / 128.0f;
            float alignedDry = in;
            float out = processSample(c, in, alignedDry);
            float rawMixed = out * wet + alignedDry * dry;
            float mixed = std::isfinite(rawMixed) ? clampf(rawMixed, -1.0f, 1.0f) : 0.0f;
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
            // طبيعي نقي (~121.5 Hz) مع قص الهسيس عند 9.4kHz وتوضيح الكلام
            p.eqBandsDb[0] = -1.5f;
            p.eqBandsDb[1] = -0.8f;
            p.eqBandsDb[3] = 1.8f;
            p.eqBandsDb[4] = -2.5f;
            p.deRaspAmount = 0.45f;
            p.deEssAmount = 0.55f;
            p.hissCutAmount = 0.58f;
            p.gainDb = 0.8f;
            break;
        case PresetId::SOFT_LIFT:
            // أرفع قليلاً (~140 Hz / +2.5 st) — رفع خفيف وطبيعي بدون أي شخيخ
            p.pitchSemitones = 1.4f;
            p.softLiftAmount = 0.32f; // +1.1st -> +2.5st total
            p.formantShift = 0.25f;
            p.eqBandsDb[0] = -3.0f;
            p.eqBandsDb[1] = -1.5f;
            p.eqBandsDb[2] = 0.5f;
            p.eqBandsDb[3] = 2.4f;
            p.eqBandsDb[4] = -3.5f;
            p.deRaspAmount = 0.70f;
            p.deEssAmount = 0.78f;
            p.hissCutAmount = 0.70f;
            p.gainDb = 1.4f;
            break;
        case PresetId::BRIGHT_CLEAN:
            // أنثوي دافئ (~228 Hz / +10.9 st) — أنثوي ناعم وواضح جداً للمكالمات
            p.pitchSemitones = 10.4f;
            p.softLiftAmount = 0.14f; // +0.5st -> +10.9st total (~228Hz)
            p.formantShift = 0.72f;
            p.eqBandsDb[0] = -7.5f;
            p.eqBandsDb[1] = -4.2f;
            p.eqBandsDb[2] = 0.8f;
            p.eqBandsDb[3] = 2.8f;
            p.eqBandsDb[4] = -3.8f;
            p.deRaspAmount = 0.76f;
            p.deEssAmount = 0.84f;
            p.hissCutAmount = 0.76f;
            p.gainDb = 2.6f;
            break;
        case PresetId::FEMALE:
            // أنثوي طبيعي (~254 Hz / +12.8 st) — تحول واضح ومقنع من صوت رجل 121.5Hz!
            p.pitchSemitones = 12.1f;
            p.softLiftAmount = 0.20f; // +0.7st -> +12.8st total (~254Hz)
            p.formantShift = 0.85f;
            p.eqBandsDb[0] = -9.0f;
            p.eqBandsDb[1] = -5.5f;
            p.eqBandsDb[2] = 0.8f;
            p.eqBandsDb[3] = 3.2f;
            p.eqBandsDb[4] = -3.8f;
            p.deRaspAmount = 0.78f;
            p.deEssAmount = 0.86f;
            p.hissCutAmount = 0.80f;
            p.gainDb = 3.2f;
            break;
        case PresetId::BROADCAST:
            // إذاعي دافئ (~110 Hz / -1.7 st)
            p.pitchSemitones = -1.7f;
            p.formantShift = -0.22f;
            p.eqBandsDb[0] = 2.5f;
            p.eqBandsDb[1] = 1.8f;
            p.eqBandsDb[2] = -0.8f;
            p.eqBandsDb[3] = 2.6f;
            p.eqBandsDb[4] = -2.0f;
            p.deRaspAmount = 0.60f;
            p.deEssAmount = 0.74f;
            p.hissCutAmount = 0.62f;
            p.gainDb = 1.4f;
            break;
        case PresetId::DEEP:
            // عميق وهادئ (~95 Hz / -4.3 st)
            p.pitchSemitones = -4.3f;
            p.formantShift = -0.52f;
            p.eqBandsDb[0] = 3.5f;
            p.eqBandsDb[1] = 2.4f;
            p.eqBandsDb[3] = 1.2f;
            p.eqBandsDb[4] = -3.5f;
            p.deRaspAmount = 0.50f;
            p.deEssAmount = 0.62f;
            p.hissCutAmount = 0.65f;
            p.gainDb = 1.8f;
            break;
        case PresetId::YOUTHFUL:
            // شبابي خفيف (~167 Hz / +5.5 st)
            p.pitchSemitones = 4.6f;
            p.softLiftAmount = 0.26f; // +0.9st -> +5.5st total
            p.formantShift = 0.44f;
            p.eqBandsDb[0] = -4.2f;
            p.eqBandsDb[1] = -2.2f;
            p.eqBandsDb[2] = 0.6f;
            p.eqBandsDb[3] = 2.8f;
            p.eqBandsDb[4] = -4.0f;
            p.deRaspAmount = 0.74f;
            p.deEssAmount = 0.80f;
            p.hissCutAmount = 0.74f;
            p.gainDb = 1.6f;
            break;
        case PresetId::CHIPMUNK:
            // سنجاب كرتوني مضحك حقيقي (~334 Hz / +17.5 st!)
            p.pitchSemitones = 17.5f;
            p.formantShift = 0.96f;
            p.eqBandsDb[0] = -10.0f;
            p.eqBandsDb[1] = -6.5f;
            p.eqBandsDb[2] = 1.5f;
            p.eqBandsDb[3] = 3.8f;
            p.eqBandsDb[4] = -2.5f;
            p.deRaspAmount = 0.60f;
            p.deEssAmount = 0.75f;
            p.hissCutAmount = 0.68f;
            p.gainDb = 4.0f;
            break;
        case PresetId::HELIUM:
            // هيليوم بالون مضحك جداً (~398 Hz / +20.5 st!)
            p.pitchSemitones = 20.5f;
            p.formantShift = 1.0f;
            p.eqBandsDb[0] = -11.5f;
            p.eqBandsDb[1] = -7.5f;
            p.eqBandsDb[2] = 1.8f;
            p.eqBandsDb[3] = 4.2f;
            p.eqBandsDb[4] = -2.0f;
            p.deRaspAmount = 0.55f;
            p.deEssAmount = 0.72f;
            p.hissCutAmount = 0.65f;
            p.gainDb = 4.5f;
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
