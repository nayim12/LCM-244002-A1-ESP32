/*
  pad4_test.ino : find out what pad 4 (GPIO8) is, now that power and SPI are known.
  Hypothesis: pad 4 = SDO (serial data OUT, for reading registers).

  Bit-banged 3-wire 9-bit SPI at ~100 kHz. For each read command the bits that come
  back are sampled on BOTH the SDA pin (GPIO17, released to input) and GPIO8.
  Each read is done twice: GPIO8 with pull-up and with pull-down. If pad 4 drives the
  line, both readings agree; if it floats, they follow the pull.

  Expected after "display on": 0x0A (power mode) = 0x9C, 0x0C (pixel format) = 0x55 (or 0x05/0x50).
*/
#include <Arduino.h>

const int P_CS = 9, P_SCK = 18, P_SDA = 17, RST = 15, PAD4 = 8;

void power() {
  pinMode(12, INPUT); pinMode(7, INPUT);
  pinMode(10, OUTPUT); digitalWrite(10, LOW);    // LED-
  pinMode(11, OUTPUT); digitalWrite(11, LOW);    // pad 2 GND
  pinMode(6, OUTPUT);  digitalWrite(6, HIGH);    // IOVCC
  pinMode(5, OUTPUT);  digitalWrite(5, HIGH);    // VCI
  delay(100);
}

inline void clk(bool v) { digitalWrite(P_SCK, v); delayMicroseconds(5); }

void wbit(bool b) { digitalWrite(P_SDA, b); clk(0); clk(1); }
void w9(bool dc, uint8_t v) { wbit(dc); for (int i = 7; i >= 0; i--) wbit((v >> i) & 1); }

void cmd(uint8_t c) { digitalWrite(P_CS, 0); w9(0, c); digitalWrite(P_CS, 1); }
void cmd1(uint8_t c, uint8_t d) { digitalWrite(P_CS, 0); w9(0, c); w9(1, d); digitalWrite(P_CS, 1); }

// Send read command c, then clock 'bits' bits (dummy bit included if asked).
// Returns the bits seen on SDA and on PAD4.
void readCmd(uint8_t c, int bits, bool dummy, uint32_t &onSda, uint32_t &onPad4, int pad4Mode) {
  pinMode(P_SDA, OUTPUT);
  pinMode(PAD4, pad4Mode);
  digitalWrite(P_CS, 0);
  w9(0, c);
  pinMode(P_SDA, INPUT);                 // release P_SDA so the panel can drive it
  if (dummy) { clk(0); clk(1); }
  onSda = onPad4 = 0;
  for (int i = 0; i < bits; i++) {
    clk(0);                            // panel shifts data out on the falling edge
    clk(1);                            // sample on the rising edge
    onSda  = (onSda  << 1) | digitalRead(P_SDA);
    onPad4 = (onPad4 << 1) | digitalRead(PAD4);
  }
  digitalWrite(P_CS, 1);
  pinMode(P_SDA, OUTPUT);
}

void report(const char *name, uint8_t c, int bits, bool dummy) {
  uint32_t s1, p1, s2, p2;
  readCmd(c, bits, dummy, s1, p1, INPUT_PULLUP);
  readCmd(c, bits, dummy, s2, p2, INPUT_PULLDOWN);
  int hex = (bits + 3) / 4;
  Serial.printf("%-22s 0x%02X: P_SDA pu=%0*lX pd=%0*lX | PAD4 pu=%0*lX pd=%0*lX %s\n", name, c,
                hex, (unsigned long)s1, hex, (unsigned long)s2, hex, (unsigned long)p1, hex, (unsigned long)p2,
                (p1 == p2) ? "<-- PAD4 driven" : "(PAD4 floating)");
}

void runAll() {
  Serial.println("\n--- reads (dummy bit for 24/32-bit reads) ---");
  report("RDDID (ID1-3)", 0x04, 24, true);
  report("RDDST (status)", 0x09, 32, true);
  report("RDDPM (power mode)", 0x0A, 8, false);
  report("RDDMADCTL", 0x0B, 8, false);
  report("RDDCOLMOD", 0x0C, 8, false);
  report("RDID1", 0xDA, 8, false);
  report("RDID2", 0xDB, 8, false);
  report("RDID3", 0xDC, 8, false);
  Serial.println("--- same, no dummy bit on 24/32-bit ---");
  report("RDDID (no dummy)", 0x04, 24, false);
  report("RDDST (no dummy)", 0x09, 32, false);
}

void setup() {
  Serial.begin(115200);
  delay(500);
  power();
  pinMode(P_CS, OUTPUT); digitalWrite(P_CS, 1);
  pinMode(P_SCK, OUTPUT); digitalWrite(P_SCK, 1);
  pinMode(P_SDA, OUTPUT); digitalWrite(P_SDA, 1);
  pinMode(RST, OUTPUT);
  digitalWrite(RST, 1); delay(5); digitalWrite(RST, 0); delay(20); digitalWrite(RST, 1); delay(150);

  Serial.println("\n=== pad 4 test: panel in reset state (sleep) ===");
  runAll();

  cmd(0x11); delay(120);            // sleep out
  cmd1(0x3A, 0x55);                 // RGB565
  cmd1(0x36, 0x00);
  cmd(0x29); delay(20);             // display on
  Serial.println("\n=== after sleep-out, COLMOD=0x55, display on (expect RDDPM 0x9C, COLMOD 0x55) ===");
  runAll();
  Serial.println("\ndone. send r to repeat");
}

void loop() {
  if (Serial.available() && Serial.read() == 'r') runAll();
}
