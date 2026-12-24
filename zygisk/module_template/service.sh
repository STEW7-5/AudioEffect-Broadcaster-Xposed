#!/system/bin/sh
mkdir -p /data/adb/voiceforge
chmod 755 /data/adb/voiceforge
[ -f /data/adb/voiceforge/targets.txt ] && chmod 644 /data/adb/voiceforge/targets.txt
[ -f /data/adb/voiceforge/config.bin ] && chmod 644 /data/adb/voiceforge/config.bin
