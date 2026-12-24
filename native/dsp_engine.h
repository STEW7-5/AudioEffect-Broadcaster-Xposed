#pragma once

#include "voice_config.h"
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
        return y;
    }

    void setPeaking(float sampleRate, float freq, float q, float gainDb);
    void setLowShelf(float sampleRate, float freq, float gainDb);
    void setHighShelf(float sampleRate, float freq, float gainDb);
    void setHighPass(float sampleRate, float freq, float q);
    void setLowPass(float sampleRate, float freq, float q);
};

class VoiceDspEngine {
public:
    VoiceDspEngine();
    ~VoiceDspEngine() = default;

    // Configure stream format. Reallocates internal delay lines only if sample rate / channels change.
    void prepare(int sampleRate, int channels);

    // Update DSP parameters (safe to call between blocks).
    void setConfig(const VoiceConfigPacket& config);
    const VoiceConfigPacket& getConfig() const { return config_; }

    // Apply a built-in preset directly to a packet.
    static void applyPreset(VoiceConfigPacket& pkt, PresetId preset);

    // In-place audio processing. All functions are fail-closed when kFlagZeroLeak is active.
    void processFloat32(float* buffer, int frameCount, int channels);
    void processPcm16(int16_t* buffer, int frameCount, int channels);
    void processPcm8(uint8_t* buffer, int frameCount, int channels);

    // Returns true if processing is actively altering or muting audio (enabled or mute flag).
    bool isActive() const {
        return (config_.flags & (kFlagEnabled | kFlagMuteMic)) != 0;
    }

private:
    static constexpr int kMaxChannels = 2;
    static constexpr int kEqBands = 5;
    static constexpr int kPitchGrainSamples = 2048; // ~42ms @ 48kHz

    struct ChannelState {
        BiquadState eq[kEqBands];
        BiquadState formantLow;
        BiquadState formantHigh;
        BiquadState bpHighPass;
        BiquadState bpLowPass;
        BiquadState whisperHp;

        // Granular dual-head pitch shifter ring buffer
        std::vector<float> pitchBuf;
        int pitchWriteIdx = 0;
        float pitchPhase = 0.0f;

        // Echo delay line
        std::vector<float> echoBuf;
        int echoWriteIdx = 0;

        // Chorus delay line
        std::vector<float> chorusBuf;
        int chorusWriteIdx = 0;

        // Sub-octave tracking
        float lastSample = 0.0f;
        float subOctaveSign = 1.0f;
        float subOctaveLp = 0.0f;

        // Bitcrush sample-and-hold
        float holdSample = 0.0f;
        int holdCounter = 0;

        // Envelope follower for noise gate & whisper
        float env = 0.0f;

        // Modulator phases
        float robotPhase = 0.0f;
        float chorusPhase = 0.0f;
        float tremoloPhase = 0.0f;

        void resetStates();
    };

    void updateFilters();
    float processSample(int ch, float in);
    float nextNoise();

    int sampleRate_ = 48000;
    int channels_ = 1;
    bool prepared_ = false;
    bool filtersDirty_ = true;

    VoiceConfigPacket config_;
    ChannelState chState_[kMaxChannels];

    // Xorshift PRNG for whisper breath noise (fast, allocation-free)
    uint32_t rngState_ = 0x12345678u;

    // Gate gain smoothing
    float gateGain_ = 1.0f;
};

} // namespace voiceforge
