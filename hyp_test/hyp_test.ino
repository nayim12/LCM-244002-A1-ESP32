/*
  hyp_test.ino : test a ZJH-style 14-pin ST7789V pinout on the LCM-244002-A1.

  Reference (ZJH 2.4" 14-pin ST7789V module):
    1 GND  2 RESET  3 SCL  4 RS(D/C)  5 CSX  6 SDA  7 SDO  8 GND  9 VDD
    10 LEDA  11-14 LEDK1-4
  Our panel lights with pad 11 = LED+ and pads 12-14 = LED-, so the guess is
    1 GND  2 RESET  3 SCL  4 RS  5 CS  6 SDA  7 SDO  8 GND  9 VDD  10 VDD/IOVCC?

  Wiring: pad 1->GPIO12  2->11  3->9  4->8  5->18  6->17  7->15  8->7  9->6  10->5
          pad 11 -> 3V3 (LED+)   pads 12-14 -> GPIO10 (LED-)
*/
#include <Arduino.h>

// Variant A (ZJH as-is):   1 GND 2 RST 3 SCL 4 RS 5 CS 6 SDA 7 SDO 8 GND 9 VDD 10 ?
// Variant C (shifted +1):  1 ?   2 GND 3 RST 4 SCL 5 RS 6 CS 7 SDA 8 SDO 9 GND 10 VDD
int P_GND1 = 12, P_RST = 11, P_SCL = 9, P_RS = 8, P_CS = 18, P_SDA = 17,
    P_SDO = 15, P_GND8 = 7, P_VDD = 6, P_P10 = 5;
const int P_LEDK = 10;
void variantA() { P_GND1 = 12; P_RST = 11; P_SCL = 9; P_RS = 8; P_CS = 18; P_SDA = 17; P_SDO = 15; P_GND8 = 7; P_VDD = 6; P_P10 = 5; }
// In variant C: P_GND1 = pad2, P_GND8 = pad9, P_VDD = pad10, P_P10 = pad1 (unknown extra)
void variantC() { P_GND1 = 11; P_RST = 9; P_SCL = 8; P_RS = 18; P_CS = 17; P_SDA = 15; P_SDO = 7; P_GND8 = 6; P_VDD = 5; P_P10 = 12; }

void sb(bool b) {
  digitalWrite(P_SCL, LOW);
  digitalWrite(P_SDA, b);
  delayMicroseconds(1);
  digitalWrite(P_SCL, HIGH);
  delayMicroseconds(1);
}
void wbyte(uint8_t v, bool data) { digitalWrite(P_RS, data); for (int i = 7; i >= 0; i--) sb((v >> i) & 1); }
void cmd(uint8_t c) { digitalWrite(P_CS, LOW); wbyte(c, false); digitalWrite(P_CS, HIGH); }
void cmd1(uint8_t c, uint8_t d) { digitalWrite(P_CS, LOW); wbyte(c, false); wbyte(d, true); digitalWrite(P_CS, HIGH); }

// Read 'bits' bits after a command, sampling SDO (pad 7) and SDA (pad 6).
void readId(uint8_t c, int bits) {
  digitalWrite(P_CS, LOW);
  wbyte(c, false);
  pinMode(P_SDA, INPUT_PULLDOWN);
  pinMode(P_SDO, INPUT_PULLDOWN);
  uint32_t vo = 0, va = 0;
  for (int i = 0; i < bits; i++) {
    digitalWrite(P_SCL, LOW);  delayMicroseconds(2);
    digitalWrite(P_SCL, HIGH); delayMicroseconds(1);
    vo = (vo << 1) | digitalRead(P_SDO);
    va = (va << 1) | digitalRead(P_SDA);
    delayMicroseconds(1);
  }
  digitalWrite(P_CS, HIGH);
  pinMode(P_SDA, OUTPUT);
  pinMode(P_SDO, INPUT);
  Serial.printf("  read %02X: SDO(pad7)=%08lX  SDA(pad6)=%08lX\n", c, vo, va);
}

void fill(uint16_t col) {
  digitalWrite(P_CS, LOW);
  wbyte(0x2A, false); wbyte(0, 1); wbyte(0, 1); wbyte(0, 1); wbyte(239, 1);
  digitalWrite(P_CS, HIGH);
  digitalWrite(P_CS, LOW);
  wbyte(0x2B, false); wbyte(0, 1); wbyte(0, 1); wbyte(1, 1); wbyte(0x3F, 1);
  digitalWrite(P_CS, HIGH);
  digitalWrite(P_CS, LOW);
  wbyte(0x2C, false);
  for (long i = 0; i < 240L * 320; i++) { wbyte(col >> 8, true); wbyte(col & 0xFF, true); }
  digitalWrite(P_CS, HIGH);
}

void run(bool pad10High) {
  Serial.printf("\n=== power: pad1+pad8 GND, pad9 VDD, pad10 %s ===\n", pad10High ? "HIGH" : "input");
  pinMode(P_LEDK, OUTPUT); digitalWrite(P_LEDK, LOW);
  pinMode(P_GND1, OUTPUT); digitalWrite(P_GND1, LOW);
  pinMode(P_GND8, OUTPUT); digitalWrite(P_GND8, LOW);
  pinMode(P_VDD, OUTPUT);  digitalWrite(P_VDD, HIGH);
  if (pad10High) { pinMode(P_P10, OUTPUT); digitalWrite(P_P10, HIGH); } else pinMode(P_P10, INPUT);
  pinMode(P_CS, OUTPUT);  digitalWrite(P_CS, HIGH);
  pinMode(P_SCL, OUTPUT); digitalWrite(P_SCL, HIGH);
  pinMode(P_SDA, OUTPUT); digitalWrite(P_SDA, HIGH);
  pinMode(P_RS, OUTPUT);  digitalWrite(P_RS, HIGH);
  pinMode(P_SDO, INPUT);
  pinMode(P_RST, OUTPUT);
  digitalWrite(P_RST, HIGH); delay(20);
  digitalWrite(P_RST, LOW);  delay(20);
  digitalWrite(P_RST, HIGH); delay(150);

  readId(0x04, 25);   // RDDID: dummy bit + 24 bits (ST7789: 85 85 52)
  readId(0xDA, 9);
  readId(0xDB, 9);
  readId(0xDC, 9);

  cmd(0x01); delay(150);
  cmd(0x11); delay(150);
  cmd1(0x3A, 0x55);
  cmd1(0x36, 0x00);
  cmd(0x21);
  cmd(0x29); delay(20);
  const uint16_t cols[] = {0xF800, 0x07E0, 0x001F};
  const char *names[] = {"RED", "GREEN", "BLUE"};
  for (int i = 0; i < 3; i++) {
    Serial.printf("  fill %s\n", names[i]);
    fill(cols[i]);
    delay(2500);
  }
  Serial.println("  done");
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nhyp_test ready: a = pad10 input, b = pad10 HIGH");
}

void loop() {
  if (!Serial.available()) return;
  char c = Serial.read();
  if (c == 'a') { variantA(); run(false); }
  else if (c == 'b') { variantA(); run(true); }
  else if (c == 'c') { variantC(); run(false); }   // shifted, pad 1 floating
  else if (c == 'd') { variantC(); run(true); }    // shifted, pad 1 HIGH
}
