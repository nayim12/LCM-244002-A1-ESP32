/*
  lcd_fast.ino : PC performance monitor on the LCM-244002-A1 2.4" 240x320 LCD (ESP32-S3).

  Pinout (pad -> signal -> ESP32-S3 GPIO in the current wiring):
     2 GND      GND                       9  IOVCC   3V3 rail (tied with 10, 11)
     3 CS       GPIO4                     10 VCI     3V3 rail
     5 SCK      GPIO5                     11 LED+    3V3 rail
     6 SDA      GPIO6                     12-14 LED- GPIO10 held LOW (or GND)
     7 RESET    GPIO7
  Pads 1 (NC), 4 (D/C, unused in 3-wire mode) and 8 (TE) are not needed.

  Screens: PC monitor (home), video stream / PSRAM clip, WiFi setup hotspot with QR codes.
  Web page (IP on the serial log / monitor footer): SPI clock, theme, WiFi, PC install.
*/
#include "LCD9.h"
#include <WiFi.h>
#include <WebServer.h>
#include "wifi_secrets.h"
#include <Preferences.h>

#include "video.h"
#include "monitor.h"
#include "wifi_setup.h"
#include "webpage.h"
#include "pc_script.h"

WebServer server(80);
Preferences prefs;                            // remembers the monitor theme across restarts
uint32_t lastFps = 0;
bool wifiShown = false;
uint32_t restartAt = 0;                       // set after new WiFi is saved

// 5 = video stream, 6 = PSRAM clip, 7 = PC monitor (home), 10 = WiFi setup screen (hotspot + QR)
int mode = 7;

uint32_t SPI_HZ = 60000000;   // asks 60 MHz; ESP32-S3 SPI = 80/n, so the real clock is 40 MHz
// Serial: m<MHz> sets the SPI clock, t<0-4> the monitor theme, w<ssid>;<pass> the WiFi.

const int PIN_CS = 4, PIN_SCK = 5, PIN_SDA = 6, PIN_RST = 7;
const int PWR_LEDK = 10;

LCD9 tft(PIN_SCK, PIN_SDA, PIN_CS, PIN_RST, SPI_HZ);

void powerPanel() {
  pinMode(PWR_LEDK, OUTPUT);     digitalWrite(PWR_LEDK, LOW);      // backlight on
  delay(50);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  powerPanel();
  tft.turn = 2;                                // whole display flipped 180 degrees
  if (!tft.begin()) { Serial.println("SPI init failed"); while (true) delay(1000); }

  prefs.begin("lcd", false);
  net::begin(prefs, WIFI_SSID, WIFI_PASS);   // saved network (web page) or wifi_secrets.h
  server.on("/", handleRoot);
  server.on("/set", handleSet);
  server.on("/status", handleStatus);
  server.on("/theme", handleTheme);
  server.on("/scan", handleScan);
  server.on("/wifi", HTTP_POST, handleWifi);
  server.on("/pc_monitor.py", [] {           // the PC sender; it installs itself when opened
    server.sendHeader("Content-Disposition", "attachment; filename=\"pc_monitor.py\"");
    server.send_P(200, "text/x-python", PC_SCRIPT);
  });
  server.onNotFound([] {                     // captive portal: any URL on the hotspot -> setup page
    if (net::apOn) { server.sendHeader("Location", "http://192.168.4.1/"); server.send(302, "text/plain", ""); }
    else server.send(404, "text/plain", "not found");
  });
  server.begin();
  video::begin(tft);
  video::beginUpload();
  mon::begin();
  mon::theme = constrain(prefs.getInt("theme", 1), 0, mon::THEMES - 1);
  Serial.printf("\nlcd_fast: SPI %lu Hz\n", (unsigned long)tft.spiHz());
  setMode(7);                                // home screen: PC monitor (waits for data)
}


String jsonEsc(const String &v) {
  String o;
  for (char c : v) { if (c == '"' || c == '\\') o += '\\'; if ((uint8_t)c >= 32) o += c; }
  return o;
}
String wifiJson() {
  bool up = net::online();
  return String(",\"wifi\":{\"up\":") + (up ? "true" : "false") + ",\"ssid\":\"" + jsonEsc(net::ssid) +
         "\",\"ip\":\"" + (up ? WiFi.localIP().toString() : String("")) + "\",\"ap\":" + (net::apOn ? "true" : "false") +
         ",\"apname\":\"" + net::apName + "\"}";
}
String statusJson(bool ok) {
  return String("{\"ok\":") + (ok ? "true" : "false") + ",\"hz\":" + tft.spiHz() +
         ",\"fps\":" + lastFps + ",\"mode\":" + mode + ",\"theme\":" + mon::theme + wifiJson() + "}";
}
void setMode(int m) {
  if (mode == 5 && m != 5) video::stop();
  mode = m; lastFps = 0;
  Serial.printf("mode: %s\n", m == 7 ? "monitor" : m == 10 ? "wifi setup" : "video");
  if (m == 10) net::drawSetupScreen(tft);
  if (m == 7) { tft.setRotation(1); mon::render(tft); }
}
void setTheme(int t) {
  t = constrain(t, 0, mon::THEMES - 1);
  mon::theme = t;
  prefs.putInt("theme", t);
  Serial.printf("monitor theme: %d\n", t);
}
void handleTheme() {                         // /theme?t=0|1|2 : pick the theme and show the monitor
  setTheme(server.arg("t").toInt());
  if (mode != 7 && mode != 5 && mode != 6) setMode(7);
  server.send(200, "application/json", statusJson(true));
}
void handleScan() {                          // /scan : nearby networks as [{s,r,o}]
  int n = WiFi.scanNetworks();
  String j = "[";
  for (int i = 0; i < n; i++) {
    String sid = WiFi.SSID(i);
    if (!sid.length()) continue;
    bool dup = false;
    for (int k = 0; k < i; k++) if (WiFi.SSID(k) == sid) { dup = true; break; }
    if (dup) continue;
    if (j.length() > 1) j += ",";
    j += "{\"s\":\"" + jsonEsc(sid) + "\",\"r\":" + WiFi.RSSI(i) + ",\"o\":" +
         (WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  WiFi.scanDelete();
  server.send(200, "application/json", j + "]");
}
void handleWifi() {                          // POST /wifi ssid=..&pass=.. : save and restart
  String s = server.arg("ssid"), p = server.arg("pass");
  if (!s.length()) { server.send(400, "application/json", "{\"ok\":false}"); return; }
  net::save(s, p);
  Serial.printf("wifi: saved \"%s\", restarting\n", s.c_str());
  server.send(200, "application/json", "{\"ok\":true}");
  restartAt = millis() + 1500;
}
void handleRoot()   { server.send_P(200, "text/html", PAGE); }
void handleStatus() { server.send(200, "application/json", statusJson(true)); }
void handleSet() {
  float mhz = server.arg("mhz").toFloat();
  bool ok = mhz >= 1 && mhz <= 80 && tft.setSpeed((uint32_t)(mhz * 1e6));
  if (ok) { Serial.printf("web: asked %.1f MHz, real %.2f MHz\n", mhz, tft.spiHz() / 1e6); }
  server.send(200, "application/json", statusJson(ok));
}

uint32_t frames = 0, lastT = 0;


void loop() {
  server.handleClient();
  int ev = net::loop();
  if (ev == 1) setMode(10);                    // no network: hotspot + QR setup screen
  else if (ev == 2 && mode == 10) setMode(7);
  if (restartAt && millis() > restartAt) ESP.restart();
  bool up = net::online();
  if (up != wifiShown) {
    wifiShown = up;
    if (up) Serial.printf("WiFi connected: open http://%s\n", WiFi.localIP().toString().c_str());
  }
  if (Serial.available()) {
    String c = Serial.readStringUntil('\n'); c.trim();
    if (c.startsWith("m")) {
      float mhz = c.substring(1).toFloat();
      if (mhz > 0.1 && mhz <= 80 && tft.setSpeed((uint32_t)(mhz * 1e6))) {
        Serial.printf("asked %.1f MHz, real %.2f MHz\n", mhz, tft.spiHz() / 1e6);
      }
      else Serial.println("bad speed");
    } else if (c.startsWith("w")) {          // w<ssid>;<pass> : save a network over USB and restart
      int k = c.indexOf(';');
      String sid = k < 0 ? c.substring(1) : c.substring(1, k), pw = k < 0 ? "" : c.substring(k + 1);
      if (sid.length()) { net::save(sid, pw); Serial.printf("wifi: saved \"%s\", restarting\n", sid.c_str()); delay(200); ESP.restart(); }
    } else if (c.startsWith("t")) {          // t0..t4: HUD, Reactor, Quantum, Classic, Neon
      setTheme(c.substring(1).toInt());
      if (mode != 5 && mode != 6) setMode(7);
    }
  }

  // ---- PC monitor (pc_monitor/pc_monitor.py sends UDP packets) ----
  if (mode == 10) return;
  if (mon::poll()) Serial.println("monitor: PC data arriving");
  if (mode == 7) {
    if (mon::due()) {                         // ~15 fps: values glide, rings spin
      uint32_t t0 = millis();
      mon::render(tft);
      static uint32_t n = 0, sum = 0;
      sum += millis() - t0;
      if (++n == 150) { Serial.printf("monitor: %lu ms per frame\n", (unsigned long)(sum / n)); n = sum = 0; }
    }
    // (falls through so a video upload / stream can still take over)
  }

  // ---- clip upload into PSRAM (video/upload_psram.py), then local playback ----
  if (video::pollUpload()) {
    if (mode == 5) video::stop();
    mode = 6; lastFps = 0; frames = 0; lastT = millis();
    video::usDecode = 0;
    tft.setRotation(1);
    tft.fillScreen(0x0000);
  }
  if (mode == 6) {
    video::playStep();
    uint32_t now = millis();
    if (now - lastT >= 1000) {
      uint32_t n = video::frames;
      Serial.printf("psram fps: %lu  (target %.1f)  decode+draw %lu ms per frame\n", (unsigned long)n,
                    video::clipFps100 / 100.0, n ? video::usDecode / n / 1000 : 0);
      lastFps = n; video::frames = 0; video::usDecode = 0; lastT = now;
    }
    if (!video::poll()) return;               // a live stream takes over if one connects
    mode = 5; lastFps = 0;
    tft.setRotation(1); tft.fillScreen(0x0000);
  }

  // ---- video stream from the PC (video/stream_video.py) ----
  if (video::poll()) {
    Serial.printf("video: sender connected from %s\n", video::client.remoteIP().toString().c_str());
    if (mode != 5) { mode = 5; lastFps = 0; }
    tft.setRotation(1);                      // landscape 320x240
    tft.fillScreen(0x0000);
  }
  if (mode == 5) {
    if (!video::active()) {
      Serial.println("video: sender gone, back to the monitor");
      setMode(7);
      return;
    }
    if (video::step()) frames++;
    uint32_t now = millis();
    if (now - lastT >= 1000) {
      Serial.printf("video fps: %lu  (%lu KB/s)  read %lu ms  decode+draw %lu ms per frame\n", (unsigned long)frames,
                    (unsigned long)(video::bytes / 1024), frames ? video::usRead / frames / 1000 : 0,
                    frames ? video::usDecode / frames / 1000 : 0);
      video::usRead = video::usDecode = 0;
      lastFps = frames; frames = 0; video::bytes = 0; lastT = now;
    }
    return;
  }

}
