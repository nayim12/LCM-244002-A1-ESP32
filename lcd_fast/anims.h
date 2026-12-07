// anims.h : full-screen animations for LCD9, streamed straight to the panel
// (no frame buffer). Each effect is computed at half resolution (120x160) and
// every pixel is sent as a 2x2 block, so a frame is one full 240x320 write.
#pragma once
#include "LCD9.h"

namespace anim {

const int HW = 120, HH = 160;          // half-resolution size

static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

static int8_t   sinT[256];
static uint16_t palRainbow[256], palFire[256], palTunnel[256];
static uint8_t  tAng[HW * HH], tDist[HW * HH];   // tunnel lookup tables
static uint8_t  fire[HW * (HH + 1)];             // fire heat map (+1 seed row)
static uint16_t row[HW];

static uint32_t rngState = 0x12345678;
static inline uint32_t rnd() { rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5; return rngState; }

static uint16_t hsv(uint8_t h, uint8_t s, uint8_t v) {
  uint8_t reg = h / 43, rem = (h - reg * 43) * 6;
  uint8_t p = (v * (255 - s)) >> 8, q = (v * (255 - ((s * rem) >> 8))) >> 8,
          t = (v * (255 - ((s * (255 - rem)) >> 8))) >> 8;
  switch (reg) {
    case 0: return rgb(v, t, p); case 1: return rgb(q, v, p); case 2: return rgb(p, v, t);
    case 3: return rgb(p, q, v); case 4: return rgb(t, p, v); default: return rgb(v, p, q);
  }
}

void init() {
  for (int i = 0; i < 256; i++) {
    sinT[i] = (int8_t)(127 * sinf(i * 2 * PI / 256));
    palRainbow[i] = hsv(i, 255, 255);
    // fire: black -> red -> orange -> yellow -> white
    uint8_t r = i < 85 ? i * 3 : 255;
    uint8_t g = i < 85 ? 0 : (i < 170 ? (i - 85) * 3 : 255);
    uint8_t b = i < 170 ? 0 : (i - 170) * 3;
    palFire[i] = rgb(r, g, b);
    // tunnel: deep blue / purple / cyan bands
    palTunnel[i] = hsv(160 + (sinT[i] >> 2), 200, 80 + (uint8_t)((sinT[(i * 2) & 255] + 128) * 175 / 255));
  }
  for (int y = 0; y < HH; y++)
    for (int x = 0; x < HW; x++) {
      float dx = x - HW / 2 + 0.5f, dy = y - HH / 2 + 0.5f;
      float d = sqrtf(dx * dx + dy * dy);
      tAng[y * HW + x]  = (uint8_t)(int)(256 * (atan2f(dy, dx) / (2 * PI) + 0.5f));
      float td = 2048.0f / (d + 1); tDist[y * HW + x] = td > 255 ? 255 : (uint8_t)td;
    }
  memset(fire, 0, sizeof(fire));
}

// Send the current half-res row as two full-res rows (each pixel doubled).
static inline void emitRow(LCD9 &t) {
  for (int k = 0; k < 2; k++)
    for (int x = 0; x < HW; x++) { t.pushPixel(row[x]); t.pushPixel(row[x]); }
}

// 1. Plasma: four sine waves summed, rainbow palette.
void plasma(LCD9 &t, uint32_t f) {
  t.startPixels(0, 0, 240, 320);
  uint8_t a = f * 2, b = f * 3, c = f;
  for (int y = 0; y < HH; y++) {
    int sy = sinT[(uint8_t)(y * 3 + b)] + sinT[(uint8_t)(y * 2 - a)];
    for (int x = 0; x < HW; x++) {
      int v = sy + sinT[(uint8_t)(x * 4 + a)] + sinT[(uint8_t)((x + y) * 2 + c * 3)];
      row[x] = palRainbow[(uint8_t)((v >> 2) + f)];
    }
    emitRow(t);
  }
  t.endPixels();
}

// 2. Tunnel: flying into a twisting checkered tube.
void tunnel(LCD9 &t, uint32_t f) {
  t.startPixels(0, 0, 240, 320);
  uint8_t rot = f * 2, fly = f * 4;
  for (int y = 0; y < HH; y++) {
    const uint8_t *ang = &tAng[y * HW], *dst = &tDist[y * HW];
    for (int x = 0; x < HW; x++) {
      uint8_t u = ang[x] * 2 + rot, v = dst[x] + fly;
      uint8_t tex = (u ^ v);
      row[x] = (tex & 0x20) ? palTunnel[(uint8_t)(tex + f)] : palRainbow[(uint8_t)(v + f)];
      if (dst[x] == 255) row[x] = 0;                                // black hole at the far end
    }
    emitRow(t);
  }
  t.endPixels();
}

// 3. Fire: classic heat diffusion with random cooling.
void fireFx(LCD9 &t, uint32_t f) {
  // seed the bottom row
  for (int x = 0; x < HW; x++) fire[HH * HW + x] = (rnd() & 3) ? 255 : 160 + (rnd() & 63);
  // spread upward
  for (int y = 0; y < HH; y++)
    for (int x = 0; x < HW; x++) {
      uint32_t r = rnd();
      int sx = x + (int)(r & 3) - 1;
      if (sx < 0) sx = 0; else if (sx >= HW) sx = HW - 1;
      int below = fire[(y + 1) * HW + sx];
      int cool = (r >> 4) & 7;
      fire[y * HW + x] = below > cool ? below - cool : 0;
    }
  t.startPixels(0, 0, 240, 320);
  for (int y = 0; y < HH; y++) {
    for (int x = 0; x < HW; x++) row[x] = palFire[fire[y * HW + x]];
    emitRow(t);
  }
  t.endPixels();
  (void)f;
}

const char *NAMES[] = {"demo", "plasma", "tunnel", "fire", "cycle", "video", "psram", "monitor"};
const int COUNT = 3;   // number of animations (1..3)

void draw(LCD9 &t, int which, uint32_t f) {
  if (which == 1) plasma(t, f);
  else if (which == 2) tunnel(t, f);
  else fireFx(t, f);
}

}  // namespace anim
