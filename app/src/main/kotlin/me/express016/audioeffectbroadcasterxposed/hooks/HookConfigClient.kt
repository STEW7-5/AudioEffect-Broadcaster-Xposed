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
import de.robv.android.xposed.XSharedPreferences
import me.express016.audioeffectbroadcasterxposed.ACTION_VOICE_CONFIG_UPDATED
import me.express016.audioeffectbroadcasterxposed.APP_CACHE_LIVE_CONFIG
import me.express016.audioeffectbroadcasterxposed.BuildConfig
import me.express016.audioeffectbroadcasterxposed.CONFIG_PROVIDER_URI
import me.express016.audioeffectbroadcasterxposed.DEFAULT_MIC_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.EXTRA_ALL_APPS_MIC
import me.express016.audioeffectbroadcasterxposed.EXTRA_BLOCK_MEDIA_RECORDER
import me.express016.audioeffectbroadcasterxposed.EXTRA_CONFIG_BYTES
import me.express016.audioeffectbroadcasterxposed.EXTRA_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.PREFS
import me.express016.audioeffectbroadcasterxposed.PREFS_ALL_APPS_MIC_HOOK
import me.express016.audioeffectbroadcasterxposed.PREFS_MIC_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.PREFS_VOICE_CONFIG_JSON
import me.express016.audioeffectbroadcasterxposed.TAG
import me.express016.audioeffectbroadcasterxposed.data.ipc.ConfigProvider
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import java.io.File
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong

/**
 * Lives inside each LSPosed-hooked target process.
 * Secure, non-blocking config sync across Android 7..16:
 *  - LSPosed New XSharedPreferences (immune to Android 11-16 <queries> & spoofed broadcasts!)
 *  - Payload-less ACTION_VOICE_CONFIG_UPDATED invalidation ping triggers immediate XPrefs reload
 *  - ContentProvider fallback if XPrefs is unreadable
 *  - Background single-thread executor writes target cacheDir/vf_live.bin atomically for Zygisk Native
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

    private val lastFetchMs = AtomicLong(0L)
    private val lastRegisterAttemptMs = AtomicLong(0L)
    private val receiverRegistered = AtomicBoolean(false)
    private val loadedOnce = AtomicBoolean(false)
    private val fileWriteLock = Any()

    private val bgExecutor = Executors.newSingleThreadExecutor { r ->
        Thread(r, "VF-ConfigSync").apply { isDaemon = true }
    }

    private val xPrefs: XSharedPreferences? by lazy {
        try {
            XSharedPreferences(BuildConfig.APPLICATION_ID, PREFS)
        } catch (_: Throwable) {
            null
        }
    }

    fun shouldProcessCurrentApp(): Boolean {
        val pkg = currentPackageName
        if (pkg.isEmpty()) return false
        return allAppsMic || targetPackages.contains(pkg)
    }

    fun ensureInitialized(context: Context? = null, forceAsyncRefresh: Boolean = false) {
        val ctx = context ?: AndroidAppHelper.currentApplication()
        if (ctx != null && currentPackageName.isEmpty()) {
            currentPackageName = ctx.packageName
        }

        val now = System.currentTimeMillis()
        if (ctx != null && !receiverRegistered.get()) {
            val prevAttempt = lastRegisterAttemptMs.get()
            if (now - prevAttempt > 10_000L && lastRegisterAttemptMs.compareAndSet(prevAttempt, now)) {
                registerReceiver(ctx)
            }
        }

        val prevFetch = lastFetchMs.get()
        if (forceAsyncRefresh || (now - prevFetch > 1800L && lastFetchMs.compareAndSet(prevFetch, now))) {
            if (forceAsyncRefresh) lastFetchMs.set(now)
            val appCtx = ctx?.applicationContext ?: ctx
            bgExecutor.execute {
                val ok = refreshFromXSharedPreferences(appCtx, forceReload = forceAsyncRefresh)
                if (!ok && appCtx != null) {
                    refreshFromProvider(appCtx)
                }
            }
        }
    }

    private fun registerReceiver(ctx: Context) {
        if (!receiverRegistered.compareAndSet(false, true)) return
        try {
            val filter = IntentFilter(ACTION_VOICE_CONFIG_UPDATED)
            val receiver = object : BroadcastReceiver() {
                override fun onReceive(context: Context?, intent: Intent?) {
                    // Security: treat broadcast strictly as an invalidation ping — NEVER trust extras!
                    ensureInitialized(context ?: ctx, forceAsyncRefresh = true)
                }
            }

            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                ctx.registerReceiver(receiver, filter, Context.RECEIVER_EXPORTED)
            } else {
                @Suppress("UnspecifiedRegisterReceiverFlag")
                ctx.registerReceiver(receiver, filter)
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Failed registering config ping receiver in $currentPackageName: ${t.message}")
            receiverRegistered.set(false)
        }
    }

    private fun refreshFromXSharedPreferences(ctx: Context?, forceReload: Boolean): Boolean {
        val prefs = xPrefs ?: return false
        return try {
            val file = prefs.file
            if (file == null || !file.canRead()) return false
            if (loadedOnce.get() && !forceReload && !prefs.hasFileChanged()) return true

            prefs.reload()
            val json = prefs.getString(PREFS_VOICE_CONFIG_JSON, null) ?: return false
            val parsed = VoiceConfig.fromJson(json)
            val targets = prefs.getStringSet(PREFS_MIC_TARGET_PACKAGES, DEFAULT_MIC_TARGET_PACKAGES)
                ?.toSet() ?: DEFAULT_MIC_TARGET_PACKAGES
            val allApps = prefs.getBoolean(PREFS_ALL_APPS_MIC_HOOK, false)

            targetPackages = targets
            allAppsMic = allApps
            loadedOnce.set(true)
            applyConfig(parsed, ctx)
            true
        } catch (t: Throwable) {
            Log.w(TAG, "XSharedPreferences read skipped in $currentPackageName: ${t.message}")
            false
        }
    }

    private fun refreshFromProvider(ctx: Context) {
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

            if (targets != null) targetPackages = targets.toSet()
            allAppsMic = allApps

            val parsed = VoiceConfig.fromPacketBytes(bytes)
            if (parsed != null) {
                applyConfig(parsed.copy(blockMediaRecorder = blockMr), ctx)
            }
        } catch (t: Throwable) {
            Log.w(TAG, "ConfigProvider fetch failed in $currentPackageName: ${t.message}")
        }
    }

    private fun applyConfig(config: VoiceConfig, ctx: Context?) {
        // Monotonicity guard: never let an older config rollback a newer sequence
        val prev = currentConfig
        if (config.sequence < prev.sequence && loadedOnce.get()) {
            return
        }
        currentConfig = config

        if (ctx != null) {
            val packet = config.toPacketBytes()
            if (VoiceConfig.isValidPacket(packet)) {
                synchronized(fileWriteLock) {
                    try {
                        val dest = File(ctx.cacheDir, APP_CACHE_LIVE_CONFIG)
                        val tmp = File(ctx.cacheDir, "$APP_CACHE_LIVE_CONFIG.${Thread.currentThread().id}.tmp")
                        tmp.writeBytes(packet)
                        if (!tmp.renameTo(dest)) {
                            dest.writeBytes(packet)
                            tmp.delete()
                        }
                    } catch (_: Throwable) {
                    }
                }
            }
        }
    }
}
