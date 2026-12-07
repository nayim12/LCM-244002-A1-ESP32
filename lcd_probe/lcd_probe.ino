/*
  lcd_probe.ino : find the pinout of an unknown 14-pin SPI feature-phone LCD
  (LCM-244002-A1) and test it, on an ESP32-S3-DevKitC-1.

  Open Serial Monitor at 115200 and send:
    m  : MAP. Shows which pads float, which are tied high or low.
    s  : SCAN. The unknown signal pads go to CAND[].
         Tries every assignment of CS/SCK/SDA/DC/RST to them, in 4-wire
         (with DC) and 3-wire (9-bit, no DC) SPI, and reads the panel ID.
         A real driver answers with the same ID whatever the pull resistor
         on SDA is, so noise is rejected. Hits are printed.
    t  : TEST. Uses the TEST_* pins below (put in the scan result), runs a
         generic init and fills the screen red / green / blue / white,
         then draws colour bars.
    i  : read ID with the TEST_* pins only.

  Wire 1 kOhm resistors in series with every signal line while scanning:
  some pads are outputs (TE, SDO, ID) and the scan drives every pad.
  Bit-banged and slow on purpose; only for finding the pinout.
*/

#include <Arduino.h>
#include "pins.h"

// ---- your wiring (display pad -> ESP32-S3 GPIO) ----
//   pad 1 -> GPIO12 (new wire; LOW by default, 'v' sets it HIGH, 'g' LOW)
//   pad 2 -> GPIO11 (HIGH = 3.3 V supply, guess)
//   pads 12,13,14 -> GPIO10 (soldered together; LOW = GND + LED-)
//   pad 11 -> 3V3 pin (LED+; backlight on whenever GPIO10 is LOW)
//   pad 3->9  4->8  5->18  6->17  7->15  8->7  9->6  10->5
const int GND_PIN = 10, VCC_PIN = 11, LED_PIN = 4, PAD1_PIN = 12;
const int PWR_PIN = VCC_PIN;

// true if pins a and b are connected through the panel (b pulls a LOW).
bool connected(int a, int b) {
  pinMode(b, OUTPUT); digitalWrite(b, LOW);
  pinMode(a, INPUT_PULLUP); delay(5);
  bool c = digitalRead(a) == LOW;
  pinMode(a, INPUT); pinMode(b, INPUT);
  return c;
}
// Measured with diode_map (7 Dec 2026):
//   pad 2 = GND (GPIO11 LOW), pad 9 = IOVCC (GPIO6 HIGH), pad 10 = VCI (GPIO5 HIGH),
//   pad 1 = NC, pads 3-8 = the 6 control lines.
const int CAND[] = {9, 8, 18, 17, 15, 7};
const int PAD[]  = {3, 4, 5,  6,  7,  8};   // pad number for each CAND
const int NCAND = sizeof(CAND) / sizeof(CAND[0]);
const int IOVCC_PIN = 6, VCI_PIN = 5, PAD2_GND = 11;

int padOf(int gpio) { for (int i = 0; i < NCAND; i++) if (CAND[i] == gpio) return PAD[i]; return -1; }

bool powerOn() {
  for (int i = 0; i < NCAND; i++) pinMode(CAND[i], INPUT);
  pinMode(PAD1_PIN, INPUT);                                   // pad 1 NC
  pinMode(GND_PIN, OUTPUT);  digitalWrite(GND_PIN, LOW);      // pads 12-14 LED-
  pinMode(LED_PIN, INPUT);                                    // pad 11 LED+ on 3V3
  pinMode(PAD2_GND, OUTPUT); digitalWrite(PAD2_GND, LOW);     // pad 2 GND
  pinMode(IOVCC_PIN, OUTPUT); digitalWrite(IOVCC_PIN, HIGH);  // pad 9 IOVCC
  pinMode(VCI_PIN, OUTPUT);  digitalWrite(VCI_PIN, HIGH);     // pad 10 VCI
  delay(200);
  return true;
}

// Idle level of every pad with pull-up and with pull-down (panel powered).
// HIGH/HIGH = tied to supply, LOW/LOW = tied to GND, follows = floating input.
void mapPads() {
  for (int i = 0; i < NCAND; i++) {
    pinMode(CAND[i], INPUT_PULLUP);   delay(3); int u = digitalRead(CAND[i]);
    pinMode(CAND[i], INPUT_PULLDOWN); delay(3); int d = digitalRead(CAND[i]);
    pinMode(CAND[i], INPUT);
    const char *what = (u && d) ? "driven HIGH / tied to supply" :
                       (!u && !d) ? "driven LOW / tied to GND (LED-? ID?)" : "floating input (signal)";
    Serial.printf("  pad %2d (GPIO%2d): pullup=%d pulldown=%d -> %s\n", PAD[i], CAND[i], u, d, what);
  }
}

// ---- test config: fill these in from the scan result ----
int TEST_CS = 9, TEST_SCK = 8, TEST_SDA = 18, TEST_DC = 17, TEST_RST = 15;   // placeholder
bool TEST_3WIRE = false;           // true = 9-bit SPI, DC unused (-1)
const int W = 240, H = 320;

// ------------------------------------------------------------------------
Pins P;

static inline void clk(bool bit) {
  digitalWrite(P.sck, LOW);
  digitalWrite(P.sda, bit);
  delayMicroseconds(2);
  digitalWrite(P.sck, HIGH);        // panel latches on rising edge
  delayMicroseconds(2);
}

void sendByte(uint8_t v, bool isData) {
  if (P.three) clk(isData);         // 9th bit = D/C in 3-wire mode
  else digitalWrite(P.dc, isData);
  for (int i = 7; i >= 0; i--) clk((v >> i) & 1);
}

void cmd(uint8_t c)  { digitalWrite(P.cs, LOW); sendByte(c, false); digitalWrite(P.cs, HIGH); }
void cmdBegin(uint8_t c) { digitalWrite(P.cs, LOW); sendByte(c, false); }
void dat(uint8_t d) { sendByte(d, true); }
void end() { digitalWrite(P.cs, HIGH); }

// Send a read command, then clock in 'bits' bits on SDA.
uint32_t readRaw(uint8_t c, int bits, bool pullUp) {
  digitalWrite(P.cs, LOW);
  sendByte(c, false);
  pinMode(P.sda, pullUp ? INPUT_PULLUP : INPUT_PULLDOWN);
  delayMicroseconds(5);
  uint32_t v = 0;
  for (int i = 0; i < bits; i++) {
    digitalWrite(P.sck, LOW);  delayMicroseconds(3);
    digitalWrite(P.sck, HIGH); delayMicroseconds(1);
    v = (v << 1) | digitalRead(P.sda);
    delayMicroseconds(2);
  }
  digitalWrite(P.cs, HIGH);
  pinMode(P.sda, OUTPUT);
  return v;
}

void setupPins(const Pins &p, bool hwReset) {
  P = p;
  for (int i = 0; i < NCAND; i++) pinMode(CAND[i], INPUT);   // release all
  pinMode(P.cs, OUTPUT);  digitalWrite(P.cs, HIGH);
  pinMode(P.sck, OUTPUT); digitalWrite(P.sck, HIGH);
  pinMode(P.sda, OUTPUT); digitalWrite(P.sda, HIGH);
  if (!P.three) { pinMode(P.dc, OUTPUT); digitalWrite(P.dc, HIGH); }
  pinMode(P.rst, OUTPUT);
  if (hwReset) {
    digitalWrite(P.rst, LOW);  delay(20);
    digitalWrite(P.rst, HIGH); delay(150);
  } else {
    digitalWrite(P.rst, HIGH); delay(10);
  }
}

bool plausible(uint32_t a, uint32_t b, int bits) {
  uint32_t all = (bits >= 32) ? 0xFFFFFFFF : ((1UL << bits) - 1);
  a &= all; b &= all;
  return a == b && a != 0 && a != all;
}

// Send a read command, then clock in 'bits' bits on SDA AND on every other
// candidate pad that is not CS/SCK/DC/RST (the answer may come out on a
// separate SDO pad).
void readMulti(uint8_t c, int bits, bool pullUp, uint32_t out[]) {
  bool listen[NCAND];
  for (int j = 0; j < NCAND; j++) {
    int g = CAND[j];
    listen[j] = g != P.cs && g != P.sck && g != P.dc && g != P.rst;
    out[j] = 0;
  }
  digitalWrite(P.cs, LOW);
  sendByte(c, false);
  for (int j = 0; j < NCAND; j++) if (listen[j]) pinMode(CAND[j], pullUp ? INPUT_PULLUP : INPUT_PULLDOWN);
  delayMicroseconds(5);
  for (int i = 0; i < bits; i++) {
    digitalWrite(P.sck, LOW);  delayMicroseconds(3);
    digitalWrite(P.sck, HIGH); delayMicroseconds(1);
    for (int j = 0; j < NCAND; j++) if (listen[j]) out[j] = (out[j] << 1) | digitalRead(CAND[j]);
    delayMicroseconds(2);
  }
  digitalWrite(P.cs, HIGH);
  for (int j = 0; j < NCAND; j++) if (listen[j]) pinMode(CAND[j], INPUT);
  pinMode(P.sda, OUTPUT); digitalWrite(P.sda, HIGH);
}

int answerPad = -1;   // pad the last answer came from

// Returns true if the panel answered with a stable, non-trivial ID on any pad.
bool tryId(bool print) {
  const uint8_t cmds[3] = {0x04, 0xDA, 0xD3};
  const int bits[3] = {33, 9, 33};
  bool ok = false;
  for (int k = 0; k < 3; k++) {
    uint32_t up[NCAND], dn[NCAND];
    readMulti(cmds[k], bits[k], true, up);
    readMulti(cmds[k], bits[k], false, dn);
    for (int j = 0; j < NCAND; j++) {
      bool hit = plausible(up[j], dn[j], bits[k] >= 32 ? 32 : bits[k]);
      if (hit) { ok = true; answerPad = PAD[j]; }
      if (print || hit)
        Serial.printf("  cmd %02X on pad %2d: up=%08lX dn=%08lX%s\n", cmds[k], PAD[j],
                      up[j], dn[j], hit ? "  <-- ANSWER" : "");
    }
  }
  return ok;
}

void scan() {
  Serial.println("Scanning... (takes a few minutes)");
  int hits = 0;
  for (int three = 0; three <= 1; three++) {
    for (int a = 0; a < NCAND; a++) for (int b = 0; b < NCAND; b++)
    for (int c = 0; c < NCAND; c++) for (int d = 0; d < NCAND; d++)
    for (int e = 0; e < NCAND; e++) {
      int dcIdx = three ? -1 : d;
      int idx[5] = {a, b, c, dcIdx, e};
      bool dup = false;
      for (int i = 0; i < 5; i++) for (int j = i + 1; j < 5; j++)
        if (idx[i] >= 0 && idx[i] == idx[j]) dup = true;
      if (dup) continue;
      if (three && d != 0) continue;            // DC unused: avoid repeats
      Pins p = {CAND[a], CAND[b], CAND[c], three ? -1 : CAND[d], CAND[e], (bool)three};
      setupPins(p, false);
      if (tryId(false)) {
        hits++;
        Serial.printf("HIT %s: CS=pad %d SCK=pad %d SDA=pad %d DC=pad %d RST=pad %d  answer on pad %d\n",
                      three ? "3-wire" : "4-wire", padOf(p.cs), padOf(p.sck),
                      padOf(p.sda), padOf(p.dc), padOf(p.rst), answerPad);
      }
    }
  }
  for (int i = 0; i < NCAND; i++) pinMode(CAND[i], INPUT);
  Serial.printf("Scan done, %d hit(s).\n", hits);
  if (!hits) Serial.println("No hits: check power (VCI/IOVCC/GND), resistors, and that all signal pads are on CAND[].");
}

void setWindow(int x0, int y0, int x1, int y1) {
  cmdBegin(0x2A); dat(x0 >> 8); dat(x0); dat(x1 >> 8); dat(x1); end();
  cmdBegin(0x2B); dat(y0 >> 8); dat(y0); dat(y1 >> 8); dat(y1); end();
}

void fillRect(int x, int y, int w, int h, uint16_t c) {
  setWindow(x, y, x + w - 1, y + h - 1);
  cmdBegin(0x2C);
  for (long i = 0; i < (long)w * h; i++) { dat(c >> 8); dat(c & 0xFF); }
  end();
}

void initPanel() {
  cmd(0x01); delay(150);                        // software reset
  cmd(0xFE); cmd(0xEF);                         // GC9306 inter-register enable (ignored by others)
  cmd(0x11); delay(150);                        // sleep out
  cmdBegin(0x3A); dat(0x55); end();             // 16-bit colour
  cmdBegin(0x36); dat(0x00); end();             // memory access control
  cmd(0x21);                                    // inversion on (IPS ST7789 needs it; send 'n' to undo)
  cmd(0x13);                                    // normal mode
  cmd(0x29); delay(20);                         // display on
}

void testPanel() {
  Pins p = {TEST_CS, TEST_SCK, TEST_SDA, TEST_3WIRE ? -1 : TEST_DC, TEST_RST, TEST_3WIRE};
  setupPins(p, true);
  tryId(true);
  initPanel();
  const uint16_t cols[] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
  const char *names[] = {"red", "green", "blue", "white"};
  for (int i = 0; i < 4; i++) {
    Serial.printf("Fill %s (slow, bit-banged)...\n", names[i]);
    fillRect(0, 0, W, H, cols[i]);
  }
  const uint16_t bars[] = {0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000};
  for (int i = 0; i < 8; i++) fillRect(i * (W / 8), 0, W / 8, H, bars[i]);
  Serial.println("Done. If colours look inverted send 'n'.");
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\nLCD probe ready. Commands: m=map pads, s=scan, t=test, i=read ID, n=inversion off");
  for (int i = 0; i < NCAND; i++) pinMode(CAND[i], INPUT);
  if (powerOn()) { Serial.println("Power: pad2 GND, pad9 IOVCC, pad10 VCI, LED on. Pad map:"); mapPads(); }
}

void loop() {
  if (!Serial.available()) return;
  char ch = Serial.read();
  if (ch == 'm') mapPads();
  else if (ch == 's') scan();
  else if (ch == 't') testPanel();
  else if (ch == 'i') {
    Pins p = {TEST_CS, TEST_SCK, TEST_SDA, TEST_3WIRE ? -1 : TEST_DC, TEST_RST, TEST_3WIRE};
    setupPins(p, true); tryId(true);
  }
  else if (ch == 'n') {
    if (P.sck == 0) { Serial.println("Run 't' first."); return; }
    cmd(0x20); Serial.println("Inversion off.");
  }
}
