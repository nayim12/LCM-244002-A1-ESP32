/*
  diode_map.ino : map the ESD-diode network of the LCM-244002-A1 pads.

  For every pair (A, B): A = OUTPUT LOW, B = INPUT_PULLUP (~45 kohm).
  B reads LOW if current flows B -> A (a forward diode or a short).
    GND pad : pulled LOW whenever a signal pad is held LOW   (column full of 1s)
    VDD pad : when held LOW, pulls the signal pads LOW       (row full of 1s)
    signals : do not affect each other
  Pad 11 (LED+) is on 3V3 and not measured.
*/
#include <Arduino.h>

struct Line { int gpio; const char *name; };
const Line L[] = {
  {12, "p1"}, {11, "p2"}, {9, "p3"}, {8, "p4"}, {18, "p5"}, {17, "p6"},
  {15, "p7"}, {7, "p8"}, {6, "p9"}, {5, "p10"}, {10, "p12-14"},
};
const int N = sizeof(L) / sizeof(L[0]);

void releaseAll() { for (int i = 0; i < N; i++) pinMode(L[i].gpio, INPUT); }

void mapIt() {
  releaseAll(); delay(50);
  Serial.println("\nRow = pad held LOW, column = pad with pull-up. 1 = column pulled LOW.");
  Serial.print("        ");
  for (int b = 0; b < N; b++) Serial.printf("%7s", L[b].name);
  Serial.println();
  int colSum[N] = {0}, rowSum[N] = {0};
  for (int a = 0; a < N; a++) {
    Serial.printf("%7s ", L[a].name);
    for (int b = 0; b < N; b++) {
      if (a == b) { Serial.print("      -"); continue; }
      releaseAll();
      pinMode(L[a].gpio, OUTPUT); digitalWrite(L[a].gpio, LOW);
      pinMode(L[b].gpio, INPUT_PULLUP);
      delay(3);
      int low = digitalRead(L[b].gpio) == LOW;
      Serial.printf("%7d", low);
      colSum[b] += low; rowSum[a] += low;
    }
    Serial.println();
  }
  releaseAll();
  Serial.println("\nSummary (row = pulls others LOW, col = gets pulled LOW):");
  for (int i = 0; i < N; i++)
    Serial.printf("  %-7s row=%2d col=%2d\n", L[i].name, rowSum[i], colSum[i]);

  // Idle levels with all lines released, pull-up vs pull-down.
  Serial.println("\nIdle (others floating): pullup / pulldown reads");
  for (int i = 0; i < N; i++) {
    releaseAll();
    pinMode(L[i].gpio, INPUT_PULLUP);   delay(3); int u = digitalRead(L[i].gpio);
    pinMode(L[i].gpio, INPUT_PULLDOWN); delay(3); int d = digitalRead(L[i].gpio);
    Serial.printf("  %-7s %d / %d\n", L[i].name, u, d);
  }
  releaseAll();
  Serial.println("done");
}

void setup() {
  Serial.begin(115200);
  delay(500);
  releaseAll();
  Serial.println("\ndiode_map ready: send m");
}

void loop() {
  if (Serial.available() && Serial.read() == 'm') mapIt();
}
