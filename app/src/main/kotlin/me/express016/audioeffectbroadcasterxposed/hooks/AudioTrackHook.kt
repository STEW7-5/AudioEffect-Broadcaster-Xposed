package me.express016.audioeffectbroadcasterxposed.hooks

import android.media.AudioTrack
import android.media.audiofx.AudioEffect
import android.os.Handler
import android.os.Looper
import android.util.Log
import de.robv.android.xposed.XC_MethodHook
import de.robv.android.xposed.XposedHelpers
import de.robv.android.xposed.callbacks.XC_LoadPackage
import me.express016.audioeffectbroadcasterxposed.TAG
import me.express016.audioeffectbroadcasterxposed.Utils.broadcastAudioEffectAction
import me.express016.audioeffectbroadcasterxposed.model.ExecutionMode
import me.express016.audioeffectbroadcasterxposed.toHook

private val mainHandler by lazy { Handler(Looper.getMainLooper()) }
private val pendingRunnables = java.util.concurrent.ConcurrentHashMap<Int, Runnable>()

private fun scheduleBroadcast(sessionId: Int, action: String, delay: Long) {
    pendingRunnables.remove(sessionId)?.let { mainHandler.removeCallbacks(it) }
    val r = Runnable {
        pendingRunnables.remove(sessionId)
        broadcastAudioEffectAction(sessionId, action)
    }
    pendingRunnables[sessionId] = r
    mainHandler.postDelayed(r, delay)
}

fun hookAudioTrack(
    lpparam: XC_LoadPackage.LoadPackageParam,
    delay: Long = 0,
    executionMode: ExecutionMode = ExecutionMode.POST_HOOK
) {
    try {
        val audioTrack = XposedHelpers.findClass("android.media.AudioTrack", lpparam.classLoader)

        Log.d(TAG, "Hooking ${audioTrack.name}")

        XposedHelpers.findAndHookMethod(
            audioTrack, "play", executionMode.toHook { param ->
                val track = param?.thisObject as? AudioTrack ?: return@toHook null
                val sessionId = try { track.audioSessionId } catch (_: Throwable) { 0 }
                if (sessionId <= 0) return@toHook null
                val stateOk = try {
                    if (executionMode == ExecutionMode.PRE_HOOK) {
                        track.state == AudioTrack.STATE_INITIALIZED
                    } else {
                        track.playState == AudioTrack.PLAYSTATE_PLAYING
                    }
                } catch (_: Throwable) { false }

                if (stateOk) {
                    scheduleBroadcast(
                        sessionId,
                        AudioEffect.ACTION_OPEN_AUDIO_EFFECT_CONTROL_SESSION,
                        delay
                    )
                }
            })

        arrayOf("pause", "stop").forEach { methodName ->
            XposedHelpers.findAndHookMethod(
                audioTrack, methodName, executionMode.toHook { param ->
                    val track = param?.thisObject as? AudioTrack ?: return@toHook param?.result
                    val sessionId = try { track.audioSessionId } catch (_: Throwable) { 0 }
                    if (sessionId > 0) {
                        scheduleBroadcast(
                            sessionId,
                            AudioEffect.ACTION_CLOSE_AUDIO_EFFECT_CONTROL_SESSION,
                            delay
                        )
                    }
                    return@toHook param?.result
                })
        }

        // Capture sessionId BEFORE native track is destroyed by release()!
        XposedHelpers.findAndHookMethod(audioTrack, "release", object : XC_MethodHook() {
            override fun beforeHookedMethod(param: MethodHookParam) {
                val track = param.thisObject as? AudioTrack ?: return
                val sessionId = try { track.audioSessionId } catch (_: Throwable) { 0 }
                if (sessionId > 0) {
                    scheduleBroadcast(
                        sessionId,
                        AudioEffect.ACTION_CLOSE_AUDIO_EFFECT_CONTROL_SESSION,
                        delay
                    )
                }
            }
        })
    } catch (e: Throwable) {
        Log.e(TAG, "hookAudioTrack Error", e)
    }
}
