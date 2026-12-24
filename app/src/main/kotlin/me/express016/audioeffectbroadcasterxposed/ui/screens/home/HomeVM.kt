package me.express016.audioeffectbroadcasterxposed.ui.screens.home

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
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
import me.express016.audioeffectbroadcasterxposed.model.SheetType
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import me.express016.audioeffectbroadcasterxposed.model.VoicePreset

@OptIn(ExperimentalCoroutinesApi::class)
class HomeViewModel(
    private val settings: AppSettingsManager,
    private val appContext: Context? = null
) : ViewModel() {

    private val micTargetAppsState = MutableStateFlow<Set<String>>(emptySet())
    val micTargetApps: StateFlow<Set<String>> = micTargetAppsState.asStateFlow()

    private val allAppsMicState = MutableStateFlow(false)
    val allAppsMic: StateFlow<Boolean> = allAppsMicState.asStateFlow()

    private val voiceConfigState = MutableStateFlow(VoiceConfig())
    val voiceConfig: StateFlow<VoiceConfig> = voiceConfigState.asStateFlow()

    private val zygiskStatusState = MutableStateFlow(ZygiskStatus())
    val zygiskStatus: StateFlow<ZygiskStatus> = zygiskStatusState.asStateFlow()

    private val syncMessageState = MutableStateFlow<String?>(null)
    val syncMessage: StateFlow<String?> = syncMessageState.asStateFlow()

    private val _settingsLoaded = MutableStateFlow(false)
    val settingsLoaded: StateFlow<Boolean> = _settingsLoaded.asStateFlow()

    private val previewEngine = VoicePreviewEngine()
    val isPreviewRunning: StateFlow<Boolean> = previewEngine.isRunning
    val previewLevel: StateFlow<Float> = previewEngine.level
    val previewError: StateFlow<String?> = previewEngine.error

    var currentSheet by mutableStateOf(SheetType.NONE)
        private set

    // Single sequential dispatcher guarantees all disk & root writes execute strictly in order!
    private val ioSerial = Dispatchers.IO.limitedParallelism(1)
    private var syncDebounceJob: Job? = null
    private var toastDismissJob: Job? = null

    init {
        viewModelScope.launch(ioSerial) {
            val loadedTargets = settings.getMicTargetApps()
            val loadedAll = settings.getAllAppsMicHook()
            val loadedVoice = settings.getVoiceConfig()

            micTargetAppsState.value = loadedTargets
            allAppsMicState.value = loadedAll
            voiceConfigState.value = loadedVoice
            _settingsLoaded.value = true

            val status = ZygiskSyncManager.checkStatus()
            val ok = if (status.hasRoot && status.moduleInstalled) {
                ZygiskSyncManager.syncToZygiskRoot(loadedVoice, loadedTargets, loadedAll)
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
        viewModelScope.launch(ioSerial) {
            val status = ZygiskSyncManager.checkStatus()
            val ok = if (status.hasRoot && status.moduleInstalled) {
                ZygiskSyncManager.syncToZygiskRoot(
                    voiceConfigState.value,
                    micTargetAppsState.value,
                    allAppsMicState.value
                )
            } else {
                false
            }
            zygiskStatusState.value = status.copy(lastSyncOk = ok)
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

    private fun schedulePersistAndSync(immediate: Boolean = false) {
        syncDebounceJob?.cancel()
        syncDebounceJob = viewModelScope.launch(ioSerial) {
            if (!immediate) delay(160)
            // Always read LATEST StateFlow snapshots — never stale captured values!
            val cfg = voiceConfigState.value
            val targets = micTargetAppsState.value
            val allApps = allAppsMicState.value
            settings.saveVoiceConfig(cfg)
            settings.saveMicTargetApps(targets)
            settings.saveAllAppsMicHook(allApps)

            var status = zygiskStatusState.value
            if (!status.hasRoot || !status.moduleInstalled) {
                status = ZygiskSyncManager.checkStatus()
            }
            val ok = if (status.hasRoot && status.moduleInstalled) {
                ZygiskSyncManager.syncToZygiskRoot(cfg, targets, allApps)
            } else {
                false
            }
            zygiskStatusState.update {
                status.copy(lastSyncOk = ok)
            }
        }
    }

    fun selectPreset(preset: VoicePreset) {
        if (!_settingsLoaded.value) return
        updateVoiceConfig(immediatePersist = true) { it.withPreset(preset) }
    }

    fun toggleMasterEnabled() {
        if (!_settingsLoaded.value) return
        updateVoiceConfig(immediatePersist = true) {
            it.copy(enabled = !it.enabled, sequence = it.sequence + 1)
        }
    }

    fun toggleZeroLeak() {
        if (!_settingsLoaded.value) return
        updateVoiceConfig(immediatePersist = true) {
            it.copy(zeroLeak = !it.zeroLeak, sequence = it.sequence + 1)
        }
    }

    fun toggleMuteMic() {
        if (!_settingsLoaded.value) return
        val next = updateVoiceConfig(immediatePersist = true) {
            it.copy(muteMic = !it.muteMic, sequence = it.sequence + 1)
        }
        if (next.muteMic && previewEngine.isRunning.value) {
            previewEngine.stop()
            showBanner("تم إيقاف التجربة بسبب كتم الميكروفون")
        }
    }

    fun toggleVocalPolish() {
        if (!_settingsLoaded.value) return
        updateVoiceConfig(immediatePersist = true) {
            it.copy(vocalPolishEnabled = !it.vocalPolishEnabled, sequence = it.sequence + 1)
        }
    }

    fun updateVoiceParam(transform: (VoiceConfig) -> VoiceConfig) {
        if (!_settingsLoaded.value) return
        updateVoiceConfig(immediatePersist = false) { cfg ->
            transform(cfg).copy(preset = VoicePreset.CUSTOM, sequence = cfg.sequence + 1)
        }
    }

    fun updateEqBand(index: Int, db: Float) {
        if (!_settingsLoaded.value) return
        updateVoiceConfig(immediatePersist = false) { cfg ->
            val updated = cfg.eqBandsDb.toMutableList()
            while (updated.size < 5) updated.add(0f)
            if (index in 0..4) updated[index] = db.coerceIn(-12f, 12f)
            cfg.copy(eqBandsDb = updated, preset = VoicePreset.CUSTOM, sequence = cfg.sequence + 1)
        }
    }

    fun resetCustomParameters() {
        if (!_settingsLoaded.value) return
        updateVoiceConfig(immediatePersist = true) { it.withPreset(VoicePreset.FEMALE) }
    }

    private fun updateVoiceConfig(
        immediatePersist: Boolean = false,
        transform: (VoiceConfig) -> VoiceConfig
    ): VoiceConfig {
        val next = voiceConfigState.updateAndGet(transform)
        previewEngine.updateConfig(next)
        schedulePersistAndSync(immediate = immediatePersist)
        return next
    }

    fun toggleMicApp(packageName: String) {
        if (!_settingsLoaded.value) return
        micTargetAppsState.update { currentSet ->
            currentSet.toMutableSet().apply {
                if (!add(packageName)) remove(packageName)
            }
        }
        schedulePersistAndSync(immediate = true)
    }

    fun toggleAllAppsMic() {
        if (!_settingsLoaded.value) return
        allAppsMicState.update { !it }
        schedulePersistAndSync(immediate = true)
    }

    fun startPreviewConfirmed() {
        if (voiceConfigState.value.muteMic) {
            showBanner("الميكروفون مكتوم حالياً — ألغِ الكتم أولاً لتجربة صوتك")
            return
        }
        previewEngine.start(voiceConfigState.value)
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
