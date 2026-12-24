package me.express016.audioeffectbroadcasterxposed

const val TAG = "VoiceForge"

val DEFAULT_FORCE_AUDIOTRACK_PACKAGES = setOf(
    // Has ExoPlayer but doesn't use it
    "com.apple.android.music"
)

// Default popular communication apps pre-suggested for Mic Voice Changer
val DEFAULT_MIC_TARGET_PACKAGES = setOf(
    "com.google.android.apps.tachyon",      // Google Meet (formerly Duo)
    "com.google.android.apps.meetings",     // Legacy Google Meet
    "com.whatsapp",
    "com.whatsapp.w4b",
    "org.telegram.messenger",
    "com.discord",
    "us.zoom.videomeetings",
    "com.facebook.orca",
    "com.snapchat.android",
    "com.instagram.android",
    "com.zhiliaoapp.musically",
    "com.skype.raider",
    "com.viber.voip"
)

const val PREFS = "prefs"
const val PREFS_FORCED_AUDIOTRACK_PACKAGES = "forced_audiotrack_packages"
const val PREFS_DELAYS = "delays"
const val PREFS_EXECUTION_MODE = "execution_mode"
const val PREFS_VOICE_CONFIG_JSON = "voice_config_json"
const val PREFS_MIC_TARGET_PACKAGES = "mic_target_packages"
const val PREFS_ALL_APPS_MIC_HOOK = "all_apps_mic_hook"

const val CONFIG_PROVIDER_AUTHORITY = "me.express016.audioeffectbroadcasterxposed.config"
const val CONFIG_PROVIDER_URI = "content://$CONFIG_PROVIDER_AUTHORITY/voice"
const val ACTION_VOICE_CONFIG_UPDATED = "me.express016.audioeffectbroadcasterxposed.ACTION_CONFIG_UPDATED"
const val EXTRA_CONFIG_BYTES = "config_bytes"
const val EXTRA_VOICE_ENABLED = "voice_enabled"
const val EXTRA_ZERO_LEAK = "zero_leak"
const val EXTRA_MUTE_MIC = "mute_mic"
const val EXTRA_BLOCK_MEDIA_RECORDER = "block_media_recorder"
const val EXTRA_ALL_APPS_MIC = "all_apps_mic"
const val EXTRA_TARGET_PACKAGES = "target_packages"
const val EXTRA_SEQUENCE = "sequence"

// Shared filesystem paths for Zygisk root companion & in-app hot reload
const val ZYGISK_DATA_DIR = "/data/adb/voiceforge"
const val ZYGISK_CONFIG_BIN = "$ZYGISK_DATA_DIR/config.bin"
const val ZYGISK_TARGETS_TXT = "$ZYGISK_DATA_DIR/targets.txt"
const val ZYGISK_MODULE_PROP = "/data/adb/modules/voiceforge_zygisk/module.prop"
const val APP_CACHE_LIVE_CONFIG = "vf_live.bin"
