// wifi_setup.h : WiFi with saved credentials and a setup hotspot.
//
// Boot: joins the network saved on the web page (NVS), else the one in wifi_secrets.h.
// If that fails for 20 s (or nothing is saved) it starts its own hotspot "LCD-Monitor-XXXX"
// with a captive portal, and the display shows QR codes to join it and open the setup page.
// While the hotspot is up it retries the saved network every 60 s (only when no phone is
// connected to the hotspot); once the network is back the hotspot is turned off.
#pragma once
#include <WiFi.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <esp_mac.h>
#include "qrcode.h"                           // ESP-IDF esp_qrcode (built into the ESP32 core)
#include "LCD9.h"

namespace net {

const uint32_t AP_AFTER_MS = 20000, RETRY_MS = 60000;
Preferences *prefs = nullptr;
DNSServer dns;
String ssid, pass;
bool apOn = false;
uint32_t downSince = 0, lastRetry = 0;
char apName[24] = "", apPass[16] = "";

void begin(Preferences &p, const char *defSsid, const char *defPass) {
  prefs = &p;
  ssid = p.getString("ssid", defSsid ? defSsid : "");
  pass = p.getString("pass", defPass ? defPass : "");
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);    // works before the radio is up
  snprintf(apName, sizeof apName, "LCD-Monitor-%02X%02X", mac[4], mac[5]);
  snprintf(apPass, sizeof apPass, "lcd%02x%02x%02x", mac[3], mac[4], mac[5]);
  if (ssid.length()) WiFi.begin(ssid.c_str(), pass.c_str());
  downSince = millis();
}

void startAP() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(apName, apPass);
  dns.start(53, "*", WiFi.softAPIP());       // every name resolves to us -> phone opens the setup page
  apOn = true;
  lastRetry = millis();
  Serial.printf("wifi: hotspot %s (password %s), setup at http://%s\n", apName, apPass,
                WiFi.softAPIP().toString().c_str());
}

void stopAP() {
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apOn = false;
  Serial.println("wifi: network is back, hotspot off");
}

bool online() { return WiFi.status() == WL_CONNECTED; }

// Call every loop. Returns 1 when the hotspot just started, 2 when the network just came back.
int loop() {
  if (apOn) dns.processNextRequest();
  if (online()) {
    downSince = millis();
    if (apOn) { stopAP(); return 2; }
    return 0;
  }
  if (!apOn && (!ssid.length() || millis() - downSince > AP_AFTER_MS)) { startAP(); return 1; }
  if (apOn && ssid.length() && millis() - lastRetry > RETRY_MS && WiFi.softAPgetStationNum() == 0) {
    lastRetry = millis();
    Serial.printf("wifi: retrying \"%s\"\n", ssid.c_str());
    WiFi.begin(ssid.c_str(), pass.c_str());
  }
  return 0;
}

void save(const String &s, const String &p) {
  prefs->putString("ssid", s);
  prefs->putString("pass", p);
}

// ---------------- setup screen with QR codes ----------------
struct QrTarget { LCD9 *lcd; int x, y, box; };

void drawQrCb(esp_qrcode_handle_t q, void *ud) {
  QrTarget *t = (QrTarget *)ud;
  int n = esp_qrcode_get_size(q);
  int scale = t->box / (n + 4);               // keep a 2-module quiet zone
  if (scale < 1) scale = 1;
  int side = (n + 4) * scale;
  int ox = t->x + (t->box - side) / 2, oy = t->y + (t->box - side) / 2;
  t->lcd->fillRect(ox, oy, side, side, 0xFFFF);
  for (int yy = 0; yy < n; yy++)
    for (int xx = 0; xx < n; xx++)
      if (esp_qrcode_get_module(q, xx, yy))
        t->lcd->fillRect(ox + (xx + 2) * scale, oy + (yy + 2) * scale, scale, scale, 0x0000);
}

void drawQr(LCD9 &lcd, const char *text, int x, int y, int box) {
  QrTarget t = {&lcd, x, y, box};
  esp_qrcode_config_t cfg = {};
  cfg.display_func_with_cb = drawQrCb;
  cfg.max_qrcode_version = 10;
  cfg.qrcode_ecc_level = ESP_QRCODE_ECC_MED;
  cfg.user_data = &t;
  esp_qrcode_generate(&cfg, text);
}

void centered(LCD9 &lcd, int cx, int y, const char *s, uint16_t c, int size = 1) {
  lcd.setFont(); lcd.setTextSize(size); lcd.setTextColor(c);
  lcd.setCursor(cx - (int)strlen(s) * 3 * size, y); lcd.print(s);
}

void drawSetupScreen(LCD9 &lcd) {
  lcd.setRotation(1);
  lcd.fillScreen(0x0000);
  const uint16_t CY = 0x07FF, MG = 0xF81F, DIM = 0x8C71, AMB = 0xFD20;
  lcd.fillRect(0, 0, 320, 18, CY);
  centered(lcd, 160, 5, "WIFI SETUP", 0x0000);

  char wifiQr[96];
  snprintf(wifiQr, sizeof wifiQr, "WIFI:T:WPA;S:%s;P:%s;;", apName, apPass);
  char url[40];
  snprintf(url, sizeof url, "http://%s", WiFi.softAPIP().toString().c_str());
  drawQr(lcd, wifiQr, 18, 32, 120);
  drawQr(lcd, url, 182, 32, 120);
  centered(lcd, 78, 156, "1. SCAN TO JOIN", CY);
  centered(lcd, 242, 156, "2. OPEN SETUP", MG);
  lcd.drawFastVLine(160, 36, 130, 0x2945);

  char line[64];
  snprintf(line, sizeof line, "Hotspot  %s", apName);    centered(lcd, 160, 176, line, 0xFFFF);
  snprintf(line, sizeof line, "Password %s", apPass);    centered(lcd, 160, 188, line, 0xFFFF);
  snprintf(line, sizeof line, "then open %s", url);       centered(lcd, 160, 202, line, DIM);
  if (ssid.length()) {
    snprintf(line, sizeof line, "Can't reach \"%s\" - retrying", ssid.c_str());
    centered(lcd, 160, 222, line, AMB);
  } else {
    centered(lcd, 160, 222, "No WiFi saved yet", AMB);
  }
}

}  // namespace net
