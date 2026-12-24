package me.express016.audioeffectbroadcasterxposed.hooks

import android.app.AndroidAppHelper
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.util.Log
import me.express016.audioeffectbroadcasterxposed.ACTION_VOICE_CONFIG_UPDATED
import me.express016.audioeffectbroadcasterxposed.APP_CACHE_LIVE_CONFIG
import me.express016.audioeffectbroadcasterxposed.CONFIG_PROVIDER_URI
import me.express016.audioeffectbroadcasterxposed.DEFAULT_MIC_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.EXTRA_ALL_APPS_MIC
import me.express016.audioeffectbroadcasterxposed.EXTRA_BLOCK_MEDIA_RECORDER
import me.express016.audioeffectbroadcasterxposed.EXTRA_CONFIG_BYTES
import me.express016.audioeffectbroadcasterxposed.EXTRA_MUTE_MIC
import me.express016.audioeffectbroadcasterxposed.EXTRA_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.TAG
import me.express016.audioeffectbroadcasterxposed.data.ipc.ConfigProvider
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import java.io.File
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Lives inside each LSPosed-hooked target process (e.g. Google Meet, WhatsApp, Discord).
 * Keeps the latest [VoiceConfig] synchronized via:
 *  - Exported [ConfigProvider] pull on startup / periodic refresh
 *  - [ACTION_VOICE_CONFIG_UPDATED] live broadcast receiver
 *  - Mirrors the verified 132-byte packet into target `cacheDir/vf_live.bin` so the
 *    Zygisk native AAudio/OpenSL hooks in the exact same process hot-reload instantly.
 */
object HookConfigClient {
    @Volatile
    var currentConfig: VoiceConfig = VoiceConfig(enabled = false, zeroLeak = true)
        private set

    @Volatile
    var targetPackages: Set<String> = DEFAULT_MIC_TARGET_PACKAGES
        private set

    @Volatile
    var allAppsMic: Boolean = false
        private set

    @Volatile
    var currentPackageName: String = ""

    @Volatile
    private var lastFetchMs: Long = 0L

    private val receiverRegistered = AtomicBoolean(false)
    private val listeners = ArrayList<(VoiceConfig) -> Unit>()
    private val lock = Any()

    fun addListener(listener: (VoiceConfig) -> Unit) {
        synchronized(lock) {
            listeners.add(listener)
        }
    }

    fun shouldProcessCurrentApp(): Boolean {
        val pkg = currentPackageName
        if (pkg.isEmpty()) return false
        return allAppsMic || targetPackages.contains(pkg)
    }

    fun ensureInitialized(context: Context? = null) {
        val ctx = context ?: AndroidAppHelper.currentApplication() ?: return
        if (currentPackageName.isEmpty()) {
            currentPackageName = ctx.packageName
        }

        if (receiverRegistered.compareAndSet(false, true)) {
            registerReceiver(ctx)
        }

        val now = System.currentTimeMillis()
        if (now - lastFetchMs > 2500L) {
            lastFetchMs = now
            refreshFromProvider(ctx)
        }
    }

    private fun registerReceiver(ctx: Context) {
        try {
            val filter = IntentFilter(ACTION_VOICE_CONFIG_UPDATED)
            val receiver = object : BroadcastReceiver() {
                override fun onReceive(context: Context?, intent: Intent?) {
                    if (intent == null) return
                    val bytes = intent.getByteArrayExtra(EXTRA_CONFIG_BYTES)
                    val targets = intent.getStringArrayListExtra(EXTRA_TARGET_PACKAGES)
                    val allApps = intent.getBooleanExtra(EXTRA_ALL_APPS_MIC, allAppsMic)
                    val blockMr = intent.getBooleanExtra(EXTRA_BLOCK_MEDIA_RECORDER, currentConfig.blockMediaRecorder)
                    val muteMic = intent.getBooleanExtra(EXTRA_MUTE_MIC, currentConfig.muteMic)

                    if (targets != null) {
                        targetPackages = targets.toSet()
                    }
                    allAppsMic = allApps

                    val parsed = VoiceConfig.fromPacketBytes(bytes)
                    if (parsed != null) {
                        applyConfig(
                            parsed.copy(
                                blockMediaRecorder = blockMr,
                                muteMic = muteMic || parsed.muteMic
                            ),
                            context ?: ctx,
                            bytes
                        )
                    }
                }
            }

            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                ctx.registerReceiver(receiver, filter, Context.RECEIVER_EXPORTED)
            } else {
                @Suppress("UnspecifiedRegisterReceiverFlag")
                ctx.registerReceiver(receiver, filter)
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Failed registering config receiver in $currentPackageName: ${t.message}")
            receiverRegistered.set(false)
        }
    }

    fun refreshFromProvider(context: Context? = null) {
        val ctx = context ?: AndroidAppHelper.currentApplication() ?: return
        try {
            val bundle: Bundle? = ctx.contentResolver.call(
                Uri.parse(CONFIG_PROVIDER_URI),
                ConfigProvider.METHOD_GET_CONFIG,
                null,
                null
            )
            if (bundle == null) return

            val bytes = bundle.getByteArray(EXTRA_CONFIG_BYTES)
            val targets = bundle.getStringArrayList(EXTRA_TARGET_PACKAGES)
            val allApps = bundle.getBoolean(EXTRA_ALL_APPS_MIC, false)
            val blockMr = bundle.getBoolean(EXTRA_BLOCK_MEDIA_RECORDER, false)

            if (targets != null) {
                targetPackages = targets.toSet()
            }
            allAppsMic = allApps

            val parsed = VoiceConfig.fromPacketBytes(bytes)
            if (parsed != null) {
                applyConfig(parsed.copy(blockMediaRecorder = blockMr), ctx, bytes)
            }
        } catch (t: Throwable) {
            // ContentProvider may be blocked by Android package visibility if app lacks query access;
            // keep last known config (default zeroLeak = true) rather than leaking raw audio.
            Log.w(TAG, "ConfigProvider fetch failed in $currentPackageName: ${t.message}")
        }
    }

    private fun applyConfig(config: VoiceConfig, ctx: Context?, rawPacket: ByteArray?) {
        currentConfig = config
        if (rawPacket != null && ctx != null && VoiceConfig.isValidPacket(rawPacket)) {
            try {
                // Bridge live packet into target app cacheDir so Zygisk native hooks can hot-reload
                val tmp = File(ctx.cacheDir, "$APP_CACHE_LIVE_CONFIG.tmp")
                val dest = File(ctx.cacheDir, APP_CACHE_LIVE_CONFIG)
                tmp.writeBytes(rawPacket)
                tmp.renameTo(dest)
            } catch (_: Throwable) {
            }
        }
        val snapshot = synchronized(lock) { listeners.toList() }
        snapshot.forEach { cb ->
            try {
                cb(config)
            } catch (_: Throwable) {
            }
        }
    }
}
