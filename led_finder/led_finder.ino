/*
  led_finder.ino : find the backlight LED pads of the LCM-244002-A1.

  Wiring now: pads 1,2 -> GPIO11, pads 12,13,14 -> GPIO10,
              pad 3->9 4->8 5->18 6->17 7->15 8->7 9->6 10->5 11->4

  Tries pairs of lines: A = HIGH, B = LOW, everything else floating.
  The board's own RGB LED (GPIO48) tells you which pair is active, so you
  only need to report the colour/blink you see when the backlight lights.

  MODE 0 (default, coarse):
    RED    steady  : pads 1,2 HIGH,  pads 12-14 LOW
    RED    blinking: pads 12-14 HIGH, pads 1,2 LOW
    GREEN  steady  : pads 1,2 HIGH,  one of pads 3..11 LOW   (goes 3 -> 11)
    GREEN  blinking: one of pads 3..11 HIGH, pads 1,2 LOW
    BLUE   steady  : pads 12-14 HIGH, one of pads 3..11 LOW
    BLUE   blinking: one of pads 3..11 HIGH, pads 12-14 LOW
  MODE 1 (fine, after we know the colour): send "1g" / "1G" / "1b" / "1B"
    over serial; then each pad 3..11 is shown by its own colour.
*/
#include <Arduino.h>

#ifndef RGB_BUILTIN
#define RGB_BUILTIN 48
#endif

struct Line { int gpio; const char *pads; };
const Line L[] = {
  {11, "1,2"}, {10, "12-14"},
  {9, "3"}, {8, "4"}, {18, "5"}, {17, "6"}, {15, "7"},
  {7, "8"}, {6, "9"}, {5, "10"}, {4, "11"},
};
const int N = sizeof(L) / sizeof(L[0]);

// colours for pads 3..11 in fine mode
const uint8_t PADCOL[9][3] = {
  {64, 0, 0}, {0, 64, 0}, {0, 0, 64}, {64, 40, 0}, {0, 50, 50},
  {50, 0, 50}, {50, 50, 50}, {64, 12, 0}, {20, 0, 64}};
const char *PADCOLNAME[9] = {"red", "green", "blue", "yellow", "cyan",
                             "magenta", "white", "orange", "purple"};

void releaseAll() { for (int i = 0; i < N; i++) pinMode(L[i].gpio, INPUT); }
void rgb(uint8_t r, uint8_t g, uint8_t b) { rgbLedWrite(RGB_BUILTIN, r, g, b); }

// Hold pair a=HIGH, b=LOW for 4 s, showing colour c (blinking if blink).
void hold(int a, int b, const uint8_t c[3], bool blink, const char *tag) {
  releaseAll();
  pinMode(L[a].gpio, OUTPUT); digitalWrite(L[a].gpio, HIGH);
  pinMode(L[b].gpio, OUTPUT); digitalWrite(L[b].gpio, LOW);
  Serial.printf(">> %-16s HIGH=pads %-5s (GPIO%2d)  LOW=pads %-5s (GPIO%2d)\n",
                tag, L[a].pads, L[a].gpio, L[b].pads, L[b].gpio);
  for (int t = 0; t < 8; t++) {
    if (!blink || (t % 2 == 0)) rgb(c[0], c[1], c[2]); else rgb(0, 0, 0);
    delay(500);
  }
  releaseAll();
  rgb(0, 0, 0);
  delay(1000);
}

const uint8_t RED[3] = {64, 0, 0}, GREEN[3] = {0, 64, 0}, BLUE[3] = {0, 0, 64};

void coarse() {
  Serial.println("== coarse round ==");
  hold(0, 1, RED, false, "RED steady");
  hold(1, 0, RED, true,  "RED blink");
  for (int i = 2; i < N; i++) hold(0, i, GREEN, false, "GREEN steady");
  for (int i = 2; i < N; i++) hold(i, 0, GREEN, true,  "GREEN blink");
  for (int i = 2; i < N; i++) hold(1, i, BLUE, false,  "BLUE steady");
  for (int i = 2; i < N; i++) hold(i, 1, BLUE, true,   "BLUE blink");
}

// group: 0 = pads 1,2 ; 1 = pads 12-14.  padHigh: pad 3..11 is the HIGH side.
void fine(int group, bool padHigh) {
  Serial.printf("== fine round: group %s, pad side %s ==\n", L[group].pads, padHigh ? "HIGH" : "LOW");
  for (int i = 2; i < N; i++) {
    char tag[24]; snprintf(tag, sizeof(tag), "pad %s = %s", L[i].pads, PADCOLNAME[i - 2]);
    if (padHigh) hold(i, group, PADCOL[i - 2], false, tag);
    else         hold(group, i, PADCOL[i - 2], false, tag);
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  releaseAll();
  rgb(0, 0, 0);
  Serial.println("\n=== LED finder v3 (colour-coded) ===");
  Serial.println("Commands: c=coarse round, 1g/1G/1b/1B=fine round. Waiting.");
}

void loop() {
  if (Serial.available()) {
    String s = Serial.readStringUntil('\n'); s.trim();
    if (s == "B") {
      // Binary patterns: line i is HIGH if bit k of i is 1 (or 0 when inverted),
      // otherwise LOW. Every possible anode/cathode pair lights in at least
      // one of the 8 patterns. Report the colours seen.
      const uint8_t PC[8][3] = {{64,0,0},{0,64,0},{0,0,64},{64,40,0},
                                {0,50,50},{50,0,50},{50,50,50},{64,12,0}};
      const char *PN[8] = {"red","green","blue","yellow","cyan","magenta","white","orange"};
      for (int p = 0; p < 8; p++) {
        int k = p / 2; bool inv = p % 2;
        releaseAll();
        Serial.printf(">> pattern %d = %s: HIGH=", p, PN[p]);
        for (int i = 0; i < N; i++) {
          bool hi = ((i >> k) & 1) ^ inv;
          pinMode(L[i].gpio, OUTPUT); digitalWrite(L[i].gpio, hi);
          if (hi) Serial.printf("[%s] ", L[i].pads);
        }
        Serial.println();
        rgb(PC[p][0], PC[p][1], PC[p][2]);
        delay(6000);
        releaseAll(); rgb(0, 0, 0); delay(2000);
      }
    }
    else if (s == "L") {                       // backlight check on GPIO10 / GPIO11 only
      for (int k = 0; k < 3; k++) {
        Serial.printf("-- L round %d --\n", k + 1);
        releaseAll(); pinMode(11, OUTPUT); pinMode(10, OUTPUT);
        digitalWrite(11, HIGH); digitalWrite(10, LOW); rgb(64, 0, 0);
        Serial.println(">> RED   : pads 1,2 (GPIO11) HIGH, pads 12-14 (GPIO10) LOW");
        delay(8000);
        digitalWrite(11, LOW); rgb(0, 0, 0); delay(2000);
        digitalWrite(10, HIGH); rgb(0, 0, 64);
        Serial.println(">> BLUE  : pads 12-14 (GPIO10) HIGH, pads 1,2 (GPIO11) LOW");
        delay(8000);
        digitalWrite(10, LOW); rgb(0, 0, 0); releaseAll(); delay(2000);
      }
    }
    else if (s == "c") coarse();
    else if (s == "1g") fine(0, false);   // GREEN steady  -> pads 1,2 HIGH
    else if (s == "1G") fine(0, true);    // GREEN blink   -> pad HIGH, pads 1,2 LOW
    else if (s == "1b") fine(1, false);   // BLUE steady
    else if (s == "1B") fine(1, true);    // BLUE blink
    Serial.println("done");
  }
}
