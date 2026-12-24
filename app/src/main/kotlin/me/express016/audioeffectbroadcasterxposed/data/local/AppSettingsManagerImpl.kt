package me.express016.audioeffectbroadcasterxposed.data.local

import android.content.SharedPreferences
import androidx.core.content.edit
import me.express016.audioeffectbroadcasterxposed.DEFAULT_FORCE_AUDIOTRACK_PACKAGES
import me.express016.audioeffectbroadcasterxposed.DEFAULT_MIC_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.PREFS_ALL_APPS_MIC_HOOK
import me.express016.audioeffectbroadcasterxposed.PREFS_DELAYS
import me.express016.audioeffectbroadcasterxposed.PREFS_EXECUTION_MODE
import me.express016.audioeffectbroadcasterxposed.PREFS_FORCED_AUDIOTRACK_PACKAGES
import me.express016.audioeffectbroadcasterxposed.PREFS_MIC_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.PREFS_VOICE_CONFIG_JSON
import me.express016.audioeffectbroadcasterxposed.model.ExecutionMode
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig

class AppSettingsManagerImpl(private val prefs: SharedPreferences) : AppSettingsManager {
    override fun getCheckedApps(): Set<String> {
        return prefs.getStringSet(
            PREFS_FORCED_AUDIOTRACK_PACKAGES, DEFAULT_FORCE_AUDIOTRACK_PACKAGES
        )?.toSet() ?: DEFAULT_FORCE_AUDIOTRACK_PACKAGES
    }

    override fun saveCheckedApps(apps: Set<String>) {
        prefs.edit(commit = true) { putStringSet(PREFS_FORCED_AUDIOTRACK_PACKAGES, apps.toSet()) }
    }

    override fun getMicTargetApps(): Set<String> {
        return prefs.getStringSet(
            PREFS_MIC_TARGET_PACKAGES, DEFAULT_MIC_TARGET_PACKAGES
        )?.toSet() ?: DEFAULT_MIC_TARGET_PACKAGES
    }

    override fun saveMicTargetApps(apps: Set<String>) {
        prefs.edit(commit = true) { putStringSet(PREFS_MIC_TARGET_PACKAGES, apps.toSet()) }
    }

    override fun getAllAppsMicHook(): Boolean {
        return prefs.getBoolean(PREFS_ALL_APPS_MIC_HOOK, false)
    }

    override fun saveAllAppsMicHook(enabled: Boolean) {
        prefs.edit(commit = true) { putBoolean(PREFS_ALL_APPS_MIC_HOOK, enabled) }
    }

    override fun getDelay(): Long {
        return prefs.getLong(PREFS_DELAYS, 0)
    }

    override fun saveDelay(value: Long) {
        prefs.edit(commit = true) { putLong(PREFS_DELAYS, value) }
    }

    override fun getExecutionMode(): ExecutionMode {
        val savedExecutionMode = prefs.getInt(PREFS_EXECUTION_MODE, ExecutionMode.POST_HOOK.ordinal)
        return ExecutionMode.entries.getOrElse(savedExecutionMode) { ExecutionMode.POST_HOOK }
    }

    override fun saveExecutionMode(mode: ExecutionMode) {
        prefs.edit(commit = true) { putInt(PREFS_EXECUTION_MODE, mode.ordinal) }
    }

    override fun getVoiceConfig(): VoiceConfig {
        return VoiceConfig.fromJson(prefs.getString(PREFS_VOICE_CONFIG_JSON, null))
    }

    override fun saveVoiceConfig(config: VoiceConfig) {
        prefs.edit(commit = true) { putString(PREFS_VOICE_CONFIG_JSON, config.toJson()) }
    }
}
