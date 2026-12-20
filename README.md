# Van logger: OBD-II and Eberspächer heater → Google Sheets

> **OBD logger:** the actively developed version (0.3.x, backup phone hotspot, dashboard, analysis) is
> [polishrandom/sprinter-health](https://github.com/polishrandom/sprinter-health). This repo keeps the original
> OBD logger, the Eberspächer heater logger and the bench tools.

ESP32 firmware for a campervan, no Raspberry Pi needed. Data goes to a Google Sheet in your own Google account.

- **OBD logger** (`firmware/obd_logger`, ESP32-S3 Super Mini) reads a cheap **Wi-Fi ELM327** OBD dongle:
  one row per minute while the engine runs (rpm, speed, load, coolant, fuel level, voltages…), stored fault
  codes, and battery voltage while parked. Read-only.
- **Heater logger** (`firmware/heater_logger`, NodeMCU-32S) listens on the blue/white diagnosis wire of an
  Eberspächer Airtronic with an EasyStart Timer and records the raw messages. Receive-only.

Both: web page with login, setup hotspot, USB console, offline queue in flash, updates over Wi-Fi (OTA).
AI agents: read `AGENTS.md` first.

## Google Sheet (once)
1. New Google Sheet → Extensions → Apps Script → paste `apps-script/Code.gs` → save.
2. Project settings → Script properties → add `TOKEN` = a long random string.
3. Deploy → New deployment → Web app; execute as **Me**, access **Anyone** → copy the `/exec` URL.
Tabs **OBD**, **Heater**, **Events** appear with the first upload.

## First start of a board
Passwords are created on the board at first start and printed on the USB serial console (115200 baud);
`pw` shows them again. Join the hotspot (`OBD-Logger-xxxx` / `Heater-xxxx`), open `http://192.168.4.1`,
log in as `admin`, open Settings: your internet Wi-Fi, the `/exec` URL and TOKEN; for the OBD logger also
the dongle's Wi-Fi name (often `WiFi_OBDII`). Save. Afterwards: `http://obd-logger.local` / `http://heater.local`.

## OBD logger behaviour
One radio, two networks: while the engine runs it stays on the dongle's Wi-Fi and logs (uploads wait);
parked, it sits on your internet Wi-Fi, uploads, and checks the dongle for ~2 s every minute. The dongle
allows one client: set OBD to `off` in Settings to use a phone app.

## Heater logger wiring (receive only)
At the EasyStart Timer's 10-pin plug: pin 4 blue/white → 33 kΩ → GPIO16, with 10 kΩ GPIO16→GND;
pin 3 brown → GND; pin 1 red (+12 V, add a 1 A fuse) → 12 V-to-USB converter → board. EasyStart Timer
fault codes: spanner menu, hold the bottom-left button > 5 s → workshop menu → 1.2.1 (F1–F5), 1.1.1 (current).

## Build and update
`tools/setup.sh` once, `tools/build.sh obd_logger`, then `tools/ota.sh obd-logger.local <admin pw>
build/obd_logger/obd_logger.ino.bin` or upload the `.ino.bin` at `http://obd-logger.local/update`.
Automatic builds: copy `docs/github-actions-build.yml` to `.github/workflows/build.yml` in your fork; every push then builds (download the `*-firmware` artifact). Settings survive updates.

## Bench testing without a car
`tools/fake-elm.py <your IP>` is a fake Wi-Fi ELM327 (engine on/off every 4 min); `tools/mock-receiver.py`
stands in for Google. `firmware/fake_elm` does the same on a spare ESP32 with its own `WiFi_OBDII` network.
