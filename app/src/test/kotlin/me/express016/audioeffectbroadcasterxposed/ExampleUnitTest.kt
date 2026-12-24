package me.express016.audioeffectbroadcasterxposed

import android.media.AudioFormat
import me.express016.audioeffectbroadcasterxposed.dsp.KotlinDspEngine
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import me.express016.audioeffectbroadcasterxposed.model.VoicePreset
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.sin
import kotlin.math.sqrt

class ExampleUnitTest {

    private fun sineWave(samples: Int, sr: Int, freqHz: Float, amp: Float = 0.5f): FloatArray {
        return FloatArray(samples) { i -> (sin(2.0 * PI * freqHz * i / sr) * amp).toFloat() }
    }

    private fun rms(samples: FloatArray, start: Int = samples.size / 4): Float {
        var sum = 0.0
        val count = (samples.size - start).coerceAtLeast(1)
        for (i in start until samples.size) {
            sum += samples[i].toDouble() * samples[i].toDouble()
        }
        return sqrt(sum / count).toFloat()
    }

    @Test
    fun packetAbiLayoutAndRoundTripAllPresets() {
        assertEquals(148, VoiceConfig.PACKET_SIZE)
        assertEquals(0x56464347, VoiceConfig.CONFIG_MAGIC)
        assertEquals(2, VoiceConfig.CONFIG_VERSION)

        val defaultPkt = VoiceConfig().toPacketBytes()
        assertEquals(148, defaultPkt.size)
        assertTrue(VoiceConfig.isValidPacket(defaultPkt))

        val buf = ByteBuffer.wrap(defaultPkt).order(ByteOrder.LITTLE_ENDIAN)
        assertEquals(VoiceConfig.CONFIG_MAGIC, buf.getInt(0))
        assertEquals(VoiceConfig.CONFIG_VERSION, buf.getInt(4))
        assertEquals(VoiceConfig.FLAG_ZERO_LEAK or VoiceConfig.FLAG_VOCAL_POLISH, buf.getInt(8))
        assertEquals(VoicePreset.FEMALE.id, buf.getInt(12))
        assertEquals(12.1f, buf.getFloat(20), 1e-6f)
        assertEquals(0.20f, buf.getFloat(128), 1e-6f)
        assertEquals(0.78f, buf.getFloat(132), 1e-6f)
        assertEquals(0.86f, buf.getFloat(136), 1e-6f)
        assertEquals(0.80f, buf.getFloat(140), 1e-6f)
        assertEquals(VoiceConfig.computeFnv1a(defaultPkt, 144), buf.getInt(144))

        for (preset in VoicePreset.entries) {
            val cfg = VoiceConfig().withPreset(preset).copy(enabled = true)
            val pkt = cfg.toPacketBytes()
            assertTrue("Preset $preset packet invalid", VoiceConfig.isValidPacket(pkt))
            val decoded = VoiceConfig.fromPacketBytes(pkt)
            assertNotNull("Preset $preset decoded null", decoded)
            assertEquals(preset, decoded!!.preset)
            assertEquals(cfg.pitchSemitones, decoded.pitchSemitones, 1e-6f)
            assertEquals(cfg.hissCutAmount, decoded.hissCutAmount, 1e-6f)
        }
    }

    @Test
    fun packetRejectsCorruptionAndEveryNonFiniteFloatField() {
        assertFalse(VoiceConfig.isValidPacket(null))
        assertFalse(VoiceConfig.isValidPacket(ByteArray(147)))
        assertFalse(VoiceConfig.isValidPacket(ByteArray(149)))

        val base = VoiceConfig().toPacketBytes()
        val flipped = base.copyOf().also { it[20] = (it[20].toInt() xor 1).toByte() }
        assertFalse(VoiceConfig.isValidPacket(flipped))

        // Corrupt EVERY single one of the 31 float fields with NaN, +Inf, -Inf + valid checksum
        for (badVal in floatArrayOf(Float.NaN, Float.POSITIVE_INFINITY, Float.NEGATIVE_INFINITY)) {
            for (offset in 20 until 144 step 4) {
                val pkt = base.copyOf()
                val bb = ByteBuffer.wrap(pkt).order(ByteOrder.LITTLE_ENDIAN)
                bb.putFloat(offset, badVal)
                bb.putInt(144, VoiceConfig.computeFnv1a(pkt, 144))
                assertFalse("Should reject $badVal at offset $offset", VoiceConfig.isValidPacket(pkt))
            }
        }
    }

    @Test
    fun presetIdsUniqueAndFromJsonRejectsOverflow() {
        val ids = VoicePreset.entries.map { it.id }.toSet()
        assertEquals((0..18).toSet(), ids)
        assertEquals(VoicePreset.FEMALE, VoicePreset.fromId(999))

        val overflowJson = """{"pitchSemitones": 1e300}"""
        val recovered = VoiceConfig.fromJson(overflowJson)
        assertTrue(VoiceConfig.isValidPacket(recovered.toPacketBytes()))
        assertEquals(12.1f, recovered.pitchSemitones, 1e-6f)
        assertEquals(17.5f, VoiceConfig().withPreset(VoicePreset.CHIPMUNK).pitchSemitones, 1e-6f)
        assertEquals(20.5f, VoiceConfig().withPreset(VoicePreset.HELIUM).pitchSemitones, 1e-6f)
    }

    @Test
    fun dspFiniteAndBoundedAcrossAllPresetsAt16kAnd48k() {
        val engine = KotlinDspEngine()
        for (sr in intArrayOf(16000, 48000)) {
            engine.prepare(sr, 2)
            for (preset in VoicePreset.entries) {
                val cfg = VoiceConfig().withPreset(preset).copy(enabled = true, zeroLeak = true)
                engine.setConfig(cfg)
                val tone = sineWave(sr / 10, sr, 121.5f, 0.7f)
                val stereo = FloatArray(tone.size * 2) { i -> tone[i / 2] }
                engine.processFloat(stereo, 0, stereo.size, 2)
                for (s in stereo) {
                    assertTrue("Non-finite sample at $sr Hz preset $preset", s.isFinite())
                    assertTrue("Out-of-bounds sample $s at $sr Hz preset $preset", abs(s) <= 1.0f)
                }
            }
        }
    }

    @Test
    fun dspMuteFailClosedAnd9400HzHissAttenuation() {
        val engine = KotlinDspEngine()
        engine.prepare(48000, 1)

        // Mute mic zeroes PCM16 & ByteBuffer PCM8=128
        engine.setConfig(VoiceConfig(enabled = true, muteMic = true))
        val pcm16 = ShortArray(256) { 12345 }
        engine.processPcm16(pcm16, 0, pcm16.size, 1)
        assertTrue(pcm16.all { it == 0.toShort() })

        val bb = ByteBuffer.allocateDirect(64)
        for (i in 0 until 64) bb.put(i, 200.toByte())
        engine.processByteBuffer(bb, 0, 64, AudioFormat.ENCODING_PCM_8BIT, 1)
        for (i in 0 until 64) assertEquals(128.toByte(), bb.get(i))

        // Unsupported ByteBuffer encoding zeros under zeroLeak
        engine.setConfig(VoiceConfig(enabled = true, zeroLeak = true))
        for (i in 0 until 64) bb.put(i, 42.toByte())
        engine.processByteBuffer(bb, 0, 64, 999, 1)
        for (i in 0 until 64) assertEquals(0.toByte(), bb.get(i))

        // Fail-closed on corrupt NaN config
        engine.setConfig(VoiceConfig(enabled = true, pitchSemitones = Float.NaN))
        val afterBad = FloatArray(128) { 0.5f }
        engine.processFloat(afterBad, 0, afterBad.size, 1)
        assertTrue(afterBad.all { it == 0f })

        // Pre-pitch 9.4kHz hiss notch strongly attenuates 9.4kHz peak at 48kHz even on NORMAL
        val hissNoCut = sineWave(9600, 48000, 9400f, 0.5f)
        val hissWithCut = hissNoCut.copyOf()
        engine.setConfig(VoiceConfig().withPreset(VoicePreset.NORMAL).copy(enabled = true, hissCutAmount = 0f, deEssAmount = 0f))
        engine.processFloat(hissNoCut, 0, hissNoCut.size, 1)
        engine.prepare(48000, 1)
        engine.setConfig(VoiceConfig().withPreset(VoicePreset.NORMAL).copy(enabled = true, hissCutAmount = 0.80f, deEssAmount = 0f))
        engine.processFloat(hissWithCut, 0, hissWithCut.size, 1)
        assertTrue("9.4kHz hiss should be strongly attenuated", rms(hissWithCut) < rms(hissNoCut) * 0.45f)
    }

    @Test
    fun dspStereoIsolationAndFuzzExtremeFiniteParams() {
        val engine = KotlinDspEngine()
        engine.prepare(48000, 2)
        engine.setConfig(VoiceConfig().withPreset(VoicePreset.FEMALE).copy(enabled = true))

        // Impulse only on Left channel -> Right channel stays exact 0
        val buf = FloatArray(200)
        buf[0] = 0.5f
        engine.processFloat(buf, 0, buf.size, 2)
        for (f in 0 until 100) {
            assertEquals("Stereo crosstalk on frame $f", 0f, buf[f * 2 + 1], 0f)
        }

        // Extreme valid finite modulation parameters must stay finite & bounded
        engine.setConfig(
            VoiceConfig(
                enabled = true,
                robotFreqHz = 1e9f,
                robotMix = 1f,
                tremoloRateHz = 1e9f,
                tremoloDepth = 1f,
                bitcrushBits = 4f,
                bitcrushDownsample = 1e12f,
                wetMix = 0.5f
            )
        )
        val fuzz = sineWave(2048, 48000, 200f, 0.6f)
        fuzz[10] = Float.NaN
        fuzz[11] = Float.POSITIVE_INFINITY
        engine.processFloat(fuzz, 0, fuzz.size, 1)
        assertTrue(fuzz.all { it.isFinite() && abs(it) <= 1.0f })
    }
}
