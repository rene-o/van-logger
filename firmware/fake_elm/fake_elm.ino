// BENCH TOOL ONLY: pretends to be a cheap Wi-Fi ELM327 (open AP "WiFi_OBDII", 192.168.0.10:35000).
// Engine "runs" 4 min, then "off" 4 min, repeating. Answers the commands the OBD logger uses.
#include <WiFi.h>
WiFiServer srv(35000);
WiFiClient cl;
String buf;
bool echo = true;
uint32_t t0;
bool engineOn() { return ((millis() - t0) / 240000UL) % 2 == 0; }
String answer(String c) {
  c.toUpperCase(); c.replace(" ", "");
  bool on = engineOn();
  if (c == "ATZ") { echo = true; return "\r\rELM327 v1.5"; }
  if (c == "ATE0") { echo = false; return "OK"; }
  if (c == "ATI") return "ELM327 v1.5";
  if (c == "ATRV") return on ? "14.2V" : "12.5V";
  if (c == "ATDPN") return "A6";
  if (c.startsWith("AT")) return "OK";
  if (!on) return (c == "0100") ? "SEARCHING...\rUNABLE TO CONNECT" : "NO DATA";
  uint32_t s = millis() / 1000;
  char r[40];
  if (c == "0100") return "41 00 BE 3F A8 13";
  if (c == "0120") return "41 20 80 01 A0 00";
  if (c == "010C") { int rpm = 1500 + (s % 30) * 40; snprintf(r, sizeof r, "41 0C %02X %02X", (rpm * 4) >> 8, (rpm * 4) & 255); return r; }
  if (c == "010D") { snprintf(r, sizeof r, "41 0D %02X", (int)(60 + s % 40)); return r; }
  if (c == "0104") return "41 04 64";
  if (c == "0105") return "41 05 7B";
  if (c == "010F") return "41 0F 37";
  if (c == "0110") return "41 10 03 E8";
  if (c == "0111") return "41 11 33";
  if (c == "011F") { snprintf(r, sizeof r, "41 1F %02X %02X", (s >> 8) & 255, s & 255); return r; }
  if (c == "0121") return "41 21 00 00";
  if (c == "0101") return "41 01 81 07 65 00";
  if (c == "03") return "43 01 01 33";
  return "NO DATA";
}
void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(IPAddress(192, 168, 0, 10), IPAddress(192, 168, 0, 10), IPAddress(255, 255, 255, 0));
  WiFi.softAP("WiFi_OBDII");
  srv.begin();
  t0 = millis();
  Serial.println("fake ELM327 on WiFi_OBDII 192.168.0.10:35000");
}
void loop() {
  if (!cl || !cl.connected()) { cl = srv.accept(); if (cl) { Serial.println("client"); echo = true; buf = ""; } }
  while (cl && cl.available()) {
    char ch = cl.read();
    if (ch == '\r') {
      String a = answer(buf);
      Serial.printf("%s -> %s\n", buf.c_str(), a.c_str());
      cl.print((echo ? buf + "\r" : String("")) + a + "\r\r>");
      buf = "";
    } else if (ch != '\n') buf += ch;
  }
  delay(2);
}
