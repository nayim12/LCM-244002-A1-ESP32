/*
  lcd_fast.ino : fast hardware-SPI demo for the LCM-244002-A1 2.4" 240x320 LCD.

  Pinout (pad -> signal -> ESP32-S3 GPIO in the current wiring):
     2 GND      GND                       9  IOVCC   3V3 rail (tied with 10, 11)
     3 CS       GPIO4                     10 VCI     3V3 rail
     5 SCK      GPIO5                     11 LED+    3V3 rail
     6 SDA      GPIO6                     12-14 LED- GPIO10 held LOW (or GND)
     7 RESET    GPIO7
  Pads 1 (NC), 4 (D/C, unused in 3-wire mode) and 8 (TE) are not needed.

  Serial (115200) prints timings. Change SPI_HZ to try other clock speeds.

  Web page: joins the WiFi set in wifi_secrets.h (copy wifi_secrets.example.h). Open the IP
  shown on the display / serial in a browser to set the SPI MHz.
*/
#include "LCD9.h"
#include <Fonts/FreeSansBold12pt7b.h>
#include <WiFi.h>
#include <WebServer.h>
#include "wifi_secrets.h"
#include <Preferences.h>

#include "anims.h"
#include "video.h"
#include "monitor.h"
#include "wifi_setup.h"
#include "webpage.h"
#include "pc_script.h"

WebServer server(80);
Preferences prefs;                            // remembers the monitor theme across restarts
uint32_t lastFillUs = 0, lastFps = 0;
bool wifiShown = false;
uint32_t restartAt = 0;                       // set after new WiFi is saved

// 0 = test screen + bouncing box, 1 = plasma, 2 = tunnel, 3 = fire, 4 = cycle all,
// 5 = video stream, 6 = PSRAM clip, 7 = PC monitor, 10 = WiFi setup screen (hotspot + QR)
int mode = 4;
const uint32_t CYCLE_MS = 8000;
uint32_t animFrame = 0, cycleStart = 0;
int cycleWhich = 1;

uint32_t SPI_HZ = 60000000;   // asks 60 MHz; ESP32-S3 SPI = 80/n, so the real clock is 40 MHz
// Serial: send  m<MHz>  (e.g. m8, m10, m16) to change speed and redraw the demo.

const int PIN_CS = 4, PIN_SCK = 5, PIN_SDA = 6, PIN_RST = 7;
const int PWR_LEDK = 10;

LCD9 tft(PIN_SCK, PIN_SDA, PIN_CS, PIN_RST, SPI_HZ);

void powerPanel() {
  pinMode(PWR_LEDK, OUTPUT);     digitalWrite(PWR_LEDK, LOW);      // backlight on
  delay(50);
}

uint32_t timeFill(uint16_t c) {
  uint32_t t = micros();
  tft.fillScreen(c);
  return micros() - t;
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
  server.on("/anim", handleAnim);
  server.on("/theme", handleTheme);
  server.on("/scan", handleScan);
  server.on("/wifi", HTTP_POST, handleWifi);
  server.on("/pc_monitor.py", [] { server.send_P(200, "text/plain", PC_SCRIPT); });
  server.onNotFound([] {                     // captive portal: any URL on the hotspot -> setup page
    if (net::apOn) { server.sendHeader("Location", "http://192.168.4.1/"); server.send(302, "text/plain", ""); }
    else server.send(404, "text/plain", "not found");
  });
  server.begin();
  anim::init();
  video::begin(tft);
  video::beginUpload();
  mon::begin();
  mon::theme = constrain(prefs.getInt("theme", 1), 0, mon::THEMES - 1);

  demo();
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
         ",\"fill\":" + lastFillUs + ",\"fps\":" + lastFps + ",\"mode\":" + mode + ",\"theme\":" + mon::theme + wifiJson() + "}";
}
void setMode(int m) {
  if (mode == 5 && m != 5) video::stop();
  if (mode >= 5 && m < 5) tft.setRotation(0);
  mode = m; animFrame = 0; cycleStart = millis(); cycleWhich = 1; lastFps = 0;
  Serial.printf("mode: %s\n", m < 8 ? anim::NAMES[m] : "wifi setup");
  if (m == 0) demo();
  if (m == 10) net::drawSetupScreen(tft);
  if (m == 7) { tft.setRotation(1); mon::render(tft); }
}
void handleAnim() {
  int m = server.arg("m").toInt();
  if (m >= 7 && m <= 9) { setTheme(m - 7); m = 7; }
  if ((m >= 0 && m <= 4) || m == 7) setMode(m);
  server.send(200, "application/json", statusJson(true));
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
  if (ok) { Serial.printf("web: asked %.1f MHz, real %.2f MHz\n", mhz, tft.spiHz() / 1e6); if (mode == 0) demo(); }
  server.send(200, "application/json", statusJson(ok));
}

void showIp() {
  tft.fillRect(0, 92, 240, 14, 0x0000);
  tft.setFont(); tft.setTextSize(1); tft.setCursor(12, 95);
  if (WiFi.status() == WL_CONNECTED) {
    tft.setTextColor(0x07E0);
    tft.printf("http://%s", WiFi.localIP().toString().c_str());
  } else {
    tft.setTextColor(0xFBE0);
    tft.printf("WiFi \"%s\": connecting...", WIFI_SSID);
  }
}

void demo() {
  Serial.printf("\nlcd_fast: SPI %lu Hz\n", (unsigned long)tft.spiHz());

  const uint16_t cols[] = {0xF800, 0x07E0, 0x001F, 0xFFFF, 0x0000};
  const char *names[] = {"red", "green", "blue", "white", "black"};
  for (int i = 0; i < 5; i++) {
    uint32_t us = timeFill(cols[i]);
    Serial.printf("fillScreen %-5s : %lu us\n", names[i], (unsigned long)us);
    lastFillUs = us;
    delay(300);
  }

  // Text and shapes
  tft.fillScreen(0x0000);
  tft.setFont(&FreeSansBold12pt7b);
  tft.setTextColor(0xFFFF);
  tft.setCursor(12, 36);
  tft.print("LCM-244002-A1");
  tft.setFont();
  tft.setTextSize(2);
  tft.setTextColor(0x07FF);
  tft.setCursor(12, 56);
  tft.print("ESP32-S3  9-bit SPI");
  tft.setTextColor(0xFFE0);
  tft.setCursor(12, 80);
  tft.printf("%lu MHz", (unsigned long)(tft.spiHz() / 1000000));

  const uint16_t bars[] = {0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000};
  for (int i = 0; i < 8; i++) tft.fillRect(i * 30, 110, 30, 60, bars[i]);
  tft.drawRect(0, 110, 240, 60, 0x8410);

  tft.fillCircle(60, 230, 35, 0xF800);
  tft.drawCircle(60, 230, 40, 0xFFFF);
  tft.fillTriangle(120, 270, 160, 195, 200, 270, 0x07E0);
  tft.fillRoundRect(140, 280, 90, 30, 8, 0x001F);
  tft.setTextSize(1);
  tft.setTextColor(0xFFFF);
  tft.setCursor(156, 291);
  tft.print("it works!");
  showIp();
  Serial.println("demo drawn; starting bouncing box with FPS counter");
  delay(2500);
}

// Bouncing box + FPS counter in the bottom strip.
int bx = 20, by = 190, dx = 3, dy = 2;
uint32_t frames = 0, lastT = 0;

void loop() {
  server.handleClient();
  int ev = net::loop();
  if (ev == 1) setMode(10);                    // no network: hotspot + QR setup screen
  else if (ev == 2 && mode == 10) setMode(4);
  if (restartAt && millis() > restartAt) ESP.restart();
  bool up = net::online();
  if (up != wifiShown) {
    wifiShown = up;
    if (mode == 0) showIp();
    if (up) Serial.printf("WiFi connected: open http://%s\n", WiFi.localIP().toString().c_str());
  }
  if (Serial.available()) {
    String c = Serial.readStringUntil('\n'); c.trim();
    if (c.startsWith("m")) {
      float mhz = c.substring(1).toFloat();
      if (mhz > 0.1 && mhz <= 80 && tft.setSpeed((uint32_t)(mhz * 1e6))) {
        Serial.printf("asked %.1f MHz, real %.2f MHz\n", mhz, tft.spiHz() / 1e6);
        if (mode == 0) demo();
      }
      else Serial.println("bad speed");
    } else if (c.startsWith("w")) {          // w<ssid>;<pass> : save a network over USB and restart
      int k = c.indexOf(';');
      String sid = k < 0 ? c.substring(1) : c.substring(1, k), pw = k < 0 ? "" : c.substring(k + 1);
      if (sid.length()) { net::save(sid, pw); Serial.printf("wifi: saved \"%s\", restarting\n", sid.c_str()); delay(200); ESP.restart(); }
    } else if (c.startsWith("a")) {          // a0..a4: test screen, plasma, tunnel, fire, cycle; a7 monitor
      int m = c.substring(1).toInt();       // a7 HUD, a8 Reactor, a9 Quantum monitor
      if (m >= 7 && m <= 9) { setTheme(m - 7); m = 7; }
      if ((m >= 0 && m <= 4) || m == 7) setMode(m);
    }
  }

  // ---- PC monitor (pc_monitor/pc_monitor.py sends UDP packets) ----
  if (mode == 10) return;
  if (mon::poll() && mode < 5) { Serial.println("monitor: PC data arriving"); setMode(7); }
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
      Serial.println("video: sender gone, back to animations");
      tft.setRotation(0);
      mode = 0; setMode(4);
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

  if (mode == 7) return;

  if (mode != 0) {                           // full-screen animation
    int which = mode;
    if (mode == 4) {
      if (millis() - cycleStart > CYCLE_MS) { cycleStart = millis(); cycleWhich = cycleWhich % anim::COUNT + 1; }
      which = cycleWhich;
    }
    anim::draw(tft, which, animFrame++);
    frames++;
    uint32_t now = millis();
    if (now - lastT >= 1000) {
      Serial.printf("%s fps: %lu\n", anim::NAMES[which], (unsigned long)frames);
      lastFps = frames; frames = 0; lastT = now;
    }
    return;
  }

  const int top = 185, bottom = 320, size = 24;
  tft.fillRect(bx, by, size, size, 0x0000);       // erase
  bx += dx; by += dy;
  if (bx <= 0 || bx + size >= 240) dx = -dx;
  if (by <= top || by + size >= bottom) dy = -dy;
  tft.fillRect(bx, by, size, size, 0xFD20);       // orange box
  frames++;
  uint32_t now = millis();
  if (now - lastT >= 1000) {
    tft.fillRect(0, 175, 240, 10, 0x0000);
    tft.setTextSize(1); tft.setTextColor(0x07E0); tft.setCursor(4, 176);
    tft.printf("box fps: %lu", (unsigned long)frames);
    Serial.printf("box fps: %lu\n", (unsigned long)frames);
    lastFps = frames;
    frames = 0; lastT = now;
  }
}
