#pragma once

#include "voice_config.h"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace voiceforge {

struct BiquadState {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void reset() { z1 = 0.0f; z2 = 0.0f; }

    inline float process(float x) {
        float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        // Anti-denormal guard keeps ARM NEON/VFP fast during silence
        if (std::fabs(z1) < 1e-18f) z1 = 0.0f;
        if (std::fabs(z2) < 1e-18f) z2 = 0.0f;
        return y;
    }

    void setPeaking(float sampleRate, float freq, float q, float gainDb);
    void setLowShelf(float sampleRate, float freq, float gainDb);
    void setHighShelf(float sampleRate, float freq, float gainDb);
    void setHighPass(float sampleRate, float freq, float q);
    void setLowPass(float sampleRate, float freq, float q);
    void setBandPass(float sampleRate, float freq, float q);
};

class VoiceDspEngine {
public:
    VoiceDspEngine();
    ~VoiceDspEngine() = default;

    void prepare(int sampleRate, int channels);
    void setConfig(const VoiceConfigPacket& config);
    const VoiceConfigPacket& getConfig() const { return config_; }

    static void applyPreset(VoiceConfigPacket& pkt, PresetId preset);

    void processFloat32(float* buffer, int frameCount, int channels);
    void processPcm16(int16_t* buffer, int frameCount, int channels);
    void processPcm8(uint8_t* buffer, int frameCount, int channels);

    bool isActive() const {
        return (config_.flags & (kFlagEnabled | kFlagMuteMic)) != 0;
    }

private:
    static constexpr int kMaxChannels = 8;
    static constexpr int kEqBands = 5;

    struct ChannelState {
        // Vocal polish front-end & anti-rasp / anti-hiss stages
        BiquadState rumbleHp;
        BiquadState prePitchLp;
        BiquadState deRaspDetect;
        BiquadState deRaspCut;
        BiquadState deEssDetect;
        BiquadState hissNotch9k;
        BiquadState hissLowPass;
        BiquadState warmthShelf;

        // Standard EQ & shaping filters
        BiquadState eq[kEqBands];
        BiquadState formantLow;
        BiquadState formantHigh;
        BiquadState bpHighPass;
        BiquadState bpLowPass;
        BiquadState whisperHp;

        // 3-head Hann-windowed smooth granular pitch shifter + dry latency alignment
        std::vector<float> pitchBuf;
        int pitchWriteIdx = 0;
        float pitchPhase = 0.0f;

        // Delay lines
        std::vector<float> echoBuf;
        int echoWriteIdx = 0;
        std::vector<float> chorusBuf;
        int chorusWriteIdx = 0;

        // Sub-octave & bitcrush
        float lastSample = 0.0f;
        float subOctaveSign = 1.0f;
        float subOctaveLp = 0.0f;
        float holdSample = 0.0f;
        int holdCounter = 0;

        // Per-channel envelopes & dynamics (prevents stereo crosstalk!)
        float env = 0.0f;       // pre-pitch (for noise gate)
        float pitchEnv = 0.0f;  // post-pitch (for Sub-Octave / Whisper)
        float postEnv = 0.0f;   // post-EQ (aligned with De-Rasp / De-Esser)
        float raspEnv = 0.0f;
        float sibEnv = 0.0f;
        float gateGain = 1.0f;
        float compGain = 1.0f;
        float deRaspGain = 1.0f;
        float deEssGain = 1.0f;

        // Modulator phases
        float robotPhase = 0.0f;
        float chorusPhase = 0.0f;
        float tremoloPhase = 0.0f;

        void resetStates();
    };

    void updateFilters();
    void updateTimeConstants();
    float processSample(int ch, float in, float& alignedDryOut);
    float nextNoise();

    int sampleRate_ = 48000;
    int channels_ = 1;
    bool prepared_ = false;
    bool filtersDirty_ = true;

    // Sample-rate scaled dynamics coefficients
    float envAtk_ = 0.004f, envRel_ = 0.0003f;
    float gateAtk_ = 0.005f, gateRel_ = 0.0003f;
    float raspAtk_ = 0.005f, raspRel_ = 0.0005f;
    float deRaspAtk_ = 0.007f, deRaspRel_ = 0.0003f;
    float sibAtk_ = 0.014f, sibRel_ = 0.0007f;
    float deEssAtk_ = 0.017f, deEssRel_ = 0.0005f;
    float compAtk_ = 0.003f, compRel_ = 0.0002f;
    float subLpAlpha_ = 0.03f;

    VoiceConfigPacket config_;
    std::vector<ChannelState> chState_;
    uint32_t rngState_ = 0x12345678u;
};

} // namespace voiceforge
