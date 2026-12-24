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
    static constexpr int kMaxChannels = 2;
    static constexpr int kEqBands = 5;

    struct ChannelState {
        // Vocal polish front-end & anti-rasp / anti-hiss stages
        BiquadState rumbleHp;       // Removes plosives & low mud (~85Hz)
        BiquadState deRaspDetect;   // Detects harsh throat/nasal rasp (~2.2kHz)
        BiquadState deRaspCut;      // Gentle static notch to smooth rasp
        BiquadState deEssDetect;    // Detects sibilance / hiss ("س/ش/خ" ~6.2kHz)
        BiquadState hissLowPass;    // Anti-fizz ceiling (smooths digital grain)
        BiquadState warmthShelf;    // Restores body after pitch lift

        // Standard EQ & shaping filters
        BiquadState eq[kEqBands];
        BiquadState formantLow;
        BiquadState formantHigh;
        BiquadState bpHighPass;
        BiquadState bpLowPass;
        BiquadState whisperHp;

        // 3-head Hann-windowed smooth granular pitch shifter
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

        // Envelopes for gate, whisper, de-rasp, de-esser, vocal compressor
        float env = 0.0f;
        float raspEnv = 0.0f;
        float sibEnv = 0.0f;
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
    float processSample(int ch, float in);
    float nextNoise();

    int sampleRate_ = 48000;
    int channels_ = 1;
    bool prepared_ = false;
    bool filtersDirty_ = true;

    VoiceConfigPacket config_;
    ChannelState chState_[kMaxChannels];

    uint32_t rngState_ = 0x12345678u;
    float gateGain_ = 1.0f;
};

} // namespace voiceforge
