package me.express016.audioeffectbroadcasterxposed.hooks

import android.media.audiofx.AudioEffect
import android.os.Handler
import android.os.Looper
import android.util.Log
import de.robv.android.xposed.XposedHelpers
import de.robv.android.xposed.callbacks.XC_LoadPackage
import me.express016.audioeffectbroadcasterxposed.TAG
import me.express016.audioeffectbroadcasterxposed.Utils.broadcastAudioEffectAction
import me.express016.audioeffectbroadcasterxposed.model.ExecutionMode
import me.express016.audioeffectbroadcasterxposed.toHook

private val exoHandler by lazy { Handler(Looper.getMainLooper()) }
private val exoPending = java.util.concurrent.ConcurrentHashMap<Int, Runnable>()

fun hookExoPlayerImpl(
    lpparam: XC_LoadPackage.LoadPackageParam,
    delay: Long = 0,
    executionMode: ExecutionMode = ExecutionMode.POST_HOOK
): Boolean {
    try {
        val exoPlayerImpl = findExoPlayerImplClass(lpparam.classLoader) ?: return false

        Log.d(TAG, "Hooking ${exoPlayerImpl.name}")

        XposedHelpers.findAndHookMethod(
            exoPlayerImpl, "setPlayWhenReady", Boolean::class.javaPrimitiveType,
            executionMode.toHook { param ->
                val playerInstance = param?.thisObject ?: return@toHook null
                val playWhenReady = param.args?.getOrNull(0) as? Boolean ?: return@toHook null

                val action = if (playWhenReady) {
                    AudioEffect.ACTION_OPEN_AUDIO_EFFECT_CONTROL_SESSION
                } else {
                    AudioEffect.ACTION_CLOSE_AUDIO_EFFECT_CONTROL_SESSION
                }

                val audioSessionId = try {
                    XposedHelpers.callMethod(playerInstance, "getAudioSessionId") as? Int ?: 0
                } catch (_: Throwable) {
                    0
                }
                if (audioSessionId <= 0) return@toHook null

                exoPending.remove(audioSessionId)?.let { exoHandler.removeCallbacks(it) }
                val r = Runnable {
                    exoPending.remove(audioSessionId)
                    broadcastAudioEffectAction(audioSessionId, action)
                }
                exoPending[audioSessionId] = r
                exoHandler.postDelayed(r, delay)
            })

        return true
    } catch (e: Throwable) {
        Log.e(TAG, "hookExoPlayerImpl Error", e)
        return false
    }
}

private fun findExoPlayerImplClass(classLoader: ClassLoader): Class<*>? {
    val classNames = listOf(
        "androidx.media3.exoplayer.ExoPlayerImpl",
        "com.google.android.exoplayer2.ExoPlayerImpl",
    )

    for (className in classNames) {
        try {
            return XposedHelpers.findClass(className, classLoader)
        } catch (_: XposedHelpers.ClassNotFoundError) {
        }
    }

    return null
}
