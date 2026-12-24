package me.express016.audioeffectbroadcasterxposed.model

import org.json.JSONArray
import org.json.JSONObject
import java.nio.ByteBuffer
import java.nio.ByteOrder

data class VoiceConfig(
    val enabled: Boolean = false,
    val zeroLeak: Boolean = true,
    val muteMic: Boolean = false,
    val blockMediaRecorder: Boolean = false,
    val bandpassEnabled: Boolean = false,
    val whisperEnabled: Boolean = false,
    val subOctaveEnabled: Boolean = false,
    val micHookEnabled: Boolean = true,
    val playbackHookEnabled: Boolean = true,
    val preset: VoicePreset = VoicePreset.NORMAL,
    val sequence: Int = 1,

    val pitchSemitones: Float = 0f,
    val formantShift: Float = 0f,
    val eqBandsDb: List<Float> = listOf(0f, 0f, 0f, 0f, 0f),

    val robotFreqHz: Float = 0f,
    val robotMix: Float = 0f,

    val echoDelayMs: Float = 0f,
    val echoFeedback: Float = 0f,
    val echoMix: Float = 0f,

    val chorusDepthMs: Float = 0f,
    val chorusRateHz: Float = 1.5f,
    val chorusMix: Float = 0f,

    val tremoloRateHz: Float = 0f,
    val tremoloDepth: Float = 0f,

    val drive: Float = 0f,
    val bitcrushBits: Float = 16f,
    val bitcrushDownsample: Float = 1f,

    val bandpassLowHz: Float = 300f,
    val bandpassHighHz: Float = 3400f,

    val whisperMix: Float = 0f,
    val subOctaveMix: Float = 0f,

    val noiseGateDb: Float = -80f,
    val gainDb: Float = 0f,
    val wetMix: Float = 1f,
) {
    fun flags(): Int {
        var f = 0
        if (enabled) f = f or FLAG_ENABLED
        if (zeroLeak) f = f or FLAG_ZERO_LEAK
        if (muteMic) f = f or FLAG_MUTE_MIC
        if (bandpassEnabled) f = f or FLAG_BANDPASS
        if (whisperEnabled) f = f or FLAG_WHISPER
        if (subOctaveEnabled) f = f or FLAG_SUB_OCTAVE
        return f
    }

    /**
     * Encodes this config into the exact 132-byte little-endian struct defined in native/voice_config.h
     */
    fun toPacketBytes(): ByteArray {
        val buf = ByteBuffer.allocate(PACKET_SIZE).order(ByteOrder.LITTLE_ENDIAN)
        buf.putInt(CONFIG_MAGIC)
        buf.putInt(CONFIG_VERSION)
        buf.putInt(flags())
        buf.putInt(preset.id)
        buf.putInt(sequence)

        buf.putFloat(pitchSemitones)
        buf.putFloat(formantShift)
        for (i in 0 until 5) {
            buf.putFloat(eqBandsDb.getOrElse(i) { 0f })
        }

        buf.putFloat(robotFreqHz)
        buf.putFloat(robotMix)

        buf.putFloat(echoDelayMs)
        buf.putFloat(echoFeedback)
        buf.putFloat(echoMix)

        buf.putFloat(chorusDepthMs)
        buf.putFloat(chorusRateHz)
        buf.putFloat(chorusMix)

        buf.putFloat(tremoloRateHz)
        buf.putFloat(tremoloDepth)

        buf.putFloat(drive)
        buf.putFloat(bitcrushBits)
        buf.putFloat(bitcrushDownsample)

        buf.putFloat(bandpassLowHz)
        buf.putFloat(bandpassHighHz)

        buf.putFloat(whisperMix)
        buf.putFloat(subOctaveMix)

        buf.putFloat(noiseGateDb)
        buf.putFloat(gainDb)
        buf.putFloat(wetMix)

        val bytes = buf.array()
        val checksum = computeFnv1a(bytes, PACKET_SIZE - 4)
        buf.putInt(checksum)
        return bytes
    }

    fun toJson(): String {
        val obj = JSONObject()
        obj.put("enabled", enabled)
        obj.put("zeroLeak", zeroLeak)
        obj.put("muteMic", muteMic)
        obj.put("blockMediaRecorder", blockMediaRecorder)
        obj.put("bandpassEnabled", bandpassEnabled)
        obj.put("whisperEnabled", whisperEnabled)
        obj.put("subOctaveEnabled", subOctaveEnabled)
        obj.put("micHookEnabled", micHookEnabled)
        obj.put("playbackHookEnabled", playbackHookEnabled)
        obj.put("preset", preset.id)
        obj.put("sequence", sequence)
        obj.put("pitchSemitones", pitchSemitones.toDouble())
        obj.put("formantShift", formantShift.toDouble())
        val eqArr = JSONArray()
        for (i in 0 until 5) eqArr.put(eqBandsDb.getOrElse(i) { 0f }.toDouble())
        obj.put("eqBandsDb", eqArr)
        obj.put("robotFreqHz", robotFreqHz.toDouble())
        obj.put("robotMix", robotMix.toDouble())
        obj.put("echoDelayMs", echoDelayMs.toDouble())
        obj.put("echoFeedback", echoFeedback.toDouble())
        obj.put("echoMix", echoMix.toDouble())
        obj.put("chorusDepthMs", chorusDepthMs.toDouble())
        obj.put("chorusRateHz", chorusRateHz.toDouble())
        obj.put("chorusMix", chorusMix.toDouble())
        obj.put("tremoloRateHz", tremoloRateHz.toDouble())
        obj.put("tremoloDepth", tremoloDepth.toDouble())
        obj.put("drive", drive.toDouble())
        obj.put("bitcrushBits", bitcrushBits.toDouble())
        obj.put("bitcrushDownsample", bitcrushDownsample.toDouble())
        obj.put("bandpassLowHz", bandpassLowHz.toDouble())
        obj.put("bandpassHighHz", bandpassHighHz.toDouble())
        obj.put("whisperMix", whisperMix.toDouble())
        obj.put("subOctaveMix", subOctaveMix.toDouble())
        obj.put("noiseGateDb", noiseGateDb.toDouble())
        obj.put("gainDb", gainDb.toDouble())
        obj.put("wetMix", wetMix.toDouble())
        return obj.toString()
    }

    fun withPreset(newPreset: VoicePreset): VoiceConfig {
        val base = copy(
            preset = newPreset,
            sequence = sequence + 1,
            bandpassEnabled = false,
            whisperEnabled = false,
            subOctaveEnabled = false,
            pitchSemitones = 0f,
            formantShift = 0f,
            eqBandsDb = listOf(0f, 0f, 0f, 0f, 0f),
            robotFreqHz = 0f,
            robotMix = 0f,
            echoDelayMs = 0f,
            echoFeedback = 0f,
            echoMix = 0f,
            chorusDepthMs = 0f,
            chorusRateHz = 1.5f,
            chorusMix = 0f,
            tremoloRateHz = 0f,
            tremoloDepth = 0f,
            drive = 0f,
            bitcrushBits = 16f,
            bitcrushDownsample = 1f,
            bandpassLowHz = 300f,
            bandpassHighHz = 3400f,
            whisperMix = 0f,
            subOctaveMix = 0f,
            gainDb = 0f,
            wetMix = 1f
        )

        return when (newPreset) {
            VoicePreset.NORMAL -> base
            VoicePreset.DEEP -> base.copy(
                pitchSemitones = -4.2f,
                formantShift = -0.55f,
                eqBandsDb = listOf(4f, 3.5f, 0f, 0f, -2f),
                gainDb = 1.5f
            )
            VoicePreset.FEMALE -> base.copy(
                pitchSemitones = 4.5f,
                formantShift = 0.6f,
                eqBandsDb = listOf(-3.5f, 0f, 0f, 3f, 2.5f),
                gainDb = 1f
            )
            VoicePreset.CHIPMUNK -> base.copy(
                pitchSemitones = 8.5f,
                formantShift = 0.75f,
                eqBandsDb = listOf(-4f, 0f, 0f, 3.5f, 0f),
                gainDb = 1.5f
            )
            VoicePreset.ROBOT -> base.copy(
                pitchSemitones = -1f,
                robotFreqHz = 85f,
                robotMix = 0.85f,
                bitcrushBits = 9f,
                eqBandsDb = listOf(0f, 0f, 3f, 0f, 0f),
                gainDb = 2f
            )
            VoicePreset.DEMON -> base.copy(
                pitchSemitones = -6.5f,
                formantShift = -0.8f,
                subOctaveEnabled = true,
                subOctaveMix = 0.45f,
                drive = 0.25f,
                echoDelayMs = 130f,
                echoFeedback = 0.35f,
                echoMix = 0.32f,
                eqBandsDb = listOf(5f, 3f, 0f, 0f, 0f),
                gainDb = 1f
            )
            VoicePreset.RADIO -> base.copy(
                bandpassEnabled = true,
                bandpassLowHz = 420f,
                bandpassHighHz = 2800f,
                drive = 0.42f,
                bitcrushBits = 11f,
                eqBandsDb = listOf(0f, 0f, 4f, 0f, 0f),
                gainDb = 3f
            )
            VoicePreset.TELEPHONE -> base.copy(
                bandpassEnabled = true,
                bandpassLowHz = 320f,
                bandpassHighHz = 3200f,
                drive = 0.18f,
                gainDb = 2.5f
            )
            VoicePreset.MEGAPHONE -> base.copy(
                bandpassEnabled = true,
                bandpassLowHz = 550f,
                bandpassHighHz = 3800f,
                drive = 0.62f,
                echoDelayMs = 95f,
                echoFeedback = 0.22f,
                echoMix = 0.2f,
                eqBandsDb = listOf(0f, 0f, 5f, 0f, 0f),
                gainDb = 2f
            )
            VoicePreset.CAVE -> base.copy(
                pitchSemitones = -1.5f,
                echoDelayMs = 260f,
                echoFeedback = 0.58f,
                echoMix = 0.48f,
                eqBandsDb = listOf(0f, 2f, 0f, 0f, -2.5f)
            )
            VoicePreset.ALIEN -> base.copy(
                pitchSemitones = 2f,
                robotFreqHz = 145f,
                robotMix = 0.55f,
                chorusDepthMs = 9f,
                chorusRateHz = 3.2f,
                chorusMix = 0.65f,
                tremoloRateHz = 6.5f,
                tremoloDepth = 0.35f,
                gainDb = 2f
            )
            VoicePreset.WHISPER -> base.copy(
                whisperEnabled = true,
                whisperMix = 0.88f,
                eqBandsDb = listOf(-8f, -4f, 0f, 4f, 5f),
                gainDb = 3.5f
            )
            VoicePreset.EIGHT_BIT -> base.copy(
                bitcrushBits = 5.5f,
                bitcrushDownsample = 4f,
                drive = 0.2f,
                eqBandsDb = listOf(0f, 0f, 2.5f, 0f, 0f),
                gainDb = 2f
            )
            VoicePreset.HELIUM -> base.copy(
                pitchSemitones = 11f,
                formantShift = 0.9f,
                eqBandsDb = listOf(-6f, 0f, 0f, 4f, 3.5f),
                gainDb = 2f
            )
            VoicePreset.CUSTOM -> copy(preset = VoicePreset.CUSTOM, sequence = sequence + 1)
        }
    }

    companion object {
        const val CONFIG_MAGIC = 0x56464347 // "VFCG"
        const val CONFIG_VERSION = 1
        const val PACKET_SIZE = 132

        const val FLAG_ENABLED = 1 shl 0
        const val FLAG_ZERO_LEAK = 1 shl 1
        const val FLAG_MUTE_MIC = 1 shl 2
        const val FLAG_BANDPASS = 1 shl 3
        const val FLAG_WHISPER = 1 shl 4
        const val FLAG_SUB_OCTAVE = 1 shl 5

        fun computeFnv1a(bytes: ByteArray, length: Int): Int {
            var h = -0x7ee3623b // 2166136261u as signed Int
            for (i in 0 until length) {
                h = h xor (bytes[i].toInt() and 0xFF)
                h *= 0x01000193 // 16777619u
            }
            return h
        }

        fun isValidPacket(bytes: ByteArray?): Boolean {
            if (bytes == null || bytes.size != PACKET_SIZE) return false
            val buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
            if (buf.int != CONFIG_MAGIC) return false
            if (buf.int != CONFIG_VERSION) return false
            val stored = ByteBuffer.wrap(bytes, PACKET_SIZE - 4, 4).order(ByteOrder.LITTLE_ENDIAN).int
            return computeFnv1a(bytes, PACKET_SIZE - 4) == stored
        }

        fun fromPacketBytes(bytes: ByteArray?): VoiceConfig? {
            if (!isValidPacket(bytes) || bytes == null) return null
            val buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
            buf.int // magic
            buf.int // version
            val flags = buf.int
            val presetId = buf.int
            val sequence = buf.int
            val pitch = buf.float
            val formant = buf.float
            val eq = List(5) { buf.float }
            val robotFreq = buf.float
            val robotMix = buf.float
            val echoDelay = buf.float
            val echoFb = buf.float
            val echoMix = buf.float
            val chorusDepth = buf.float
            val chorusRate = buf.float
            val chorusMix = buf.float
            val tremRate = buf.float
            val tremDepth = buf.float
            val drive = buf.float
            val bcBits = buf.float
            val bcDs = buf.float
            val bpLow = buf.float
            val bpHigh = buf.float
            val whisperMix = buf.float
            val subOctMix = buf.float
            val gateDb = buf.float
            val gainDb = buf.float
            val wetMix = buf.float

            return VoiceConfig(
                enabled = (flags and FLAG_ENABLED) != 0,
                zeroLeak = (flags and FLAG_ZERO_LEAK) != 0,
                muteMic = (flags and FLAG_MUTE_MIC) != 0,
                bandpassEnabled = (flags and FLAG_BANDPASS) != 0,
                whisperEnabled = (flags and FLAG_WHISPER) != 0,
                subOctaveEnabled = (flags and FLAG_SUB_OCTAVE) != 0,
                preset = VoicePreset.fromId(presetId),
                sequence = sequence,
                pitchSemitones = pitch,
                formantShift = formant,
                eqBandsDb = eq,
                robotFreqHz = robotFreq,
                robotMix = robotMix,
                echoDelayMs = echoDelay,
                echoFeedback = echoFb,
                echoMix = echoMix,
                chorusDepthMs = chorusDepth,
                chorusRateHz = chorusRate,
                chorusMix = chorusMix,
                tremoloRateHz = tremRate,
                tremoloDepth = tremDepth,
                drive = drive,
                bitcrushBits = bcBits,
                bitcrushDownsample = bcDs,
                bandpassLowHz = bpLow,
                bandpassHighHz = bpHigh,
                whisperMix = whisperMix,
                subOctaveMix = subOctMix,
                noiseGateDb = gateDb,
                gainDb = gainDb,
                wetMix = wetMix
            )
        }

        fun fromJson(json: String?): VoiceConfig {
            if (json.isNullOrBlank()) return VoiceConfig()
            return try {
                val obj = JSONObject(json)
                val eqArr = obj.optJSONArray("eqBandsDb")
                val eq = List(5) { idx ->
                    if (eqArr != null && idx < eqArr.length()) eqArr.optDouble(idx, 0.0).toFloat() else 0f
                }
                VoiceConfig(
                    enabled = obj.optBoolean("enabled", false),
                    zeroLeak = obj.optBoolean("zeroLeak", true),
                    muteMic = obj.optBoolean("muteMic", false),
                    blockMediaRecorder = obj.optBoolean("blockMediaRecorder", false),
                    bandpassEnabled = obj.optBoolean("bandpassEnabled", false),
                    whisperEnabled = obj.optBoolean("whisperEnabled", false),
                    subOctaveEnabled = obj.optBoolean("subOctaveEnabled", false),
                    micHookEnabled = obj.optBoolean("micHookEnabled", true),
                    playbackHookEnabled = obj.optBoolean("playbackHookEnabled", true),
                    preset = VoicePreset.fromId(obj.optInt("preset", 0)),
                    sequence = obj.optInt("sequence", 1),
                    pitchSemitones = obj.optDouble("pitchSemitones", 0.0).toFloat(),
                    formantShift = obj.optDouble("formantShift", 0.0).toFloat(),
                    eqBandsDb = eq,
                    robotFreqHz = obj.optDouble("robotFreqHz", 0.0).toFloat(),
                    robotMix = obj.optDouble("robotMix", 0.0).toFloat(),
                    echoDelayMs = obj.optDouble("echoDelayMs", 0.0).toFloat(),
                    echoFeedback = obj.optDouble("echoFeedback", 0.0).toFloat(),
                    echoMix = obj.optDouble("echoMix", 0.0).toFloat(),
                    chorusDepthMs = obj.optDouble("chorusDepthMs", 0.0).toFloat(),
                    chorusRateHz = obj.optDouble("chorusRateHz", 1.5).toFloat(),
                    chorusMix = obj.optDouble("chorusMix", 0.0).toFloat(),
                    tremoloRateHz = obj.optDouble("tremoloRateHz", 0.0).toFloat(),
                    tremoloDepth = obj.optDouble("tremoloDepth", 0.0).toFloat(),
                    drive = obj.optDouble("drive", 0.0).toFloat(),
                    bitcrushBits = obj.optDouble("bitcrushBits", 16.0).toFloat(),
                    bitcrushDownsample = obj.optDouble("bitcrushDownsample", 1.0).toFloat(),
                    bandpassLowHz = obj.optDouble("bandpassLowHz", 300.0).toFloat(),
                    bandpassHighHz = obj.optDouble("bandpassHighHz", 3400.0).toFloat(),
                    whisperMix = obj.optDouble("whisperMix", 0.0).toFloat(),
                    subOctaveMix = obj.optDouble("subOctaveMix", 0.0).toFloat(),
                    noiseGateDb = obj.optDouble("noiseGateDb", -80.0).toFloat(),
                    gainDb = obj.optDouble("gainDb", 0.0).toFloat(),
                    wetMix = obj.optDouble("wetMix", 1.0).toFloat()
                )
            } catch (_: Throwable) {
                VoiceConfig()
            }
        }
    }
}
