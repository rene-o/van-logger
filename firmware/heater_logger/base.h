#pragma once
// Shared basics: version, pins, log ring, config, status lock, time helpers.
#include <Arduino.h>
#include <Preferences.h>
#include <time.h>
#include <esp_random.h>

#define FW_VERSION "0.2.2"
#define PIN_KLINE_RX 16  // heater K-line receive (through a K-line/LIN transceiver, see README)
#define PIN_LED 2

// ---------- log ring (served at /log) ----------
static SemaphoreHandle_t logMux;
static char logBuf[4096];
static size_t logHead = 0;
static bool logWrapped = false;

void logMsg(const char *fmt, ...) {
  char line[240];
  uint32_t ms = millis();
  int n = snprintf(line, sizeof line, "%lu.%03lu ", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000));
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line + n, sizeof(line) - n - 2, fmt, ap);
  va_end(ap);
  size_t len = strlen(line);
  line[len++] = '\n';
  line[len] = 0;
  Serial.print(line);
  if (logMux) xSemaphoreTake(logMux, portMAX_DELAY);
  for (size_t i = 0; i < len; i++) {
    logBuf[logHead++] = line[i];
    if (logHead >= sizeof logBuf) { logHead = 0; logWrapped = true; }
  }
  if (logMux) xSemaphoreGive(logMux);
}

String logDump() {
  String out;
  out.reserve(sizeof logBuf + 1);
  xSemaphoreTake(logMux, portMAX_DELAY);
  if (logWrapped) for (size_t i = logHead; i < sizeof logBuf; i++) out += logBuf[i];
  for (size_t i = 0; i < logHead; i++) out += logBuf[i];
  xSemaphoreGive(logMux);
  return out;
}

// ---------- config (NVS) ----------
struct Cfg {
  String ssid, pass, gsUrl, gsToken, adminPass, apPass;
  uint16_t uploadMin;
  bool kline;
} cfg;
static Preferences prefs;
uint32_t bootId = 0;

void cfgLoad() {
  prefs.begin("cfg", true);
  cfg.ssid = prefs.getString("ssid", "");
  cfg.pass = prefs.getString("pass", "");
  cfg.gsUrl = prefs.getString("gsurl", "");
  cfg.gsToken = prefs.getString("gstok", "");
  cfg.adminPass = prefs.getString("admin", "");
  cfg.apPass = prefs.getString("appass", "");
  cfg.uploadMin = prefs.getUShort("upmin", 5);
  cfg.kline = prefs.getBool("kline", true);
  prefs.end();
  prefs.begin("sys", false);
  bootId = prefs.getUInt("boot", 0) + 1;
  prefs.putUInt("boot", bootId);
  prefs.end();
}

void cfgSave() {
  prefs.begin("cfg", false);
  prefs.putString("ssid", cfg.ssid);
  prefs.putString("pass", cfg.pass);
  prefs.putString("gsurl", cfg.gsUrl);
  prefs.putString("gstok", cfg.gsToken);
  prefs.putString("admin", cfg.adminPass);
  prefs.putString("appass", cfg.apPass);
  prefs.putUShort("upmin", cfg.uploadMin);
  prefs.putBool("kline", cfg.kline);
  prefs.end();
}

// Passwords are made on the board at first start (no secrets in the source, so it can be built anywhere).
// They are printed on the USB serial console then, and again with the "pw" command.
String randomPass() {
  static const char al[] = "abcdefghjkmnpqrstuvwxyz23456789";  // no 0/O, 1/l/i
  String p;
  for (int i = 0; i < 12; i++) p += al[esp_random() % (sizeof(al) - 1)];
  return p;
}
bool ensurePasswords() {  // call after Wi-Fi is on (true random numbers need the radio)
  bool made = false;
  if (cfg.apPass.length() < 8) { cfg.apPass = randomPass(); made = true; }
  if (cfg.adminPass.length() < 8) { cfg.adminPass = randomPass(); made = true; }
  if (made) cfgSave();
  return made;
}

// ---------- time ----------
uint32_t nowEpoch() {
  time_t t = time(nullptr);
  return t > 1700000000 ? (uint32_t)t : 0;
}

// Common row prefix: sheet, boot id, uptime ms, epoch (0 until NTP sync).
String rowStart(const char *sheet) {
  String r = "{\"s\":\"";
  r += sheet;
  r += "\",\"b\":";
  r += bootId;
  r += ",\"up\":";
  r += millis();
  r += ",\"t\":";
  r += nowEpoch();
  return r;
}

String jsonEsc(const String &s) {
  String o;
  for (char c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((uint8_t)c < 0x20) o += ' ';
    else o += c;
  }
  return o;
}

// ---------- shared status (read by the web page) ----------
static SemaphoreHandle_t stMux;
struct Status {
  char klState[48] = "off";
  char klFmt[16] = "";
  uint32_t klBytes = 0, klErrors = 0, klFrames = 0, klDistinct = 0, klEdges = 0, klEstBaud = 0;
  char upResult[96] = "never";
  uint32_t upAtMs = 0;
} st;

#define ST_LOCK() xSemaphoreTake(stMux, portMAX_DELAY)
#define ST_UNLOCK() xSemaphoreGive(stMux)
void stSet(char *dst, size_t n, const char *fmt, ...) {
  char tmp[128];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(tmp, sizeof tmp, fmt, ap);
  va_end(ap);
  ST_LOCK();
  strlcpy(dst, tmp, n);
  ST_UNLOCK();
}
#define STSET(field, ...) stSet(st.field, sizeof st.field, __VA_ARGS__)
