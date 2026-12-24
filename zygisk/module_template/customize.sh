#!/system/bin/sh
ui_print "****************************************"
ui_print " VoiceForge Native Mic Engine (Zygisk) "
ui_print "****************************************"

if [ "$KSU" = "true" ] || [ "$APATCH" = "true" ]; then
  if [ ! -d /data/adb/modules/zygisksu ] && [ ! -d /data/adb/modules/rezygisk ]; then
    ui_print "! Warning: ZygiskNext / ReZygisk not detected!"
    ui_print "! Install ZygiskNext or ReZygisk so VoiceForge can load."
  fi
fi

ui_print "- Preparing /data/adb/voiceforge directory..."
mkdir -p /data/adb/voiceforge
chown 0:0 /data/adb/voiceforge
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
fi
chown 0:0 /data/adb/voiceforge/targets.txt
chmod 600 /data/adb/voiceforge/targets.txt

if [ -f /data/adb/voiceforge/config.bin ]; then
  chown 0:0 /data/adb/voiceforge/config.bin
  chmod 600 /data/adb/voiceforge/config.bin
fi

set_perm_recursive "$MODPATH" 0 0 0755 0644
[ -f "$MODPATH/post-fs-data.sh" ] && set_perm "$MODPATH/post-fs-data.sh" 0 0 0755

ui_print "- Installed! Standalone pure-Zygisk engine (no LSPosed required)."
ui_print "- Reboot to activate Java AudioRecord JNI + AAudio + OpenSL ES hooks."
