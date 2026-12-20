#!/bin/bash
# First flash / recovery over USB:  tools/flash-usb.sh obd_logger /dev/ttyACM0   (Windows: COM5)
# ESP32-S3 Super Mini not seen? Hold BOOT while plugging in USB, release, retry.
set -euo pipefail
cd "$(dirname "$0")/.."; source tools/boards.sh
SK=${1:?sketch}; PORT=${2:?serial port}
arduino-cli upload -p "$PORT" --fqbn "$(fqbn_for "$SK")" --input-dir "build/$SK" "firmware/$SK"
