// video.h : play a JPEG frame stream sent over WiFi (TCP port 5000).
// Protocol: for each frame the PC sends [uint32 length, little-endian][JPEG bytes];
// the ESP32 decodes it, draws it centred in landscape (320x240) and replies 'K'.
// Sender: video/stream_video.py on the PC.
#pragma once
#include <WiFi.h>
#include <JPEGDEC.h>
#include "LCD9.h"

namespace video {

const uint16_t PORT = 5000;
const size_t MAX_JPEG = 48 * 1024;

WiFiServer server(PORT);
WiFiClient client;
JPEGDEC jpeg;
uint8_t *bufs[2] = {nullptr, nullptr};
uint32_t lens[2] = {0, 0};
QueueHandle_t freeQ, fullQ;
volatile bool rxRun = false;
LCD9 *lcd = nullptr;
int offX = 0, offY = 0, imgH = 0;
uint32_t frames = 0, bytes = 0, usRead = 0, usDecode = 0;

int drawBlock(JPEGDRAW *p) {
  int h = p->iHeight;
  if (p->y + h > imgH) h = imgH - p->y;        // last MCU row may run past the image
  if (h <= 0) return 1;
  lcd->streamWindow(offX + p->x, offY + p->y, p->iWidth, h);
  const uint16_t *px = p->pPixels;
  for (int i = 0, n = p->iWidth * h; i < n; i++) lcd->pushPixel(px[i]);
  return 1;
}

// Read exactly n bytes, waiting up to 3 s without progress.
bool readAll(uint8_t *dst, size_t n) {
  uint32_t t0 = millis();
  size_t got = 0;
  while (got < n) {
    if (!rxRun) return false;
    int a = client.available();
    if (a > 0) {
      int r = client.read(dst + got, min((size_t)a, n - got));
      if (r > 0) { got += r; t0 = millis(); continue; }
    }
    if (!client.connected() || millis() - t0 > 3000) return false;
    vTaskDelay(1);
  }
  return true;
}

// Core-0 task: receive frames into whichever buffer is free, ack each at once.
void rxTask(void *) {
  for (;;) {
    if (!rxRun) { vTaskDelay(10); continue; }
    int i;
    if (xQueueReceive(freeQ, &i, pdMS_TO_TICKS(100)) != pdTRUE) continue;
    uint32_t t0 = micros(), len = 0;
    bool ok = readAll((uint8_t *)&len, 4) && len > 0 && len <= MAX_JPEG && readAll(bufs[i], len);
    if (!ok) {
      xQueueSend(freeQ, &i, 0);
      if (rxRun) Serial.println("video: stream ended");
      rxRun = false;
      client.stop();
      continue;
    }
    lens[i] = len;
    usRead += micros() - t0;
    client.write('K');
    xQueueSend(fullQ, &i, portMAX_DELAY);
  }
}

void begin(LCD9 &t) {
  lcd = &t;
  for (int i = 0; i < 2; i++) bufs[i] = (uint8_t *)malloc(MAX_JPEG);
  freeQ = xQueueCreate(2, sizeof(int));
  fullQ = xQueueCreate(2, sizeof(int));
  for (int i = 0; i < 2; i++) xQueueSend(freeQ, &i, 0);
  server.begin();
  server.setNoDelay(true);
  // Receiver runs on core 0 (next to the WiFi stack); decoding stays on core 1.
  xTaskCreatePinnedToCore(rxTask, "vidrx", 4096, nullptr, 2, nullptr, 0);
}

// Returns true when a new sender just connected.
bool poll() {
  if (rxRun || uxQueueMessagesWaiting(fullQ)) return false;
  WiFiClient c = server.accept();
  if (!c) return false;
  client = c;
  client.setNoDelay(true);
  frames = bytes = 0;
  rxRun = true;
  return true;
}

bool active() { return rxRun || uxQueueMessagesWaiting(fullQ) > 0; }
void stop() {
  rxRun = false;
  int i;
  while (xQueueReceive(fullQ, &i, 0) == pdTRUE) xQueueSend(freeQ, &i, 0);
}

// Decode one JPEG and draw it centred (real size, no scaling).
void decodeDraw(uint8_t *data, uint32_t len) {
  uint32_t t1 = micros();
  if (jpeg.openRAM(data, len, drawBlock)) {
    jpeg.setPixelType(RGB565_LITTLE_ENDIAN);
    imgH = jpeg.getHeight();
    offX = (lcd->width() - jpeg.getWidth()) / 2;  if (offX < 0) offX = 0;
    offY = (lcd->height() - imgH) / 2;           if (offY < 0) offY = 0;
    lcd->beginStream();
    jpeg.decode(0, 0, 0);
    lcd->endStream();
    jpeg.close();
  }
  usDecode += micros() - t1;
  frames++; bytes += len;
}

// Decode and draw one received (streamed) frame if one is ready.
bool step() {
  int i;
  if (xQueueReceive(fullQ, &i, 0) != pdTRUE) return false;
  decodeDraw(bufs[i], lens[i]);
  xQueueSend(freeQ, &i, 0);
  return true;
}

// ================= PSRAM clip: upload once (TCP 5001), then play locally =================
// Upload protocol: "VID1", uint32 count, uint32 fps*100, then count x [uint32 len][JPEG].
// The ESP32 answers "OK <frames> <bytes>\n" when everything is stored.
WiFiServer upServer(5001);
uint8_t **clip = nullptr;
uint32_t *clipLen = nullptr;
uint32_t clipCount = 0, clipFps100 = 3000, clipBytes = 0;
uint32_t playIdx = 0, playStart = 0, shown = 0, skipped = 0;

void freeClip() {
  if (clip) { for (uint32_t i = 0; i < clipCount; i++) free(clip[i]); free(clip); clip = nullptr; }
  if (clipLen) { free(clipLen); clipLen = nullptr; }
  clipCount = clipBytes = 0;
}

void beginUpload() { upServer.begin(); }

// Read exactly n bytes from c, waiting up to 3 s without progress.
bool readFrom(WiFiClient &c, uint8_t *dst, size_t n) {
  uint32_t t0 = millis();
  size_t got = 0;
  while (got < n) {
    int a = c.available();
    if (a > 0) {
      int r = c.read(dst + got, min((size_t)a, n - got));
      if (r > 0) { got += r; t0 = millis(); continue; }
    }
    if (!c.connected() || millis() - t0 > 3000) return false;
    delay(1);
  }
  return true;
}

// Blocking upload from the PC. Returns true when a complete clip is in PSRAM.
bool pollUpload() {
  WiFiClient c = upServer.accept();
  if (!c) return false;
  c.setNoDelay(true);
  char magic[4]; uint32_t n = 0, fps = 0;
  bool ok = readFrom(c, (uint8_t *)magic, 4) && memcmp(magic, "VID1", 4) == 0 &&
            readFrom(c, (uint8_t *)&n, 4) && readFrom(c, (uint8_t *)&fps, 4) && n > 0 && n < 5000;
  if (ok) {
    freeClip();
    clip = (uint8_t **)ps_malloc(n * sizeof(uint8_t *));
    clipLen = (uint32_t *)ps_malloc(n * sizeof(uint32_t));
    ok = clip && clipLen;
    if (ok) memset(clip, 0, n * sizeof(uint8_t *));
    Serial.printf("psram: receiving %lu frames, PSRAM free %lu KB\n", (unsigned long)n, (unsigned long)(ESP.getFreePsram() / 1024));
    uint32_t t0 = millis();
    for (uint32_t i = 0; ok && i < n; i++) {
      uint32_t len = 0;
      ok = readFrom(c, (uint8_t *)&len, 4) && len > 0 && len <= MAX_JPEG;
      if (!ok) break;
      clip[i] = (uint8_t *)ps_malloc(len);
      if (!clip[i]) { Serial.printf("psram: full at frame %lu\n", (unsigned long)i); ok = false; break; }
      ok = readFrom(c, clip[i], len);
      clipLen[i] = len; clipBytes += len; clipCount = i + 1;
    }
    if (ok) {
      clipFps100 = fps ? fps : 3000;
      Serial.printf("psram: stored %lu frames, %lu KB in %lu ms\n", (unsigned long)clipCount,
                    (unsigned long)(clipBytes / 1024), (unsigned long)(millis() - t0));
      c.printf("OK %lu %lu\n", (unsigned long)clipCount, (unsigned long)clipBytes);
    } else {
      Serial.println("psram: upload failed");
      c.print("FAIL\n");
      freeClip();
    }
  }
  c.stop();
  playIdx = shown = skipped = 0; playStart = millis();
  return ok;
}

// Real-time playback from PSRAM: show the frame that is due now, skip late ones.
void playStep() {
  if (!clipCount) return;
  uint32_t t = millis() - playStart;
  uint32_t due = (uint32_t)((uint64_t)t * clipFps100 / 100000);   // frame index for "now"
  if (due >= clipCount) {                                          // loop
    playStart = millis(); due = 0;
    Serial.printf("psram loop: shown %lu of %lu frames (target %.1f fps)\n", (unsigned long)shown,
                  (unsigned long)clipCount, clipFps100 / 100.0);
    shown = skipped = 0; playIdx = 0;
  }
  if (due < playIdx) return;                                       // early: wait
  skipped += due - playIdx;
  uint32_t len = clipLen[due];
  memcpy(bufs[0], clip[due], len);                                 // PSRAM -> internal RAM (faster decode)
  decodeDraw(bufs[0], len);
  shown++;
  playIdx = due + 1;
}

}  // namespace video
