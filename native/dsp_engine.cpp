#include "dsp_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace voiceforge {

namespace {

constexpr float kPi = 3.14159265358979323846f;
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
    // Fast smooth tanh-like limiter keeping voice crisp without digital clipping
    if (x > 0.99f || x < -0.99f) {
        return std::tanh(x);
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

void VoiceDspEngine::ChannelState::resetStates() {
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

    const int pitchSize = std::max(1024, (sampleRate_ * 85) / 1000); // ~85ms ring
    const int echoSize = std::max(2048, (sampleRate_ * 550) / 1000); // ~550ms ring
    const int chorusSize = std::max(512, (sampleRate_ * 45) / 1000); // ~45ms ring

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
        // Keep fail-closed state if invalid packet is ever passed
        config_.flags |= kFlagZeroLeak;
        return;
    }
    config_ = config;
    filtersDirty_ = true;
}

void VoiceDspEngine::updateFilters() {
    if (!filtersDirty_ || !prepared_) return;
    const float sr = static_cast<float>(sampleRate_);

    for (int ch = 0; ch < kMaxChannels; ++ch) {
        ChannelState& s = chState_[ch];
        // 5-band parametric EQ
        s.eq[0].setLowShelf(sr, kEqFreqs[0], config_.eqBandsDb[0]);
        for (int i = 1; i < kEqBands - 1; ++i) {
            s.eq[i].setPeaking(sr, kEqFreqs[i], kEqQs[i], config_.eqBandsDb[i]);
        }
        s.eq[4].setHighShelf(sr, kEqFreqs[4], config_.eqBandsDb[4]);

        // Formant tilt shelves (shifts perceived vocal tract warmth/brightness)
        float fm = clampf(config_.formantShift, -1.0f, 1.0f);
        s.formantLow.setPeaking(sr, 380.0f, 0.9f, -fm * 8.0f);
        s.formantHigh.setPeaking(sr, 2600.0f, 1.1f, fm * 9.0f);

        // Bandpass for Radio / Telephone / Megaphone
        float lo = clampf(config_.bandpassLowHz, 60.0f, 3000.0f);
        float hi = clampf(config_.bandpassHighHz, lo + 200.0f, sr * 0.45f);
        s.bpHighPass.setHighPass(sr, lo, 0.85f);
        s.bpLowPass.setLowPass(sr, hi, 0.85f);

        // High-pass for whisper breathiness
        s.whisperHp.setHighPass(sr, 1100.0f, 0.7f);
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

    // 1. Input envelope follower (used by Noise Gate & Whisper)
    float absIn = std::fabs(in);
    float envCoeff = (absIn > s.env) ? 0.08f : 0.002f;
    s.env += envCoeff * (absIn - s.env);

    // 2. Noise gate
    if (config_.noiseGateDb > -79.5f) {
        float thresh = dbToLinear(config_.noiseGateDb);
        float target = (s.env >= thresh) ? 1.0f : 0.0f;
        gateGain_ += ((target > gateGain_) ? 0.05f : 0.004f) * (target - gateGain_);
    } else {
        gateGain_ = 1.0f;
    }

    float x = in * gateGain_;

    // 3. Dual-head Hann-windowed granular pitch shifter
    const float semitones = clampf(config_.pitchSemitones, -12.0f, 12.0f);
    if (std::fabs(semitones) > 0.05f && !s.pitchBuf.empty()) {
        const int bufSize = static_cast<int>(s.pitchBuf.size());
        const float grainLen = static_cast<float>(std::min(bufSize - 64, std::max(512, (sampleRate_ * 40) / 1000)));
        const float pitchRatio = std::pow(2.0f, semitones / 12.0f);
        const float phaseStep = (1.0f - pitchRatio) / grainLen;

        s.pitchBuf[s.pitchWriteIdx] = x;

        float ph1 = s.pitchPhase;
        float ph2 = ph1 + 0.5f;
        if (ph2 >= 1.0f) ph2 -= 1.0f;

        float delay1 = ph1 * grainLen + 4.0f;
        float delay2 = ph2 * grainLen + 4.0f;

        float idx1 = static_cast<float>(s.pitchWriteIdx) - delay1;
        float idx2 = static_cast<float>(s.pitchWriteIdx) - delay2;

        // Hann window for seamless glitch-free crossfade
        float w1 = 0.5f * (1.0f - std::cos(kTwoPi * ph1));
        float w2 = 0.5f * (1.0f - std::cos(kTwoPi * ph2));

        x = readLinear(s.pitchBuf, idx1) * w1 + readLinear(s.pitchBuf, idx2) * w2;

        s.pitchPhase += phaseStep;
        if (s.pitchPhase >= 1.0f) s.pitchPhase -= 1.0f;
        if (s.pitchPhase < 0.0f) s.pitchPhase += 1.0f;

        if (++s.pitchWriteIdx >= bufSize) s.pitchWriteIdx = 0;
    }

    // 4. Sub-octave synth blend (Demon / Monster depth)
    if ((config_.flags & kFlagSubOctave) != 0 && config_.subOctaveMix > 0.01f) {
        if ((s.lastSample <= 0.0f && x > 0.0f)) {
            s.subOctaveSign = -s.subOctaveSign;
        }
        s.lastSample = x;
        float subRaw = s.subOctaveSign * s.env * 1.4f;
        s.subOctaveLp += 0.08f * (subRaw - s.subOctaveLp);
        float mix = clampf(config_.subOctaveMix, 0.0f, 1.0f);
        x = x * (1.0f - mix * 0.4f) + s.subOctaveLp * mix;
    }

    // 5. Whisper breath-noise carrier modulation
    if ((config_.flags & kFlagWhisper) != 0 && config_.whisperMix > 0.01f) {
        float breath = s.whisperHp.process(nextNoise()) * (s.env * 4.5f);
        float mix = clampf(config_.whisperMix, 0.0f, 1.0f);
        x = x * (1.0f - mix) + breath * mix;
    }

    // 6. Formant tilt shelves
    if (std::fabs(config_.formantShift) > 0.02f) {
        x = s.formantLow.process(x);
        x = s.formantHigh.process(x);
    }

    // 7. 5-band parametric EQ
    for (int i = 0; i < kEqBands; ++i) {
        if (std::fabs(config_.eqBandsDb[i]) > 0.05f) {
            x = s.eq[i].process(x);
        }
    }

    // 8. Ring modulator (Robot / Alien)
    if (config_.robotFreqHz > 5.0f && config_.robotMix > 0.01f) {
        float mod = std::sin(kTwoPi * s.robotPhase);
        s.robotPhase += config_.robotFreqHz / sr;
        if (s.robotPhase >= 1.0f) s.robotPhase -= 1.0f;
        float mix = clampf(config_.robotMix, 0.0f, 1.0f);
        x = x * (1.0f - mix) + (x * mod * 1.25f) * mix;
    }

    // 9. Tremolo LFO
    if (config_.tremoloRateHz > 0.2f && config_.tremoloDepth > 0.01f) {
        float lfo = 0.5f * (1.0f + std::sin(kTwoPi * s.tremoloPhase));
        s.tremoloPhase += config_.tremoloRateHz / sr;
        if (s.tremoloPhase >= 1.0f) s.tremoloPhase -= 1.0f;
        float depth = clampf(config_.tremoloDepth, 0.0f, 1.0f);
        x *= (1.0f - depth * (1.0f - lfo));
    }

    // 10. Soft saturation / drive
    if (config_.drive > 0.01f) {
        float d = 1.0f + clampf(config_.drive, 0.0f, 1.0f) * 8.0f;
        x = std::tanh(x * d) / std::tanh(d);
    }

    // 11. Bitcrusher / Lo-Fi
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

    // 12. Bandpass filter (Radio / Telephone / Megaphone)
    if ((config_.flags & kFlagBandpass) != 0) {
        x = s.bpHighPass.process(x);
        x = s.bpLowPass.process(x);
    }

    // 13. Chorus / Alien doubler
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

    // 14. Echo / Cave Delay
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

    // 15. Output gain + anti-clip soft limiter
    x *= dbToLinear(clampf(config_.gainDb, -18.0f, 18.0f));
    return clampf(softLimit(x), -1.0f, 1.0f);
}

void VoiceDspEngine::processFloat32(float* buffer, int frameCount, int channels) {
    if (!buffer || frameCount <= 0 || channels <= 0) return;

    // Hard mute guard
    if ((config_.flags & kFlagMuteMic) != 0) {
        std::memset(buffer, 0, static_cast<size_t>(frameCount) * channels * sizeof(float));
        return;
    }

    // Disabled passthrough
    if ((config_.flags & kFlagEnabled) == 0) {
        return;
    }

    if (!prepared_) {
        prepare(sampleRate_, channels);
    }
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

    if ((config_.flags & kFlagEnabled) == 0) {
        return;
    }

    if (!prepared_) {
        prepare(sampleRate_, channels);
    }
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

    if ((config_.flags & kFlagEnabled) == 0) {
        return;
    }

    if (!prepared_) {
        prepare(sampleRate_, channels);
    }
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
    // Preserve enabled / zero-leak / mute flags
    uint32_t keepFlags = p.flags & (kFlagEnabled | kFlagZeroLeak | kFlagMuteMic);
    p.flags = keepFlags;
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

    switch (preset) {
        case PresetId::NORMAL:
            break;
        case PresetId::DEEP:
            p.pitchSemitones = -4.2f;
            p.formantShift = -0.55f;
            p.eqBandsDb[0] = 4.0f;
            p.eqBandsDb[1] = 3.5f;
            p.eqBandsDb[4] = -2.0f;
            p.gainDb = 1.5f;
            break;
        case PresetId::FEMALE:
            p.pitchSemitones = 4.5f;
            p.formantShift = 0.6f;
            p.eqBandsDb[0] = -3.5f;
            p.eqBandsDb[3] = 3.0f;
            p.eqBandsDb[4] = 2.5f;
            p.gainDb = 1.0f;
            break;
        case PresetId::CHIPMUNK:
            p.pitchSemitones = 8.5f;
            p.formantShift = 0.75f;
            p.eqBandsDb[0] = -4.0f;
            p.eqBandsDb[3] = 3.5f;
            p.gainDb = 1.5f;
            break;
        case PresetId::ROBOT:
            p.pitchSemitones = -1.0f;
            p.robotFreqHz = 85.0f;
            p.robotMix = 0.85f;
            p.bitcrushBits = 9.0f;
            p.eqBandsDb[2] = 3.0f;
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
            p.gainDb = 1.0f;
            break;
        case PresetId::RADIO:
            p.flags |= kFlagBandpass;
            p.bandpassLowHz = 420.0f;
            p.bandpassHighHz = 2800.0f;
            p.drive = 0.42f;
            p.bitcrushBits = 11.0f;
            p.eqBandsDb[2] = 4.0f;
            p.gainDb = 3.0f;
            break;
        case PresetId::TELEPHONE:
            p.flags |= kFlagBandpass;
            p.bandpassLowHz = 320.0f;
            p.bandpassHighHz = 3200.0f;
            p.drive = 0.18f;
            p.gainDb = 2.5f;
            break;
        case PresetId::MEGAPHONE:
            p.flags |= kFlagBandpass;
            p.bandpassLowHz = 550.0f;
            p.bandpassHighHz = 3800.0f;
            p.drive = 0.62f;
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
            p.gainDb = 2.0f;
            break;
        case PresetId::WHISPER:
            p.flags |= kFlagWhisper;
            p.whisperMix = 0.88f;
            p.eqBandsDb[0] = -8.0f;
            p.eqBandsDb[1] = -4.0f;
            p.eqBandsDb[3] = 4.0f;
            p.eqBandsDb[4] = 5.0f;
            p.gainDb = 3.5f;
            break;
        case PresetId::EIGHT_BIT:
            p.bitcrushBits = 5.5f;
            p.bitcrushDownsample = 4.0f;
            p.drive = 0.2f;
            p.eqBandsDb[2] = 2.5f;
            p.gainDb = 2.0f;
            break;
        case PresetId::HELIUM:
            p.pitchSemitones = 11.0f;
            p.formantShift = 0.9f;
            p.eqBandsDb[0] = -6.0f;
            p.eqBandsDb[3] = 4.0f;
            p.eqBandsDb[4] = 3.5f;
            p.gainDb = 2.0f;
            break;
        case PresetId::CUSTOM:
            break;
    }

    finalizeConfig(p);
}

} // namespace voiceforge
