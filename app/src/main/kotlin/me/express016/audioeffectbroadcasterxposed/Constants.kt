package me.express016.audioeffectbroadcasterxposed

const val TAG = "VoiceForge"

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
const val PREFS_VOICE_CONFIG_JSON = "voice_config_json"
const val PREFS_MIC_TARGET_PACKAGES = "mic_target_packages"
const val PREFS_ALL_APPS_MIC_HOOK = "all_apps_mic_hook"

// Shared filesystem paths for Zygisk root companion (sealed memfd live RAM sync)
const val ZYGISK_DATA_DIR = "/data/adb/voiceforge"
const val ZYGISK_CONFIG_BIN = "$ZYGISK_DATA_DIR/config.bin"
const val ZYGISK_TARGETS_TXT = "$ZYGISK_DATA_DIR/targets.txt"
const val ZYGISK_MODULE_PROP = "/data/adb/modules/voiceforge_zygisk/module.prop"
