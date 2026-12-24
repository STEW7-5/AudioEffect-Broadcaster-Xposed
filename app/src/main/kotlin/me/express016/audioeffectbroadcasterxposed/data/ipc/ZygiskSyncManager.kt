package me.express016.audioeffectbroadcasterxposed.data.ipc

import android.content.Context
import android.content.Intent
import android.util.Base64
import android.util.Log
import me.express016.audioeffectbroadcasterxposed.ACTION_VOICE_CONFIG_UPDATED
import me.express016.audioeffectbroadcasterxposed.APP_CACHE_LIVE_CONFIG
import me.express016.audioeffectbroadcasterxposed.EXTRA_ALL_APPS_MIC
import me.express016.audioeffectbroadcasterxposed.EXTRA_BLOCK_MEDIA_RECORDER
import me.express016.audioeffectbroadcasterxposed.EXTRA_CONFIG_BYTES
import me.express016.audioeffectbroadcasterxposed.EXTRA_MUTE_MIC
import me.express016.audioeffectbroadcasterxposed.EXTRA_SEQUENCE
import me.express016.audioeffectbroadcasterxposed.EXTRA_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.EXTRA_VOICE_ENABLED
import me.express016.audioeffectbroadcasterxposed.EXTRA_ZERO_LEAK
import me.express016.audioeffectbroadcasterxposed.TAG
import me.express016.audioeffectbroadcasterxposed.ZYGISK_CONFIG_BIN
import me.express016.audioeffectbroadcasterxposed.ZYGISK_DATA_DIR
import me.express016.audioeffectbroadcasterxposed.ZYGISK_MODULE_PROP
import me.express016.audioeffectbroadcasterxposed.ZYGISK_TARGETS_TXT
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import java.io.File
import java.util.concurrent.TimeUnit

data class ZygiskStatus(
    val hasRoot: Boolean = false,
    val moduleInstalled: Boolean = false,
    val moduleVersion: String = "غير مثبت",
    val lastSyncOk: Boolean = false
)

/**
 * Synchronizes VoiceConfig across all layers:
 * 1. Local app cacheDir/vf_live.bin (for in-app preview / consistency).
 * 2. Broadcast ACTION_VOICE_CONFIG_UPDATED (instant live update to LSPosed hooks + target cacheDir/vf_live.bin).
 * 3. Root filesystem /data/adb/voiceforge/{config.bin,targets.txt} (read by Zygisk Companion at app launch).
 */
object ZygiskSyncManager {

    fun broadcastLiveUpdate(
        context: Context,
        config: VoiceConfig,
        targets: Set<String>,
        allAppsMic: Boolean
    ) {
        val packet = config.toPacketBytes()
        try {
            val f = File(context.cacheDir, APP_CACHE_LIVE_CONFIG)
            f.writeBytes(packet)
        } catch (t: Throwable) {
            Log.w(TAG, "Failed writing local cache config: ${t.message}")
        }

        val intent = Intent(ACTION_VOICE_CONFIG_UPDATED).apply {
            putExtra(EXTRA_CONFIG_BYTES, packet)
            putExtra(EXTRA_VOICE_ENABLED, config.enabled)
            putExtra(EXTRA_ZERO_LEAK, config.zeroLeak)
            putExtra(EXTRA_MUTE_MIC, config.muteMic)
            putExtra(EXTRA_BLOCK_MEDIA_RECORDER, config.blockMediaRecorder)
            putExtra(EXTRA_ALL_APPS_MIC, allAppsMic)
            putStringArrayListExtra(EXTRA_TARGET_PACKAGES, ArrayList(targets))
            putExtra(EXTRA_SEQUENCE, config.sequence)
        }
        try {
            context.sendBroadcast(intent)
        } catch (t: Throwable) {
            Log.w(TAG, "Broadcast live update failed: ${t.message}")
        }
    }

    fun syncToZygiskRoot(
        config: VoiceConfig,
        targets: Set<String>,
        allAppsMic: Boolean
    ): Boolean {
        val b64 = Base64.encodeToString(config.toPacketBytes(), Base64.NO_WRAP)
        val targetsContent = buildString {
            if (allAppsMic) {
                appendLine("*")
            }
            targets.sorted().forEach { appendLine(it) }
        }
        val targetsB64 = Base64.encodeToString(targetsContent.toByteArray(Charsets.UTF_8), Base64.NO_WRAP)

        // Atomic write via temp files so Zygisk Companion never sees a partial packet
        val cmd = buildString {
            append("mkdir -p $ZYGISK_DATA_DIR && ")
            append("echo '$b64' | base64 -d > ${ZYGISK_CONFIG_BIN}.tmp && ")
            append("chmod 644 ${ZYGISK_CONFIG_BIN}.tmp && ")
            append("mv -f ${ZYGISK_CONFIG_BIN}.tmp $ZYGISK_CONFIG_BIN && ")
            append("echo '$targetsB64' | base64 -d > ${ZYGISK_TARGETS_TXT}.tmp && ")
            append("chmod 644 ${ZYGISK_TARGETS_TXT}.tmp && ")
            append("mv -f ${ZYGISK_TARGETS_TXT}.tmp $ZYGISK_TARGETS_TXT")
        }

        return runSu(cmd) != null
    }

    fun checkStatus(): ZygiskStatus {
        val rootTest = runSu("id -u")
        val hasRoot = rootTest?.trim() == "0"
        if (!hasRoot) {
            return ZygiskStatus(hasRoot = false, moduleInstalled = false, moduleVersion = "يتطلب Root")
        }
        val prop = runSu("cat $ZYGISK_MODULE_PROP 2>/dev/null || echo MISSING") ?: "MISSING"
        if (prop.contains("MISSING") || prop.isBlank()) {
            return ZygiskStatus(hasRoot = true, moduleInstalled = false, moduleVersion = "غير مثبت")
        }
        val versionLine = prop.lineSequence().firstOrNull { it.startsWith("version=") }
        val version = versionLine?.substringAfter("=")?.trim().orEmpty().ifBlank { "مثبت" }
        return ZygiskStatus(
            hasRoot = true,
            moduleInstalled = true,
            moduleVersion = version,
            lastSyncOk = true
        )
    }

    private fun runSu(command: String): String? {
        return try {
            val proc = ProcessBuilder("su", "-c", command)
                .redirectErrorStream(true)
                .start()
            val finished = proc.waitFor(4, TimeUnit.SECONDS)
            if (!finished) {
                proc.destroyForcibly()
                return null
            }
            val output = proc.inputStream.bufferedReader().use { it.readText() }
            if (proc.exitValue() == 0) output else null
        } catch (t: Throwable) {
            Log.w(TAG, "su failed: ${t.message}")
            null
        }
    }
}
