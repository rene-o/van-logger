# Instructions for AI coding agents (ChatGPT / Codex / others)

Firmware for two ESP32 boards in a campervan, logging to a Google Sheet via `apps-script/Code.gs`.

| Sketch | Board | Hostname | Purpose |
|---|---|---|---|
| `firmware/obd_logger` | ESP32-S3 Super Mini | `obd-logger.local` | Wi-Fi ELM327 dongle → OBD-II rows (read-only) |
| `firmware/heater_logger` | NodeMCU-32S (ESP32) | `heater.local` | listens on an Eberspächer heater's K-line diagnosis wire (receive-only) |
| `firmware/fake_elm` | any ESP32 | AP `WiFi_OBDII` | bench tool: fake Wi-Fi ELM327 |

## Build, flash, check
- Setup once: `tools/setup.sh` (arduino-cli + **esp32 core 3.3.11**; keep this version unless asked).
- Build: `tools/build.sh obd_logger` → `build/obd_logger/obd_logger.ino.bin`. For automatic builds copy `docs/github-actions-build.yml`
  to `.github/workflows/build.yml` (artifacts `*-firmware`).
- Flash over Wi-Fi (laptop on the same Wi-Fi as the board): `tools/ota.sh obd-logger.local <admin pw> <bin>`,
  or the browser page `http://obd-logger.local/update`. USB only for first flash / recovery / partition change:
  `tools/flash-usb.sh obd_logger <port>`.
- Live state: `curl -u admin:<pw> http://obd-logger.local/status.json` and `/log`. USB console 115200 baud:
  `help`, `show`, `log`, settings commands, `save`.
- Ask the owner for the admin password; it is created on the device (console `pw`). Never put it in the repo.

## Rules
1. **OBD stays read-only.** `elmAllowed()` in `obd.h` permits only adapter setup AT commands, Mode 01 PIDs and
   Mode 03. Never add Mode 04 (clear codes), Mode 08, 0x2E/0x31/0x27 or any write, routine or security access.
2. **Heater input stays receive-only** (UART opened without a TX pin). Any heater *control* is a separate,
   reviewed feature with a hardware switch-on path, maximum run time and off-on-power-loss.
3. **No secrets in git**: no Wi-Fi passwords, tokens, admin passwords, Apps Script URLs, MAC addresses.
4. **Keep the partition scheme** (`PartitionScheme=default`, see `tools/boards.sh`); OTA cannot change it and
   the flash queue lives there. Keep `.ino.bin` < 1.31 MB.
5. Bump `FW_VERSION` in `base.h` for every change; note it in the commit.
6. Test before flashing the van: `tools/fake-elm.py <laptop IP>` emulates the dongle (engine on/off every
   4 min); point the logger at it with console `obdssid <laptop Wi-Fi>`, `obdhost <laptop IP>`, `save`, and set
   `url http://<laptop IP>:8190/` with `tools/mock-receiver.py <laptop IP> 8190` to see uploaded rows.
   Restore the real settings afterwards (`obdssid WiFi_OBDII`, `obdhost` blank, real URL).
7. Never flash while the van is driving unless the owner says so.

## How the OBD logger works (obd.h)
One Wi-Fi radio, two networks: the dongle's own AP (`WiFi_OBDII`, ELM327 at gateway:35000, no internet) and
the owner's internet Wi-Fi. Engine running → stays on the dongle, one row per minute; engine off → internet
Wi-Fi, uploads (`uploader.h`), and a ~2 s dongle visit every minute (battery voltage; probes the ECU when
voltage ≥ 13.0 V, else every 30 min). Rows queue in LittleFS (`queue.h`, ~1.4 MB) until uploaded.
