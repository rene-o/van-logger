#!/bin/bash
# tools/build.sh obd_logger|heater_logger|fake_elm   -> build/<sketch>/<sketch>.ino.bin
set -euo pipefail
cd "$(dirname "$0")/.."; source tools/boards.sh
SK=${1:?usage: build.sh obd_logger|heater_logger|fake_elm}
arduino-cli compile --fqbn "$(fqbn_for "$SK")" --output-dir "build/$SK" "firmware/$SK"
ls -l "build/$SK/$SK.ino.bin"
