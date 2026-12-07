/*
  lcd_visual_scan.ino : find the SPI pinout of a write-only feature-phone LCD
  (LCM-244002-A1) by drawing, not by reading an ID.

  Wiring: pad 1 -> GPIO12, pad 2 -> GPIO11 (VCC), pads 12-14 -> GPIO10 (GND, LED-),
          pad 11 -> 3V3 (LED+), pad 3->9 4->8 5->18 6->17 7->15 8->7 9->6 10->5

  For every way of choosing CS / SCK / SDA / DC (4-wire) or CS / SCK / SDA
  (3-wire, 9-bit) among pads 3-10, it sends a short init and draws a
  barcode in the top 40 rows of the screen:
     12 stripes, 20 px each:  [RED marker][bit10]...[bit0]
     white stripe = 1, black stripe = 0  ->  combo number.
  Only the right combo can draw it, and it stays on screen.
  Take a photo of the screen afterwards.
  Unused pads stay as inputs with pull-up, so RESET stays released.

  Serial commands:  s = run the scan    k<number> = redraw one combo full screen
                    1 = pad 1 HIGH      0 = pad 1 LOW (default)
*/
#include <Arduino.h>
#include "soc/gpio_reg.h"

// Measured power: pad 2 GND (GPIO11), pad 9 IOVCC (GPIO6), pad 10 VCI (GPIO5),
// pads 12-14 LED- (GPIO10), pad 11 LED+ on 3V3, pad 1 NC, pad 8 = output (TE/ID).
const int GND_PIN = 10, PAD2_GND = 11, IOVCC_PIN = 6, VCI_PIN = 5, PAD1_PIN = 12, PAD8_PIN = 7;
const int CAND[] = {9, 8, 18, 17, 15};
const int PAD[]  = {3, 4, 5,  6,  7};
const int NC = 5;

int cs, sck, sda, dc; bool three;
const int TOTAL = 5*4*3*2 + 5*4*3;   // 120 four-wire + 60 three-wire
uint32_t mCS, mSCK, mSDA, mDC;

static inline void hi(uint32_t m) { REG_WRITE(GPIO_OUT_W1TS_REG, m); }
static inline void lo(uint32_t m) { REG_WRITE(GPIO_OUT_W1TC_REG, m); }

// ~250 kHz SPI clock: slow enough for any feature-phone driver.
static inline void sbit(bool b) {
  lo(mSCK);
  if (b) hi(mSDA); else lo(mSDA);
  delayMicroseconds(2);
  hi(mSCK);
  delayMicroseconds(2);
}
static inline void byteOut(uint8_t v, bool isData) {
  if (three) sbit(isData); else { if (isData) hi(mDC); else lo(mDC); }
  for (int i = 7; i >= 0; i--) sbit((v >> i) & 1);
}
void cmd(uint8_t c) { lo(mCS); byteOut(c, false); hi(mCS); }
void cmd1(uint8_t c, uint8_t d) { lo(mCS); byteOut(c, false); byteOut(d, true); hi(mCS); }
void win(int x0, int y0, int x1, int y1) {
  lo(mCS); byteOut(0x2A, false); byteOut(x0 >> 8, 1); byteOut(x0, 1); byteOut(x1 >> 8, 1); byteOut(x1, 1); hi(mCS);
  lo(mCS); byteOut(0x2B, false); byteOut(y0 >> 8, 1); byteOut(y0, 1); byteOut(y1 >> 8, 1); byteOut(y1, 1); hi(mCS);
}

void select(int a, int b, int c, int d, bool t) {
  for (int i = 0; i < NC; i++) pinMode(CAND[i], INPUT_PULLUP);
  cs = CAND[a]; sck = CAND[b]; sda = CAND[c]; three = t; dc = t ? -1 : CAND[d];
  mCS = 1UL << cs; mSCK = 1UL << sck; mSDA = 1UL << sda; mDC = t ? 0 : (1UL << dc);
  pinMode(cs, OUTPUT); pinMode(sck, OUTPUT); pinMode(sda, OUTPUT);
  if (!t) pinMode(dc, OUTPUT);
  hi(mCS | mSCK | mSDA | mDC);
}

void initPanel() {
  cmd(0x01);                   // software reset
  delay(120);
  cmd(0xFE); cmd(0xEF);        // GC9306/GC9305 inter-register enable (others ignore)
  cmd(0x11);                   // sleep out
  delay(120);
  cmd1(0x3A, 0x55);            // RGB565
  cmd1(0x36, 0x00);
  cmd(0x13);
  cmd(0x29);                   // display on
  cmd1(0x35, 0x00);            // tearing effect line ON (V-blank) -> pulses on TE pad
}

// Count level changes on pad 8 (TE) for 'ms' milliseconds.
int countTE(int ms) {
  int n = 0, last = digitalRead(PAD8_PIN);
  uint32_t t0 = millis();
  while (millis() - t0 < (uint32_t)ms) {
    int v = digitalRead(PAD8_PIN);
    if (v != last) { n++; last = v; }
  }
  return n;
}

void drawCode(int k, int rows) {
  win(0, 0, 239, rows - 1);
  lo(mCS); byteOut(0x2C, false);
  for (int y = 0; y < rows; y++)
    for (int x = 0; x < 240; x++) {
      int s = x / 20;
      uint16_t c;
      if (s == 0) c = 0xF800;                          // red marker
      else if (s >= 9) c = 0x001F;                     // blue end marker
      else c = ((k >> (8 - s)) & 1) ? 0xFFFF : 0x0000; // 8 bits: s=1..8 -> bit7..bit0
      byteOut(c >> 8, true); byteOut(c & 0xFF, true);
    }
  hi(mCS);
}

// combo k -> pin choice. 0..1679 = 4-wire, 1680..2015 = 3-wire.
bool decode(int k, int &a, int &b, int &c, int &d, bool &t) {
  int n = 0;
  for (t = false;; t = true) {
    for (a = 0; a < NC; a++) for (b = 0; b < NC; b++) for (c = 0; c < NC; c++)
      for (d = 0; d < (t ? 1 : NC); d++) {
        if (a == b || a == c || b == c) continue;
        if (!t && (d == a || d == b || d == c)) continue;
        if (n++ == k) return true;
      }
    if (t) return false;
  }
}

void describe(int k) {
  int a, b, c, d; bool t;
  if (!decode(k, a, b, c, d, t)) { Serial.println("bad combo"); return; }
  Serial.printf("combo %d: %s  CS=pad %d  SCK=pad %d  SDA=pad %d  DC=%s%d  other(RST?)=", k,
                t ? "3-wire" : "4-wire", PAD[a], PAD[b], PAD[c], t ? "none " : "pad ", t ? 0 : PAD[d]);
  for (int i = 0; i < NC; i++)
    if (i != a && i != b && i != c && (t || i != d)) Serial.printf("pad %d ", PAD[i]);
  Serial.println();
}

void powerOn() {
  pinMode(PAD1_PIN, INPUT); pinMode(PAD8_PIN, INPUT);
  pinMode(GND_PIN, OUTPUT);  digitalWrite(GND_PIN, LOW);
  pinMode(PAD2_GND, OUTPUT); digitalWrite(PAD2_GND, LOW);
  pinMode(IOVCC_PIN, OUTPUT); digitalWrite(IOVCC_PIN, HIGH);
  pinMode(VCI_PIN, OUTPUT);  digitalWrite(VCI_PIN, HIGH);
  delay(200);
}

void scan() {
  Serial.printf("TE scan: %d combos. Baseline TE edges in 100 ms: %d\n", TOTAL, countTE(100));
  int a, b, c, d; bool t;
  int hits = 0;
  for (int k = 0; k < TOTAL; k++) {
    decode(k, a, b, c, d, t);
    select(a, b, c, d, t);
    initPanel();
    int te = countTE(60);
    if (te >= 4) {
      hits++;
      Serial.printf("HIT  TE edges=%d  ", te);
      describe(k);
      drawCode(k, 24);
      delay(1500);
    }
    if (k % 20 == 0) Serial.printf("  %d / %d\n", k, TOTAL);
  }
  Serial.printf("hits: %d\n", hits);
  for (int i = 0; i < NC; i++) pinMode(CAND[i], INPUT_PULLUP);
  Serial.println("Scan done. Photograph the screen and decode the stripes.");
}

void setup() {
  Serial.begin(115200);
  delay(500);
  powerOn();
  Serial.println("\nVisual scan ready. s=scan, k<n>=show combo n, 1/0=pad 1 HIGH/LOW");
}

void loop() {
  if (!Serial.available()) return;
  String s = Serial.readStringUntil('\n'); s.trim();
  if (s == "r") {
    // Which leftover pad is RESET? Wake the panel with combo 124, then pulse each
    // candidate LOW: if TE stops afterwards, that pad reset the chip.
    const int cand[2] = {8, 15};   // GPIO for pad 4, pad 7
    const int cpad[2] = {4, 7};
    for (int i = 0; i < 2; i++) {
      int a, b, c, d; bool t;
      decode(124, a, b, c, d, t);
      select(a, b, c, d, t);
      initPanel();
      int before = countTE(60);
      pinMode(cand[i], OUTPUT); digitalWrite(cand[i], LOW); delay(20);
      pinMode(cand[i], INPUT_PULLUP); delay(150);
      int after = countTE(60);
      Serial.printf("pulse pad %d LOW: TE edges before=%d after=%d %s\n", cpad[i], before, after,
                    (before >= 4 && after < 2) ? "<-- RESET" : "");
    }
  }
  else if (s == "f") {
    // Full-screen colour test with combo 124.
    int a, b, c, d; bool t;
    decode(124, a, b, c, d, t);
    select(a, b, c, d, t);
    initPanel();
    const uint16_t cols[] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
    const char *names[] = {"RED", "GREEN", "BLUE", "WHITE"};
    for (int i = 0; i < 4; i++) {
      Serial.printf("fill %s\n", names[i]);
      win(0, 0, 239, 319);
      lo(mCS); byteOut(0x2C, false);
      for (long p = 0; p < 240L * 320; p++) { byteOut(cols[i] >> 8, true); byteOut(cols[i] & 0xFF, true); }
      hi(mCS);
      delay(1500);
    }
    drawCode(124, 320);
    Serial.println("done (bars left on screen)");
  }
  else if (s == "s") scan();
  else if (s.startsWith("k")) {
    int k = s.substring(1).toInt();
    int a, b, c, d; bool t;
    if (decode(k, a, b, c, d, t)) {
      describe(k);
      select(a, b, c, d, t);
      initPanel();
      drawCode(k, 320);
      Serial.println("drawn full screen");
    }
  }
}
