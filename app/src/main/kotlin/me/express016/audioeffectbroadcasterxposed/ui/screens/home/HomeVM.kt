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
import kotlinx.coroutines.flow.updateAndGet
import kotlinx.coroutines.launch
import me.express016.audioeffectbroadcasterxposed.data.ipc.ZygiskStatus
import me.express016.audioeffectbroadcasterxposed.data.ipc.ZygiskSyncManager
import me.express016.audioeffectbroadcasterxposed.data.local.AppSettingsManager
import me.express016.audioeffectbroadcasterxposed.dsp.VoicePreviewEngine
import me.express016.audioeffectbroadcasterxposed.model.ExecutionMode
import me.express016.audioeffectbroadcasterxposed.model.SheetType
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import me.express016.audioeffectbroadcasterxposed.model.VoicePreset
import java.util.concurrent.atomic.AtomicBoolean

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

    private val checkedDirty = AtomicBoolean(false)
    private val targetsDirty = AtomicBoolean(false)
    private val allAppsDirty = AtomicBoolean(false)
    private val delayDirty = AtomicBoolean(false)
    private val modeDirty = AtomicBoolean(false)
    private val voiceDirty = AtomicBoolean(false)

    private val _settingsLoaded = MutableStateFlow(false)
    val settingsLoaded: StateFlow<Boolean> = _settingsLoaded.asStateFlow()

    private val previewEngine = VoicePreviewEngine()
    val isPreviewRunning: StateFlow<Boolean> = previewEngine.isRunning
    val previewLevel: StateFlow<Float> = previewEngine.level
    val previewError: StateFlow<String?> = previewEngine.error

    var currentSheet by mutableStateOf(SheetType.NONE)
        private set

    private var syncDebounceJob: Job? = null
    private var toastDismissJob: Job? = null

    init {
        viewModelScope.launch(Dispatchers.IO) {
            val loadedChecked = settings.getCheckedApps()
            val loadedTargets = settings.getMicTargetApps()
            val loadedAll = settings.getAllAppsMicHook()
            val loadedDelay = settings.getDelay()
            val loadedMode = settings.getExecutionMode()
            val loadedVoice = settings.getVoiceConfig()

            if (!checkedDirty.get()) checkedAppsState.value = loadedChecked
            if (!targetsDirty.get()) micTargetAppsState.value = loadedTargets
            if (!allAppsDirty.get()) allAppsMicState.value = loadedAll
            if (!delayDirty.get()) delayState.value = loadedDelay
            if (!modeDirty.get()) executionModeState.value = loadedMode
            if (!voiceDirty.get()) voiceConfigState.value = loadedVoice
            _settingsLoaded.value = true

            // Probe Zygisk/root immediately at startup so live sync works without manual Refresh!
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
        }
    }

    private fun showBanner(message: String) {
        toastDismissJob?.cancel()
        syncMessageState.value = message
        toastDismissJob = viewModelScope.launch {
            delay(2800)
            syncMessageState.value = null
        }
    }

    fun showInfoMessage(message: String) = showBanner(message)

    fun hasHeadsetConnected(): Boolean {
        val ctx = appContext ?: return true
        return previewEngine.hasHeadsetConnected(ctx)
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
            appContext?.let { ZygiskSyncManager.broadcastLiveUpdate(it, voiceConfigState.value) }
            showBanner(
                when {
                    !status.hasRoot -> "يتطلب صلاحية Root للمزامنة مع وحدة Zygisk"
                    !status.moduleInstalled -> "وحدة Zygisk غير مثبتة — ثبّتها وأعد التشغيل"
                    ok -> "تمت مزامنة الإعدادات الحيّة مع Zygisk (${status.moduleVersion})"
                    else -> "تعذرت الكتابة لمجلد Zygisk (/data/adb/voiceforge)"
                }
            )
        }
    }

    fun selectPreset(preset: VoicePreset) {
        updateVoiceConfig(immediatePersist = true) { it.withPreset(preset) }
    }

    fun toggleMasterEnabled() {
        updateVoiceConfig(immediatePersist = true) {
            it.copy(enabled = !it.enabled, sequence = it.sequence + 1)
        }
    }

    fun toggleZeroLeak() {
        updateVoiceConfig(immediatePersist = true) {
            it.copy(zeroLeak = !it.zeroLeak, sequence = it.sequence + 1)
        }
    }

    fun toggleMuteMic() {
        updateVoiceConfig(immediatePersist = true) {
            it.copy(muteMic = !it.muteMic, sequence = it.sequence + 1)
        }
    }

    fun toggleBlockMediaRecorder() {
        updateVoiceConfig(immediatePersist = true) {
            it.copy(blockMediaRecorder = !it.blockMediaRecorder, sequence = it.sequence + 1)
        }
    }

    fun toggleVocalPolish() {
        updateVoiceConfig(immediatePersist = true) {
            it.copy(vocalPolishEnabled = !it.vocalPolishEnabled, sequence = it.sequence + 1)
        }
    }

    fun updateVoiceParam(transform: (VoiceConfig) -> VoiceConfig) {
        updateVoiceConfig(immediatePersist = false) { cfg ->
            transform(cfg).copy(preset = VoicePreset.CUSTOM, sequence = cfg.sequence + 1)
        }
    }

    fun updateEqBand(index: Int, db: Float) {
        updateVoiceConfig(immediatePersist = false) { cfg ->
            val updated = cfg.eqBandsDb.toMutableList()
            while (updated.size < 5) updated.add(0f)
            if (index in 0..4) updated[index] = db.coerceIn(-12f, 12f)
            cfg.copy(eqBandsDb = updated, preset = VoicePreset.CUSTOM, sequence = cfg.sequence + 1)
        }
    }

    fun resetCustomParameters() {
        updateVoiceConfig(immediatePersist = true) { it.withPreset(VoicePreset.FEMALE) }
    }

    private fun updateVoiceConfig(
        immediatePersist: Boolean = false,
        transform: (VoiceConfig) -> VoiceConfig
    ) {
        voiceDirty.set(true)
        val next = voiceConfigState.updateAndGet(transform)
        previewEngine.updateConfig(next)

        // Debounce all disk I/O, broadcasts & root sync off the main thread!
        syncDebounceJob?.cancel()
        syncDebounceJob = viewModelScope.launch(Dispatchers.IO) {
            if (!immediatePersist) delay(160)
            settings.saveVoiceConfig(next)
            appContext?.let { ZygiskSyncManager.broadcastLiveUpdate(it, next) }
            if (zygiskStatusState.value.hasRoot) {
                val ok = ZygiskSyncManager.syncToZygiskRoot(
                    next, micTargetAppsState.value, allAppsMicState.value
                )
                zygiskStatusState.update { it.copy(lastSyncOk = ok) }
            }
        }
    }

    fun toggleMicApp(packageName: String) {
        targetsDirty.set(true)
        val newSet = micTargetAppsState.updateAndGet { currentSet ->
            currentSet.toMutableSet().apply {
                if (!add(packageName)) remove(packageName)
            }
        }
        viewModelScope.launch(Dispatchers.IO) {
            settings.saveMicTargetApps(newSet)
            appContext?.let { ZygiskSyncManager.broadcastLiveUpdate(it, voiceConfigState.value) }
            if (zygiskStatusState.value.hasRoot) {
                val ok = ZygiskSyncManager.syncToZygiskRoot(
                    voiceConfigState.value, newSet, allAppsMicState.value
                )
                zygiskStatusState.update { it.copy(lastSyncOk = ok) }
            }
        }
    }

    fun toggleAllAppsMic() {
        allAppsDirty.set(true)
        val next = allAppsMicState.updateAndGet { !it }
        viewModelScope.launch(Dispatchers.IO) {
            settings.saveAllAppsMicHook(next)
            appContext?.let { ZygiskSyncManager.broadcastLiveUpdate(it, voiceConfigState.value) }
            if (zygiskStatusState.value.hasRoot) {
                val ok = ZygiskSyncManager.syncToZygiskRoot(
                    voiceConfigState.value, micTargetAppsState.value, next
                )
                zygiskStatusState.update { it.copy(lastSyncOk = ok) }
            }
        }
    }

    fun toggleApp(packageName: String) {
        checkedDirty.set(true)
        val newSet = checkedAppsState.updateAndGet { currentSet ->
            currentSet.toMutableSet().apply {
                if (!add(packageName)) remove(packageName)
            }
        }
        viewModelScope.launch(Dispatchers.IO) {
            settings.saveCheckedApps(newSet)
        }
    }

    fun saveDelay(value: Long) {
        delayDirty.set(true)
        delayState.value = value
        viewModelScope.launch(Dispatchers.IO) {
            settings.saveDelay(value)
        }
    }

    fun saveExecutionMode(value: ExecutionMode) {
        modeDirty.set(true)
        executionModeState.value = value
        viewModelScope.launch(Dispatchers.IO) {
            settings.saveExecutionMode(value)
        }
    }

    fun startPreviewConfirmed() {
        if (voiceConfigState.value.muteMic) {
            showBanner("الميكروفون مكتوم حالياً — ألغِ الكتم لسماع صوتك")
        }
        previewEngine.start(voiceConfigState.value)
    }

    fun togglePreview() {
        if (previewEngine.isRunning.value) {
            previewEngine.stop()
        } else {
            val ctx = appContext
            if (ctx != null && !previewEngine.hasHeadsetConnected(ctx)) {
                showBanner("يُنصح بتوصيل سماعة أذن لتفادي صدى أو صفير الصوت")
            }
            if (voiceConfigState.value.muteMic) {
                showBanner("الميكروفون مكتوم حالياً — ألغِ الكتم لسماع صوتك")
            }
            previewEngine.start(voiceConfigState.value)
        }
    }

    fun stopPreview() {
        previewEngine.stop()
    }

    fun clearPreviewError() {
        previewEngine.clearError()
    }

    fun openSheet(type: SheetType) {
        currentSheet = type
    }

    fun dismissSheet() {
        currentSheet = SheetType.NONE
    }

    override fun onCleared() {
        super.onCleared()
        previewEngine.stop()
    }
}
