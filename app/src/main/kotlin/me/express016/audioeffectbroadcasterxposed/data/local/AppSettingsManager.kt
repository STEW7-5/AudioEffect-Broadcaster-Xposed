package me.express016.audioeffectbroadcasterxposed.data.local

import me.express016.audioeffectbroadcasterxposed.model.ExecutionMode
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig

interface AppSettingsManager {
    fun getCheckedApps(): Set<String>
    fun saveCheckedApps(apps: Set<String>)
    fun getMicTargetApps(): Set<String>
    fun saveMicTargetApps(apps: Set<String>)
    fun getAllAppsMicHook(): Boolean
    fun saveAllAppsMicHook(enabled: Boolean)
    fun getDelay(): Long
    fun saveDelay(value: Long)
    fun getExecutionMode(): ExecutionMode
    fun saveExecutionMode(mode: ExecutionMode)
    fun getVoiceConfig(): VoiceConfig
    fun saveVoiceConfig(config: VoiceConfig)
}
