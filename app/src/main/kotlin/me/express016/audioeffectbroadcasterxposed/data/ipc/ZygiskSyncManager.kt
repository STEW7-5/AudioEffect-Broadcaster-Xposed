package me.express016.audioeffectbroadcasterxposed.data.ipc

import android.util.Base64
import android.util.Log
import me.express016.audioeffectbroadcasterxposed.TAG
import me.express016.audioeffectbroadcasterxposed.ZYGISK_CONFIG_BIN
import me.express016.audioeffectbroadcasterxposed.ZYGISK_DATA_DIR
import me.express016.audioeffectbroadcasterxposed.ZYGISK_MODULE_PROP
import me.express016.audioeffectbroadcasterxposed.ZYGISK_TARGETS_TXT
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

data class ZygiskStatus(
    val hasRoot: Boolean = false,
    val moduleInstalled: Boolean = false,
    val moduleVersion: String = "غير مثبت",
    val lastSyncOk: Boolean = false
)

/**
 * Pure-Zygisk root sync manager.
 * Atomically writes /data/adb/voiceforge/{config.bin,targets.txt} (0700 / 0600 perms).
 * The Zygisk companion daemon watches config.bin every 200ms and updates the sealed
 * read-only memfd page shared directly with targeted apps in RAM.
 */
object ZygiskSyncManager {
    private val pkgRegex = Regex("^[a-zA-Z0-9._]{1,255}$")
    private val rootSyncLock = Any()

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
            append("mkdir -p '$ZYGISK_DATA_DIR' && chown 0:0 '$ZYGISK_DATA_DIR' && chmod 700 '$ZYGISK_DATA_DIR' && ")
            append("printf '%s' '$b64' | base64 -d > '${ZYGISK_CONFIG_BIN}.tmp' && ")
            append("chown 0:0 '${ZYGISK_CONFIG_BIN}.tmp' && chmod 600 '${ZYGISK_CONFIG_BIN}.tmp' && ")
            append("mv -f '${ZYGISK_CONFIG_BIN}.tmp' '$ZYGISK_CONFIG_BIN' && ")
            append("printf '%s' '$targetsB64' | base64 -d > '${ZYGISK_TARGETS_TXT}.tmp' && ")
            append("chown 0:0 '${ZYGISK_TARGETS_TXT}.tmp' && chmod 600 '${ZYGISK_TARGETS_TXT}.tmp' && ")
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
