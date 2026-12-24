#!/system/bin/sh
ui_print "****************************************"
ui_print " VoiceForge Native Mic Engine (Zygisk) "
ui_print "****************************************"
ui_print "- Preparing /data/adb/voiceforge directory..."

mkdir -p /data/adb/voiceforge
chmod 700 /data/adb/voiceforge

if [ ! -f /data/adb/voiceforge/targets.txt ]; then
  cat << 'EOF' > /data/adb/voiceforge/targets.txt
com.google.android.apps.tachyon
com.google.android.apps.meetings
com.whatsapp
com.whatsapp.w4b
org.telegram.messenger
com.discord
us.zoom.videomeetings
com.facebook.orca
com.snapchat.android
com.instagram.android
EOF
  chmod 600 /data/adb/voiceforge/targets.txt
fi

[ -f /data/adb/voiceforge/config.bin ] && chmod 600 /data/adb/voiceforge/config.bin

ui_print "- Installed! Enable VoiceForge in LSPosed as well."
ui_print "- Reboot to activate Zygisk native AAudio/OpenSL hooks."
