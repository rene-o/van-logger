#pragma once
// Offline row queue on LittleFS: JSON lines in ~4 KB segment files /q/<n>.j.
// Rows survive reboots and Wi-Fi gaps; each uploaded segment is deleted only after Google confirms it.
#include <LittleFS.h>

static SemaphoreHandle_t qMux;
static uint32_t qHead = 0;  // oldest segment not yet uploaded
static uint32_t qTail = 0;  // segment currently being written
static const size_t SEG_MAX = 4096;
static uint32_t qDropped = 0;

String segPath(uint32_t i) {
  char b[24];
  snprintf(b, sizeof b, "/q/%08lu.j", (unsigned long)i);
  return String(b);
}

void qInit() {
  qMux = xSemaphoreCreateMutex();
  LittleFS.mkdir("/q");
  File d = LittleFS.open("/q");
  uint32_t mn = UINT32_MAX, mx = 0;
  bool any = false;
  if (d) {
    for (File f = d.openNextFile(); f; f = d.openNextFile()) {
      const char *nm = strrchr(f.name(), '/');
      uint32_t i = strtoul(nm ? nm + 1 : f.name(), nullptr, 10);
      mn = min(mn, i);
      mx = max(mx, i);
      any = true;
      f.close();
    }
    d.close();
  }
  if (any) { qHead = mn; qTail = mx + 1; }  // start a fresh write segment after a reboot
  logMsg("queue: segments %lu..%lu, fs used %u of %u", (unsigned long)qHead, (unsigned long)qTail,
       (unsigned)LittleFS.usedBytes(), (unsigned)LittleFS.totalBytes());
}

// important rows (events, important rows) may use the last reserve; OBD rows stop earlier.
bool qPush(const String &row, bool important = false) {
  xSemaphoreTake(qMux, portMAX_DELAY);
  size_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
  size_t reserve = important ? 12 * 1024 : 24 * 1024;
  if (used + reserve > total) {
    qDropped++;
    xSemaphoreGive(qMux);
    return false;
  }
  File f = LittleFS.open(segPath(qTail), "a");
  if (f && f.size() + row.length() + 1 > SEG_MAX && f.size() > 0) {
    f.close();
    qTail++;
    f = LittleFS.open(segPath(qTail), "a");
  }
  bool ok = false;
  if (f) {
    ok = f.print(row) == row.length() && f.print('\n') == 1;
    f.close();
  }
  if (!ok) qDropped++;
  xSemaphoreGive(qMux);
  return ok;
}

uint32_t qSegments() {
  xSemaphoreTake(qMux, portMAX_DELAY);
  uint32_t n = qTail - qHead + (LittleFS.exists(segPath(qTail)) ? 1 : 0);
  xSemaphoreGive(qMux);
  return n;
}

// Oldest complete segment as a comma-joined JSON row list. Rotates the write segment if
// it is the only one with data. Returns false when there is nothing to send.
bool qTakeOldest(uint32_t &seg, String &rows) {
  xSemaphoreTake(qMux, portMAX_DELAY);
  while (qHead < qTail && !LittleFS.exists(segPath(qHead))) qHead++;
  if (qHead == qTail) {
    if (!LittleFS.exists(segPath(qTail))) {
      xSemaphoreGive(qMux);
      return false;
    }
    qTail++;  // close the current segment so it can be sent
  }
  seg = qHead;
  File f = LittleFS.open(segPath(seg), "r");
  rows = "";
  while (f && f.available()) {
    String l = f.readStringUntil('\n');
    l.trim();
    if (l.length() > 2 && l[0] == '{' && l[l.length() - 1] == '}') {  // skip a line cut by power loss
      if (rows.length()) rows += ',';
      rows += l;
    }
  }
  if (f) f.close();
  xSemaphoreGive(qMux);
  return true;
}

void qDone(uint32_t seg) {
  xSemaphoreTake(qMux, portMAX_DELAY);
  LittleFS.remove(segPath(seg));
  if (seg == qHead) qHead++;
  xSemaphoreGive(qMux);
}

void qEvent(const char *type, const String &msg) {
  String r = rowStart("events");
  r += ",\"type\":\"";
  r += type;
  r += "\",\"msg\":\"";
  r += jsonEsc(msg);
  r += "\"}";
  qPush(r, true);
  logMsg("event %s: %s", type, msg.c_str());
}
