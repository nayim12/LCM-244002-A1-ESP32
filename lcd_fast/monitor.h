// monitor.h : PC performance monitor, sci-fi HUD style (landscape 320x240).
// The PC runs pc_monitor/pc_monitor.py, which sends one UDP text packet per update to port 5002:
//   PCM2;host;HH:MM:SS;gpuName;cpu%;cpuGHz;ramUsedGB;ramTotalGB;gpu%;gpuTempC;gpuW;gpuMHz;
//        vramUsedMB;vramTotalMB;netDown B/s;netUp B/s;diskRead B/s;diskWrite B/s;cpuW;core0,core1,...
//
// Drawing: a static layer (hex grid, panel frames, scales) is drawn once into a PSRAM canvas and
// copied in at the start of each frame; the live parts go on top, then the effects (scan sweep,
// glitch, intro reveal) work directly on the frame buffer before it is pushed in one go.
#pragma once
#include <WiFiUdp.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include "LCD9.h"

namespace mon {

const uint16_t PORT = 5002;
const int W = 320, H = 240;
const int HIST = 154;                        // graph samples (2 px each)
const uint32_t STALE_MS = 5000;              // no packet for this long = link lost
const uint32_t FRAME_MS = 66;                // frame pacing (actual rate is set by draw time)
const float CPU_MAX_W = 253, GPU_MAX_W = 450; // full scale of the power rings

// neon palette (RGB565)
const uint16_t BG = 0x0000, HEXG = 0x08A3, GLASS = 0x0083, FRAME = 0x0A69, LBL = 0x3D3B, TXT = 0xDFFF,
               DARK = 0x0904, CYAN = 0x07FF, BLUE = 0x041F, MAG = 0xF81F, PURP = 0x781F, HOT = 0xF8A4,
               AMB = 0xFD20, AMB_D = 0x2100;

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
GFXcanvas16 *cv = nullptr, *bgLayer = nullptr;
uint8_t hCpu[HIST], hGpu[HIST];
int hN = 0;
uint32_t lastPkt = 0, packets = 0, lastFrame = 0, bootStart = 0, nextGlitch = 4000, glitchEnd = 0;
bool everGot = false, dirty = false;
char pcIp[16] = "";                          // address the packets come from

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
      if (wasStale) { started = true; bootStart = millis(); }
      everGot = true; lastPkt = millis(); packets++; dirty = true;
      copyField(pcIp, sizeof pcIp, udp.remoteIP().toString().c_str());
    }
  }
  return started;
}

bool due() { return millis() - lastFrame >= FRAME_MS; }

// ---------------- colour + text helpers ----------------
uint16_t lerp565(uint16_t a, uint16_t b, float t) {
  if (t < 0) t = 0;
  if (t > 1) t = 1;
  int r = ((a >> 11) & 31) + (int)((((b >> 11) & 31) - ((a >> 11) & 31)) * t);
  int g = ((a >> 5) & 63) + (int)((((b >> 5) & 63) - ((a >> 5) & 63)) * t);
  int bl = (a & 31) + (int)(((b & 31) - (a & 31)) * t);
  return (r << 11) | (g << 5) | bl;
}

// network speed in bits per second (kb/s, Mb/s, Gb/s; 1 kb = 1000 bits)
void fmtBits(float bytesPerSec, char *out) {
  float b = bytesPerSec * 8;
  if (b < 1000) sprintf(out, "%d b/s", (int)b);
  else if (b < 1e6f) { float k = b / 1e3f; sprintf(out, k < 10 ? "%.1f kb/s" : "%.0f kb/s", k); }
  else if (b < 1e9f) { float m = b / 1e6f; sprintf(out, m < 100 ? "%.1f Mb/s" : "%.0f Mb/s", m); }
  else sprintf(out, "%.2f Gb/s", b / 1e9f);
}

void fmtRate(float b, char *out) {
  if (b < 1024) sprintf(out, "%d B/s", (int)b);
  else if (b < 1024.0f * 1024) { float k = b / 1024; sprintf(out, k < 10 ? "%.1f KB/s" : "%.0f KB/s", k); }
  else if (b < 1024.0f * 1024 * 1024) { float m = b / 1048576; sprintf(out, m < 100 ? "%.1f MB/s" : "%.0f MB/s", m); }
  else sprintf(out, "%.2f GB/s", b / 1073741824.0f);
}

void txt(GFXcanvas16 *c, int x, int y, const char *t, uint16_t col) {
  c->setFont(); c->setTextSize(1); c->setTextColor(col); c->setCursor(x, y); c->print(t);
}
void txt(int x, int y, const char *t, uint16_t c) { txt(cv, x, y, t, c); }
void txtR(int xr, int y, const char *t, uint16_t c) { txt(xr - (int)strlen(t) * 6, y, t, c); }
void txtC(int xc, int y, const char *t, uint16_t c) { txt(xc - (int)strlen(t) * 3, y, t, c); }

// Text with a soft neon glow: dark copies around it, bright copy on top.
void glowText(const GFXfont *f, int x, int y, const char *t, uint16_t c, uint16_t glow) {
  cv->setFont(f); cv->setTextSize(1);
  cv->setTextColor(glow);
  const int8_t o[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
  for (auto &d : o) { cv->setCursor(x + d[0], y + d[1]); cv->print(t); }
  cv->setTextColor(c); cv->setCursor(x, y); cv->print(t);
  cv->setFont();
}
int textW(const GFXfont *f, const char *t, int16_t *bxOut = nullptr) {
  int16_t bx, by; uint16_t bw, bh;
  cv->setFont(f); cv->setTextSize(1);
  cv->getTextBounds(t, 0, 0, &bx, &by, &bw, &bh);
  cv->setFont();
  if (bxOut) *bxOut = bx;
  return bw;
}

// ---------------- shapes ----------------
void arcSeg(GFXcanvas16 *c, int cx, int cy, int r1, int r2, float a0, float a1, uint16_t col) {
  float c0 = cosf(a0), s0 = sinf(a0), c1 = cosf(a1), s1 = sinf(a1);
  int x0 = cx + r1 * c0, y0 = cy + r1 * s0, x1 = cx + r2 * c0, y1 = cy + r2 * s0;
  int x2 = cx + r2 * c1, y2 = cy + r2 * s1, x3 = cx + r1 * c1, y3 = cy + r1 * s1;
  c->fillTriangle(x0, y0, x1, y1, x2, y2, col);
  c->fillTriangle(x0, y0, x2, y2, x3, y3, col);
}

// Pointy-top hexagon. 'fill' false draws only the outline.
void hexagon(GFXcanvas16 *c, int cx, int cy, int r, uint16_t col, bool fill) {
  int hw = (r * 866) / 1000;                 // half width = r*sqrt(3)/2
  int px[6] = {cx, cx + hw, cx + hw, cx, cx - hw, cx - hw};
  int py[6] = {cy - r, cy - r / 2, cy + r / 2, cy + r, cy + r / 2, cy - r / 2};
  if (fill) {
    c->fillRect(cx - hw, cy - r / 2, 2 * hw + 1, r + 1, col);
    c->fillTriangle(px[5], py[5], px[0], py[0], px[1], py[1], col);
    c->fillTriangle(px[4], py[4], px[3], py[3], px[2], py[2], col);
  } else {
    for (int i = 0; i < 6; i++) c->drawLine(px[i], py[i], px[(i + 1) % 6], py[(i + 1) % 6], col);
  }
}

// Panel with cut corners (top-left, bottom-right), glass fill and bright corner accents.
void panel(GFXcanvas16 *c, int x, int y, int w, int h, uint16_t accent) {
  const int k = 7;
  c->fillRect(x + k, y, w - k, h - k, GLASS);
  c->fillRect(x, y + k, k, h - k, GLASS);
  c->fillRect(x + k, y + h - k, w - 2 * k, k, GLASS);
  c->fillTriangle(x, y + k, x + k, y, x + k, y + k, GLASS);
  c->fillTriangle(x + w - k, y + h - k, x + w - 1, y + h - k, x + w - k, y + h - 1, GLASS);
  c->drawLine(x, y + k, x + k, y, accent);                       // cut corner TL
  c->drawFastHLine(x + k, y, w - k, FRAME);
  c->drawFastVLine(x, y + k, h - k, FRAME);
  c->drawFastVLine(x + w - 1, y, h - k, FRAME);
  c->drawFastHLine(x, y + h - 1, w - k, FRAME);
  c->drawLine(x + w - 1, y + h - k, x + w - k, y + h - 1, accent); // cut corner BR
  c->drawFastHLine(x + k, y, 14, accent);                       // accents
  c->drawFastVLine(x + w - 1, y + h - k - 12, 12, accent);
}

// Title tab: filled slanted label at the top-left of a panel.
void tab(GFXcanvas16 *c, int x, int y, const char *t, uint16_t col) {
  int w = strlen(t) * 6 + 8;
  c->fillRect(x + 7, y, w, 9, col);
  c->fillTriangle(x + 7 + w, y, x + 7 + w + 8, y, x + 7 + w, y + 8, col);
  txt(c, x + 11, y + 1, t, BG);
}

// ---------------- static layer (drawn once) ----------------
const int GCX = 57, GGX = 263, GCY = 74;    // gauge centres
const float A0 = 0.75f * PI, SPAN = 1.5f * PI;

void buildBackground() {
  GFXcanvas16 *c = bgLayer;
  c->fillScreen(BG);
  // hexagon grid
  for (int row = 0, y = 18; y < H + 10; row++, y += 14)
    for (int x = (row & 1) ? 8 : 0; x < W + 10; x += 16) hexagon(c, x, y, 9, HEXG, false);
  // gauge scale ticks (every 10 %) between the main ring and the spinning ring
  for (int g = 0; g < 2; g++) {
    int cx = g ? GGX : GCX;
    c->fillCircle(cx, GCY, 54, BG);
    for (int i = 0; i <= 10; i++) {
      float a = A0 + SPAN * i / 10;
      int r1 = (i % 5) ? 47 : 46;
      c->drawLine(cx + r1 * cosf(a), GCY + r1 * sinf(a), cx + 49 * cosf(a), GCY + 49 * sinf(a), LBL);
    }
    // dark tracks of the power ring
    for (int k = 0; k < 40; k++) arcSeg(c, cx, GCY, 31, 33, A0 + SPAN * k / 40, A0 + SPAN * (k + 1) / 40, AMB_D);
  }
  // panels
  panel(c, 113, 18, 94, 112, CYAN);
  tab(c, 113, 18, "CORES", CYAN);
  panel(c, 4, 133, 312, 33, CYAN);
  tab(c, 4, 133, "LOAD.HISTORY", CYAN);
  panel(c, 4, 169, 154, 60, CYAN);
  tab(c, 4, 169, "MEMORY", CYAN);
  panel(c, 162, 169, 154, 60, MAG);
  tab(c, 162, 169, "I/O.STREAM", MAG);
  // static labels
  txt(c, 118, 88, "CLK", LBL);
  txt(c, 118, 98, "GPU", LBL);
  txt(c, 118, 108, "TMP", LBL);
  txt(c, 118, 118, "SUM", LBL);
  txt(c, 9, 182, "RAM", LBL);
  txt(c, 9, 205, "VRAM", LBL);
  c->drawFastHLine(118, 84, 84, FRAME);
  c->drawFastHLine(167, 215, 144, FRAME);
  // header line
  c->fillRect(0, 0, W, 14, BG);
  c->drawFastHLine(0, 14, W, FRAME);
  c->drawFastHLine(0, 14, 70, CYAN);
  c->drawFastHLine(W - 70, 14, 70, MAG);
  c->fillRect(0, 0, 58, 12, CYAN);
  c->fillTriangle(58, 0, 66, 0, 58, 11, CYAN);
  txt(c, 4, 2, "SYS//MON", BG);
  // footer strip
  c->fillRect(0, 230, W, 10, BG);
}

// ---------------- live parts ----------------
// 3-stop gradient: a at 0, b at 0.5, c at 1
uint16_t lerp3(uint16_t a, uint16_t b, uint16_t c, float t) {
  return t < 0.5f ? lerp565(a, b, t * 2) : lerp565(b, c, (t - 0.5f) * 2);
}

// core colour by load: blue (0) > green (1/3) > yellow (2/3) > red (1)
uint16_t coreHue(float t) {
  t = constrain(t, 0.0f, 1.0f) * 3;
  if (t < 1) return lerp565(0x041F, 0x07E0, t);
  if (t < 2) return lerp565(0x07E0, 0xFFE0, t - 1);
  return lerp565(0xFFE0, 0xF800, t - 2);
}

void gauge(int cx, int cy, float v, float watts, float maxW, const char *label, uint16_t cLo, uint16_t cHi,
           uint16_t g0, uint16_t g1, uint16_t g2, float spin, bool dim) {
  const int N = 32;
  float lit = v / 100.0f * N;
  for (int k = 0; k < N; k++) {
    float a0 = A0 + SPAN * k / N, a1 = A0 + SPAN * (k + 0.68f) / N;
    uint16_t full = lerp3(g0, g1, g2, (float)k / (N - 1));
    uint16_t ghost = lerp565(BG, full, 0.22f);           // unlit part shows the gradient, dimmed
    uint16_t c = ghost;
    if (k < lit) {
      c = full;
      if (k + 1 > lit) c = lerp565(ghost, full, lit - k);
      if (dim) c = lerp565(ghost, full, 0.35f);
    }
    arcSeg(cv, cx, cy, 36, 45, a0, a1, c);
  }
  // power ring (inner, amber) with a bright tip
  float pf = constrain(watts / maxW, 0.0f, 1.0f);
  int pk = (int)(pf * 40);
  for (int k = 0; k < pk; k++)
    arcSeg(cv, cx, cy, 31, 33, A0 + SPAN * k / 40, A0 + SPAN * (k + 1) / 40, lerp565(AMB_D, AMB, 0.4f + 0.6f * k / 40));
  if (pk > 0) {
    float a = A0 + SPAN * pf;
    cv->fillCircle(cx + 32 * cosf(a), cy + 32 * sinf(a), 2, TXT);
  }
  // spinning outer ring: ticks with a scanner sector, plus three counter-rotating arcs
  for (int k = 0; k < 40; k++) {
    float a = spin + k * (2 * PI / 40);
    float d = k / 40.0f;
    uint16_t c = d < 0.2f ? lerp565(cHi, FRAME, d / 0.2f) : FRAME;
    float ca = cosf(a), sa = sinf(a);
    cv->drawLine(cx + 50 * ca, cy + 50 * sa, cx + 52 * ca, cy + 52 * sa, c);
  }
  for (int k = 0; k < 3; k++) {
    float a = -spin * 0.7f + k * (2 * PI / 3);
    arcSeg(cv, cx, cy, 54, 55, a, a + 0.5f, lerp565(FRAME, cHi, 0.5f));
  }
  // value with glow
  char t[12];
  sprintf(t, "%d", (int)(v + 0.5f));
  int16_t bx;
  int bw = textW(&FreeSansBold18pt7b, t, &bx);
  int x = cx - (bw + 12) / 2 - bx;
  glowText(&FreeSansBold18pt7b, x, cy + 6, t, dim ? LBL : TXT, dim ? DARK : lerp565(BG, cHi, 0.45f));
  cv->setFont(&FreeSansBold9pt7b); cv->setTextColor(cHi);
  cv->setCursor(x + bx + bw + 2, cy + 6); cv->print("%");
  cv->setFont();
  txtC(cx, cy + 13, label, cHi);
  // watts in the gap at the bottom of the ring
  sprintf(t, "%d", (int)(watts + 0.5f));
  bw = textW(&FreeSansBold9pt7b, t, &bx);
  int wx = cx - (bw + 9) / 2 - bx;
  glowText(&FreeSansBold9pt7b, wx, cy + 45, t, dim ? LBL : AMB, AMB_D);
  txt(wx + bx + bw + 3, cy + 38, "W", AMB);
}

void hexCores() {
  if (s.ncores <= 0) return;
  int cols = 8, rows = (s.ncores + cols - 1) / cols;
  int r = rows <= 4 ? 6 : 4;
  int dx = (r * 1732) / 1000 + 1, dy = r * 3 / 2 + 1;
  int ox = 160 - (cols * dx + dx / 2) / 2 + dx / 2, oy = 37;
  for (int i = 0; i < s.ncores; i++) {
    int row = i / cols, col = i % cols;
    int cx = ox + col * dx + ((row & 1) ? dx / 2 : 0), cy = oy + row * dy;
    float v = dCore[i] / 100.0f;
    uint16_t hue = coreHue(v);                                     // blue > green > yellow > red by load
    uint16_t c = lerp565(lerp565(BG, hue, 0.3f), hue, min(1.0f, v * 2.5f));   // idle = dim, busy = bright
    hexagon(cv, cx, cy, r - 1, c, true);
    if (v > 0.8f) hexagon(cv, cx, cy, r, TXT, false);
  }
}

void segBar(int x, int y, int segs, float frac, uint16_t cLo, uint16_t cHi) {
  float lit = frac * segs;
  for (int k = 0; k < segs; k++) {
    uint16_t c = DARK;
    if (k < lit) {
      c = (k >= segs * 0.9f) ? HOT : lerp565(cLo, cHi, (float)k / (segs - 1));
      if (k + 1 > lit) c = lerp565(DARK, c, lit - k);
    }
    for (int r = 0; r < 7; r++) cv->drawFastHLine(x + k * 6 + (6 - r) / 2, y + r, 4, c);   // slanted segment
  }
}

void wave(int x, int y, int w, int h, const uint8_t *hist, uint16_t c, uint16_t glow) {
  int px = -1, py = 0;
  for (int i = HIST - hN; i < HIST; i++) {
    int gx = x + w - 1 - (HIST - 1 - i) * 2;
    if (gx < x) continue;
    int gy = y + h - 2 - hist[i] * (h - 4) / 100;
    if (px >= 0) {
      cv->drawLine(px, py + 1, gx, gy + 1, glow);
      cv->drawLine(px, py - 1, gx, gy - 1, glow);
      cv->drawLine(px, py, gx, gy, c);
    }
    px = gx; py = gy;
  }
  if (px >= 0) { cv->fillCircle(px, py, (millis() / 250) % 2 ? 3 : 2, glow); cv->fillCircle(px, py, 1, TXT); }
}

// ---------------- frame-buffer effects ----------------
inline uint16_t blend(uint16_t a, uint16_t b, int t) {      // t = 0..32
  uint32_t r = (((a >> 11) & 31) * (32 - t) + ((b >> 11) & 31) * t) >> 5;
  uint32_t g = (((a >> 5) & 63) * (32 - t) + ((b >> 5) & 63) * t) >> 5;
  uint32_t bl = ((a & 31) * (32 - t) + (b & 31) * t) >> 5;
  return (r << 11) | (g << 5) | bl;
}

void scanSweep() {                           // bright line with a fading trail moving down
  uint16_t *fb = cv->getBuffer();
  int y0 = (int)((millis() / 10) % (H + 160)) - 20;
  for (int d = 0; d < 14; d++) {
    int y = y0 - d;
    if (y < 16 || y >= H) continue;
    int t = d == 0 ? 14 : (13 - d);
    uint16_t *row = fb + y * W;
    for (int x = 0; x < W; x++) row[x] = blend(row[x], CYAN, t);
  }
}

void glitch() {
  uint32_t now = millis();
  if (now >= nextGlitch) { glitchEnd = now + 140; nextGlitch = now + 4000 + random(6000); }
  if (now > glitchEnd) return;
  uint16_t *fb = cv->getBuffer();
  static uint16_t tmp[W];
  for (int b = 0; b < 4; b++) {
    int y = random(16, H - 8), h = random(2, 7), sh = random(-10, 11);
    uint16_t tint = (b & 1) ? MAG : CYAN;
    for (int yy = y; yy < y + h; yy++) {
      uint16_t *row = fb + yy * W;
      memcpy(tmp, row, sizeof tmp);
      for (int x = 0; x < W; x++) {
        int sx = x - sh;
        uint16_t p = (sx >= 0 && sx < W) ? tmp[sx] : BG;
        row[x] = blend(p, tint, 8);
      }
    }
  }
}

void introReveal() {                         // first second after the link comes up
  uint32_t t = millis() - bootStart;
  if (t > 1100) return;
  uint16_t *fb = cv->getBuffer();
  int ry = 16 + (int)((H - 16) * t / 1100);
  for (int y = ry + 1; y < H; y++) memset(fb + y * W, 0, W * 2);
  cv->drawFastHLine(0, ry, W, TXT);
  if (ry - 1 >= 16) cv->drawFastHLine(0, ry - 1, W, CYAN);
  if (ry + 14 < H) txtC(160, ry + 6, (t / 120) % 2 ? "SYNCING TELEMETRY" : "LINK ESTABLISHED", CYAN);
}

// ---------------- screens ----------------
void waiting(float spin) {
  int cx = 160, cy = 110;
  for (int k = 0; k < 48; k++) {
    float a = spin * 1.5f + k * (2 * PI / 48);
    arcSeg(cv, cx, cy, 40, 48, a, a + 0.09f, lerp565(CYAN, DARK, k / 48.0f));
  }
  for (int k = 0; k < 6; k++) {
    float a = -spin + k * (PI / 3);
    hexagon(cv, cx + 30 * cosf(a), cy + 30 * sinf(a), 4, FRAME, false);
  }
  if ((millis() / 500) % 2) txtC(cx, cy - 4, "AWAITING", CYAN);
  txtC(cx, cy + 6, "LINK", CYAN);
  txtC(cx, 176, "run on the PC:  python pc_monitor.py", TXT);
  char t[48];
  if (WiFi.status() == WL_CONNECTED) sprintf(t, "NODE %s  UDP:%u", WiFi.localIP().toString().c_str(), PORT);
  else sprintf(t, "WIFI CONNECTING...");
  txtC(cx, 192, t, LBL);
}

int theme = 1;   // 0 = HUD, 1 = Reactor (default), 2 = Quantum, 3 = Classic, 4 = Neon
const int THEMES = 5;
int builtTheme = -1;

void footer(bool off, uint16_t c1, uint16_t c2, uint16_t dim) {
  int fy = 231;
  txt(4, fy, "PC", LBL);  txt(19, fy, pcIp, c1);
  char esp[16];
  copyField(esp, sizeof esp, WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "--");
  txtR(316, fy, esp, c2); int ex = 316 - strlen(esp) * 6 - 6; txtR(ex, fy, "ESP", LBL);
  int lx0 = 19 + strlen(pcIp) * 6 + 6, lx1 = ex - 30;
  if (lx1 > lx0 + 10) {
    int head = off ? -100 : lx0 + (int)((millis() / 6) % (lx1 - lx0));
    for (int xx = lx0; xx <= lx1; xx += 4) {
      int d = head - xx;
      uint16_t c = (d >= 0 && d < 28) ? lerp565(TXT, c1, d / 28.0f) : dim;
      cv->fillRect(xx, fy + 3, 2, 2, c);
    }
    txt(lx1 + 2, fy, "\x10", off ? HOT : c1);
  }
}

// ======================= theme 0 : HUD =======================
void hudHeader(bool off, bool blink) {
  char t[48];
  // ---- header ----
  if (everGot) { txt(72, 3, "::", LBL); txt(86, 3, s.host, TXT); }
  if (off && everGot) { if (blink) txtR(316, 3, "!! LINK LOST", HOT); }
  else if (everGot) {
    strcpy(t, s.clock);
    if (!blink) for (char *p = t; *p; p++) if (*p == ':') *p = ' ';
    txtR(316, 3, t, TXT);
    cv->fillCircle(316 - strlen(t) * 6 - 8, 6, blink ? 3 : 2, 0x07E0);
  }
  int sx = (millis() / 8) % (W + 40) - 40;   // light running along the header line
  cv->drawFastHLine(max(0, sx), 14, 40 - max(0, -sx), TXT);

}

void renderHud(float spin, bool off, bool blink) {
  char t[48], r[20];
  // ---- gauges ----
  gauge(GCX, GCY, dCpu, dCpow, CPU_MAX_W, "CPU", BLUE, CYAN, CYAN, 0x07E0, 0xFFE0, spin, off);      // cyan > green > yellow
  const char *gname = s.gpuName[0] ? s.gpuName : "GPU";
  gauge(GGX, GCY, dGpu, dGpow, GPU_MAX_W, strlen(gname) <= 10 ? gname : "GPU", PURP, MAG, PURP, MAG, 0xFC00, -spin * 1.3f, off);  // purple > magenta > orange

  // ---- centre panel ----
  sprintf(t, "%d", s.ncores); txtR(202, 21, t, CYAN);
  hexCores();
  sprintf(t, "%.2f GHz", s.ghz);                   txtR(202, 88, t, CYAN);
  sprintf(t, "%d MHz", (int)s.gclk);               txtR(202, 98, t, MAG);
  sprintf(t, "%d\xF8" "C", (int)(s.gtemp + 0.5f));
  txtR(202, 108, t, s.gtemp >= 80 ? HOT : s.gtemp >= 70 ? AMB : TXT);
  sprintf(t, "%d W", (int)(s.cpow + s.gpow + 0.5f)); txtR(202, 118, t, AMB);

  // ---- history graph ----
  int gx = 8, gy = 143, gw = 304, gh = 21;
  int scroll = (packets * 2) % 24;
  for (int xx = gx + gw - 1 - scroll; xx > gx; xx -= 24)
    for (int yy = gy; yy < gy + gh; yy += 3) cv->drawPixel(xx, yy, FRAME);
  wave(gx, gy, gw, gh, hGpu, MAG, PURP & 0x7BEF);
  wave(gx, gy, gw, gh, hCpu, CYAN, BLUE & 0x7BEF);
  txt(106, 135, "CPU", CYAN); txt(130, 135, "GPU", MAG);
  txtR(311, 135, "T-77s", LBL);

  // ---- memory ----
  sprintf(t, "%.1f/%.0f GB", s.ramU, s.ramT);              txtR(153, 182, t, TXT);
  segBar(9, 192, 24, dRam, BLUE, CYAN);
  sprintf(t, "%.1f/%.0f GB", s.vramU / 1024, s.vramT / 1024); txtR(153, 205, t, TXT);
  segBar(9, 215, 24, dVram, PURP, MAG);

  // ---- network / disk ----
  txt(167, 186, "\x19", CYAN); fmtBits(s.netD, r);      // two rows 17 px apart (9pt bold is ~13 px tall)
  int bw = textW(&FreeSansBold9pt7b, r);
  glowText(&FreeSansBold9pt7b, 311 - bw, 194, r, CYAN, BLUE & 0x7BEF);
  txt(167, 203, "\x18", MAG);  fmtBits(s.netU, r);
  bw = textW(&FreeSansBold9pt7b, r);
  glowText(&FreeSansBold9pt7b, 311 - bw, 211, r, MAG, PURP & 0x7BEF);
  fmtRate(s.dskR, r); sprintf(t, "R %s", r); txt(167, 219, t, TXT);    // disk read / write on one row
  fmtRate(s.dskW, r); sprintf(t, "W %s", r); txtR(311, 219, t, AMB);

  footer(off, CYAN, MAG, FRAME);
  if (off) for (int yy = 16; yy < H; yy += 2) cv->drawFastHLine(0, yy, W, BG);
}

// ======================= theme 1 : Reactor =======================
const uint16_t R_AMB = 0xFD20, R_ORG = 0xFB80, R_AMB_D = 0x2100, R_TEAL = 0x07D9, R_TEAL_D = 0x00E6,
               R_LINE = 0x31A4, R_DIM = 0x8C2C, R_TRACK = 0x1081;
const int RCX = 160, RCY = 112;
const float R_A0 = 2.0944f, R_SPAN = 5.2360f;   // rings start at 120 deg, run 300 deg (gap at the bottom)
float peak[64];

void bracketsOn(GFXcanvas16 *c, int x, int y, int w, int h, uint16_t col) {
  const int L = 6;
  c->drawFastHLine(x, y, L, col);             c->drawFastVLine(x, y, L, col);
  c->drawFastHLine(x + w - L, y, L, col);     c->drawFastVLine(x + w - 1, y, L, col);
  c->drawFastHLine(x, y + h - 1, L, col);     c->drawFastVLine(x, y + h - L, L, col);
  c->drawFastHLine(x + w - L, y + h - 1, L, col); c->drawFastVLine(x + w - 1, y + h - L, L, col);
}

void buildReactorBg() {
  GFXcanvas16 *c = bgLayer;
  c->fillScreen(BG);
  // faint radial structure
  for (int r = 88; r < 200; r += 14) c->drawCircle(RCX, RCY, r, 0x0841);
  for (int k = 0; k < 24; k++) {
    float a = k * PI / 12;
    c->drawLine(RCX + 88 * cosf(a), RCY + 88 * sinf(a), RCX + 200 * cosf(a), RCY + 200 * sinf(a), 0x0841);
  }
  // crosshair through the reactor
  for (int x = 0; x < W; x += 3) c->drawPixel(x, RCY, R_LINE);
  for (int y = 16; y < 196; y += 3) c->drawPixel(RCX, y, R_LINE);
  c->fillCircle(RCX, RCY, 86, BG);
  // ring tracks
  for (int k = 0; k < 60; k++) {
    float a0 = R_A0 + R_SPAN * k / 60, a1 = R_A0 + R_SPAN * (k + 0.7f) / 60;
    arcSeg(c, RCX, RCY, 70, 80, a0, a1, R_TRACK);
  }
  for (int k = 0; k < 48; k++) {
    float a0 = R_A0 + R_SPAN * k / 48, a1 = R_A0 + R_SPAN * (k + 0.7f) / 48;
    arcSeg(c, RCX, RCY, 57, 66, a0, a1, R_TRACK);
  }
  for (int k = 0; k < 50; k++) {
    float a0 = R_A0 + R_SPAN * k / 50, a1 = R_A0 + R_SPAN * (k + 1) / 50;
    arcSeg(c, RCX, RCY, 51, 52, a0, a1, R_AMB_D);
    arcSeg(c, RCX, RCY, 47, 48, a0, a1, R_TEAL_D);
  }
  // scale ticks every 10 % outside the CPU ring
  for (int i = 0; i <= 10; i++) {
    float a = R_A0 + R_SPAN * i / 10;
    int r1 = (i % 5) ? 82 : 81;
    c->drawLine(RCX + r1 * cosf(a), RCY + r1 * sinf(a), RCX + 85 * cosf(a), RCY + 85 * sinf(a), R_DIM);
  }
  c->drawCircle(RCX, RCY, 43, R_LINE);
  // side columns
  bracketsOn(c, 2, 18, 70, 176, R_ORG);
  bracketsOn(c, 248, 18, 70, 176, R_TEAL);
  txt(c, 8, 22, "MEMORY", R_ORG);
  txt(c, 254, 22, "TELEMETRY", R_TEAL);
  txt(c, 10, 36, "RAM", R_DIM);
  txt(c, 42, 36, "VRAM", R_DIM);
  const char *lbl[] = {"NET", "DISK", "CPU", "GPU"};
  const int ly[] = {36, 76, 116, 148};
  for (int i = 0; i < 4; i++) { txt(c, 254, ly[i], lbl[i], R_DIM); c->drawFastHLine(254 + strlen(lbl[i]) * 6 + 3, ly[i] + 3, 58 - strlen(lbl[i]) * 6, R_LINE); }
  // core equalizer frame
  c->drawFastHLine(2, 197, W - 4, R_LINE);
  txt(c, 4, 200, "CORES", R_DIM);
  // header
  c->fillRect(0, 0, W, 14, BG);
  c->drawFastHLine(0, 14, W, R_LINE);
  c->fillRect(0, 13, 90, 2, R_ORG);
  c->fillRect(W - 90, 13, 90, 2, R_TEAL);
  txt(c, 4, 3, "REACTOR", R_AMB);
  txt(c, 50, 3, "//", R_TEAL);
  c->fillRect(0, 230, W, 10, BG);
}

void reactorHeader(bool off, bool blink) {
  char t[16];
  if (everGot) txt(68, 3, s.host, TXT);
  if (off && everGot) { if (blink) txtR(316, 3, "!! LINK LOST", HOT); }
  else if (everGot) {
    strcpy(t, s.clock);
    if (!blink) for (char *p = t; *p; p++) if (*p == ':') *p = ' ';
    txtR(316, 3, t, TXT);
    cv->fillTriangle(316 - strlen(t) * 6 - 12, 3, 316 - strlen(t) * 6 - 12, 10, 316 - strlen(t) * 6 - 6, 6,
                     blink ? R_AMB : R_ORG);
  }
}

void ring(int r1, int r2, int n, float v, uint16_t lo, uint16_t hi, bool dim) {
  float lit = v / 100.0f * n;
  for (int k = 0; k < n && k < lit; k++) {
    float a0 = R_A0 + R_SPAN * k / n, a1 = R_A0 + R_SPAN * (k + 0.7f) / n;
    uint16_t c = (k >= n * 0.88f) ? HOT : lerp565(lo, hi, (float)k / (n - 1));
    if (k + 1 > lit) c = lerp565(R_TRACK, c, lit - k);
    if (dim) c = lerp565(R_TRACK, c, 0.35f);
    arcSeg(cv, RCX, RCY, r1, r2, a0, a1, c);
  }
}

void thinRing(int r1, int r2, float frac, uint16_t col) {
  frac = constrain(frac, 0.0f, 1.0f);
  int n = (int)(frac * 50);
  for (int k = 0; k < n; k++)
    arcSeg(cv, RCX, RCY, r1, r2, R_A0 + R_SPAN * k / 50, R_A0 + R_SPAN * (k + 1) / 50, col);
  if (n > 0) {
    float a = R_A0 + R_SPAN * frac;
    cv->fillCircle(RCX + (r1 + 1) * cosf(a), RCY + (r1 + 1) * sinf(a), 2, TXT);
  }
}

void vbar(int x, int y, int w, int h, float frac, uint16_t lo, uint16_t hi) {
  const int seg = 5;
  int n = h / seg;
  float lit = constrain(frac, 0.0f, 1.0f) * n;
  for (int k = 0; k < n; k++) {
    uint16_t c = R_TRACK;
    if (k < lit) {
      c = (k >= n * 0.9f) ? HOT : lerp565(lo, hi, (float)k / (n - 1));
      if (k + 1 > lit) c = lerp565(R_TRACK, c, lit - k);
    }
    cv->fillRect(x, y + h - (k + 1) * seg, w, seg - 1, c);
  }
}

void renderReactor(float spin, bool off) {
  char t[48], r[20];
  // radar sweep inside the core
  float sw = millis() * 0.0025f;
  for (int j = 0; j < 14; j++) {
    float a0 = sw - (j + 1) * 0.07f, a1 = sw - j * 0.07f;
    uint16_t c = lerp565(BG, 0x0A26, 1.0f - j / 14.0f);
    cv->fillTriangle(RCX, RCY, RCX + 42 * cosf(a0), RCY + 42 * sinf(a0), RCX + 42 * cosf(a1), RCY + 42 * sinf(a1), c);
  }
  cv->drawLine(RCX, RCY, RCX + 42 * cosf(sw), RCY + 42 * sinf(sw), R_TEAL_D | 0x0208);

  // rings: CPU load (outer, amber), GPU load (teal), power (thin)
  ring(70, 80, 60, dCpu, R_ORG, R_AMB, off);
  ring(57, 66, 48, dGpu, R_TEAL_D | 0x03E0, R_TEAL, off);
  thinRing(51, 52, dCpow / CPU_MAX_W, R_AMB);
  thinRing(47, 48, dGpow / GPU_MAX_W, R_TEAL);

  // rotating decorations
  for (int k = 0; k < 4; k++) {                 // outer dashes
    float a = spin * 0.6f + k * (PI / 2);
    arcSeg(cv, RCX, RCY, 84, 85, a, a + 0.8f, R_ORG);
  }
  for (int k = 0; k < 3; k++) {                 // inner markers
    float a = -spin * 1.4f + k * (2 * PI / 3);
    int x0 = RCX + 44 * cosf(a), y0 = RCY + 44 * sinf(a);
    int x1 = RCX + 40 * cosf(a + 0.08f), y1 = RCY + 40 * sinf(a + 0.08f);
    int x2 = RCX + 40 * cosf(a - 0.08f), y2 = RCY + 40 * sinf(a - 0.08f);
    cv->fillTriangle(x0, y0, x1, y1, x2, y2, R_TEAL);
  }

  // centre readout
  txtC(RCX, RCY - 30, "CPU", R_AMB);
  sprintf(t, "%d", (int)(dCpu + 0.5f));
  int16_t bx;
  int bw = textW(&FreeSansBold18pt7b, t, &bx);
  int x = RCX - (bw + 12) / 2 - bx;
  glowText(&FreeSansBold18pt7b, x, RCY + 6, t, off ? R_DIM : TXT, off ? BG : R_AMB_D | 0x2000);
  cv->setFont(&FreeSansBold9pt7b); cv->setTextColor(R_AMB);
  cv->setCursor(x + bx + bw + 2, RCY + 6); cv->print("%"); cv->setFont();
  cv->drawFastHLine(RCX - 22, RCY + 11, 44, R_LINE);
  sprintf(t, "%d%%", (int)(dGpu + 0.5f));
  bw = textW(&FreeSansBold9pt7b, t, &bx);
  glowText(&FreeSansBold9pt7b, RCX - bw / 2 - bx, RCY + 29, t, R_TEAL, R_TEAL_D);
  txtC(RCX, RCY + 32, "GPU", R_TEAL);

  // watts in the gap at the bottom of the rings
  sprintf(t, "%dW", (int)(dCpow + 0.5f));   txtR(RCX - 4, RCY + 74, t, R_AMB);
  sprintf(t, "%dW", (int)(dGpow + 0.5f));   txt(RCX + 4, RCY + 74, t, R_TEAL);

  // left column: RAM / VRAM vertical bars
  vbar(12, 48, 16, 120, dRam, R_ORG, R_AMB);
  vbar(46, 48, 16, 120, dVram, R_TEAL_D | 0x03E0, R_TEAL);
  sprintf(t, "%.1f", s.ramU);           txtC(20, 172, t, TXT);
  sprintf(t, "%.1f", s.vramU / 1024);   txtC(54, 172, t, TXT);
  sprintf(t, "/%.0fG", s.ramT);         txtC(20, 182, t, R_DIM);
  sprintf(t, "/%.0fG", s.vramT / 1024); txtC(54, 182, t, R_DIM);

  // right column: telemetry
  txt(254, 48, "\x19", R_AMB);  fmtBits(s.netD, r); txtR(314, 48, r, R_AMB);
  txt(254, 60, "\x18", R_TEAL); fmtBits(s.netU, r); txtR(314, 60, r, R_TEAL);
  txt(254, 88, "R", R_DIM);      fmtRate(s.dskR, r); txtR(314, 88, r, TXT);
  txt(254, 100, "W", R_DIM);     fmtRate(s.dskW, r); txtR(314, 100, r, R_AMB);
  sprintf(t, "%.2f GHz", s.ghz);               txtR(314, 128, t, R_AMB);
  sprintf(t, "%d\xF8" "C", (int)(s.gtemp + 0.5f));
  txtR(314, 160, t, s.gtemp >= 80 ? HOT : s.gtemp >= 70 ? R_AMB : TXT);
  sprintf(t, "%d MHz", (int)s.gclk);           txtR(314, 172, t, R_TEAL);
  sprintf(t, "%dW", (int)(s.cpow + s.gpow + 0.5f)); txtR(314, 184, t, R_AMB);
  txt(254, 184, "SUM", R_DIM);

  // core equalizer with peak-hold
  int n = s.ncores;
  if (n > 0) {
    int bwid = (W - 48) / n;                   // leave room for the label
    int ox = 40 + ((W - 44) - bwid * n) / 2;
    for (int i = 0; i < n; i++) {
      float v = dCore[i];
      peak[i] = max(peak[i] - 0.8f, v);
      int bh = (int)(v * 26 / 100);
      int x0 = ox + i * bwid;
      for (int yy = 0; yy < bh; yy += 2)       // striped bar
        cv->drawFastHLine(x0, 226 - yy, bwid - 2, lerp565(R_ORG, yy > 18 ? HOT : R_AMB, yy / 26.0f));
      int py = 226 - (int)(peak[i] * 26 / 100) - 1;
      cv->drawFastHLine(x0, py, bwid - 2, R_TEAL);
    }
  }
  sprintf(t, "%d", n); txt(4, 212, t, R_AMB);

  footer(off, R_AMB, R_TEAL, R_LINE);
  if (off) for (int yy = 16; yy < H; yy += 2) cv->drawFastHLine(0, yy, W, BG);
}

// ======================= theme 2 : Quantum (3D holographic) =======================
const uint16_t Q_CY = 0x07FF, Q_MG = 0xF81F, Q_VI = 0x801F, Q_SKY = 0x2006, Q_DIMV = 0x2008, Q_GRIDV = 0x3007,
               Q_LBL = 0x6B5F, Q_AMB = 0xFD20;
const int QCX = 160, QCY = 86, HY = 150, FB = 228;
float qv[42][3];
uint8_t qe[130][2];
int qnv = 0, qne = 0;
struct Star { int16_t x, y; uint8_t sp; } stars[40];
uint32_t qLast = 0;

void qInit() {
  const float P = 1.618034f;
  const float base[12][3] = {{-1, P, 0}, {1, P, 0}, {-1, -P, 0}, {1, -P, 0}, {0, -1, P}, {0, 1, P},
                             {0, -1, -P}, {0, 1, -P}, {P, 0, -1}, {P, 0, 1}, {-P, 0, -1}, {-P, 0, 1}};
  const uint8_t F[20][3] = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
                            {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8},
                            {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
  qnv = qne = 0;
  for (int i = 0; i < 12; i++) {
    float l = sqrtf(base[i][0] * base[i][0] + base[i][1] * base[i][1] + base[i][2] * base[i][2]);
    for (int j = 0; j < 3; j++) qv[qnv][j] = base[i][j] / l;
    qnv++;
  }
  static int mids[30][3];
  int nm = 0;
  auto mid = [&](int a, int b) -> int {
    if (a > b) { int t = a; a = b; b = t; }
    for (int m = 0; m < nm; m++) if (mids[m][0] == a && mids[m][1] == b) return mids[m][2];
    float x = qv[a][0] + qv[b][0], y = qv[a][1] + qv[b][1], z = qv[a][2] + qv[b][2];
    float l = sqrtf(x * x + y * y + z * z);
    qv[qnv][0] = x / l; qv[qnv][1] = y / l; qv[qnv][2] = z / l;
    mids[nm][0] = a; mids[nm][1] = b; mids[nm][2] = qnv; nm++;
    return qnv++;
  };
  auto edge = [&](int a, int b) {
    if (a > b) { int t = a; a = b; b = t; }
    for (int e = 0; e < qne; e++) if (qe[e][0] == a && qe[e][1] == b) return;
    qe[qne][0] = a; qe[qne][1] = b; qne++;
  };
  for (int f = 0; f < 20; f++) {
    int a = F[f][0], b = F[f][1], c = F[f][2];
    int ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
    edge(a, ab); edge(ab, ca); edge(ca, a);
    edge(b, bc); edge(bc, ab);
    edge(c, ca); edge(bc, ca);
  }
  for (auto &st : stars) { st.x = random(W); st.y = random(16, HY - 4); st.sp = random(1, 4); }
}

void buildQuantumBg() {
  GFXcanvas16 *c = bgLayer;
  c->fillScreen(BG);
  for (int y = 15; y < HY; y++) {                  // sky gradient
    float t = (float)(y - 15) / (HY - 15);
    c->drawFastHLine(0, y, W, lerp565(BG, Q_SKY, t * t));
  }
  for (int k = 1; k <= 4; k++) c->drawFastHLine(0, HY - k, W, lerp565(Q_SKY, Q_MG, 0.5f / k));  // horizon glow
  c->drawFastHLine(0, HY, W, Q_MG);
  for (int k = -10; k <= 10; k++) c->drawLine(QCX + k * 8, HY, QCX + k * 44, FB, Q_GRIDV);      // floor rays
  c->drawFastHLine(0, 14, W, Q_DIMV);
  c->fillRect(0, 229, W, 11, BG);
}

void glass(int x, int y, int w, int h, uint16_t edge) {
  uint16_t *fb = cv->getBuffer();
  for (int yy = max(y, 0); yy < min(y + h, H); yy++) {
    uint16_t *row = fb + yy * W;
    for (int xx = max(x, 0); xx < min(x + w, W); xx++) row[xx] = ((row[xx] >> 2) & 0x39E7) | 0x0001;
  }
  cv->drawFastHLine(x, y, w, lerp565(BG, edge, 0.5f));
  cv->drawFastHLine(x, y + h - 1, w, lerp565(BG, edge, 0.3f));
  cv->drawFastHLine(x, y, 10, edge); cv->drawFastVLine(x, y, 6, edge);
  cv->drawFastHLine(x + w - 10, y + h - 1, 10, edge); cv->drawFastVLine(x + w - 1, y + h - 6, 6, edge);
}

// Big number with red / blue fringes (chromatic aberration) and an occasional jitter.
void chroma(int x, int y, const char *t, uint16_t main) {
  int j = (random(40) == 0) ? 3 : 1;
  cv->setFont(&FreeSansBold18pt7b); cv->setTextSize(1);
  cv->setTextColor(0xF800); cv->setCursor(x - 1 - j, y); cv->print(t);
  cv->setTextColor(0x001F); cv->setCursor(x + 1 + j, y); cv->print(t);
  cv->setTextColor(main);   cv->setCursor(x, y);         cv->print(t);
  cv->setFont();
}
void chromaSmall(int x, int y, const char *t, uint16_t main) {
  txt(x - 1, y, t, 0xF800); txt(x + 1, y, t, 0x001F); txt(x, y, t, main);
}

void qProject(float x, float y, float z, float ca, float sa, float cb, float sb, int &sx, int &sy, float &zz) {
  float x1 = x * ca + z * sa, z1 = -x * sa + z * ca;      // yaw
  float y1 = y * cb - z1 * sb, z2 = y * sb + z1 * cb;     // pitch
  float f = 170.0f / (z2 + 170.0f);
  sx = QCX + (int)(x1 * f); sy = QCY + (int)(y1 * f); zz = z2;
}

void spark(int x, int y, int w, int h, const uint8_t *hist, uint16_t c) {
  int n = min(hN, w / 2), px = -1, py = 0;
  for (int i = HIST - n; i < HIST; i++) {
    int gx = x + w - 1 - (HIST - 1 - i) * 2;
    int gy = y + h - 1 - hist[i] * (h - 1) / 100;
    cv->drawFastVLine(gx, gy, y + h - gy, lerp565(BG, c, 0.25f));
    if (px >= 0) cv->drawLine(px, py, gx, gy, c);
    px = gx; py = gy;
  }
}

void sidePanel(int x, const char *title, float v, float w, const uint8_t *hist, uint16_t c, uint16_t c2,
               const char *l1, const char *l2, bool off) {
  glass(x, 20, 82, 124, c);
  chromaSmall(x + 5, 24, title, c);
  char t[12];
  sprintf(t, "%d", (int)(v + 0.5f));
  chroma(x + 6, 58, t, off ? Q_LBL : TXT);
  int16_t bx; int bw = textW(&FreeSansBold18pt7b, t, &bx);
  cv->setFont(&FreeSansBold9pt7b); cv->setTextColor(c); cv->setCursor(x + 8 + bx + bw, 58); cv->print("%"); cv->setFont();
  // load bar
  int lw = (int)(72 * constrain(v / 100.0f, 0.0f, 1.0f));
  cv->drawFastHLine(x + 5, 64, 72, Q_DIMV);
  for (int i = 0; i < lw; i++) cv->drawFastVLine(x + 5 + i, 63, 3, lerp565(c2, c, i / 72.0f));
  // readouts
  sprintf(t, "%d W", (int)(w + 0.5f));
  txt(x + 5, 72, l1, TXT);
  txtR(x + 77, 72, t, Q_AMB);
  txt(x + 5, 83, l2, Q_LBL);
  spark(x + 4, 96, 74, 44, hist, c);
}

void renderQuantum(float spin, bool off) {
  char t[40], r[20];
  float tm = millis() / 1000.0f;

  // stars drifting left
  uint32_t now = millis();
  int step = (now - qLast) / 40; if (step > 0) qLast = now;
  for (auto &st : stars) {
    if (step) { st.x -= st.sp * step; if (st.x < 0) { st.x = W - 1; st.y = random(16, HY - 4); } }
    cv->drawPixel(st.x, st.y, st.sp == 3 ? TXT : st.sp == 2 ? Q_LBL : Q_DIMV);
  }

  // moving floor lines
  float ph = fmodf(tm * 1.3f, 1.0f);
  for (int i = 0; i < 15; i++) {
    float z = i + 1 - ph;
    int y = HY + (int)((FB - HY) / (z * 0.35f + 1));
    if (y > FB || y <= HY) continue;
    cv->drawFastHLine(0, y, W, lerp565(Q_MG, Q_DIMV, min(1.0f, z / 9)));
  }

  // halo behind the sphere
  cv->drawCircle(QCX, QCY, 58, Q_DIMV);
  cv->drawCircle(QCX, QCY, 59, lerp565(BG, Q_VI, 0.25f));

  // 3D core sphere
  float ya = tm * 0.7f, pa = 0.45f + 0.25f * sinf(tm * 0.4f);
  float ca = cosf(ya), sa = sinf(ya), cb = cosf(pa), sb = sinf(pa);
  float R = 34 + 2.0f * sinf(tm * 5) * (0.3f + dCpu / 100);
  static int psx[42], psy[42]; static float pz[42];
  for (int i = 0; i < qnv; i++) {
    float load = i < s.ncores ? dCore[i] : dCpu;
    float rr = R * (1.0f + 0.0045f * load);
    qProject(qv[i][0] * rr, qv[i][1] * rr, qv[i][2] * rr, ca, sa, cb, sb, psx[i], psy[i], pz[i]);
  }
  // orbit ring (GPU load): back half first
  const int RS = 72;
  int rx[RS + 1], ry[RS + 1]; float rz[RS + 1];
  float oya = -tm * 0.5f, opa = 0.32f;
  float oca = cosf(oya), osa = sinf(oya), ocb = cosf(opa), osb = sinf(opa);
  for (int k = 0; k <= RS; k++) {
    float u = k * 2 * PI / RS;
    qProject(66 * cosf(u), 0, 66 * sinf(u), oca, osa, ocb, osb, rx[k], ry[k], rz[k]);
  }
  int litK = (int)(dGpu / 100 * RS);
  for (int pass = 0; pass < 2; pass++) {
    if (pass == 1) {
      // sphere edges, depth-cued
      for (int e = 0; e < qne; e++) {
        int a = qe[e][0], b = qe[e][1];
        float zt = constrain(((pz[a] + pz[b]) * 0.5f + 50) / 100, 0.0f, 1.0f);
        cv->drawLine(psx[a], psy[a], psx[b], psy[b], lerp565(off ? Q_LBL : Q_CY, Q_DIMV, zt));
      }
      for (int i = 0; i < s.ncores && i < qnv; i++) {
        if (dCore[i] < 50 || pz[i] > 10) continue;
        uint16_t c = lerp565(Q_CY, Q_MG, (dCore[i] - 50) / 50);
        cv->fillCircle(psx[i], psy[i], dCore[i] > 85 ? 2 : 1, c);
      }
      cv->fillCircle(QCX, QCY, 3, lerp565(Q_VI, TXT, 0.5f + 0.5f * sinf(tm * 6)));
    }
    for (int k = 0; k < RS; k++) {
      bool back = (rz[k] + rz[k + 1]) > 0;
      if (back != (pass == 0)) continue;
      bool lit = k < litK;
      uint16_t c = lit ? (back ? Q_VI : Q_MG) : (back ? 0x1004 : Q_DIMV);
      cv->drawLine(rx[k], ry[k], rx[k + 1], ry[k + 1], c);
      if (lit && !back) cv->drawLine(rx[k], ry[k] + 1, rx[k + 1], ry[k + 1] + 1, Q_VI);
    }
  }
  if (litK > 0) cv->fillCircle(rx[litK], ry[litK], rz[litK] > 0 ? 2 : 3, TXT);

  // side panels
  char l2[20];
  sprintf(t, "%.2f GHz", s.ghz);  sprintf(l2, "%d CORES", s.ncores);
  sidePanel(2, "CPU.CORE", dCpu, dCpow, hCpu, Q_CY, 0x041F, t, l2, off);
  const char *gname = s.gpuName[0] ? s.gpuName : "GPU";
  sprintf(t, "%d MHz", (int)s.gclk);
  sprintf(l2, "%d\xF8" "C  %s", (int)(s.gtemp + 0.5f), strlen(gname) <= 7 ? gname : "");
  sidePanel(236, strlen(gname) <= 12 ? gname : "GPU", dGpu, dGpow, hGpu, Q_MG, Q_VI, t, l2, off);

  // floating glass strips over the floor
  glass(2, 160, 154, 66, Q_CY);
  chromaSmall(7, 164, "MEMORY", Q_CY);
  sprintf(t, "%d W TOTAL", (int)(s.cpow + s.gpow + 0.5f)); txtR(151, 164, t, Q_AMB);
  txt(7, 180, "RAM", Q_LBL);  sprintf(t, "%.1f/%.0fG", s.ramU, s.ramT);              txtR(151, 180, t, TXT);
  txt(7, 205, "VRAM", Q_LBL); sprintf(t, "%.1f/%.0fG", s.vramU / 1024, s.vramT / 1024); txtR(151, 205, t, TXT);
  for (int b = 0; b < 2; b++) {
    float f = b ? dVram : dRam;
    int y = b ? 215 : 190, lw = (int)(144 * constrain(f, 0.0f, 1.0f));
    cv->drawRect(7, y, 144, 6, Q_DIMV);
    for (int i = 0; i < lw; i += 2) cv->drawFastVLine(7 + i, y + 1, 4, lerp565(b ? Q_VI : 0x041F, b ? Q_MG : Q_CY, i / 144.0f));
  }
  glass(164, 160, 154, 66, Q_MG);
  chromaSmall(169, 164, "DATA.FLOW", Q_MG);
  txt(169, 180, "\x19 NET", Q_LBL); fmtBits(s.netD, r); txtR(313, 180, r, Q_CY);
  txt(169, 192, "\x18 NET", Q_LBL); fmtBits(s.netU, r); txtR(313, 192, r, Q_MG);
  txt(169, 206, "R DSK", Q_LBL);    fmtRate(s.dskR, r); txtR(313, 206, r, TXT);
  txt(169, 218, "W DSK", Q_LBL);    fmtRate(s.dskW, r); txtR(313, 218, r, Q_AMB);

  footer(off, Q_CY, Q_MG, Q_DIMV);
  if (off) for (int yy = 16; yy < H; yy += 2) cv->drawFastHLine(0, yy, W, BG);
}

void quantumHeader(bool off, bool blink) {
  char t[16];
  chromaSmall(4, 3, "QUANTUM//CORE", Q_CY);
  if (everGot) txt(90, 3, s.host, Q_LBL);
  if (off && everGot) { if (blink) txtR(316, 3, "!! LINK LOST", HOT); }
  else if (everGot) {
    strcpy(t, s.clock);
    if (!blink) for (char *p = t; *p; p++) if (*p == ':') *p = ' ';
    chromaSmall(316 - strlen(t) * 6, 3, t, TXT);
  }
  int sx = (millis() / 6) % (W + 60) - 60;
  cv->drawFastHLine(max(0, sx), 14, 60 - max(0, -sx), Q_MG);
}

// ======================= theme 3 : Classic (the first card dashboard) =======================
namespace classic {
const uint16_t BG = 0x0000, CARD = 0x18E3, GRID = 0x2945, TXT = 0xFFFF, DIM = 0x8C71;
const uint16_t C_CPU = 0x2D7F, C_CPU_D = 0x112B, C_GPU = 0x7FE0, C_GPU_D = 0x2A00;
const uint16_t C_RAM = 0xFD20, C_VRAM = 0xF81F, C_DN = 0x07FF, C_UP = 0xFBE0, C_RD = 0xAFE5, C_WR = 0xFB2C;

uint16_t loadColor(int v) {                  // green -> yellow -> red
  if (v < 50) return ((v * 31 / 50) << 11) | 0x07E0;
  int g = 63 - (v - 50) * 63 / 50;
  return 0xF800 | (g << 5);
}
void textAt(int x, int y, const char *t, uint16_t c, uint8_t size = 1) {
  cv->setFont(); cv->setTextSize(size); cv->setTextColor(c); cv->setCursor(x, y); cv->print(t);
}
void textRight(int xr, int y, const char *t, uint16_t c, uint8_t size = 1) {
  textAt(xr - (int)strlen(t) * 6 * size, y, t, c, size);
}
void bigPercent(int x, int y, float v, uint16_t c) {
  char t[8];
  sprintf(t, "%d", (int)(v + 0.5f));
  cv->setFont(&FreeSansBold18pt7b); cv->setTextSize(1); cv->setTextColor(c);
  cv->setCursor(x, y); cv->print(t);
  int cx = cv->getCursorX();
  cv->setFont(&FreeSansBold9pt7b); cv->setCursor(cx + 2, y); cv->print("%");
  cv->setFont();
}
void graph(int x, int y, int w, int h, const uint8_t *hist, uint16_t c, uint16_t cd) {
  cv->fillRect(x, y, w, h, BG);
  for (int g = 1; g < 4; g++) {
    int gy = y + h - h * g / 4;
    for (int gx = x; gx < x + w; gx += 4) cv->drawPixel(gx, gy, GRID);
  }
  for (int i = HIST - hN; i < HIST; i++) {
    int col = x + w - (HIST - i) * 2;
    if (col < x) continue;
    int hh = hist[i] * (h - 1) / 100;
    if (hh > 0) cv->fillRect(col, y + h - hh, 2, hh, cd);
    cv->drawFastHLine(col, y + h - 1 - hh, 2, c);
  }
}
void bar(int x, int y, int w, int h, float frac, uint16_t c) {
  frac = constrain(frac, 0.0f, 1.0f);
  cv->fillRoundRect(x, y, w, h, 3, BG);
  int fw = (int)(w * frac + 0.5f);
  if (fw > 0) cv->fillRoundRect(x, y, fw, h, 3, c);
}
void card(int x, int y, int w, int h) { cv->fillRoundRect(x, y, w, h, 6, CARD); }

void draw() {
  cv->fillScreen(BG);
  char t[40], r[20];
  bool off = stale();
  textAt(6, 5, everGot ? s.host : "PC MONITOR", DIM);
  if (off) textRight(314, 5, everGot ? "PC OFFLINE" : "WAITING FOR PC", 0xF9E7);
  else { textRight(314, 5, s.clock, TXT); cv->fillCircle(314 - strlen(s.clock) * 6 - 8, 8, 3, 0x07E0); }

  if (!everGot) {
    textAt(20, 80, "Run on the PC:", TXT, 2);
    textAt(20, 108, "python pc_monitor.py", C_DN, 2);
    sprintf(t, "UDP port %u", PORT);
    textAt(20, 140, t, DIM, 1);
    if (WiFi.status() == WL_CONNECTED) { sprintf(t, "ESP32 IP %s", WiFi.localIP().toString().c_str()); textAt(20, 154, t, DIM, 1); }
    return;
  }

  // CPU card
  int x = 4, y = 20;
  card(x, y, 154, 108);
  textAt(x + 7, y + 6, "CPU", C_CPU);
  if (s.ghz > 0) { sprintf(t, "%.2f GHz", s.ghz); textRight(x + 148, y + 6, t, DIM); }
  bigPercent(x + 6, y + 46, s.cpu, TXT);
  if (s.ncores > 0) {
    int ax = x + 86, aw = 62, ay = y + 18, ah = 30;
    int n = min(s.ncores, aw);
    int bw = aw / n, gap = bw >= 3 ? 1 : 0;
    int ox = ax + (aw - bw * n) / 2;
    for (int i = 0; i < n; i++) {
      int bh = s.core[i] * ah / 100;
      cv->fillRect(ox + i * bw, ay, bw - gap, ah, BG);
      if (bh > 0) cv->fillRect(ox + i * bw, ay + ah - bh, bw - gap, bh, loadColor(s.core[i]));
    }
  }
  graph(x + 4, y + 56, 146, 48, hCpu, C_CPU, C_CPU_D);

  // GPU card
  x = 162;
  card(x, y, 154, 108);
  textAt(x + 7, y + 6, "GPU", C_GPU);
  textRight(x + 148, y + 6, s.gpuName, DIM);
  bigPercent(x + 6, y + 46, s.gpu, TXT);
  sprintf(t, "%d\xF8" "C", (int)(s.gtemp + 0.5f));
  textRight(x + 148, y + 20, t, loadColor(constrain((int)((s.gtemp - 30) * 2), 0, 100)));
  sprintf(t, "%d W", (int)(s.gpow + 0.5f));  textRight(x + 148, y + 31, t, TXT);
  sprintf(t, "%d MHz", (int)(s.gclk + 0.5f)); textRight(x + 148, y + 42, t, DIM);
  graph(x + 4, y + 56, 146, 48, hGpu, C_GPU, C_GPU_D);

  // RAM / VRAM
  y = 132; x = 4;
  card(x, y, 154, 44);
  textAt(x + 7, y + 6, "RAM", C_RAM);
  sprintf(t, "%.1f/%.0f GB", s.ramU, s.ramT); textRight(x + 148, y + 6, t, DIM);
  float f = s.ramT > 0 ? s.ramU / s.ramT : 0;
  sprintf(t, "%d%%", (int)(f * 100 + 0.5f)); textAt(x + 7, y + 21, t, TXT, 2);
  bar(x + 58, y + 22, 90, 14, f, C_RAM);
  x = 162;
  card(x, y, 154, 44);
  textAt(x + 7, y + 6, "VRAM", C_VRAM);
  sprintf(t, "%.1f/%.0f GB", s.vramU / 1024, s.vramT / 1024); textRight(x + 148, y + 6, t, DIM);
  f = s.vramT > 0 ? s.vramU / s.vramT : 0;
  sprintf(t, "%d%%", (int)(f * 100 + 0.5f)); textAt(x + 7, y + 21, t, TXT, 2);
  bar(x + 58, y + 22, 90, 14, f, C_VRAM);

  // network / disk
  y = 180; x = 4;
  card(x, y, 154, 56);
  textAt(x + 7, y + 6, "NETWORK", DIM);
  fmtBits(s.netD, r); sprintf(t, "\x19 %s", r); textAt(x + 7, y + 18, t, C_DN, 2);
  fmtBits(s.netU, r); sprintf(t, "\x18 %s", r); textAt(x + 7, y + 37, t, C_UP, 2);
  x = 162;
  card(x, y, 154, 56);
  textAt(x + 7, y + 6, "DISK", DIM);
  fmtRate(s.dskR, r); sprintf(t, "R %s", r); textAt(x + 7, y + 18, t, C_RD, 2);
  fmtRate(s.dskW, r); sprintf(t, "W %s", r); textAt(x + 7, y + 37, t, C_WR, 2);

  if (off) for (int yy = 20; yy < H; yy += 2) cv->drawFastHLine(0, yy, W, BG);
}
}  // namespace classic

// ======================= theme 4 : Neon (first futuristic HUD) =======================
namespace neon {
// neon palette (RGB565)
const uint16_t BG = 0x0000, DOTS = 0x0882, FRAME = 0x0A69, LBL = 0x3D3B, TXT = 0xDFFF, DARK = 0x0904;
const uint16_t CYAN = 0x07FF, BLUE = 0x041F, MAG = 0xF81F, PURP = 0x781F, HOT = 0xF8A4, AMB = 0xFD20;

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


void draw() {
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

  if (!everGot) { waiting(spin); return; }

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
  txt(167, by + 16, "\x19", CYAN);  fmtBits(s.netD, r); boldR(311, by + 22, r, CYAN);
  txt(167, by + 30, "\x18", MAG);   fmtBits(s.netU, r); boldR(311, by + 36, r, MAG);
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
}

}  // namespace neon

// ======================= frame =======================
void render(LCD9 &lcd) {
  lastFrame = millis();
  if (!cv) {
    cv = new GFXcanvas16(W, H);              // 2 x 150 KB, in PSRAM
    bgLayer = new GFXcanvas16(W, H);
    if (!cv || !cv->getBuffer() || !bgLayer || !bgLayer->getBuffer()) {
      Serial.println("monitor: no memory for canvas"); return;
    }
    cv->cp437(true); bgLayer->cp437(true);
  }
  if (builtTheme != theme && theme <= 2) {
    if (theme == 2) { if (!qnv) qInit(); buildQuantumBg(); }
    else if (theme == 1) buildReactorBg(); else buildBackground();
    builtTheme = theme;
  }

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

  if (theme == 3 || theme == 4) {             // older designs draw the whole frame themselves
    if (theme == 3) classic::draw(); else neon::draw();
    introReveal();
    lcd.pushImage(0, 0, W, H, cv->getBuffer());
    return;
  }

  memcpy(cv->getBuffer(), bgLayer->getBuffer(), W * H * 2);
  if (theme == 2) quantumHeader(off, blink); else if (theme == 1) reactorHeader(off, blink); else hudHeader(off, blink);

  if (!everGot) {
    waiting(spin);
    // (no scan sweep line on the HUD theme)
  } else if (theme == 2) renderQuantum(spin, off);
  else if (theme == 1) renderReactor(spin, off);
  else renderHud(spin, off, blink);

  introReveal();
  lcd.pushImage(0, 0, W, H, cv->getBuffer());
}

}  // namespace mon
