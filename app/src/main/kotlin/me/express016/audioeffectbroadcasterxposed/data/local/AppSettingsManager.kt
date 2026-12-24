package me.express016.audioeffectbroadcasterxposed.data.local

import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig

interface AppSettingsManager {
    fun getMicTargetApps(): Set<String>
    fun saveMicTargetApps(apps: Set<String>)
    fun getAllAppsMicHook(): Boolean
    fun saveAllAppsMicHook(enabled: Boolean)
    fun getVoiceConfig(): VoiceConfig
    fun saveVoiceConfig(config: VoiceConfig)
}
