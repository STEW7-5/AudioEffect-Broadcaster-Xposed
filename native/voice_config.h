#pragma once

#include <cstdint>
#include <cstring>

namespace voiceforge {

constexpr uint32_t kConfigMagic = 0x56464347u; // "VFCG"
constexpr uint32_t kConfigVersion = 1u;

// Bit flags in VoiceConfigPacket::flags
constexpr uint32_t kFlagEnabled       = 1u << 0;
constexpr uint32_t kFlagZeroLeak      = 1u << 1; // Fail-closed: mute on error/bypass
constexpr uint32_t kFlagMuteMic       = 1u << 2; // Hard mute mic
constexpr uint32_t kFlagBandpass      = 1u << 3; // Telephone/Radio/Megaphone bandpass
constexpr uint32_t kFlagWhisper       = 1u << 4; // Whisper breath modulator
constexpr uint32_t kFlagSubOctave     = 1u << 5; // Sub-octave synth blend (Demon/Monster)

enum class PresetId : uint32_t {
    NORMAL    = 0,
    DEEP      = 1,
    FEMALE    = 2,
    CHIPMUNK  = 3,
    ROBOT     = 4,
    DEMON     = 5,
    RADIO     = 6,
    TELEPHONE = 7,
    MEGAPHONE = 8,
    CAVE      = 9,
    ALIEN     = 10,
    WHISPER   = 11,
    EIGHT_BIT = 12,
    HELIUM    = 13,
    CUSTOM    = 14
};

#pragma pack(push, 1)
struct VoiceConfigPacket {
    uint32_t magic;            // kConfigMagic
    uint32_t version;          // kConfigVersion
    uint32_t flags;            // kFlag*
    uint32_t presetId;         // PresetId
    uint32_t sequence;         // Incremented on each save

    float pitchSemitones;      // -12.0 .. +12.0
    float formantShift;        // -1.0 .. +1.0 (spectral tilt / formant color)
    float eqBandsDb[5];        // 60Hz, 250Hz, 1kHz, 3.5kHz, 8kHz (-12..+12 dB)

    float robotFreqHz;         // 0 = off, 20..400 Hz ring mod
    float robotMix;            // 0.0 .. 1.0

    float echoDelayMs;         // 0 = off, 20..450 ms
    float echoFeedback;        // 0.0 .. 0.78
    float echoMix;             // 0.0 .. 1.0

    float chorusDepthMs;       // 0 = off, 1..15 ms
    float chorusRateHz;        // 0.1 .. 8.0 Hz
    float chorusMix;           // 0.0 .. 1.0

    float tremoloRateHz;       // 0 = off, 1..30 Hz
    float tremoloDepth;        // 0.0 .. 1.0

    float drive;               // 0.0 .. 1.0 (soft saturation / distortion)
    float bitcrushBits;        // 16 = off, 3..16 bits
    float bitcrushDownsample;  // 1 = off, 1..16 factor

    float bandpassLowHz;       // 80..2000 Hz
    float bandpassHighHz;      // 1000..12000 Hz

    float whisperMix;          // 0.0 .. 1.0
    float subOctaveMix;        // 0.0 .. 1.0

    float noiseGateDb;         // -80..0 dB (-80 = off)
    float gainDb;              // -12..+18 dB
    float wetMix;              // 0.0 .. 1.0 (usually 1.0 for zero-leak voice change)

    uint32_t checksum;         // FNV-1a over all preceding bytes
};
#pragma pack(pop)

inline uint32_t computeConfigChecksum(const VoiceConfigPacket& pkt) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(&pkt);
    constexpr size_t len = sizeof(VoiceConfigPacket) - sizeof(uint32_t);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h ^= bytes[i];
        h *= 16777619u;
    }
    return h;
}

inline void finalizeConfig(VoiceConfigPacket& pkt) {
    pkt.magic = kConfigMagic;
    pkt.version = kConfigVersion;
    pkt.checksum = computeConfigChecksum(pkt);
}

inline bool isConfigValid(const VoiceConfigPacket& pkt) {
    if (pkt.magic != kConfigMagic || pkt.version != kConfigVersion) return false;
    return computeConfigChecksum(pkt) == pkt.checksum;
}

inline VoiceConfigPacket makeDefaultConfig() {
    VoiceConfigPacket p{};
    p.magic = kConfigMagic;
    p.version = kConfigVersion;
    p.flags = kFlagZeroLeak; // safe fail-closed default
    p.presetId = static_cast<uint32_t>(PresetId::NORMAL);
    p.sequence = 1;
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
    p.noiseGateDb = -80.0f;
    p.gainDb = 0.0f;
    p.wetMix = 1.0f;
    p.checksum = computeConfigChecksum(p);
    return p;
}

} // namespace voiceforge
