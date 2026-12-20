#!/bin/bash
# Flash over Wi-Fi (same network as the logger):
#   tools/ota.sh obd-logger.local <admin password> build/obd_logger/obd_logger.ino.bin
# Alternative without tools: browser -> http://obd-logger.local/update, choose the .ino.bin file.
# Settings, passwords and queued rows survive. Partition layout can only change over USB.
set -euo pipefail
HOST=${1:?host}; PW=${2:?admin password}; BIN=${3:?firmware .ino.bin}
ESPOTA=$(ls ~/.arduino15/packages/esp32/hardware/esp32/*/tools/espota.py 2>/dev/null | tail -1)
[ -n "$ESPOTA" ] || { echo "espota.py not found: run tools/setup.sh"; exit 1; }
python3 "$ESPOTA" -i "$HOST" -a "$PW" -f "$BIN"
