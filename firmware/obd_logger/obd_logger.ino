// OBD logger: Wi-Fi ELM327 dongle (read-only) -> Google Sheets. Board: ESP32-S3 Super Mini (or any ESP32).
// Build: tools/build.sh   Partition: min_spiffs (OTA + 128 KB queue)
#include "base.h"
#include "queue.h"
#include "obd.h"
#include "uploader.h"
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <esp_mac.h>
#include "console.h"

WebServer server(80);
static bool apOn = false, otaStarted = false;
static uint32_t staLostAt = 0, staUpAt = 0;
char apName[24];
static uint32_t crashCount = 0;

bool auth() {
  if (server.authenticate("admin", cfg.adminPass.c_str())) return true;
  server.requestAuthentication(BASIC_AUTH, "obd-logger");
  return false;
}

String statusJson() {
  ST_LOCK();
  Status s = st;
  ST_UNLOCK();
  String j = "{\"fw\":\"" FW_VERSION "\",\"uptime_s\":" + String(millis() / 1000) + ",\"boot\":" + String(bootId) +
             ",\"heap\":" + String(ESP.getFreeHeap()) + ",\"heap_block\":" + String(ESP.getMaxAllocHeap()) +
             ",\"wifi\":\"" + (WiFi.status() == WL_CONNECTED ? WiFi.SSID() + " " + String(WiFi.RSSI()) + " dBm" : String("not connected")) +
             "\",\"ip\":\"" + WiFi.localIP().toString() + "\",\"time\":" + String(nowEpoch()) +
  j += ",\"obd\":{\"mode\":\"" + cfg.obdMode + "\",\"state\":\"" + jsonEsc(s.obdState) + "\",\"adapter\":\"" +
       jsonEsc(s.adapter) + "\",\"protocol\":\"" + s.protocol + "\",\"ecu_on\":" + (s.ecuOn ? "true" : "false") +
       ",\"volt\":" + (isnan(s.volt) ? String("null") : String(s.volt, 2)) + ",\"mil\":" + String(s.mil) +
       ",\"dtc_count\":" + String(s.dtcCount) + ",\"dtcs\":\"" + s.dtcs + "\",\"live\":{";
  bool first = true;
  for (int i = 0; i < NPIDS; i++) {
    if (isnan(lastVal[i])) continue;
    j += (first ? "\"" : ",\"") + String(PIDS[i].key) + "\":" + String(lastVal[i], 1);
    first = false;
  }
  j += "}},\"queue\":{\"segments\":" + String(qSegments()) +
       ",\"fs_used\":" + String(LittleFS.usedBytes()) + ",\"fs_total\":" + String(LittleFS.totalBytes()) +
       ",\"dropped\":" + String(qDropped) + "},\"upload\":{\"result\":\"" + jsonEsc(s.upResult) + "\",\"age_s\":" +
       String(s.upAtMs ? (millis() - s.upAtMs) / 1000 : -1) + "}}";
  return j;
}

static const char PAGE_HEAD[] PROGMEM =
  "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'><title>OBD logger</title>"
  "<style>body{font:15px system-ui;margin:12px;max-width:640px}pre{background:#f3f3f3;padding:8px;overflow:auto;"
  "font-size:12px}input,select{width:100%;padding:6px;margin:2px 0 10px;box-sizing:border-box}a{margin-right:12px}"
  "button{padding:8px 14px}</style><h2>OBD logger</h2><p><a href=/>Status</a>"
  "<a href=/log>Log</a><a href=/config>Settings</a><a href=/update>Firmware</a></p>";

void handleRoot() {
  if (!auth()) return;
  String h = FPSTR(PAGE_HEAD);
  h += "<pre id=s>loading…</pre><form method=post action=/upload-now><button>Upload now</button></form>"
       "<script>async function u(){let r=await fetch('/status.json');document.getElementById('s').textContent="
       "JSON.stringify(await r.json(),null,1)}u();setInterval(u,5000)</script>";
  server.send(200, "text/html; charset=utf-8", h);
}

String opt(const String &v, const String &cur) {
  return "<option" + String(v == cur ? " selected" : "") + ">" + v + "</option>";
}

void handleConfigGet() {
  if (!auth()) return;
  String h = FPSTR(PAGE_HEAD);
  h += "<form method=post action=/config>"
       "<b>Wi-Fi</b> (phone hotspot or van router)<input name=ssid placeholder=SSID value='" + cfg.ssid + "'>"
       "<input name=pass type=password placeholder='password (blank = keep)'>"
       "<b>Google Apps Script web app URL</b><input name=gsurl value='" + cfg.gsUrl + "'>"
       "<b>Token</b> (same as TOKEN in the script)<input name=gstok value='" + cfg.gsToken + "'>"
       "<b>OBD dongle (Wi-Fi ELM327)</b><select name=obdmode>" + opt("wifi", cfg.obdMode) + opt("off", cfg.obdMode) + "</select>"
       "<b>Dongle Wi-Fi name</b> (as the phone shows it, often WiFi_OBDII)<input name=obdssid value='" + cfg.obdSsid + "'>"
       "<b>Dongle Wi-Fi password</b> (usually none)<input name=obdwpass value='" + cfg.obdWifiPass + "'>"
       "<b>Dongle address</b> (blank = automatic; often 192.168.0.10)<input name=obdhost value='" + cfg.obdHost + "'>"
       "<b>Dongle port</b><input name=obdport type=number value=" + String(cfg.obdPort) + ">"
       "<b>Upload every (minutes)</b><input name=upmin type=number min=1 max=120 value=" + String(cfg.uploadMin) + ">"
       "<b>New admin password</b> (blank = keep)<input name=admin type=password>"
       "<button>Save and restart</button></form>";
  server.send(200, "text/html; charset=utf-8", h);
}

void handleConfigPost() {
  if (!auth()) return;
  cfg.ssid = server.arg("ssid");
  if (server.arg("pass").length()) cfg.pass = server.arg("pass");
  cfg.gsUrl = server.arg("gsurl");
  cfg.gsToken = server.arg("gstok");
  cfg.obdMode = server.arg("obdmode");
  cfg.obdSsid = server.arg("obdssid");
  cfg.obdWifiPass = server.arg("obdwpass");
  cfg.obdHost = server.arg("obdhost");
  cfg.obdHost.trim();
  if (server.arg("obdport").toInt() > 0) cfg.obdPort = server.arg("obdport").toInt();
  cfg.uploadMin = constrain(server.arg("upmin").toInt(), 1, 120);
  if (server.arg("admin").length() >= 8) cfg.adminPass = server.arg("admin");
  cfgSave();
  server.send(200, "text/html", "Saved. Restarting… <a href=/>back</a>");
  delay(500);
  ESP.restart();
}

void handleUpdatePage() {
  if (!auth()) return;
  String h = FPSTR(PAGE_HEAD);
  h += "<p>Firmware " FW_VERSION ". Choose <code>van_logger.ino.bin</code> (not the merged file).</p>"
       "<form method=post action=/update enctype=multipart/form-data><input type=file name=fw accept=.bin>"
       "<button>Upload and restart</button></form>";
  server.send(200, "text/html; charset=utf-8", h);
}

void setupWeb() {
  server.on("/", handleRoot);
  server.on("/status.json", [] {
    if (auth()) server.send(200, "application/json", statusJson());
  });
  server.on("/log", [] {
    if (auth()) server.send(200, "text/plain; charset=utf-8", logDump());
  });
  server.on("/config", HTTP_GET, handleConfigGet);
  server.on("/config", HTTP_POST, handleConfigPost);
  server.on("/upload-now", HTTP_POST, [] {
    if (!auth()) return;
    uploadNow = true;
    server.sendHeader("Location", "/");
    server.send(303);
  });
  server.on("/reboot", HTTP_POST, [] {
    if (!auth()) return;
    server.send(200, "text/plain", "restarting");
    delay(300);
    ESP.restart();
  });
  server.on("/update", HTTP_GET, handleUpdatePage);
  server.on(
    "/update", HTTP_POST,
    [] {
      if (!auth()) return;
      bool ok = !Update.hasError();
      server.send(200, "text/plain", ok ? "Update OK, restarting" : "Update FAILED, see /log");
      delay(500);
      if (ok) ESP.restart();
    },
    [] {
      if (!server.authenticate("admin", cfg.adminPass.c_str())) return;
      HTTPUpload &up = server.upload();
      if (up.status == UPLOAD_FILE_START) {
        logMsg("web update: %s", up.filename.c_str());
        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) logMsg("update begin failed: %s", Update.errorString());
      } else if (up.status == UPLOAD_FILE_WRITE) {
        if (Update.write(up.buf, up.currentSize) != up.currentSize) logMsg("update write failed");
      } else if (up.status == UPLOAD_FILE_END) {
        if (Update.end(true)) logMsg("update ok, %u bytes", up.totalSize);
        else logMsg("update end failed: %s", Update.errorString());
      }
    });
  server.begin();
}

void wifiLoop() {
  uint32_t now = millis();
  bool up = WiFi.status() == WL_CONNECTED;
  if (up) {
    staLostAt = 0;
    if (!staUpAt) {
      staUpAt = now;
      logMsg("wifi: %s, ip %s", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
      configTime(0, 0, "pool.ntp.org", "time.google.com");
    }
    if (apOn && now - staUpAt > 120000 && WiFi.softAPgetStationNum() == 0) {  // config AP no longer needed
      WiFi.softAPdisconnect(true);
      WiFi.mode(WIFI_STA);
      apOn = false;
      logMsg("wifi: setup hotspot off");
    }
  } else {
    staUpAt = 0;
    if (!staLostAt) staLostAt = now;
    if (!apOn && (cfg.ssid.isEmpty() || now - staLostAt > 60000)) {
      WiFi.mode(cfg.ssid.isEmpty() ? WIFI_AP : WIFI_AP_STA);
      WiFi.softAP(apName, cfg.apPass.c_str());
      apOn = true;
      logMsg("wifi: setup hotspot %s on, http://192.168.4.1", apName);
    }
  }
}

void setup() {
  Serial.begin(115200);
  logMux = xSemaphoreCreateMutex();
  stMux = xSemaphoreCreateMutex();
  cfgLoad();
  logMsg("obd logger %s, boot %lu, reset reason %d", FW_VERSION, (unsigned long)bootId, (int)esp_reset_reason());
  if (!LittleFS.begin(true)) logMsg("LittleFS mount failed");
  qInit();
  // crash-loop guard: count crash resets; after 3 stop queueing boot rows
  esp_reset_reason_t rr = esp_reset_reason();
  bool crashed = rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT ||
                 rr == ESP_RST_BROWNOUT;
  prefs.begin("sys", false);
  crashCount = crashed ? prefs.getUInt("crash", 0) + 1 : 0;
  prefs.putUInt("crash", crashCount);
  prefs.end();
  if (crashCount <= 3) qEvent("boot", "fw " FW_VERSION ", reset " + String((int)rr) + (crashCount ? ", crash " + String(crashCount) : ""));
  else logMsg("crash %lu in a row; boot row not queued", (unsigned long)crashCount);
  if (crashCount > 5 && cfg.obdMode != "off") {
    cfg.obdMode = "off";  // this boot only, not saved
    qEvent("safe_mode", "repeated crashes: OBD off until a clean restart");
  }

  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  snprintf(apName, sizeof apName, "OBD-Logger-%02X%02X", mac[4], mac[5]);
  WiFi.setHostname("obd-logger");
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  // Wi-Fi (and so the network stack) must be on before the web server starts
  WiFi.mode(cfg.ssid.length() ? WIFI_STA : WIFI_AP);
  if (ensurePasswords()) {
    logMsg("first start: passwords created, see below (type \"pw\" on this console to see them again)");
    consolePrintPasswords();
  }
  if (cfg.ssid.length()) {
    WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
  } else {
    WiFi.softAP(apName, cfg.apPass.c_str());
    apOn = true;
    logMsg("wifi: no network set; setup hotspot %s on, http://192.168.4.1", apName);
  }
  setupWeb();
  // network name + Arduino OTA (Arduino IDE network port "obd-logger", or espota.py); works on the home Wi-Fi
  // and on the setup hotspot. Password = admin password. Browser upload: /update.
  if (MDNS.begin("obd-logger")) MDNS.addService("http", "tcp", 80);
  ArduinoOTA.setHostname("obd-logger");
  ArduinoOTA.setPassword(cfg.adminPass.c_str());
  ArduinoOTA.setMdnsEnabled(false);  // mDNS already running; announce the OTA port ourselves
  MDNS.enableArduino(3232, true);
  ArduinoOTA.onStart([] { logMsg("ota: update started"); });
  ArduinoOTA.onEnd([] { logMsg("ota: update done, restarting"); });
  ArduinoOTA.onError([](ota_error_t e) { logMsg("ota: error %d", (int)e); });
  ArduinoOTA.begin();
  otaStarted = true;
  xTaskCreatePinnedToCore(obdTask, "obd", 8192, nullptr, 2, nullptr, 1);
  xTaskCreatePinnedToCore(uploadTask, "upload", 10240, nullptr, 1, nullptr, 1);
}

void loop() {
  wifiLoop();
  server.handleClient();
  consoleLoop();
  if (otaStarted) ArduinoOTA.handle();
  if (crashCount && millis() > 600000) {  // 10 min stable: clear the crash counter
    prefs.begin("sys", false);
    prefs.putUInt("crash", 0);
    prefs.end();
    crashCount = 0;
  }
  delay(2);
}
