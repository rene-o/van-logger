#pragma once
// Sends queued rows to a Google Apps Script web app (HTTPS, certificate checked against certs.h).
// A segment is deleted only when the script answers {"ok":true}, or when Google accepted the POST
// (302) but the confirmation fetch failed (avoids duplicates; the script has already run).
#include <WiFi.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include "certs.h"


int httpsPost(const String &url, const String &body, String &resp) {
  NetworkClientSecure cl;
  cl.setCACert(ROOT_CAS);
  NetworkClient plain;  // http:// only for bench tests against a local receiver
  bool isHttps = url.startsWith("https://");
  HTTPClient h;
  h.setTimeout(30000);
  h.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if (!(isHttps ? h.begin(cl, url) : h.begin(plain, url))) return -100;
  const char *hk[] = {"Location"};
  h.collectHeaders(hk, 1);
  h.addHeader("Content-Type", "application/json");
  int code = h.POST(body);
  String loc = h.header("Location");
  if (code == 200) resp = h.getString();
  h.end();
  if ((code == 302 || code == 303) && loc.length()) {
    NetworkClientSecure c2;
    c2.setCACert(ROOT_CAS);
    HTTPClient g;
    g.setTimeout(20000);
    if (g.begin(c2, loc)) {
      int c = g.GET();
      if (c == 200) resp = g.getString();
      g.end();
    }
  }
  return code;
}

void setUploadResult(const char *fmt, ...) {
  char tmp[96];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(tmp, sizeof tmp, fmt, ap);
  va_end(ap);
  ST_LOCK();
  strlcpy(st.upResult, tmp, sizeof st.upResult);
  st.upAtMs = millis();
  ST_UNLOCK();
  logMsg("upload: %s", tmp);
}

void uploadTask(void *) {
  uint32_t lastRun = 0;
  for (;;) {
    uploadBusy = false;
    vTaskDelay(pdMS_TO_TICKS(2000));
    uint32_t now = millis();
    if (cfg.obdMode == "wifi") {  // the OBD task decides when the radio is on the owner's internet Wi-Fi
      if (!uploadNow) continue;
    } else if (!uploadNow && lastRun && now - lastRun < cfg.uploadMin * 60000UL) continue;
    uploadBusy = true;
    lastRun = now;
    uploadNow = false;
    if (cfg.gsUrl.isEmpty() || WiFi.status() != WL_CONNECTED || (cfg.obdMode == "wifi" && radioNet != NET_HOME)) {
      uploadBusy = false;
      continue;
    }

    if (!qSegments()) continue;
    // TLS needs ~40 KB; if BLE + Wi-Fi leave less, stop BLE for the few seconds of the upload
    bool paused = false;
    if (obdLink && ESP.getMaxAllocHeap() < 45000) {
      obdPauseReq = true;
      for (int i = 0; i < 120 && !obdPaused; i++) vTaskDelay(pdMS_TO_TICKS(250));
      paused = true;
      if (!obdPaused) {
        obdPauseReq = false;
        setUploadResult("skipped: OBD did not pause");
        continue;
      }
      vTaskDelay(pdMS_TO_TICKS(500));
    }
    if (ESP.getMaxAllocHeap() < 40000) {
      if (paused) obdPauseReq = false;
      setUploadResult("skipped: low memory (largest block %u)", (unsigned)ESP.getMaxAllocHeap());
      continue;
    }
    int sent = 0;
    uint32_t seg;
    String rows;
    while (sent < 30 && qTakeOldest(seg, rows)) {
      if (!rows.length()) { qDone(seg); continue; }
      uint32_t ep = nowEpoch();
      String body = "{\"token\":\"" + jsonEsc(cfg.gsToken) + "\",\"dev\":\"" + WiFi.getHostname() +
                    "\",\"fw\":\"" FW_VERSION "\",\"boot\":" + String(bootId) + ",\"boot_epoch\":" +
                    String(ep ? ep - millis() / 1000 : 0) + ",\"rows\":[" + rows + "]}";
      String resp;
      int code = httpsPost(cfg.gsUrl, body, resp);
      resp.replace(" ", "");
      if (resp.indexOf("\"ok\":true") >= 0) {
        qDone(seg);
        sent++;
        setUploadResult("ok, %d segment(s), heap %u", sent, (unsigned)ESP.getFreeHeap());
      } else if ((code == 302 || code == 303) && resp.isEmpty()) {
        qDone(seg);
        sent++;
        setUploadResult("sent, not confirmed (HTTP %d)", code);
      } else {
        String err = resp.indexOf("\"ok\":false") >= 0 ? resp.substring(0, 80) : String("HTTP ") + code;
        setUploadResult("failed: %s", err.c_str());
        break;
      }
    }
    if (paused) obdPauseReq = false;
  }
}
