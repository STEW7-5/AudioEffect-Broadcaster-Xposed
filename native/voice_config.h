#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace voiceforge {

constexpr uint32_t kConfigMagic = 0x56464347u; // "VFCG"
constexpr uint32_t kConfigVersion = 2u;

// Bit flags in VoiceConfigPacket::flags
constexpr uint32_t kFlagEnabled       = 1u << 0;
constexpr uint32_t kFlagZeroLeak      = 1u << 1; // Fail-closed: mute on error/bypass
constexpr uint32_t kFlagMuteMic       = 1u << 2; // Hard mute mic
constexpr uint32_t kFlagBandpass      = 1u << 3; // Telephone/Radio/Megaphone bandpass
constexpr uint32_t kFlagWhisper       = 1u << 4; // Whisper breath modulator
constexpr uint32_t kFlagSubOctave     = 1u << 5; // Sub-octave synth blend (Demon/Monster)
constexpr uint32_t kFlagVocalPolish   = 1u << 6; // High-pass + compressor + anti-fizz ceiling

enum class PresetId : uint32_t {
    NORMAL         = 0,
    SOFT_LIFT      = 1,
    BRIGHT_CLEAN   = 2,
    FEMALE         = 3,
    BROADCAST      = 4,
    DEEP           = 5,
    YOUTHFUL       = 6,
    CHIPMUNK       = 7,
    HELIUM         = 8,
    ROBOT          = 9,
    DEMON          = 10,
    ALIEN          = 11,
    WHISPER        = 12,
    RADIO          = 13,
    TELEPHONE      = 14,
    MEGAPHONE      = 15,
    CAVE           = 16,
    EIGHT_BIT      = 17,
    CUSTOM         = 18
};

#pragma pack(push, 1)
struct VoiceConfigPacket {
    uint32_t magic;            // kConfigMagic (4)
    uint32_t version;          // kConfigVersion (8)
    uint32_t flags;            // kFlag* (12)
    uint32_t presetId;         // PresetId (16)
    uint32_t sequence;         // Incremented on each save (20)

    float pitchSemitones;      // -12.0 .. +12.0 (24)
    float formantShift;        // -1.0 .. +1.0 (28)
    float eqBandsDb[5];        // 60Hz, 250Hz, 1kHz, 3.5kHz, 8kHz (48)

    float robotFreqHz;         // 0 = off, 20..400 Hz (52)
    float robotMix;            // 0.0 .. 1.0 (56)

    float echoDelayMs;         // 0 = off, 20..450 ms (60)
    float echoFeedback;        // 0.0 .. 0.78 (64)
    float echoMix;             // 0.0 .. 1.0 (68)

    float chorusDepthMs;       // 0 = off, 0.5..18 ms (72)
    float chorusRateHz;        // 0.1 .. 12.0 Hz (76)
    float chorusMix;           // 0.0 .. 1.0 (80)

    float tremoloRateHz;       // 0 = off, 1..30 Hz (84)
    float tremoloDepth;        // 0.0 .. 1.0 (88)

    float drive;               // 0.0 .. 1.0 (92)
    float bitcrushBits;        // 16 = off, 3..16 bits (96)
    float bitcrushDownsample;  // 1 = off, 1..16 factor (100)

    float bandpassLowHz;       // 60..3000 Hz (104)
    float bandpassHighHz;      // 1000..12000 Hz (108)

    float whisperMix;          // 0.0 .. 1.0 (112)
    float subOctaveMix;        // 0.0 .. 1.0 (116)

    float noiseGateDb;         // -80..0 dB (120)
    float gainDb;              // -18..+18 dB (124)
    float wetMix;              // 0.0 .. 1.0 (128)

    float softLiftAmount;      // 0.0 .. 1.0 (132)
    float deRaspAmount;        // 0.0 .. 1.0 (136)
    float deEssAmount;         // 0.0 .. 1.0 (140)
    float hissCutAmount;       // 0.0 .. 1.0 (144)

    uint32_t checksum;         // FNV-1a over all preceding bytes (148)
};
#pragma pack(pop)

static_assert(sizeof(VoiceConfigPacket) == 148, "VoiceConfigPacket ABI size mismatch!");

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

inline bool areConfigFloatsFinite(const VoiceConfigPacket& pkt) {
    const float* f = &pkt.pitchSemitones;
    constexpr size_t count = (offsetof(VoiceConfigPacket, checksum) -
                              offsetof(VoiceConfigPacket, pitchSemitones)) / sizeof(float);
    for (size_t i = 0; i < count; ++i) {
        if (!std::isfinite(f[i])) return false;
    }
    return true;
}

inline bool isConfigValid(const VoiceConfigPacket& pkt) {
    if (pkt.magic != kConfigMagic || pkt.version != kConfigVersion) return false;
    if (computeConfigChecksum(pkt) != pkt.checksum) return false;
    return areConfigFloatsFinite(pkt);
}

inline VoiceConfigPacket makeDefaultConfig() {
    VoiceConfigPacket p{};
    p.magic = kConfigMagic;
    p.version = kConfigVersion;
    p.flags = kFlagZeroLeak | kFlagVocalPolish;
    p.presetId = static_cast<uint32_t>(PresetId::FEMALE);
    p.sequence = 1;
    // Calibrated specifically for F0 median = 121.5Hz, heavy 180-650Hz body, 9.4kHz hiss peak
    p.pitchSemitones = 8.3f;
    p.formantShift = 0.68f;
    p.eqBandsDb[0] = -6.5f;
    p.eqBandsDb[1] = -2.6f;
    p.eqBandsDb[2] = 0.8f;
    p.eqBandsDb[3] = 2.0f;
    p.eqBandsDb[4] = -5.0f;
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
    p.gainDb = 1.2f;
    p.wetMix = 1.0f;
    p.softLiftAmount = 0.20f; // +0.7st -> total +9.0st (~204Hz natural female!)
    p.deRaspAmount = 0.80f;
    p.deEssAmount = 0.88f;
    p.hissCutAmount = 0.80f;  // cuts dominant 9.4kHz hiss peak smoothly
    p.checksum = computeConfigChecksum(p);
    return p;
}

} // namespace voiceforge
