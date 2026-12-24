#!/system/bin/sh
mkdir -p /data/adb/voiceforge
chown 0:0 /data/adb/voiceforge
chmod 700 /data/adb/voiceforge
if [ -f /data/adb/voiceforge/targets.txt ]; then
  chown 0:0 /data/adb/voiceforge/targets.txt
  chmod 600 /data/adb/voiceforge/targets.txt
fi
if [ -f /data/adb/voiceforge/config.bin ]; then
  chown 0:0 /data/adb/voiceforge/config.bin
  chmod 600 /data/adb/voiceforge/config.bin
fi
