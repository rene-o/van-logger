#pragma once
// USB serial console (115200 baud): set up the logger from a computer without the hotspot.
// Commands: help, show, pw, ssid <name>, pass <pw>, url <apps script url>, token <t>, obd wifi|off,
//           obdssid <dongle wifi>, obdwpass <pw>, obdhost <ip>, obdport <port>, upmin <min>, save, log, reboot, factory yes
String statusJson();
static String conLine;
static bool conDirty = false;

void consolePrintPasswords() {
  extern char apName[];
  Serial.printf("\n  setup hotspot: %s   password: %s\n  web login: admin / %s\n\n", apName, cfg.apPass.c_str(),
                cfg.adminPass.c_str());
}

void consoleCmd(String l) {
  l.trim();
  int sp = l.indexOf(' ');
  String c = sp < 0 ? l : l.substring(0, sp), a = sp < 0 ? "" : l.substring(sp + 1);
  a.trim();
  c.toLowerCase();
  if (c == "help" || c == "?") {
    Serial.println("show | pw | ssid <name> | pass <pw> | url <url> | token <t> | obd wifi|off | obdssid <name> |"
                   " obdwpass <pw> | obdhost <ip> | obdport <n> | upmin <1-120> | save | log | reboot | factory yes");
  } else if (c == "show") {
    Serial.println(statusJson());
    Serial.printf("settings: ssid=%s url=%s obd=%s dongle_wifi=%s host=%s%s\n", cfg.ssid.c_str(), cfg.gsUrl.c_str(),
                  cfg.obdMode.c_str(), cfg.obdSsid.c_str(), cfg.obdHost.c_str(), conDirty ? "  (unsaved changes: type save)" : "");
  } else if (c == "pw") {
    consolePrintPasswords();
  } else if (c == "ssid") { cfg.ssid = a; conDirty = true;
  } else if (c == "pass") { cfg.pass = a; conDirty = true;
  } else if (c == "url") { cfg.gsUrl = a; conDirty = true;
  } else if (c == "token") { cfg.gsToken = a; conDirty = true;
  } else if (c == "obd" && (a == "wifi" || a == "off")) { cfg.obdMode = a; conDirty = true;
  } else if (c == "obdssid") { cfg.obdSsid = a; conDirty = true;
  } else if (c == "obdwpass") { cfg.obdWifiPass = a; conDirty = true;
  } else if (c == "obdhost") { cfg.obdHost = a; conDirty = true;
  } else if (c == "obdport" && a.toInt() > 0) { cfg.obdPort = a.toInt(); conDirty = true;
  } else if (c == "upmin" && a.toInt() >= 1 && a.toInt() <= 120) { cfg.uploadMin = a.toInt(); conDirty = true;
  } else if (c == "save") {
    cfgSave();
    Serial.println("saved, restarting");
    delay(300);
    ESP.restart();
  } else if (c == "log") {
    Serial.print(logDump());
  } else if (c == "reboot") {
    ESP.restart();
  } else if (c == "factory" && a == "yes") {  // all settings, passwords and queued rows
    prefs.begin("cfg", false);
    prefs.clear();
    prefs.end();
    File d = LittleFS.open("/q");
    for (File f = d.openNextFile(); f; f = d.openNextFile()) {
      String p = String("/q/") + (strrchr(f.name(), '/') ? strrchr(f.name(), '/') + 1 : f.name());
      f.close();
      LittleFS.remove(p);
    }
    Serial.println("factory reset done, restarting");
    delay(300);
    ESP.restart();
  } else if (c.length()) {
    Serial.println("unknown command; type help");
    return;
  }
  if (c.length() && c != "help" && c != "show" && c != "pw" && c != "log" && conDirty)
    Serial.println("ok (type save to keep and restart)");
}

void consoleLoop() {
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\r' || ch == '\n') {
      if (conLine.length()) consoleCmd(conLine);
      conLine = "";
    } else if (conLine.length() < 300) {
      conLine += ch;
    }
  }
}
