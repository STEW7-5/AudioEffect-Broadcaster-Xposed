#!/system/bin/sh
mkdir -p /data/adb/voiceforge
chmod 700 /data/adb/voiceforge
[ -f /data/adb/voiceforge/targets.txt ] && chmod 600 /data/adb/voiceforge/targets.txt
[ -f /data/adb/voiceforge/config.bin ] && chmod 600 /data/adb/voiceforge/config.bin
