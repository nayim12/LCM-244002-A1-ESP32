// LCD9.h : fast driver for the LCM-244002-A1 (ST7789-compatible, 240x320,
// 3-wire 9-bit SPI) on ESP32 hardware SPI with DMA, on top of Adafruit_GFX.
//
// 3-wire SPI = every byte is sent as 9 bits: [D/C][b7..b0], D/C 0 = command,
// 1 = data. The ESP32 SPI peripheral can send any number of bits, so bytes
// are packed into a 9-bit bit stream and sent in large DMA transactions.
// 8 pixels (16 bytes) = 144 bits = exactly 18 bytes, so fills are pre-packed.
#pragma once
#include <Arduino.h>
#include <Adafruit_GFX.h>
#include "driver/spi_master.h"
#include "esp_heap_caps.h"

class LCD9 : public Adafruit_GFX {
public:
  static const int16_t NATIVE_W = 240, NATIVE_H = 320;

  LCD9(int sck, int sda, int cs, int rst, uint32_t hz = 20000000)
    : Adafruit_GFX(NATIVE_W, NATIVE_H), _sck(sck), _sda(sda), _cs(cs), _rst(rst), _hz(hz) {}

  bool begin() {
    pinMode(_cs, OUTPUT); digitalWrite(_cs, HIGH);
    if (_rst >= 0) {
      pinMode(_rst, OUTPUT);
      digitalWrite(_rst, HIGH); delay(5);
      digitalWrite(_rst, LOW);  delay(20);
      digitalWrite(_rst, HIGH); delay(150);
    }
    _bufs[0] = (uint8_t *)heap_caps_malloc(BUF_BYTES, MALLOC_CAP_DMA);
    _bufs[1] = (uint8_t *)heap_caps_malloc(BUF_BYTES, MALLOC_CAP_DMA);
    if (!_bufs[0] || !_bufs[1]) return false;
    _buf = _bufs[0];

    spi_bus_config_t bus = {};
    bus.mosi_io_num = _sda;
    bus.miso_io_num = -1;
    bus.sclk_io_num = _sck;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = BUF_BYTES;
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;

    spi_device_interface_config_t dev = {};
    dev.mode = 0;
    dev.clock_speed_hz = (int)_hz;
    dev.spics_io_num = -1;          // CS handled by hand so it stays low across chunks
    dev.queue_size = 2;
    if (spi_bus_add_device(SPI2_HOST, &dev, &_spi) != ESP_OK) return false;
    int khz = 0;                                    // real clock the hardware picked
    if (spi_device_get_actual_freq(_spi, &khz) == ESP_OK && khz > 0) _hz = (uint32_t)khz * 1000;

    cmd(0x01); delay(120);          // software reset
    cmd(0x11); delay(120);          // sleep out
    cmd1(0x3A, 0x55);               // 16-bit RGB565
    cmd1(0x36, 0x00);               // MADCTL, portrait
    cmd(0x20);                      // inversion off (colours are correct without it)
    cmd(0x13);                      // normal mode
    cmd1(0x35, 0x00);               // TE on (pad 8), harmless if unused
    cmd(0x29); delay(20);           // display on
    setRotation(0);
    return true;
  }

  // ---- Adafruit_GFX overrides ----
  // Extra quarter-turns added to every rotation, done in the panel (MADCTL), so every
  // screen and the video stream follow. 2 = flipped 180 degrees. Set before begin().
  uint8_t turn = 0;
  void setRotation(uint8_t r) override {
    Adafruit_GFX::setRotation(r);
    static const uint8_t mad[4] = {0x00, 0x60, 0xC0, 0xA0};
    cmd1(0x36, mad[(rotation + turn) & 3]);
  }
  void drawPixel(int16_t x, int16_t y, uint16_t c) override {
    if (x < 0 || y < 0 || x >= _width || y >= _height) return;
    setWindow(x, y, x, y);
    uint8_t d[2] = {(uint8_t)(c >> 8), (uint8_t)c};
    csLow(); sendBytes(&d[0], 2, true); csHigh();
  }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) override {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > _width)  w = _width - x;
    if (y + h > _height) h = _height - y;
    if (w <= 0 || h <= 0) return;
    setWindow(x, y, x + w - 1, y + h - 1);
    fillPixels((uint32_t)w * h, c);
  }
  void fillScreen(uint16_t c) override { fillRect(0, 0, _width, _height, c); }
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t c) override { fillRect(x, y, w, 1, c); }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t c) override { fillRect(x, y, 1, h, c); }

  // Push a block of RGB565 pixels (for images / sprites).
  void pushImage(int16_t x, int16_t y, int16_t w, int16_t h, const uint16_t *px) {
    if (w <= 0 || h <= 0) return;
    setWindow(x, y, x + w - 1, y + h - 1);
    csLow();
    uint32_t n = (uint32_t)w * h;
    resetPack();
    for (uint32_t i = 0; i < n; i++) { pack9(0x100 | (px[i] >> 8)); pack9(0x100 | (px[i] & 0xFF)); }
    flushPack(true);
    csHigh();
  }

  uint32_t spiHz() const { return _hz; }

  // ---- Streaming pixels (for full-screen animation, no frame buffer needed) ----
  // startPixels(window) -> pushPixel() exactly w*h times -> endPixels().
  // Uses two DMA buffers: one is sent while the CPU packs the next.
  void startPixels(int16_t x, int16_t y, int16_t w, int16_t h) {
    setWindow(x, y, x + w - 1, y + h - 1);
    resetPack();
    _streaming = true;
  }
  inline void pushPixel(uint16_t c) {
    // 18 bits at once: [1][hi8][1][lo8]
    _acc = (_acc << 18) | (0x20000u | ((uint32_t)(c >> 8) << 9) | 0x100u | (c & 0xFF));
    _nb += 18;
    while (_nb >= 8) { _buf[_pos++] = (uint8_t)(_acc >> (_nb - 8)); _nb -= 8; }
    if (_pos >= BUF_BYTES - 4) queueBuf();
  }
  void endPixels() {
    _streaming = false;
    flushPack(true);
    csHigh();
  }

  // ---- Whole-frame streaming: many windows in one CS frame, never waits ----
  // beginStream() -> (streamWindow() + pushPixel() ...) repeated -> endStream().
  // 3-wire SPI carries D/C in every word, so window commands can sit in the
  // middle of the data stream; DMA sends while the CPU keeps producing pixels.
  void beginStream() {
    waitPending();
    csLow();
    resetPack();
    _streaming = true;
  }
  void streamWindow(int16_t x, int16_t y, int16_t w, int16_t h) {
    int16_t x1 = x + w - 1, y1 = y + h - 1;
    pack9(0x2A);
    pack9(0x100 | (x >> 8)); pack9(0x100 | (x & 0xFF)); pack9(0x100 | (x1 >> 8)); pack9(0x100 | (x1 & 0xFF));
    pack9(0x2B);
    pack9(0x100 | (y >> 8)); pack9(0x100 | (y & 0xFF)); pack9(0x100 | (y1 >> 8)); pack9(0x100 | (y1 & 0xFF));
    pack9(0x2C);
  }
  void endStream() {
    _streaming = false;
    flushPack(true);
    csHigh();
  }

  // Change the SPI clock at run time.
  bool setSpeed(uint32_t hz) {
    waitPending();
    if (_spi) { spi_bus_remove_device(_spi); _spi = nullptr; }
    spi_device_interface_config_t dev = {};
    dev.mode = 0;
    dev.clock_speed_hz = (int)hz;
    dev.spics_io_num = -1;
    dev.queue_size = 2;
    if (spi_bus_add_device(SPI2_HOST, &dev, &_spi) != ESP_OK) return false;
    _hz = hz;
    int khz = 0;                                    // real clock the hardware picked
    if (spi_device_get_actual_freq(_spi, &khz) == ESP_OK && khz > 0) _hz = (uint32_t)khz * 1000;
    return true;
  }

private:
  static const size_t BUF_BYTES = 18 * 512;   // 4096 pixels of pre-packed fill
  int _sck, _sda, _cs, _rst;
  uint32_t _hz;
  spi_device_handle_t _spi = nullptr;
  uint8_t *_buf = nullptr;
  uint8_t *_bufs[2] = {nullptr, nullptr};
  int _cur = 0;
  bool _streaming = false, _pending = false;
  spi_transaction_t _qt[2];

  // bit packer
  uint32_t _acc = 0; int _nb = 0; size_t _pos = 0;

  inline void csLow()  { digitalWrite(_cs, LOW); }
  inline void csHigh() { digitalWrite(_cs, HIGH); }

  void waitPending() {
    if (_pending) {
      spi_transaction_t *r;
      spi_device_get_trans_result(_spi, &r, portMAX_DELAY);
      _pending = false;
    }
  }
  // Queue the current buffer (whole bytes) and switch to the other one.
  void queueBuf() {
    waitPending();
    spi_transaction_t &t = _qt[_cur];
    memset(&t, 0, sizeof(t));
    t.length = _pos * 8;
    t.tx_buffer = _buf;
    spi_device_queue_trans(_spi, &t, portMAX_DELAY);
    _pending = true;
    _cur ^= 1;
    _buf = _bufs[_cur];
    _pos = 0;
  }

  void xmit(const uint8_t *data, size_t bits) {
    waitPending();
    if (!bits) return;
    spi_transaction_t t = {};
    t.length = bits;
    t.tx_buffer = data;
    spi_device_polling_transmit(_spi, &t);
  }

  void resetPack() { _acc = 0; _nb = 0; _pos = 0; }
  inline void pack9(uint16_t w) {
    _acc = (_acc << 9) | (w & 0x1FF);
    _nb += 9;
    while (_nb >= 8) { _buf[_pos++] = (uint8_t)(_acc >> (_nb - 8)); _nb -= 8; }
    if (_pos >= BUF_BYTES - 4) {      // flush on a whole-byte boundary
      if (_streaming) queueBuf();
      else { xmit(_buf, _pos * 8); _pos = 0; }
    }
  }
  // pad=true: this is the end of a CS frame, so append NOP commands (0x00, D/C=0)
  // until the bit count is a whole number of bytes. The ESP32-S3 SPI/DMA garbles
  // non-byte-aligned transfers (8n+1 bits is refused outright).
  void flushPack(bool pad = false) {
    if (pad) { while ((_pos * 8 + _nb) & 7) pack9(0x000); }
    else if (((_pos * 8 + _nb) & 7) == 1) pack9(0x000);
    size_t bits = _pos * 8;
    if (_nb) { _buf[_pos++] = (uint8_t)(_acc << (8 - _nb)); bits += _nb; }
    xmit(_buf, bits);
    resetPack();
  }

  void sendBytes(const uint8_t *b, size_t n, bool dc) {
    resetPack();
    for (size_t i = 0; i < n; i++) pack9((dc ? 0x100 : 0) | b[i]);
    flushPack(true);
  }
  void cmd(uint8_t c) { csLow(); sendBytes(&c, 1, false); csHigh(); }
  void cmd1(uint8_t c, uint8_t d) {
    csLow(); resetPack(); pack9(c); pack9(0x100 | d); flushPack(true); csHigh();
  }
  void setWindow(int16_t x0, int16_t y0, int16_t x1, int16_t y1) {
    csLow(); resetPack();
    pack9(0x2A);
    pack9(0x100 | (x0 >> 8)); pack9(0x100 | (x0 & 0xFF)); pack9(0x100 | (x1 >> 8)); pack9(0x100 | (x1 & 0xFF));
    pack9(0x2B);
    pack9(0x100 | (y0 >> 8)); pack9(0x100 | (y0 & 0xFF)); pack9(0x100 | (y1 >> 8)); pack9(0x100 | (y1 & 0xFF));
    pack9(0x2C);                    // memory write; pixel data follows
    flushPack();
    // CS stays low: pixel data must follow in the same CS frame
  }

  // Send n pixels of colour c (window already set, CS low).
  void fillPixels(uint32_t n, uint16_t c) {
    // Build one 8-pixel block (18 bytes) and replicate it across the buffer.
    resetPack();
    for (int i = 0; i < 8; i++) { pack9(0x100 | (c >> 8)); pack9(0x100 | (c & 0xFF)); }
    // _pos is now 18, _nb is 0
    for (size_t off = 18; off < BUF_BYTES; off += 18) memcpy(_buf + off, _buf, 18);
    const uint32_t perChunk = (BUF_BYTES / 18) * 8;   // pixels per full buffer
    while (n >= perChunk) { xmit(_buf, BUF_BYTES * 8); n -= perChunk; }
    uint32_t n4 = n & ~3u;                              // 4 px = 72 bits = 9 bytes
    if (n4) xmit(_buf, n4 * 18);
    uint32_t r = n - n4;                                // 0-3 px left: pack + NOP pad
    resetPack();
    for (uint32_t i = 0; i < r; i++) { pack9(0x100 | (c >> 8)); pack9(0x100 | (c & 0xFF)); }
    if (r) flushPack(true);
    csHigh();
    resetPack();
  }
};
