// monitor.h : PC performance monitor, futuristic HUD style (landscape 320x240).
// The PC runs pc_monitor/pc_monitor.py, which sends one UDP text packet per update to port 5002:
//   PCM2;host;HH:MM:SS;gpuName;cpu%;cpuGHz;ramUsedGB;ramTotalGB;gpu%;gpuTempC;gpuW;gpuMHz;
//        vramUsedMB;vramTotalMB;netDown B/s;netUp B/s;diskRead B/s;diskWrite B/s;cpuW;core0,core1,...
// Each frame is drawn into a PSRAM canvas and pushed in one go (no flicker). Values glide
// towards new readings and the gauge rings spin, so it redraws at ~15 fps.
#pragma once
#include <WiFiUdp.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include "LCD9.h"

namespace mon {

const uint16_t PORT = 5002;
const int W = 320, H = 240;
const int HIST = 157;                        // graph samples (2 px each across 312 px)
const uint32_t STALE_MS = 5000;              // no packet for this long = link lost
const uint32_t FRAME_MS = 66;                // ~15 fps

// neon palette (RGB565)
const uint16_t BG = 0x0000, DOTS = 0x0882, FRAME = 0x0A69, LBL = 0x3D3B, TXT = 0xDFFF, DARK = 0x0904;
const uint16_t CYAN = 0x07FF, BLUE = 0x041F, MAG = 0xF81F, PURP = 0x781F, HOT = 0xF8A4, AMB = 0xFD20;

struct Stats {
  char host[24] = "", clock[12] = "", gpuName[24] = "";
  float cpu = 0, ghz = 0, ramU = 0, ramT = 0, gpu = 0, gtemp = 0, gpow = 0, gclk = 0;
  float vramU = 0, vramT = 0, netD = 0, netU = 0, dskR = 0, dskW = 0, cpow = 0;
  int ncores = 0;
  uint8_t core[64];
} s;

// smoothed values shown on screen
float dCpu = 0, dGpu = 0, dCpow = 0, dGpow = 0, dRam = 0, dVram = 0, dCore[64];

WiFiUDP udp;
GFXcanvas16 *cv = nullptr;
uint8_t hCpu[HIST], hGpu[HIST];
int hN = 0;
uint32_t lastPkt = 0, packets = 0, lastFrame = 0;
bool everGot = false, dirty = false;
char pcIp[16] = "";                         // address the packets come from

void begin() {
  udp.begin(PORT);
  memset(hCpu, 0, sizeof hCpu);
  memset(hGpu, 0, sizeof hGpu);
  memset(dCore, 0, sizeof dCore);
}

bool stale() { return !everGot || millis() - lastPkt > STALE_MS; }

static void copyField(char *dst, size_t n, const char *src) {
  strncpy(dst, src ? src : "", n - 1);
  dst[n - 1] = 0;
}

bool parse(char *p) {
  char *save = nullptr;
  char *f[21] = {0};
  int n = 0;
  for (char *t = strtok_r(p, ";", &save); t && n < 20; t = strtok_r(nullptr, ";", &save)) f[n++] = t;
  if (n < 19 || strcmp(f[0], "PCM2") != 0) return false;
  copyField(s.host, sizeof s.host, f[1]);
  copyField(s.clock, sizeof s.clock, f[2]);
  copyField(s.gpuName, sizeof s.gpuName, f[3]);
  float *v[] = {&s.cpu, &s.ghz, &s.ramU, &s.ramT, &s.gpu, &s.gtemp, &s.gpow, &s.gclk,
                &s.vramU, &s.vramT, &s.netD, &s.netU, &s.dskR, &s.dskW, &s.cpow};
  for (int i = 0; i < 15; i++) *v[i] = atof(f[4 + i]);
  s.ncores = 0;
  if (n > 19) {
    char *cs = nullptr;
    for (char *t = strtok_r(f[19], ",", &cs); t && s.ncores < 64; t = strtok_r(nullptr, ",", &cs))
      s.core[s.ncores++] = (uint8_t)constrain(atoi(t), 0, 100);
  }
  memmove(hCpu, hCpu + 1, HIST - 1);
  memmove(hGpu, hGpu + 1, HIST - 1);
  hCpu[HIST - 1] = (uint8_t)constrain((int)(s.cpu + 0.5f), 0, 100);
  hGpu[HIST - 1] = (uint8_t)constrain((int)(s.gpu + 0.5f), 0, 100);
  if (hN < HIST) hN++;
  return true;
}

// Read waiting packets. Returns true when data starts arriving after a gap.
bool poll() {
  bool started = false;
  while (udp.parsePacket() > 0) {
    char buf[600];
    int r = udp.read(buf, sizeof buf - 1);
    if (r <= 0) continue;
    buf[r] = 0;
    bool wasStale = stale();
    if (parse(buf)) {
      if (wasStale) started = true;
      everGot = true; lastPkt = millis(); packets++; dirty = true;
      copyField(pcIp, sizeof pcIp, udp.remoteIP().toString().c_str());
    }
  }
  return started;
}

bool due() { return millis() - lastFrame >= FRAME_MS; }

// ---------------- drawing helpers ----------------
uint16_t lerp565(uint16_t a, uint16_t b, float t) {
  if (t < 0) t = 0;
  if (t > 1) t = 1;
  int r = ((a >> 11) & 31) + (int)((((b >> 11) & 31) - ((a >> 11) & 31)) * t);
  int g = ((a >> 5) & 63) + (int)((((b >> 5) & 63) - ((a >> 5) & 63)) * t);
  int bl = (a & 31) + (int)(((b & 31) - (a & 31)) * t);
  return (r << 11) | (g << 5) | bl;
}

void fmtRate(float b, char *out) {
  if (b < 1024) sprintf(out, "%d B/s", (int)b);
  else if (b < 1024.0f * 1024) { float k = b / 1024; sprintf(out, k < 10 ? "%.1f KB/s" : "%.0f KB/s", k); }
  else if (b < 1024.0f * 1024 * 1024) { float m = b / 1048576; sprintf(out, m < 100 ? "%.1f MB/s" : "%.0f MB/s", m); }
  else sprintf(out, "%.2f GB/s", b / 1073741824.0f);
}

void txt(int x, int y, const char *t, uint16_t c) {
  cv->setFont(); cv->setTextSize(1); cv->setTextColor(c); cv->setCursor(x, y); cv->print(t);
}
void txtR(int xr, int y, const char *t, uint16_t c) { txt(xr - (int)strlen(t) * 6, y, t, c); }
void txtC(int xc, int y, const char *t, uint16_t c) { txt(xc - (int)strlen(t) * 3, y, t, c); }

// 9pt bold text, right-aligned, baseline y
void boldR(int xr, int y, const char *t, uint16_t c) {
  int16_t bx, by; uint16_t bw, bh;
  cv->setFont(&FreeSansBold9pt7b); cv->setTextSize(1);
  cv->getTextBounds(t, 0, 0, &bx, &by, &bw, &bh);
  cv->setTextColor(c); cv->setCursor(xr - bw - bx, y); cv->print(t);
  cv->setFont();
}

// HUD corner brackets
void brackets(int x, int y, int w, int h, uint16_t c, int L = 7) {
  cv->drawFastHLine(x, y, L, c);             cv->drawFastVLine(x, y, L, c);
  cv->drawFastHLine(x + w - L, y, L, c);     cv->drawFastVLine(x + w - 1, y, L, c);
  cv->drawFastHLine(x, y + h - 1, L, c);     cv->drawFastVLine(x, y + h - L, L, c);
  cv->drawFastHLine(x + w - L, y + h - 1, L, c); cv->drawFastVLine(x + w - 1, y + h - L, L, c);
}

void arcSeg(int cx, int cy, int r1, int r2, float a0, float a1, uint16_t c) {
  float c0 = cosf(a0), s0 = sinf(a0), c1 = cosf(a1), s1 = sinf(a1);
  int x0 = cx + r1 * c0, y0 = cy + r1 * s0, x1 = cx + r2 * c0, y1 = cy + r2 * s0;
  int x2 = cx + r2 * c1, y2 = cy + r2 * s1, x3 = cx + r1 * c1, y3 = cy + r1 * s1;
  cv->fillTriangle(x0, y0, x1, y1, x2, y2, c);
  cv->fillTriangle(x0, y0, x2, y2, x3, y3, c);
}

// Segmented 270-degree ring gauge with a spinning outer tick ring.
void gauge(int cx, int cy, float v, float watts, const char *label, uint16_t cLo, uint16_t cHi, float spin, bool dim) {
  const int N = 32;
  const float A0 = 0.75f * PI, SPAN = 1.5f * PI;
  float lit = v / 100.0f * N;
  for (int k = 0; k < N; k++) {
    float a0 = A0 + SPAN * k / N, a1 = A0 + SPAN * (k + 0.68f) / N;
    uint16_t c = DARK;
    if (k < lit) {
      c = (k >= N * 0.85f) ? HOT : lerp565(cLo, cHi, (float)k / (N - 1));
      if (k + 1 > lit) c = lerp565(DARK, c, lit - k);          // partly lit last segment
      if (dim) c = lerp565(DARK, c, 0.35f);
    }
    arcSeg(cx, cy, 36, 46, a0, a1, c);
  }
  // spinning outer ticks with a bright "scanner" sector
  for (int k = 0; k < 40; k++) {
    float a = spin + k * (2 * PI / 40);
    float d = fmodf(k / 40.0f + 1.0f, 1.0f);                 // 0 = head of the scanner
    uint16_t c = d < 0.18f ? lerp565(cHi, FRAME, d / 0.18f) : FRAME;
    float ca = cosf(a), sa = sinf(a);
    cv->drawLine(cx + 50 * ca, cy + 50 * sa, cx + 53 * ca, cy + 53 * sa, c);
  }
  cv->drawCircle(cx, cy, 31, FRAME);
  // power draw in the gap at the bottom of the ring
  char t[12];
  sprintf(t, "%d", (int)(watts + 0.5f));
  {
    int16_t bx, by; uint16_t bw, bh;
    cv->setFont(&FreeSansBold9pt7b); cv->setTextSize(1);
    cv->getTextBounds(t, 0, 0, &bx, &by, &bw, &bh);
    int wx = cx - (bw + 9) / 2 - bx;
    cv->setTextColor(dim ? LBL : AMB); cv->setCursor(wx, cy + 45); cv->print(t);
    cv->setFont(); txt(wx + bx + bw + 3, cy + 38, "W", AMB);
  }
  // value
  sprintf(t, "%d", (int)(v + 0.5f));
  int16_t bx, by; uint16_t bw, bh;
  cv->setFont(&FreeSansBold18pt7b); cv->setTextSize(1);
  cv->getTextBounds(t, 0, 0, &bx, &by, &bw, &bh);
  int x = cx - (bw + 12) / 2 - bx;
  cv->setTextColor(dim ? LBL : TXT); cv->setCursor(x, cy + 8); cv->print(t);
  cv->setFont(&FreeSansBold9pt7b); cv->setTextColor(cHi);
  cv->setCursor(x + bx + bw + 2, cy + 8); cv->print("%");
  cv->setFont();
  txtC(cx, cy + 15, label, cHi);
}

// Segmented horizontal bar
void segBar(int x, int y, int segs, float frac, uint16_t cLo, uint16_t cHi) {
  float lit = frac * segs;
  for (int k = 0; k < segs; k++) {
    uint16_t c = DARK;
    if (k < lit) {
      c = (k >= segs * 0.9f) ? HOT : lerp565(cLo, cHi, (float)k / (segs - 1));
      if (k + 1 > lit) c = lerp565(DARK, c, lit - k);
    }
    cv->fillRect(x + k * 6, y, 5, 7, c);
  }
}

// Line of the history graph with a soft glow underneath.
void wave(int x, int y, int w, int h, const uint8_t *hist, uint16_t c, uint16_t glow) {
  int px = -1, py = 0;
  for (int i = HIST - hN; i < HIST; i++) {
    int gx = x + w - 1 - (HIST - 1 - i) * 2;
    if (gx < x) continue;
    int gy = y + h - 2 - hist[i] * (h - 4) / 100;
    if (px >= 0) {
      cv->drawLine(px, py + 1, gx, gy + 1, glow);
      cv->drawLine(px, py, gx, gy, c);
    }
    px = gx; py = gy;
  }
  if (px >= 0) cv->fillCircle(px, py, (millis() / 250) % 2 ? 2 : 1, c);   // pulsing head
}

// ---------------- screens ----------------
void waiting(float spin) {
  int cx = 160, cy = 100;
  for (int k = 0; k < 48; k++) {
    float a = spin * 1.5f + k * (2 * PI / 48);
    float d = k / 48.0f;
    uint16_t c = lerp565(CYAN, DARK, d);
    arcSeg(cx, cy, 40, 48, a, a + 0.09f, c);
  }
  for (int k = 0; k < 24; k++) {
    float a = -spin + k * (2 * PI / 24);
    cv->drawLine(cx + 30 * cosf(a), cy + 30 * sinf(a), cx + 34 * cosf(a), cy + 34 * sinf(a), FRAME);
  }
  if ((millis() / 500) % 2) txtC(cx, cy - 4, "AWAITING", CYAN);
  txtC(cx, cy + 6, "LINK", CYAN);
  txtC(cx, 166, "run on the PC:  python pc_monitor.py", TXT);
  char t[48];
  if (WiFi.status() == WL_CONNECTED) sprintf(t, "NODE %s  UDP:%u", WiFi.localIP().toString().c_str(), PORT);
  else sprintf(t, "WIFI CONNECTING...");
  txtC(cx, 182, t, LBL);
}

void render(LCD9 &lcd) {
  lastFrame = millis();
  if (!cv) {
    cv = new GFXcanvas16(W, H);              // 150 KB, lands in PSRAM
    if (!cv || !cv->getBuffer()) { Serial.println("monitor: no memory for canvas"); return; }
    cv->cp437(true);
  }
  // glide shown values towards the latest readings
  const float k = 0.22f;
  dCpu += (s.cpu - dCpu) * k;
  dGpu += (s.gpu - dGpu) * k;
  dCpow += (s.cpow - dCpow) * k;
  dGpow += (s.gpow - dGpow) * k;
  dRam += ((s.ramT > 0 ? s.ramU / s.ramT : 0) - dRam) * k;
  dVram += ((s.vramT > 0 ? s.vramU / s.vramT : 0) - dVram) * k;
  for (int i = 0; i < s.ncores; i++) dCore[i] += (s.core[i] - dCore[i]) * k;

  float spin = millis() * 0.0012f;
  bool off = stale();
  bool blink = (millis() / 500) % 2;
  char t[48], r[20];

  cv->fillScreen(BG);
  for (int y = 20; y < H; y += 8)            // faint dot grid
    for (int x = 4; x < W; x += 8) cv->drawPixel(x, y, DOTS);

  // ---- header ----
  txt(4, 4, "SYS", CYAN); txt(22, 4, "//", MAG); txt(36, 4, "MONITOR", CYAN);
  if (everGot) { txt(84, 4, "::", LBL); txt(98, 4, s.host, TXT); }
  if (off && everGot) { if (blink) txtR(316, 4, "!! LINK LOST", HOT); }
  else if (everGot) {
    strcpy(t, s.clock);
    if (!blink) for (char *p = t; *p; p++) if (*p == ':') *p = ' ';
    txtR(316, 4, t, TXT);
    cv->fillCircle(316 - strlen(t) * 6 - 8, 7, blink ? 3 : 2, 0x07E0);
  }
  cv->drawFastHLine(0, 14, W, FRAME);
  cv->drawFastHLine(0, 14, 60, CYAN);
  cv->drawFastHLine(W - 60, 14, 60, MAG);
  int sx = (millis() / 8) % (W + 40) - 40;   // light running along the header line
  cv->drawFastHLine(max(0, sx), 14, 40 - max(0, -sx), lerp565(CYAN, TXT, 0.5f));

  if (!everGot) { waiting(spin); lcd.pushImage(0, 0, W, H, cv->getBuffer()); return; }

  // ---- gauges ----
  gauge(58, 72, dCpu, dCpow, "CPU", BLUE, CYAN, spin, off);
  const char *gname = s.gpuName[0] ? s.gpuName : "GPU";
  gauge(262, 72, dGpu, dGpow, strlen(gname) <= 10 ? gname : "GPU", PURP, MAG, -spin * 1.3f, off);

  // ---- centre column: core matrix + readouts ----
  int mx = 112, mw = 96;
  brackets(mx, 18, mw, 112, FRAME, 5);
  txt(mx + 5, 22, "CORES", LBL);
  sprintf(t, "%d", s.ncores); txtR(mx + mw - 5, 22, t, CYAN);
  if (s.ncores > 0) {
    int cols = 8, rows = (s.ncores + cols - 1) / cols;
    int cw = 10, ch = constrain(44 / max(rows, 1) - 2, 2, 9);
    int ox = mx + (mw - cols * (cw + 1) + 1) / 2, oy = 33;
    for (int i = 0; i < s.ncores; i++) {
      float v = dCore[i] / 100.0f;
      uint16_t c = v < 0.7f ? lerp565(DARK, CYAN, v / 0.7f) : lerp565(CYAN, MAG, (v - 0.7f) / 0.3f);
      cv->fillRect(ox + (i % cols) * (cw + 1), oy + (i / cols) * (ch + 2), cw, ch, c);
    }
  }
  cv->drawFastHLine(mx + 5, 82, mw - 10, FRAME);
  txt(mx + 5, 87, "CLK", LBL);  sprintf(t, "%.2f GHz", s.ghz);              txtR(mx + mw - 5, 87, t, CYAN);
  txt(mx + 5, 98, "GPU", LBL);  sprintf(t, "%d MHz", (int)s.gclk);          txtR(mx + mw - 5, 98, t, MAG);
  txt(mx + 5, 109, "TMP", LBL); sprintf(t, "%d\xF8" "C", (int)(s.gtemp + 0.5f));
  txtR(mx + mw - 5, 109, t, s.gtemp >= 80 ? HOT : s.gtemp >= 70 ? AMB : TXT);
  txt(mx + 5, 120, "SUM", LBL); sprintf(t, "%d W", (int)(s.cpow + s.gpow + 0.5f)); txtR(mx + mw - 5, 120, t, AMB);

  // ---- history graph ----
  int gx = 4, gy = 133, gw = 312, gh = 32;
  brackets(gx, gy, gw, gh, FRAME);
  for (int g = 1; g < 4; g++) {
    int yy = gy + gh * g / 4;
    for (int xx = gx + 2; xx < gx + gw - 2; xx += 3) cv->drawPixel(xx, yy, DOTS);
  }
  int scroll = (packets * 2) % 24;            // vertical grid lines scroll with the data
  for (int xx = gx + gw - 1 - scroll; xx > gx; xx -= 24)
    for (int yy = gy + 2; yy < gy + gh - 2; yy += 3) cv->drawPixel(xx, yy, DOTS);
  wave(gx + 2, gy + 1, gw - 4, gh - 2, hGpu, MAG, PURP & 0x7BEF);
  wave(gx + 2, gy + 1, gw - 4, gh - 2, hCpu, CYAN, BLUE & 0x7BEF);
  txt(gx + 5, gy + 3, "CPU", CYAN); txt(gx + 29, gy + 3, "GPU", MAG);
  txtR(gx + gw - 5, gy + 3, "-78s", LBL);

  // ---- memory ----
  int by = 171;
  brackets(4, by - 2, 154, 60, FRAME);
  txt(9, by + 2, "MEM", LBL);
  sprintf(t, "%.1f/%.0fG", s.ramU, s.ramT); txtR(153, by + 2, t, TXT);
  segBar(9, by + 13, 24, dRam, BLUE, CYAN);
  txt(9, by + 27, "VRAM", LBL);
  sprintf(t, "%.1f/%.0fG", s.vramU / 1024, s.vramT / 1024); txtR(153, by + 27, t, TXT);
  segBar(9, by + 38, 24, dVram, PURP, MAG);

  // ---- network / disk ----
  brackets(162, by - 2, 154, 60, FRAME);
  txt(167, by + 2, "NET", LBL);
  txt(167, by + 16, "\x19", CYAN);  fmtRate(s.netD, r); boldR(311, by + 22, r, CYAN);
  txt(167, by + 30, "\x18", MAG);   fmtRate(s.netU, r); boldR(311, by + 36, r, MAG);
  cv->drawFastHLine(167, by + 41, 144, FRAME);
  txt(167, by + 46, "DSK", LBL);
  fmtRate(s.dskR, r); sprintf(t, "R %s", r); txt(190, by + 46, t, TXT);
  fmtRate(s.dskW, r); sprintf(t, "W %s", r); txtR(311, by + 46, t, AMB);

  // ---- footer: PC -> ESP32 link ----
  int fy = 231;
  txt(4, fy, "PC", LBL);  txt(19, fy, pcIp, CYAN);
  char esp[16];
  copyField(esp, sizeof esp, WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "--");
  txtR(316, fy, esp, MAG); int ex = 316 - strlen(esp) * 6 - 6; txtR(ex, fy, "ESP", LBL);
  int lx0 = 19 + strlen(pcIp) * 6 + 6, lx1 = ex - 30;
  if (lx1 > lx0 + 10) {
    int head = off ? -100 : lx0 + (int)((millis() / 6) % (lx1 - lx0));
    for (int xx = lx0; xx <= lx1; xx += 4) {
      int d = head - xx;                         // bright packet with a fading tail
      uint16_t c = (d >= 0 && d < 28) ? lerp565(TXT, CYAN, d / 28.0f) : FRAME;
      cv->fillRect(xx, fy + 3, 2, 2, c);
    }
    txt(lx1 + 2, fy, "", off ? HOT : CYAN);   // arrow head
  }

  if (off) for (int yy = 16; yy < H; yy += 2) cv->drawFastHLine(0, yy, W, BG);   // scanline dim
  lcd.pushImage(0, 0, W, H, cv->getBuffer());
}

}  // namespace mon
