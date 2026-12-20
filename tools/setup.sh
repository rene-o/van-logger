#!/bin/bash
# One-time: arduino-cli + the exact ESP32 core used for these builds.
set -euo pipefail
command -v arduino-cli >/dev/null || { curl -fsSL https://raw.githubusercontent.com/arduino/arduino-cli/master/install.sh | BINDIR=$HOME/.local/bin sh; export PATH=$HOME/.local/bin:$PATH; }
arduino-cli config init --overwrite
arduino-cli config add board_manager.additional_urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install esp32:esp32@3.3.11
