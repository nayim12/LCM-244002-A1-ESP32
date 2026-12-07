/*
  st7789_gfx.ino : LCM-244002-A1 (2.4" 240x320, ST7789-compatible, 3-wire 9-bit SPI)
  using the standard Arduino_GFX library ("GFX Library for Arduino" in Library Manager).

  Arduino IDE: Board "ESP32S3 Dev Module", Port COM15, Serial Monitor 115200.

  The panel has NO DC pin, so DC = GFX_NOT_DEFINED -> the library sends 9-bit words.
  (Adafruit_ST7789 / TFT_eSPI need a DC pin and cannot drive this panel.)

  Wiring (pad -> ESP32-S3):
    3 CS -> GPIO9   5 SCK -> GPIO18   6 SDA -> GPIO17   7 RESET -> GPIO15
    11 LED+ -> 3V3
    Temporary power from GPIOs (until moved to real GND/3V3 pins):
    2 GND -> GPIO11 LOW   9 IOVCC -> GPIO6 HIGH   10 VCI -> GPIO5 HIGH   12-14 LED- -> GPIO10 LOW
*/
#include <Arduino_GFX_Library.h>

#define TFT_CS   9
#define TFT_SCK  18
#define TFT_SDA  17
#define TFT_RST  15

// 1 = software SPI (slow, safest)   0 = ESP32 hardware SPI (fast)
#define USE_SW_SPI 0

#if USE_SW_SPI
Arduino_DataBus *bus = new Arduino_SWSPI(GFX_NOT_DEFINED /*DC*/, TFT_CS, TFT_SCK, TFT_SDA, GFX_NOT_DEFINED /*MISO*/);
#else
Arduino_DataBus *bus = new Arduino_ESP32SPI(GFX_NOT_DEFINED /*DC*/, TFT_CS, TFT_SCK, TFT_SDA, GFX_NOT_DEFINED /*MISO*/);
#endif

// rotation 0 (portrait), ips = false (colours are correct without inversion), 240x320
Arduino_GFX *gfx = new Arduino_ST7789(bus, TFT_RST, 0 /*rotation*/, false /*IPS*/, 240, 320);

void powerPanel() {
  pinMode(12, INPUT); pinMode(8, INPUT); pinMode(7, INPUT);   // pad 1, pad 4, pad 8 (TE) unused
  pinMode(10, OUTPUT); digitalWrite(10, LOW);    // LED-  (backlight on)
  pinMode(11, OUTPUT); digitalWrite(11, LOW);    // pad 2 GND
  pinMode(6,  OUTPUT); digitalWrite(6,  HIGH);   // pad 9 IOVCC
  pinMode(5,  OUTPUT); digitalWrite(5,  HIGH);   // pad 10 VCI
  delay(50);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  powerPanel();

  // 10 MHz: the jumper wiring showed bit errors at 20 MHz
  if (!gfx->begin(10000000)) {
    Serial.println("gfx->begin() failed");
  }
  Serial.println("Arduino_GFX ST7789 started");

  uint16_t cols[] = {RGB565_RED, RGB565_GREEN, RGB565_BLUE, RGB565_WHITE};
  for (uint16_t c : cols) {
    uint32_t t = millis();
    gfx->fillScreen(c);
    Serial.printf("fillScreen: %lu ms\n", millis() - t);
    delay(400);
  }

  gfx->fillScreen(RGB565_BLACK);
  gfx->setTextColor(RGB565_WHITE);
  gfx->setTextSize(3);
  gfx->setCursor(10, 10);
  gfx->println("ST7789");
  gfx->setTextSize(2);
  gfx->setTextColor(RGB565_CYAN);
  gfx->setCursor(10, 45);
  gfx->println("Arduino_GFX lib");
  gfx->setTextColor(RGB565_YELLOW);
  gfx->setCursor(10, 70);
  gfx->println("3-wire 9-bit SPI");

  gfx->fillCircle(60, 160, 40, RGB565_RED);
  gfx->drawCircle(60, 160, 45, RGB565_WHITE);
  gfx->fillTriangle(130, 200, 175, 120, 220, 200, RGB565_GREEN);
  gfx->fillRoundRect(20, 230, 200, 50, 10, RGB565_BLUE);
  gfx->setTextColor(RGB565_WHITE);
  gfx->setCursor(60, 248);
  gfx->print("it works!");
  for (int x = 0; x < 240; x += 8) gfx->drawLine(120, 319, x, 290, RGB565_MAGENTA);
  Serial.println("demo drawn");
}

void loop() {}
