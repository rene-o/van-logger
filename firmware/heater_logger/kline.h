#pragma once
// Heater diagnosis line (Eberspächer blue/white "K-line"), RECEIVE ONLY.
// The UART is opened with no TX pin, so this code cannot put anything on the heater's wire.
// 1. Measure edges for 15 s: shortest pulse -> baud estimate, idle level -> inversion.
// 2. Try UART formats near the estimate; lock the first one that reads cleanly.
// 3. Record frames (split on line-idle gaps), de-duplicate, queue for upload.
#include <map>
#include <driver/gpio.h>
#include <driver/uart.h>

enum KlPhase { KL_OFF, KL_EDGES, KL_SCAN, KL_LOCKED };
static KlPhase klPhase = KL_OFF;

struct KlFormat {
  uint32_t baud;
  uint32_t conf;
  const char *name;
};
// Even parity first at each speed: 8E1 read as 8N1 still gives clean bytes (the parity bit passes as the
// stop bit), so only the E-first order tells the two apart (8N1 read as 8E1 gives parity errors).
static const KlFormat KL_FORMATS[] = {
  {2400, SERIAL_8E1, "2400 8E1"}, {2400, SERIAL_8N1, "2400 8N1"}, {9600, SERIAL_8E1, "9600 8E1"},
  {9600, SERIAL_8N1, "9600 8N1"}, {4800, SERIAL_8E1, "4800 8E1"}, {4800, SERIAL_8N1, "4800 8N1"},
  {10400, SERIAL_8N1, "10400 8N1"}, {1200, SERIAL_8E1, "1200 8E1"}, {1200, SERIAL_8N1, "1200 8N1"},
  {19200, SERIAL_8N1, "19200 8N1"},
};
static const int KL_NF = sizeof(KL_FORMATS) / sizeof(KL_FORMATS[0]);
static int klOrder[KL_NF];
static int klTry = 0, klEmptyWindows = 0;
static bool klInvert = false;
static uint32_t klRetryAt = 0;  // when idle: next edge measurement
static bool klSelftest = false;
void klSelftestRoute();

// edge measurement (ISR)
static volatile uint32_t klLastEdgeUs = 0, klMinDtUs = UINT32_MAX, klEdgeCount = 0;
static uint32_t klPhaseStart = 0, klHighSamples = 0, klLowSamples = 0;

void IRAM_ATTR klIsr() {
  uint32_t t = micros();
  uint32_t dt = t - klLastEdgeUs;
  klLastEdgeUs = t;
  if (dt >= 40 && dt < klMinDtUs) klMinDtUs = dt;  // ignore glitches shorter than 40 us
  klEdgeCount++;
}

// counters written from the UART event task
static portMUX_TYPE klMuxC = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t klWinBytes = 0, klWinErrors = 0;
static uint32_t klMinuteBytes = 0, klMinuteErrors = 0, klMinuteStart = 0;

// frames
static SemaphoreHandle_t klMux;
struct FrameStat {
  uint32_t firstT, firstUp, lastT, n;
};
static std::map<String, FrameStat> klSeen;  // de-dup per upload window
static uint32_t klSeenOverflow = 0;
static const int KL_RECENT = 20;
static String klRecent[KL_RECENT];  // last frames for the web page
static int klRecentHead = 0;

void klOnError(hardwareSerial_error_t e) {
  if (e == UART_FRAME_ERROR || e == UART_PARITY_ERROR) {  // breaks can be wake-up pulses, not errors
    portENTER_CRITICAL(&klMuxC);
    klWinErrors++;
    portEXIT_CRITICAL(&klMuxC);
  }
}

// The UART driver calls this in its own small task (2 KB stack): only copy bytes into a queue here.
struct KlRaw {
  uint32_t ms;
  uint16_t total;
  uint8_t n;
  uint8_t d[48];
};
static QueueHandle_t klQ;

void klOnReceive() {  // called when the line has been idle for the RX timeout -> one frame
  KlRaw f;
  f.ms = millis();
  f.n = 0;
  f.total = 0;
  while (Serial2.available()) {
    int c = Serial2.read();
    if (c < 0) break;
    if (f.n < sizeof f.d) f.d[f.n++] = c;
    f.total++;
  }
  if (!f.total) return;
  portENTER_CRITICAL(&klMuxC);
  klWinBytes += f.total;
  portEXIT_CRITICAL(&klMuxC);
  if (klPhase == KL_LOCKED && klQ) xQueueSend(klQ, &f, 0);  // queue full: frame dropped
}

void klRecordFrame(const KlRaw &f) {  // runs in loop()
  String hex;
  hex.reserve(f.n * 3 + 8);
  for (size_t i = 0; i < f.n; i++) {
    char h[4];
    snprintf(h, sizeof h, i ? " %02X" : "%02X", f.d[i]);
    hex += h;
  }
  if (f.total > f.n) hex += " +" + String(f.total - f.n);
  uint32_t t = nowEpoch();
  xSemaphoreTake(klMux, portMAX_DELAY);
  auto it = klSeen.find(hex);
  if (it != klSeen.end()) {
    it->second.n++;
    it->second.lastT = t;
  } else if (klSeen.size() < 80) {
    klSeen[hex] = {t, f.ms, t, 1};
  } else {
    klSeenOverflow++;
  }
  char line[180];
  snprintf(line, sizeof line, "%lu.%03lu  %s", (unsigned long)(f.ms / 1000), (unsigned long)(f.ms % 1000), hex.c_str());
  klRecent[klRecentHead] = line;
  klRecentHead = (klRecentHead + 1) % KL_RECENT;
  size_t distinct = klSeen.size();
  xSemaphoreGive(klMux);
  ST_LOCK();
  st.klFrames++;
  st.klDistinct = distinct;
  ST_UNLOCK();
}

void klStartEdges() {
  Serial2.end();
  pinMode(PIN_KLINE_RX, INPUT);
  if (klSelftest) klSelftestRoute();
  klMinDtUs = UINT32_MAX;
  klEdgeCount = 0;
  klHighSamples = klLowSamples = 0;
  klLastEdgeUs = micros();
  attachInterrupt(digitalPinToInterrupt(PIN_KLINE_RX), klIsr, CHANGE);
  klPhase = KL_EDGES;
  klPhaseStart = millis();
  STSET(klState, "measuring line");
}

// ---- bench self-test: UART1 transmits fake heater traffic onto the RX pad inside the chip ----
// (console "selftest"; GPIO16's pad is driven by UART1 TX through the GPIO matrix. Never wired to a heater.)
#include <rom/gpio.h>
#include <soc/gpio_sig_map.h>
void klSelftestRoute() {
  // GPIO16 is UART2's native RX pin (IO_MUX, bypasses the matrix): switch the pad to the matrix so it can
  // carry UART1 TX out and UART2 RX in at the same time
  esp_rom_gpio_pad_select_gpio(PIN_KLINE_RX);
  gpio_set_direction((gpio_num_t)PIN_KLINE_RX, GPIO_MODE_INPUT_OUTPUT);
  esp_rom_gpio_connect_out_signal(PIN_KLINE_RX, U1TXD_OUT_IDX, false, false);
  esp_rom_gpio_connect_in_signal(PIN_KLINE_RX, U2RXD_IN_IDX, false);
}
void klSelftestTask(void *) {
  uint8_t n = 0;
  for (;;) {
    uint8_t req[] = {0x48, 0x10, 0x0F, 0x04, 0x00, 0x53};
    uint8_t resp[] = {0x48, 0x10, 0x0F, 0x04, 0x00, 0x2A, 0x0C, n, 0x00, 0x99};
    Serial1.write(req, sizeof req);
    Serial1.flush();
    vTaskDelay(pdMS_TO_TICKS(40));
    Serial1.write(resp, sizeof resp);
    Serial1.flush();
    if (++n > 3) n = 0;  // 4 different responses -> 5 distinct frames
    vTaskDelay(pdMS_TO_TICKS(300));
  }
}
void klStartSelftest(bool evenParity) {
  if (klSelftest) return;
  klSelftest = true;
  Serial1.begin(2400, evenParity ? SERIAL_8E1 : SERIAL_8N1, -1, 17);  // TX pin 17 (unused), mirrored onto RX pad
  klSelftestRoute();
  xTaskCreatePinnedToCore(klSelftestTask, "kltest", 2048, nullptr, 1, nullptr, 1);
  logMsg("selftest: fake heater traffic 2400 %s on the RX pad (until restart)", evenParity ? "8E1" : "8N1");
}

void klOpenUart(int idx) {
  const KlFormat &f = KL_FORMATS[idx];
  Serial2.end();
  Serial2.setRxBufferSize(1024);
  Serial2.onReceive(klOnReceive, true);  // only on RX timeout = end of frame
  Serial2.onReceiveError(klOnError);
  Serial2.begin(f.baud, f.conf, PIN_KLINE_RX, -1, klInvert);  // TX pin -1: receive only
  // frame gap ~10 ms, expressed in character times (10-11 bits)
  uint32_t charUs = 11000000UL / f.baud;
  uint8_t sym = constrain((int)(10000 / charUs), 2, 100);
  Serial2.setRxTimeout(sym);
  gpio_pullup_dis((gpio_num_t)PIN_KLINE_RX);  // the UART driver turns on a pull-up; the divider defines the level
  uart_enable_intr_mask(UART_NUM_2, 1 << 3);  // UART_INTR_FRAM_ERR: off by default, needed to spot a wrong format
  if (klSelftest) klSelftestRoute();
  portENTER_CRITICAL(&klMuxC);
  klWinBytes = klWinErrors = 0;
  portEXIT_CRITICAL(&klMuxC);
  klPhaseStart = millis();
}

void klBeginScan(uint32_t estBaud) {
  for (int i = 0; i < KL_NF; i++) klOrder[i] = i;
  if (estBaud) {  // nearest baud first (stable sort keeps 8N1 before 8E1)
    auto dist = [&](int i) { float r = (float)KL_FORMATS[i].baud / estBaud; return fabsf(logf(r)); };
    for (int i = 1; i < KL_NF; i++)
      for (int j = i; j > 0 && dist(klOrder[j]) < dist(klOrder[j - 1]); j--) std::swap(klOrder[j], klOrder[j - 1]);
  }
  klTry = 0;
  klEmptyWindows = 0;
  klPhase = KL_SCAN;
  klOpenUart(klOrder[0]);
  STSET(klState, "trying %s", KL_FORMATS[klOrder[0]].name);
}

void klSetup() {
  klMux = xSemaphoreCreateMutex();
  klQ = xQueueCreate(24, sizeof(KlRaw));
  if (!cfg.kline) return;
  klStartEdges();
}

void klLoop() {
  if (!cfg.kline) return;
  KlRaw f;
  while (klQ && xQueueReceive(klQ, &f, 0) == pdTRUE) klRecordFrame(f);
  uint32_t now = millis();
  if (klPhase == KL_OFF) {
    if (klRetryAt && (int32_t)(now - klRetryAt) >= 0) { klRetryAt = 0; klStartEdges(); }
    return;
  }
  if (klPhase == KL_EDGES) {
    if (digitalRead(PIN_KLINE_RX)) klHighSamples++; else klLowSamples++;
    if (now - klPhaseStart < 15000) return;
    detachInterrupt(digitalPinToInterrupt(PIN_KLINE_RX));
    uint32_t edges = klEdgeCount, minDt = klMinDtUs;
    bool idleHigh = klHighSamples >= klLowSamples;
    uint32_t est = (edges > 20 && minDt != UINT32_MAX) ? 1000000UL / minDt : 0;
    ST_LOCK();
    st.klEdges = edges;
    st.klEstBaud = est;
    ST_UNLOCK();
    if (edges < 20) {
      STSET(klState, "no traffic (line %s), retry in 60 s", idleHigh ? "high" : "low");
      logMsg("kline: %lu edges in 15 s, line %s; heater/timer probably idle", (unsigned long)edges, idleHigh ? "high" : "low");
      klRetryAt = now + 60000;
      klPhase = KL_OFF;
      return;
    }
    klInvert = !idleHigh;  // UART idles high; a low idle level means the interface inverts
    logMsg("kline: %lu edges, shortest pulse %lu us -> ~%lu baud, idle %s%s", (unsigned long)edges,
         (unsigned long)minDt, (unsigned long)est, idleHigh ? "high" : "low", klInvert ? " (inverting)" : "");
    klBeginScan(est);
    return;
  }
  if (klPhase == KL_SCAN) {
    uint32_t b, e;
    portENTER_CRITICAL(&klMuxC);
    b = klWinBytes;
    e = klWinErrors;
    portEXIT_CRITICAL(&klMuxC);
    bool timeUp = now - klPhaseStart > 30000;
    if (b < 64 && !timeUp) return;
    const KlFormat &f = KL_FORMATS[klOrder[klTry]];
    if (b == 0) {  // nothing at all in 30 s: traffic is intermittent, wait on the same format
      if (++klEmptyWindows >= 3) { klStartEdges(); return; }
      klOpenUart(klOrder[klTry]);
      return;
    }
    klEmptyWindows = 0;
    logMsg("kline: %s -> %lu bytes, %lu errors", f.name, (unsigned long)b, (unsigned long)e);
    if (b >= 16 && e * 20 <= b) {
      klPhase = KL_LOCKED;
      klMinuteStart = now;
      klMinuteBytes = klMinuteErrors = 0;
      portENTER_CRITICAL(&klMuxC);
      klWinBytes = klWinErrors = 0;
      portEXIT_CRITICAL(&klMuxC);
      STSET(klFmt, "%s%s", f.name, klInvert ? " inv" : "");
      STSET(klState, "listening %s", f.name);
      qEvent("kline_lock", String(f.name) + (klInvert ? " inverted" : ""));
      return;
    }
    if (++klTry >= KL_NF) {
      static bool told = false;
      if (!told) qEvent("kline_nolock", "no clean UART format; raw line needs a scope/logic analyser");
      else logMsg("kline: still no clean format");
      told = true;
      klStartEdges();
      return;
    }
    klOpenUart(klOrder[klTry]);
    STSET(klState, "trying %s", KL_FORMATS[klOrder[klTry]].name);
    return;
  }
  if (klPhase == KL_LOCKED && now - klMinuteStart >= 60000) {
    uint32_t b, e;
    portENTER_CRITICAL(&klMuxC);
    b = klWinBytes;
    e = klWinErrors;
    klWinBytes = klWinErrors = 0;
    portEXIT_CRITICAL(&klMuxC);
    klMinuteStart = now;
    ST_LOCK();
    st.klBytes += b;
    st.klErrors += e;
    ST_UNLOCK();
    if (e > 5 && e * 10 > b) {  // format no longer fits (or wiring problem): measure again
      qEvent("kline_unlock", String(e) + " errors in " + String(b) + " bytes");
      klStartEdges();
    }
  }
}

// Move the de-duplicated frames into the upload queue (called by the uploader).
void klFlushToQueue() {
  if (!klMux) return;
  std::map<String, FrameStat> seen;
  uint32_t overflow;
  xSemaphoreTake(klMux, portMAX_DELAY);
  seen.swap(klSeen);
  overflow = klSeenOverflow;
  klSeenOverflow = 0;
  xSemaphoreGive(klMux);
  char fmt[16];
  ST_LOCK();
  strlcpy(fmt, st.klFmt, sizeof fmt);
  st.klDistinct = 0;
  ST_UNLOCK();
  for (auto &kv : seen) {
    String r = "{\"s\":\"heater\",\"b\":" + String(bootId) + ",\"up\":" + String(kv.second.firstUp) + ",\"t\":" +
        String(kv.second.firstT) + ",\"t_last\":" + String(kv.second.lastT) + ",\"n\":" + String(kv.second.n) +
        ",\"fmt\":\"" + fmt + "\",\"hex\":\"" + kv.first + "\"}";
    qPush(r, true);
  }
  if (overflow) qEvent("kline_overflow", String(overflow) + " frames not stored (over 80 distinct per window)");
}

String klRecentDump() {
  String out;
  xSemaphoreTake(klMux, portMAX_DELAY);
  for (int i = 0; i < KL_RECENT; i++) {
    const String &l = klRecent[(klRecentHead + i) % KL_RECENT];
    if (l.length()) { out += l; out += '\n'; }
  }
  xSemaphoreGive(klMux);
  return out;
}
