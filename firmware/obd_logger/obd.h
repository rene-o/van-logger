#pragma once
// OBD-II through a Wi-Fi ELM327 dongle (TCP), READ ONLY.
// Only the commands in elmAllowed() can be sent: adapter setup, Mode 01 live data, Mode 03 stored codes.
// Mode 04 (clear codes) and anything else is refused in code.
#include <WiFi.h>

volatile bool obdPauseReq = false;  // kept for the uploader's low-memory path (not needed with Wi-Fi dongles)
volatile bool obdPaused = false;

struct Link {
  virtual bool open() = 0;
  virtual void close() = 0;
  virtual bool isOpen() = 0;
  virtual void write(const char *s) = 0;
  virtual int read() = 0;
  virtual void release() {}
  virtual ~Link() {}
};

// ---------- one radio, two networks: the dongle's Wi-Fi (no internet) and the owner's internet Wi-Fi ----------
enum RadioNet { NET_NONE = 0, NET_DONGLE = 1, NET_HOME = 2 };
volatile int radioNet = NET_NONE;

bool radioTo(int target, uint32_t timeoutMs = 15000) {
  const String &ssid = target == NET_DONGLE ? cfg.obdSsid : cfg.ssid;
  const String &pass = target == NET_DONGLE ? cfg.obdWifiPass : cfg.pass;
  if (!ssid.length()) return false;
  if (radioNet == target && WiFi.status() == WL_CONNECTED && WiFi.SSID() == ssid) return true;
  radioNet = NET_NONE;
  wifi_mode_t m = WiFi.getMode();
  if (m == WIFI_AP) WiFi.mode(WIFI_AP_STA);
  else if (m == WIFI_OFF) WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, false);
  vTaskDelay(pdMS_TO_TICKS(200));
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t t0 = millis();
  // wait for the NEW network: right after start-up the old connection can still report "connected"
  while (!(WiFi.status() == WL_CONNECTED && WiFi.SSID() == ssid) && millis() - t0 < timeoutMs)
    vTaskDelay(pdMS_TO_TICKS(100));
  if (!(WiFi.status() == WL_CONNECTED && WiFi.SSID() == ssid)) {
    logMsg("wifi: %s \"%s\" not reachable", target == NET_DONGLE ? "dongle" : "internet", ssid.c_str());
    return false;
  }
  radioNet = target;
  logMsg("wifi: on %s \"%s\", ip %s, gw %s", target == NET_DONGLE ? "dongle" : "internet", ssid.c_str(),
         WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str());
  return true;
}

// ---------- Wi-Fi ELM327 (TCP, usually 192.168.0.10:35000) ----------
struct WifiLink : Link {
  NetworkClient tcp;
  bool open() override {
    if (!radioTo(NET_DONGLE)) return false;
    String host = cfg.obdHost.length() ? cfg.obdHost : WiFi.gatewayIP().toString();
    if (!tcp.connect(host.c_str(), cfg.obdPort, 5000)) {
      logMsg("obd: no answer from %s:%u", host.c_str(), cfg.obdPort);
      return false;
    }
    tcp.setNoDelay(true);
    return true;
  }
  void close() override { tcp.stop(); }
  bool isOpen() override { return tcp.connected() && radioNet == NET_DONGLE; }
  void write(const char *s) override { tcp.print(s); }
  int read() override { return tcp.available() ? tcp.read() : -1; }
};

static Link *obdLink = nullptr;

// ---------- ELM327 ----------
bool elmAllowed(const String &c) {
  static const char *at[] = {"ATZ", "ATE0", "ATL0", "ATS0", "ATH0", "ATAT1", "ATSP0", "ATRV", "ATDPN", "ATI"};
  for (auto a : at)
    if (c == a) return true;
  if (c == "03") return true;
  return c.length() == 4 && c.startsWith("01") && isxdigit(c[2]) && isxdigit(c[3]);
}

String elm(const String &cmd, uint32_t timeoutMs = 3000) {
  if (!elmAllowed(cmd)) {
    logMsg("obd: BLOCKED command %s", cmd.c_str());
    return "BLOCKED";
  }
  while (obdLink->read() >= 0) {}
  obdLink->write((cmd + "\r").c_str());
  String r;
  uint32_t t0 = millis();
  while (millis() - t0 < timeoutMs) {
    int c = obdLink->read();
    if (c < 0) {
      vTaskDelay(pdMS_TO_TICKS(5));
      if (!obdLink->isOpen()) return "CLOSED";
      continue;
    }
    if (c == '>') {
      r.replace("SEARCHING...", "");
      r.replace(" ", "");
      r.replace("\r", "\n");
      r.trim();
      r.toUpperCase();
      return r;
    }
    if (c && r.length() < 512) r += (char)c;
  }
  return "TIMEOUT";
}

bool elmFailed(const String &r) {
  return r.isEmpty() || r == "TIMEOUT" || r == "CLOSED" || r.indexOf("NODATA") >= 0 || r.indexOf("UNABLE") >= 0 ||
         r.indexOf("ERROR") >= 0 || r.indexOf("STOPPED") >= 0 || r == "?";
}

// bytes after "41 pp" in the first matching line
int pidBytes(const String &r, uint8_t pid, uint8_t *out, int maxn) {
  char tag[5];
  snprintf(tag, sizeof tag, "41%02X", pid);
  int p = r.indexOf(tag);
  if (p < 0) return 0;
  int n = 0;
  for (int i = p + 4; i + 1 < (int)r.length() && n < maxn; i += 2) {
    if (!isxdigit(r[i]) || !isxdigit(r[i + 1])) break;
    out[n++] = strtoul(r.substring(i, i + 2).c_str(), nullptr, 16);
  }
  return n;
}

// ---------- PIDs ----------
struct Pid {
  uint8_t pid;
  const char *key;
  uint8_t nbytes;
  float (*dec)(uint8_t a, uint8_t b);
  bool avg, max;  // avg: minute average (else last value); max: also minute maximum
};
static const Pid PIDS[] = {
  {0x0C, "rpm", 2, [](uint8_t a, uint8_t b) { return (a * 256 + b) / 4.0f; }, true, true},
  {0x0D, "kmh", 1, [](uint8_t a, uint8_t) { return (float)a; }, true, true},
  {0x04, "load", 1, [](uint8_t a, uint8_t) { return a * 100 / 255.0f; }, true, true},
  {0x05, "coolant", 1, [](uint8_t a, uint8_t) { return a - 40.0f; }, false, true},
  {0x0F, "intake_air", 1, [](uint8_t a, uint8_t) { return a - 40.0f; }, false, false},
  {0x0B, "map_kpa", 1, [](uint8_t a, uint8_t) { return (float)a; }, true, true},
  {0x10, "maf_gs", 2, [](uint8_t a, uint8_t b) { return (a * 256 + b) / 100.0f; }, true, true},
  {0x11, "throttle", 1, [](uint8_t a, uint8_t) { return a * 100 / 255.0f; }, true, true},
  {0x2F, "fuel_pct", 1, [](uint8_t a, uint8_t) { return a * 100 / 255.0f; }, false, false},
  {0x33, "baro_kpa", 1, [](uint8_t a, uint8_t) { return (float)a; }, false, false},
  {0x42, "ecu_volt", 2, [](uint8_t a, uint8_t b) { return (a * 256 + b) / 1000.0f; }, false, false},
  {0x46, "ambient", 1, [](uint8_t a, uint8_t) { return a - 40.0f; }, false, false},
  {0x5C, "oil", 1, [](uint8_t a, uint8_t) { return a - 40.0f; }, false, true},
  {0x5E, "fuel_lh", 2, [](uint8_t a, uint8_t b) { return (a * 256 + b) / 20.0f; }, true, true},
  {0x1F, "run_s", 2, [](uint8_t a, uint8_t b) { return (float)(a * 256 + b); }, false, false},
  {0x31, "km_since_clear", 2, [](uint8_t a, uint8_t b) { return (float)(a * 256 + b); }, false, false},
};
static const int NPIDS = sizeof(PIDS) / sizeof(PIDS[0]);
static const int NFAST = 3;  // rpm, speed, load every round; the rest one per round

struct Acc {
  float sum = 0, mx = -1e9, last = NAN;
  uint32_t n = 0;
};
static Acc acc[NPIDS];
static bool supported[0x61];
static float lastVal[NPIDS];
static bool isCan = false;

bool queryPid(int i) {
  const Pid &p = PIDS[i];
  if (!supported[p.pid]) return true;
  char cmd[5];
  snprintf(cmd, sizeof cmd, "01%02X", p.pid);
  String r = elm(cmd);
  uint8_t b[4] = {0};
  if (pidBytes(r, p.pid, b, 4) < p.nbytes) return !elmFailed(r);
  float v = p.dec(b[0], b[1]);
  acc[i].sum += v;
  acc[i].n++;
  acc[i].mx = max(acc[i].mx, v);
  acc[i].last = v;
  lastVal[i] = v;
  return true;
}

bool readSupported() {
  memset(supported, 0, sizeof supported);
  for (uint8_t base = 0x00; base <= 0x40; base += 0x20) {
    char cmd[5];
    snprintf(cmd, sizeof cmd, "01%02X", base);
    String r = elm(cmd, base == 0 ? 15000 : 4000);
    uint8_t b[4];
    if (pidBytes(r, base, b, 4) < 4) return base > 0;
    uint32_t bits = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
    for (int k = 0; k < 32; k++)
      if (bits & (1UL << (31 - k))) supported[base + 1 + k] = true;
    if (!supported[base + 0x20]) break;
  }
  return true;
}

String decodeDtcs(const String &r) {
  // join all hex, drop CAN multi-frame line prefixes ("0:", "1:") and the length line
  String hex;
  int start = 0;
  while (start < (int)r.length()) {
    int e = r.indexOf('\n', start);
    if (e < 0) e = r.length();
    String l = r.substring(start, e);
    start = e + 1;
    int colon = l.indexOf(':');
    if (colon >= 0) l = l.substring(colon + 1);
    else if (l.length() <= 3) continue;  // ISO-TP total length line, e.g. "00A"
    hex += l;
  }
  String out;
  int p = hex.indexOf("43");
  while (p >= 0) {
    int i = p + 2 + (isCan ? 2 : 0);  // CAN replies carry a code count byte
    int end = isCan ? hex.length() : min((int)hex.length(), p + 14);  // non-CAN: 3 codes per "43" line
    for (; i + 3 < end; i += 4) {
      uint16_t v = strtoul(hex.substring(i, i + 4).c_str(), nullptr, 16);
      if (!v) continue;
      char code[7];
      snprintf(code, sizeof code, "%c%01X%03X", "PCBU"[v >> 14], (v >> 12) & 3, v & 0xFFF);
      if (out.indexOf(code) < 0) { if (out.length()) out += ' '; out += code; }
    }
    if (isCan) break;
    p = hex.indexOf("43", p + 14);
  }
  return out;
}

void emitMinuteRow(float volt, int mil, int dtcCount) {
  bool any = false;
  String r = rowStart("obd");
  r += ",\"state\":\"on\"";
  for (int i = 0; i < NPIDS; i++) {
    if (!acc[i].n) continue;
    any = true;
    float v = PIDS[i].avg ? acc[i].sum / acc[i].n : acc[i].last;
    r += ",\"" + String(PIDS[i].key) + "\":" + String(v, 1);
    if (PIDS[i].max) r += ",\"" + String(PIDS[i].key) + "_max\":" + String(acc[i].mx, 1);
    acc[i] = Acc();
  }
  if (!isnan(volt)) r += ",\"volt\":" + String(volt, 2);
  if (mil >= 0) r += ",\"mil\":" + String(mil) + ",\"dtc_count\":" + String(dtcCount);
  r += "}";
  if (any) qPush(r);
}

float readVolt() {
  String r = elm("ATRV");
  float v = r.toFloat();
  if (v > 5 && v < 32) {
    ST_LOCK();
    st.volt = v;
    ST_UNLOCK();
    return v;
  }
  return NAN;
}

// One visit to the dongle. Engine running: stays and logs until the engine stops or the link drops.
// Engine off: reads the voltage (and now and then probes the car), then returns so the radio can go
// back to the owner's internet Wi-Fi.
void obdSession() {
  static bool inited = false;
  static uint32_t lastTry = 0, lastOffRow = 0;
  static String lastCodes = "-";
  if (!inited) {
    elm("ATZ", 5000);
    vTaskDelay(pdMS_TO_TICKS(800));
  }
  for (const char *c : {"ATE0", "ATL0", "ATS0", "ATH0", "ATAT1"}) elm(c);
  if (!inited) {
    elm("ATSP0");
    String id = elm("ATI");
    STSET(adapter, "%s", id.c_str());
    logMsg("obd: adapter %s", id.c_str());
    inited = true;
  }

  bool ecuOn = false;
  int fails = 0, slow = NFAST, mil = -1, dtcCount = -1;
  uint32_t lastVolt = 0, lastMinute = millis(), lastStatus = 0, lastDtc = 0;
  float volt = NAN;
  for (int i = 0; i < NPIDS; i++) lastVal[i] = NAN;

  while (obdLink->isOpen() && !obdPauseReq) {
    uint32_t now = millis();
    if (now - lastVolt > 30000 || !lastVolt) {
      volt = readVolt();
      lastVolt = now;
    }
    if (!ecuOn) {
      STSET(obdState, "connected, engine/ECU off");
      // probe the car's bus every minute while charging voltage says the engine runs,
      // otherwise only every 30 min, so a parked car's electronics are not kept awake
      bool charging = !isnan(volt) && volt >= 13.0f;
      if ((charging && now - lastTry > 60000) || now - lastTry > 1800000 || !lastTry) {
        lastTry = now;
        if (readSupported() && supported[0x0C]) {
          String dpn = elm("ATDPN");
          char pc = dpn.length() ? dpn[dpn.length() - 1] : '0';
          isCan = pc >= '6' && pc <= '9' || pc == 'A' || pc == 'B' || pc == 'C';
          STSET(protocol, "%s", dpn.c_str());
          ecuOn = true;
          fails = 0;
          ST_LOCK();
          st.ecuOn = true;
          ST_UNLOCK();
          qEvent("ecu_on", "protocol " + dpn + (isnan(volt) ? "" : ", " + String(volt, 2) + " V"));
          lastStatus = lastDtc = 0;
          lastMinute = now;
          continue;
        }
      }
      if (now - lastOffRow > 600000 || !lastOffRow) {
        lastOffRow = now;
        if (!isnan(volt)) qPush(rowStart("obd") + ",\"state\":\"off\",\"volt\":" + String(volt, 2) + "}");
      }
      return;  // parked: end the visit
    }

    STSET(obdState, "logging");
    bool ok = true;
    for (int i = 0; i < NFAST; i++) ok &= queryPid(i);
    while (slow < NPIDS && !supported[PIDS[slow].pid]) slow++;
    if (slow < NPIDS) queryPid(slow++);
    else slow = NFAST;
    if (!ok) {
      if (++fails >= 3) {
        ecuOn = false;
        ST_LOCK();
        st.ecuOn = false;
        ST_UNLOCK();
        emitMinuteRow(volt, mil, dtcCount);
        volt = readVolt();  // fresh reading: the last one was taken with the engine running
        lastVolt = now;
        qEvent("ecu_off", isnan(volt) ? "" : String(volt, 2) + " V");
        lastTry = now;
        continue;
      }
    } else fails = 0;

    if (now - lastStatus > 60000 || !lastStatus) {
      lastStatus = now;
      String r = elm("0101");
      uint8_t b[4];
      if (pidBytes(r, 0x01, b, 4) >= 1) {
        mil = b[0] & 0x80 ? 1 : 0;
        dtcCount = b[0] & 0x7F;
        ST_LOCK();
        st.mil = mil;
        st.dtcCount = dtcCount;
        ST_UNLOCK();
      }
    }
    if ((dtcCount > 0 || mil == 1) && (now - lastDtc > 600000 || !lastDtc)) {
      lastDtc = now;
      String codes = decodeDtcs(elm("03", 5000));
      STSET(dtcs, "%s", codes.c_str());
      if (codes != lastCodes) {
        lastCodes = codes;
        qEvent("dtc", codes.length() ? codes : "none decoded (count " + String(dtcCount) + ")");
      }
    } else if (dtcCount == 0 && lastCodes != "" && lastCodes != "-") {
      lastCodes = "";
      STSET(dtcs, "");
      qEvent("dtc", "cleared (count 0)");
    }
    if (now - lastMinute >= 60000) {
      lastMinute = now;
      emitMinuteRow(volt, mil, dtcCount);
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

volatile bool uploadNow = false;   // also set by the web page
volatile bool uploadBusy = false;

void obdTask(void *) {
  if (cfg.obdMode != "wifi") {
    STSET(obdState, "off (disabled in settings)");
    vTaskDelete(nullptr);
  }
  obdLink = new WifiLink();
  uint32_t lastUpload = 0;
  for (;;) {
    // someone on the setup hotspot: don't hop networks (the hotspot would follow and drop the phone)
    while (WiFi.softAPgetStationNum() > 0) {
      STSET(obdState, "paused: phone on the setup hotspot");
      vTaskDelay(pdMS_TO_TICKS(2000));
    }
    // 1. visit the dongle (stays there while the engine runs)
    STSET(obdState, "visiting dongle");
    if (obdLink->open()) {
      obdSession();
      obdLink->close();
    } else {
      STSET(obdState, "dongle Wi-Fi not reachable (engine off / unplugged?)");
    }
    // 2. parked: go to the owner's internet Wi-Fi, upload if due, stay a minute (web page reachable there)
    if (cfg.ssid.length() && radioTo(NET_HOME)) {
      STSET(obdState, "parked, on internet Wi-Fi");
      if (!lastUpload || millis() - lastUpload > cfg.uploadMin * 60000UL) {
        uploadNow = true;
        uint32_t t0 = millis();
        while ((uploadNow || uploadBusy) && millis() - t0 < 120000) vTaskDelay(pdMS_TO_TICKS(250));
        lastUpload = millis();
      }
      for (int i = 0; i < 120 && radioNet == NET_HOME; i++) vTaskDelay(pdMS_TO_TICKS(500));  // ~60 s
    } else {
      vTaskDelay(pdMS_TO_TICKS(30000));
    }
  }
}
