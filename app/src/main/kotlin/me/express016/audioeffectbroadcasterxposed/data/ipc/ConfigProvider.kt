package me.express016.audioeffectbroadcasterxposed.data.ipc

import android.content.ContentProvider
import android.content.ContentValues
import android.content.Context
import android.database.Cursor
import android.net.Uri
import android.os.Bundle
import me.express016.audioeffectbroadcasterxposed.EXTRA_ALL_APPS_MIC
import me.express016.audioeffectbroadcasterxposed.EXTRA_BLOCK_MEDIA_RECORDER
import me.express016.audioeffectbroadcasterxposed.EXTRA_CONFIG_BYTES
import me.express016.audioeffectbroadcasterxposed.EXTRA_MUTE_MIC
import me.express016.audioeffectbroadcasterxposed.EXTRA_SEQUENCE
import me.express016.audioeffectbroadcasterxposed.EXTRA_TARGET_PACKAGES
import me.express016.audioeffectbroadcasterxposed.EXTRA_VOICE_ENABLED
import me.express016.audioeffectbroadcasterxposed.EXTRA_ZERO_LEAK
import me.express016.audioeffectbroadcasterxposed.PREFS
import me.express016.audioeffectbroadcasterxposed.data.local.AppSettingsManagerImpl

/**
 * Lightweight exported ContentProvider allowing LSPosed hooks inside any app
 * (e.g., Google Meet, Discord, WhatsApp) to read the live VoiceConfig without restarting.
 */
class ConfigProvider : ContentProvider() {

    override fun onCreate(): Boolean = true

    override fun call(method: String, arg: String?, extras: Bundle?): Bundle? {
        if (method != METHOD_GET_CONFIG) return null
        val ctx = context ?: return null
        val prefs = me.express016.audioeffectbroadcasterxposed.MainActivity.openModulePrefs(ctx)
        val settings = AppSettingsManagerImpl(prefs)
        val cfg = settings.getVoiceConfig()
        val targets = settings.getMicTargetApps()
        val allApps = settings.getAllAppsMicHook()

        return Bundle().apply {
            putByteArray(EXTRA_CONFIG_BYTES, cfg.toPacketBytes())
            putBoolean(EXTRA_VOICE_ENABLED, cfg.enabled)
            putBoolean(EXTRA_ZERO_LEAK, cfg.zeroLeak)
            putBoolean(EXTRA_MUTE_MIC, cfg.muteMic)
            putBoolean(EXTRA_BLOCK_MEDIA_RECORDER, cfg.blockMediaRecorder)
            putBoolean(EXTRA_ALL_APPS_MIC, allApps)
            putStringArrayList(EXTRA_TARGET_PACKAGES, ArrayList(targets))
            putInt(EXTRA_SEQUENCE, cfg.sequence)
        }
    }

    override fun query(
        uri: Uri,
        projection: Array<out String>?,
        selection: String?,
        selectionArgs: Array<out String>?,
        sortOrder: String?
    ): Cursor? = null

    override fun getType(uri: Uri): String? = null

    override fun insert(uri: Uri, values: ContentValues?): Uri? = null

    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?): Int = 0

    override fun update(
        uri: Uri,
        values: ContentValues?,
        selection: String?,
        selectionArgs: Array<out String>?
    ): Int = 0

    companion object {
        const val METHOD_GET_CONFIG = "get_voice_config"
    }
}
