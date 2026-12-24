package me.express016.audioeffectbroadcasterxposed.data.local

import android.content.SharedPreferences
import androidx.core.content.edit
import me.express016.audioeffectbroadcasterxposed.DEFAULT_MIC_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.PREFS_ALL_APPS_MIC_HOOK
import me.express016.audioeffectbroadcasterxposed.PREFS_MIC_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.PREFS_VOICE_CONFIG_JSON
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig

class AppSettingsManagerImpl(private val prefs: SharedPreferences) : AppSettingsManager {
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

    override fun getVoiceConfig(): VoiceConfig {
        return VoiceConfig.fromJson(prefs.getString(PREFS_VOICE_CONFIG_JSON, null))
    }

    override fun saveVoiceConfig(config: VoiceConfig) {
        prefs.edit(commit = true) { putString(PREFS_VOICE_CONFIG_JSON, config.toJson()) }
    }
}
