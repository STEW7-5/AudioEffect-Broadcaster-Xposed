package me.express016.audioeffectbroadcasterxposed

import android.util.Log
import androidx.annotation.Keep
import de.robv.android.xposed.IXposedHookLoadPackage
import de.robv.android.xposed.XC_MethodHook
import de.robv.android.xposed.XC_MethodReplacement
import de.robv.android.xposed.XSharedPreferences
import de.robv.android.xposed.XposedHelpers
import de.robv.android.xposed.callbacks.XC_LoadPackage
import me.express016.audioeffectbroadcasterxposed.hooks.HookConfigClient
import me.express016.audioeffectbroadcasterxposed.hooks.hookAudioRecord
import me.express016.audioeffectbroadcasterxposed.hooks.hookAudioTrack
import me.express016.audioeffectbroadcasterxposed.hooks.hookExoPlayerImpl
import me.express016.audioeffectbroadcasterxposed.model.ExecutionMode

class Hook @Keep constructor() : IXposedHookLoadPackage {
    val prefs: XSharedPreferences by lazy {
        XSharedPreferences(BuildConfig.APPLICATION_ID, PREFS).apply {
            makeWorldReadable()
            reload()
        }
    }

    override fun handleLoadPackage(lpparam: XC_LoadPackage.LoadPackageParam) {
        when (lpparam.packageName) {
            BuildConfig.APPLICATION_ID -> {
                val appClazz =
                    lpparam.classLoader.loadClass("${BuildConfig.APPLICATION_ID}.MainActivity")

                XposedHelpers.findAndHookMethod(
                    appClazz, "isModuleActive", XC_MethodReplacement.returnConstant(true)
                )

                Log.d(TAG, "Hooked self module status check")
            }

            else -> {
                // Skip system_server or android core framework for mic DSP hooking
                if (lpparam.packageName == "android") return

                val forceAudioTrackPackages = try {
                    prefs.reload()
                    prefs.getStringSet(
                        PREFS_FORCED_AUDIOTRACK_PACKAGES,
                        DEFAULT_FORCE_AUDIOTRACK_PACKAGES
                    ) ?: DEFAULT_FORCE_AUDIOTRACK_PACKAGES
                } catch (_: Throwable) {
                    DEFAULT_FORCE_AUDIOTRACK_PACKAGES
                }

                val delay = try {
                    prefs.getLong(PREFS_DELAYS, 0L)
                } catch (_: Throwable) {
                    0L
                }

                val executionMode = try {
                    ExecutionMode.entries.getOrElse(
                        prefs.getInt(PREFS_EXECUTION_MODE, ExecutionMode.POST_HOOK.ordinal)
                    ) { ExecutionMode.POST_HOOK }
                } catch (_: Throwable) {
                    ExecutionMode.POST_HOOK
                }

                // 1. Original playback broadcaster hooks (ExoPlayer / AudioTrack -> Wavelet / ViPER)
                if (forceAudioTrackPackages.contains(lpparam.packageName)) {
                    hookAudioTrack(lpparam, delay, executionMode)
                } else {
                    val hookedExoPlayerImpl = hookExoPlayerImpl(lpparam, delay, executionMode)
                    if (!hookedExoPlayerImpl) {
                        hookAudioTrack(lpparam, delay, executionMode)
                    }
                }

                // 2. VoiceForge Java microphone DSP & zero-leak hooks (AudioRecord + MediaRecorder)
                HookConfigClient.currentPackageName = lpparam.packageName
                hookAudioRecord(lpparam)

                Log.d(TAG, "VoiceForge Java hooks attached to ${lpparam.packageName}")
            }
        }
    }
}

fun ExecutionMode.toHook(block: (XC_MethodHook.MethodHookParam?) -> Any?): XC_MethodHook {
    return when (this@toHook) {
        ExecutionMode.PRE_HOOK -> {
            object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam?) {
                    block(param)
                }
            }
        }

        ExecutionMode.POST_HOOK -> {
            object : XC_MethodHook() {
                override fun afterHookedMethod(param: MethodHookParam?) {
                    block(param)
                }
            }
        }
    }
}
