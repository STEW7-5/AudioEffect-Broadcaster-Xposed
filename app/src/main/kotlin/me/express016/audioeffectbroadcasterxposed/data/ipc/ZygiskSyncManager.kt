package me.express016.audioeffectbroadcasterxposed.data.ipc

import android.content.Context
import android.content.Intent
import android.util.Base64
import android.util.Log
import me.express016.audioeffectbroadcasterxposed.ACTION_VOICE_CONFIG_UPDATED
import me.express016.audioeffectbroadcasterxposed.APP_CACHE_LIVE_CONFIG
import me.express016.audioeffectbroadcasterxposed.TAG
import me.express016.audioeffectbroadcasterxposed.ZYGISK_CONFIG_BIN
import me.express016.audioeffectbroadcasterxposed.ZYGISK_DATA_DIR
import me.express016.audioeffectbroadcasterxposed.ZYGISK_MODULE_PROP
import me.express016.audioeffectbroadcasterxposed.ZYGISK_TARGETS_TXT
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import java.io.File
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

data class ZygiskStatus(
    val hasRoot: Boolean = false,
    val moduleInstalled: Boolean = false,
    val moduleVersion: String = "غير مثبت",
    val lastSyncOk: Boolean = false
)

/**
 * Synchronizes VoiceConfig safely across all layers:
 * 1. Atomic local cacheDir/vf_live.bin write.
 * 2. Payload-less ACTION_VOICE_CONFIG_UPDATED invalidation ping (no sensitive data leaked or spoofable!).
 * 3. Synchronized root atomic write to /data/adb/voiceforge/{config.bin,targets.txt} (0700 / 0600 perms).
 */
object ZygiskSyncManager {
    private val pkgRegex = Regex("^[a-zA-Z0-9._]{1,255}$")
    private val rootSyncLock = Any()

    fun broadcastLiveUpdate(context: Context, config: VoiceConfig) {
        val packet = config.toPacketBytes()
        try {
            val dest = File(context.cacheDir, APP_CACHE_LIVE_CONFIG)
            val tmp = File(context.cacheDir, "$APP_CACHE_LIVE_CONFIG.tmp")
            tmp.writeBytes(packet)
            if (!tmp.renameTo(dest)) {
                dest.writeBytes(packet)
                tmp.delete()
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Failed writing local cache config: ${t.message}")
        }

        // Security: payload-less invalidation ping — target hooks reload from LSPosed XSharedPreferences!
        try {
            context.sendBroadcast(Intent(ACTION_VOICE_CONFIG_UPDATED))
        } catch (t: Throwable) {
            Log.w(TAG, "Broadcast invalidation ping failed: ${t.message}")
        }
    }

    fun syncToZygiskRoot(
        config: VoiceConfig,
        targets: Set<String>,
        allAppsMic: Boolean
    ): Boolean = synchronized(rootSyncLock) {
        val b64 = Base64.encodeToString(config.toPacketBytes(), Base64.NO_WRAP)
        val targetsContent = buildString {
            if (allAppsMic) appendLine("*")
            targets.filter { pkgRegex.matches(it) }.sorted().forEach { appendLine(it) }
        }
        val targetsB64 = Base64.encodeToString(
            targetsContent.toByteArray(Charsets.UTF_8), Base64.NO_WRAP
        )

        val cmd = buildString {
            append("mkdir -p '$ZYGISK_DATA_DIR' && chmod 700 '$ZYGISK_DATA_DIR' && ")
            append("printf '%s' '$b64' | base64 -d > '${ZYGISK_CONFIG_BIN}.tmp' && ")
            append("chmod 600 '${ZYGISK_CONFIG_BIN}.tmp' && ")
            append("mv -f '${ZYGISK_CONFIG_BIN}.tmp' '$ZYGISK_CONFIG_BIN' && ")
            append("printf '%s' '$targetsB64' | base64 -d > '${ZYGISK_TARGETS_TXT}.tmp' && ")
            append("chmod 600 '${ZYGISK_TARGETS_TXT}.tmp' && ")
            append("mv -f '${ZYGISK_TARGETS_TXT}.tmp' '$ZYGISK_TARGETS_TXT'")
            append(" || (rm -f '${ZYGISK_CONFIG_BIN}.tmp' '${ZYGISK_TARGETS_TXT}.tmp'; exit 1)")
        }

        return runSu(cmd) != null
    }

    fun checkStatus(): ZygiskStatus {
        val out = runSu("if [ \"$(id -u)\" = \"0\" ]; then echo __VF_ROOT__; if [ -f '$ZYGISK_MODULE_PROP' ]; then cat '$ZYGISK_MODULE_PROP'; fi; fi")
            ?: return ZygiskStatus(hasRoot = false, moduleInstalled = false, moduleVersion = "يتطلب Root")
        val lines = out.lineSequence().toList()
        if (lines.firstOrNull()?.trim() != "__VF_ROOT__") {
            return ZygiskStatus(hasRoot = false, moduleInstalled = false, moduleVersion = "يتطلب Root")
        }
        val versionLine = lines.firstOrNull { it.startsWith("version=") }
        if (versionLine == null) {
            return ZygiskStatus(hasRoot = true, moduleInstalled = false, moduleVersion = "غير مثبت")
        }
        val version = versionLine.substringAfter("=").trim().ifBlank { "مثبت" }
        return ZygiskStatus(
            hasRoot = true,
            moduleInstalled = true,
            moduleVersion = version,
            lastSyncOk = false
        )
    }

    private fun runSu(command: String): String? {
        return try {
            val proc = ProcessBuilder("su", "-c", command)
                .redirectErrorStream(true)
                .start()
            // Drain stream concurrently before waitFor() to prevent pipe buffer deadlock!
            val buf = StringBuilder()
            val reader = thread(isDaemon = true) {
                try {
                    proc.inputStream.bufferedReader().use { buf.append(it.readText()) }
                } catch (_: Throwable) {
                }
            }
            val finished = proc.waitFor(4, TimeUnit.SECONDS)
            if (!finished) {
                proc.destroyForcibly()
                return null
            }
            reader.join(500)
            val output = buf.toString()
            if (proc.exitValue() == 0) output else {
                Log.w(TAG, "su exit=${proc.exitValue()}: ${output.take(200)}")
                null
            }
        } catch (t: Throwable) {
            Log.w(TAG, "su failed: ${t.message}")
            null
        }
    }
}
