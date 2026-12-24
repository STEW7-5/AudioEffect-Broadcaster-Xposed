package me.express016.audioeffectbroadcasterxposed.ui.screens.home

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import me.express016.audioeffectbroadcasterxposed.data.ipc.ZygiskStatus
import me.express016.audioeffectbroadcasterxposed.data.ipc.ZygiskSyncManager
import me.express016.audioeffectbroadcasterxposed.data.local.AppSettingsManager
import me.express016.audioeffectbroadcasterxposed.dsp.VoicePreviewEngine
import me.express016.audioeffectbroadcasterxposed.model.ExecutionMode
import me.express016.audioeffectbroadcasterxposed.model.SheetType
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import me.express016.audioeffectbroadcasterxposed.model.VoicePreset

class HomeViewModel(
    private val settings: AppSettingsManager,
    private val appContext: Context? = null
) : ViewModel() {

    private val checkedAppsState = MutableStateFlow<Set<String>>(emptySet())
    val checkedApps: StateFlow<Set<String>> = checkedAppsState.asStateFlow()

    private val micTargetAppsState = MutableStateFlow<Set<String>>(emptySet())
    val micTargetApps: StateFlow<Set<String>> = micTargetAppsState.asStateFlow()

    private val allAppsMicState = MutableStateFlow(false)
    val allAppsMic: StateFlow<Boolean> = allAppsMicState.asStateFlow()

    private val delayState = MutableStateFlow(0L)
    val delay: StateFlow<Long> = delayState.asStateFlow()

    private val executionModeState = MutableStateFlow(ExecutionMode.POST_HOOK)
    val executionMode: StateFlow<ExecutionMode> = executionModeState.asStateFlow()

    private val voiceConfigState = MutableStateFlow(VoiceConfig())
    val voiceConfig: StateFlow<VoiceConfig> = voiceConfigState.asStateFlow()

    private val zygiskStatusState = MutableStateFlow(ZygiskStatus())
    val zygiskStatus: StateFlow<ZygiskStatus> = zygiskStatusState.asStateFlow()

    private val syncMessageState = MutableStateFlow<String?>(null)
    val syncMessage: StateFlow<String?> = syncMessageState.asStateFlow()

    private val previewEngine = VoicePreviewEngine()
    val isPreviewRunning: StateFlow<Boolean> = previewEngine.isRunning
    val previewLevel: StateFlow<Float> = previewEngine.level

    var currentSheet by mutableStateOf(SheetType.NONE)
        private set

    private var syncDebounceJob: Job? = null

    init {
        viewModelScope.launch(Dispatchers.IO) {
            checkedAppsState.value = settings.getCheckedApps()
            micTargetAppsState.value = settings.getMicTargetApps()
            allAppsMicState.value = settings.getAllAppsMicHook()
            delayState.value = settings.getDelay()
            executionModeState.value = settings.getExecutionMode()
            voiceConfigState.value = settings.getVoiceConfig()
            zygiskStatusState.value = ZygiskSyncManager.checkStatus()
        }
    }

    fun refreshZygiskStatus() {
        viewModelScope.launch(Dispatchers.IO) {
            val status = ZygiskSyncManager.checkStatus()
            val ok = if (status.hasRoot) {
                ZygiskSyncManager.syncToZygiskRoot(
                    voiceConfigState.value,
                    micTargetAppsState.value,
                    allAppsMicState.value
                )
            } else {
                false
            }
            zygiskStatusState.value = status.copy(lastSyncOk = ok)
            appContext?.let {
                ZygiskSyncManager.broadcastLiveUpdate(
                    it, voiceConfigState.value, micTargetAppsState.value, allAppsMicState.value
                )
            }
            syncMessageState.value = when {
                !status.hasRoot -> "تم التحديث لـ LSPosed فقط (لا يوجد Root)"
                ok -> "تمت مزامنة LSPosed + Zygisk بنجاح"
                else -> "تم تحديث LSPosed — تعذرت الكتابة لـ Zygisk"
            }
            delay(2500)
            syncMessageState.value = null
        }
    }

    fun selectPreset(preset: VoicePreset) {
        updateVoiceConfig { it.withPreset(preset) }
    }

    fun toggleMasterEnabled() {
        updateVoiceConfig { it.copy(enabled = !it.enabled, sequence = it.sequence + 1) }
    }

    fun toggleZeroLeak() {
        updateVoiceConfig { it.copy(zeroLeak = !it.zeroLeak, sequence = it.sequence + 1) }
    }

    fun toggleMuteMic() {
        updateVoiceConfig { it.copy(muteMic = !it.muteMic, sequence = it.sequence + 1) }
    }

    fun toggleBlockMediaRecorder() {
        updateVoiceConfig {
            it.copy(blockMediaRecorder = !it.blockMediaRecorder, sequence = it.sequence + 1)
        }
    }

    fun toggleVocalPolish() {
        updateVoiceConfig {
            it.copy(vocalPolishEnabled = !it.vocalPolishEnabled, sequence = it.sequence + 1)
        }
    }

    fun updateVoiceParam(transform: (VoiceConfig) -> VoiceConfig) {
        updateVoiceConfig { cfg ->
            transform(cfg).copy(preset = VoicePreset.CUSTOM, sequence = cfg.sequence + 1)
        }
    }

    fun updateEqBand(index: Int, db: Float) {
        updateVoiceConfig { cfg ->
            val updated = cfg.eqBandsDb.toMutableList()
            while (updated.size < 5) updated.add(0f)
            if (index in 0..4) updated[index] = db.coerceIn(-12f, 12f)
            cfg.copy(eqBandsDb = updated, preset = VoicePreset.CUSTOM, sequence = cfg.sequence + 1)
        }
    }

    fun resetCustomParameters() {
        updateVoiceConfig { it.withPreset(VoicePreset.NORMAL) }
    }

    private fun updateVoiceConfig(transform: (VoiceConfig) -> VoiceConfig) {
        val next = transform(voiceConfigState.value)
        voiceConfigState.value = next
        previewEngine.updateConfig(next)

        // Immediate in-memory broadcast for live LSPosed audio hooks
        appContext?.let {
            ZygiskSyncManager.broadcastLiveUpdate(it, next, micTargetAppsState.value, allAppsMicState.value)
        }

        // Persist + Root Zygisk sync debounced cleanly so slider drags stay butter-smooth
        syncDebounceJob?.cancel()
        syncDebounceJob = viewModelScope.launch(Dispatchers.IO) {
            delay(180)
            settings.saveVoiceConfig(next)
            if (zygiskStatusState.value.hasRoot) {
                val ok = ZygiskSyncManager.syncToZygiskRoot(
                    next, micTargetAppsState.value, allAppsMicState.value
                )
                zygiskStatusState.update { it.copy(lastSyncOk = ok) }
            }
        }
    }

    fun toggleMicApp(packageName: String) {
        micTargetAppsState.update { currentSet ->
            val newSet = currentSet.toMutableSet()
            if (!newSet.add(packageName)) {
                newSet.remove(packageName)
            }
            viewModelScope.launch(Dispatchers.IO) {
                settings.saveMicTargetApps(newSet)
                appContext?.let {
                    ZygiskSyncManager.broadcastLiveUpdate(
                        it, voiceConfigState.value, newSet, allAppsMicState.value
                    )
                }
                if (zygiskStatusState.value.hasRoot) {
                    ZygiskSyncManager.syncToZygiskRoot(
                        voiceConfigState.value, newSet, allAppsMicState.value
                    )
                }
            }
            newSet
        }
    }

    fun toggleAllAppsMic() {
        val next = !allAppsMicState.value
        allAppsMicState.value = next
        viewModelScope.launch(Dispatchers.IO) {
            settings.saveAllAppsMicHook(next)
            appContext?.let {
                ZygiskSyncManager.broadcastLiveUpdate(
                    it, voiceConfigState.value, micTargetAppsState.value, next
                )
            }
            if (zygiskStatusState.value.hasRoot) {
                ZygiskSyncManager.syncToZygiskRoot(
                    voiceConfigState.value, micTargetAppsState.value, next
                )
            }
        }
    }

    fun toggleApp(packageName: String) {
        checkedAppsState.update { currentSet ->
            val newSet = currentSet.toMutableSet()
            if (!newSet.add(packageName)) {
                newSet.remove(packageName)
            }
            viewModelScope.launch(Dispatchers.IO) {
                settings.saveCheckedApps(newSet)
            }
            newSet
        }
    }

    fun saveDelay(value: Long) {
        delayState.value = value
        viewModelScope.launch(Dispatchers.IO) {
            settings.saveDelay(value)
        }
    }

    fun saveExecutionMode(value: ExecutionMode) {
        executionModeState.value = value
        viewModelScope.launch(Dispatchers.IO) {
            settings.saveExecutionMode(value)
        }
    }

    fun togglePreview() {
        if (previewEngine.isRunning.value) {
            previewEngine.stop()
        } else {
            previewEngine.start(voiceConfigState.value)
        }
    }

    fun stopPreview() {
        previewEngine.stop()
    }

    fun openSheet(type: SheetType) {
        currentSheet = type
    }

    fun onMenuItemClicked(itemId: String) {
        currentSheet = when (itemId) {
            "mic_target_apps" -> SheetType.MIC_TARGET_APPS
            "forced_audiotrack_apps" -> SheetType.FORCED_AUDIOTRACK_APPS
            "misc" -> SheetType.MISCELLANEOUS
            else -> SheetType.NONE
        }
    }

    fun dismissSheet() {
        currentSheet = SheetType.NONE
    }

    override fun onCleared() {
        super.onCleared()
        previewEngine.stop()
    }
}
