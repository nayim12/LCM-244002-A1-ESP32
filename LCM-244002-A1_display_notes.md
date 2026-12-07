# LCM-244002-A1 / 24HS495-01: display notes

Gathered from the 4 photos and a web search (December 2026).
**No public datasheet was found for this exact part number.** Anything marked *(inferred)* is a best guess from the photos and from similar feature-phone panels. Check it with a multimeter before you power the panel.

## 1. What is printed on it

| Marking | Where | Meaning |
|---|---|---|
| `LCM-244002-A1` | FPC tail, back | Module part number. LCM = LCD module. "24" most likely means a 2.4" panel. A1 = revision. |
| `24HS495-01` | FPC tail, back | FPC / factory part number (the "HS" is probably the FPC maker's code) |
| `24.12` | FPC neck, back | Date code: **December 2024** |
| `1` … `14` | FPC tail, front | Pin 1 is on the **right** and pin 14 on the **left** when the glass faces you |
| Circled "R" stamp | FPC, front | Factory QC or RoHS stamp, not a part number |

## 2. Physical description

- **Type:** colour TFT LCD module for a feature phone (bar phone). It is the kind used in cheap 2G/4G phones that usually run on Spreadtrum/Unisoc SC6531E, T107, or MediaTek MT6261 chips.
- **Size:** 2.4" diagonal *(inferred from "244" and the panel proportions)*
- **Aspect ratio:** about 3:4, portrait
- **Resolution:** **240 × 320 (QVGA)** *(inferred; almost every 2.4" feature-phone panel is QVGA)*
- **Construction:** glass on a white plastic backlight frame. The back has a reflector sheet and two yellow double-sided tape strips for mounting. The driver IC is chip-on-glass (COG) under the black potting at the bottom edge of the glass.
- **Backlight:** white edge-lit LEDs. You can see the LED/light-guide strip just above the FPC exit on the back. There are typically 2–4 LEDs in parallel.
- **Connector:** 14-pin **solder-type** FPC. These are castellated pads with via holes, meant to be hand-soldered to the phone board. It is **not** a ZIF connector. Two alignment holes sit at the ends of the pad row.
- **Pad pitch:** about 0.8 mm *(inferred; measure it with calipers)*
- **FPC routing:** about 9–10 traces run straight up into the glass (the signal and power lines to the COG driver). Two wider traces branch off to the right along the glass edge. Those are most likely **LED+ / LED−** for the backlight.

## 3. Likely electrical interface *(inferred)*

With only 14 pins this cannot be an 8- or 16-bit parallel (8080) panel. It is almost certainly a **serial SPI** panel, the type used with Unisoc SC6531 and MT6261 chips:

- **Driver IC:** a common QVGA COG driver such as **GC9306, GC9305, ST7789V, ILI9341, or NV3029**. You can read the exact chip ID over SPI. ST7789 and ILI9341 use command `0x04`/`0xD3`, and GC9306 uses `0x04`.
- **Logic supply:** IOVCC is about 1.8 V on many phones and 2.8 V on others. VCI (analog supply) is about 2.8 V. **Do not use 5 V.**
- **Backlight:** about 3.0–3.2 V forward voltage, with roughly 15–20 mA per LED. Drive it from a current-limited source or through a resistor. With parallel LEDs, start at about 40–60 mA total.

### Typical 14-pin SPI feature-phone pinout (template only, unverified)

This is a common pattern, but the order varies from maker to maker. **Use it as a checklist of signals to find, not as fact.**

| Signal | Function |
|---|---|
| LED+ (A) | Backlight anode |
| LED− (K) | Backlight cathode (sometimes 2 pins: K1/K2) |
| GND | Ground (usually 2 pins) |
| VCI / VDD | 2.8 V analog supply |
| IOVCC | 1.8–2.8 V logic supply |
| RESET | Active-low reset |
| CS | Chip select |
| RS / DC (D/CX) | Command/data select |
| SCL / SCK | SPI clock |
| SDA | SPI data in (sometimes bidirectional) |
| SDA2 / SDO | Second data lane (Unisoc "2-data-lane SPI") or read-back |
| FMARK / TE | Tearing-effect output |
| ID | Panel ID (resistor to GND or VCC, so the phone can tell panel vendors apart) |

## 3b. Pad groups traced from the FPC photos (front side, pad 14 left → pad 1 right)

| Pads | What the copper shows | Likely role |
|---|---|---|
| 14, 13 | Run into the left hatched copper area | GND |
| 12 … 4 (9 pads) | Each has its own thin trace up the FPC neck to the glass | 2 supplies (VCI, IOVCC), LED+, and about 6 signals (CS, SCK, SDA, DC, RST, TE or ID) |
| 3, 2, 1 | Run into the right hatched copper area. A wide trace from that area goes up the neck and along the glass edge (backlight) | GND, and probably LED− (cathode) |

Not confirmed. Check with continuity mode: is 14 connected to 13, is 13 connected to 1/2/3, and are 1/2/3 connected to each other? If the right group is **not** connected to the left group, the right group is the LED cathode.

## 3c. Measured on the bench (7 Dec 2026)

- **Backlight confirmed:** **pad 11 = LED+ (anode)**. The cathode, LED−, is in the group **pads 12/13/14**, which are wired together on GPIO10.
  - Turned on with GPIO4 (pad 11) HIGH and GPIO10 (pads 12–14) LOW, at 3.3 V directly from the GPIO pins. So the LEDs are in parallel, not in series.
  - Pads 1,2 to pads 12–14 at 3.3 V, in either direction: no light.
- **Wiring as soldered (from the photo):** pad 1 has no wire. Pad 2 → GPIO11. Pads 12, 13 and 14 are joined by one solder blob onto a single wire (GPIO10). Pads 3–11 each have their own wire.
  - So every earlier "pads 1,2" result was really **pad 2 alone**.
- On the FPC, pad 1 (and probably pad 2) runs into the large hatched copper area on the right, which is typically GND.
- Probe scans with pad 2 HIGH, pads 12–14 LOW and the backlight on found no ID answer (scanned on pad SDA and on all pads at once).
- Pads 12–14 most likely hold LED− plus GND. Pads 1,2 are then good candidates for the supplies (VCI/IOVCC). This is still unconfirmed.

## 3f. FULL PINOUT (measured 7 Dec 2026)

| Pad | Signal | How it was found |
|---|---|---|
| 1 | NC | No diode to anything |
| 2 | **GND** | Diode map |
| 3 | **CS** (chip select, active low) | TE scan, combo 124 |
| 4 | Unused: not an output (floats during every read), and driving it does nothing. Most likely the D/CX pin, which is ignored in 3-wire mode. GPIO8 is free. | pad4_test, 7 Dec 2026 |
| 5 | **SCL / SCK** (SPI clock) | TE scan |
| 6 | **SDA** (SPI data in) | TE scan |
| 7 | **RESET** (active low) | Pulsing it stops TE |
| 8 | **TE / FMARK** (output, about 60 Hz once TE is enabled with 0x35) | Pulses once the panel is awake |
| 9 | **IOVCC** (3.3 V) | Diode map |
| 10 | **VCI** (3.3 V) | Diode map |
| 11 | **LED+** (backlight anode) | Lights at 3.3 V |
| 12–14 | **LED−** (backlight cathodes) | |

- **Interface:** **3-wire 9-bit SPI**. The first bit of each 9-bit word is D/C (0 = command, 1 = data), followed by 8 bits MSB-first, latched on the SCL rising edge.
- **Controller: ST7789V, confirmed by reading it back (pad4_test, 7 Dec 2026).** RDID1/2/3 (0xDA/0xDB/0xDC) = **0x85 0x85 0x52**. RDDPM (0x0A) = 0x08 after reset and **0x9C** after sleep-out + display-on. The panel is **readable**: data comes back on **SDA (pad 6)**, which is bidirectional. Release SDA to input after the 9-bit command; 24/32-bit reads need one dummy clock. The earlier "write-only" conclusion was wrong; it came from the wrong power wiring at the time.
- **Command set:** ST7789/GC9306-compatible: 0x01, 0x11, 0x3A=0x55, 0x29, 0x2A/0x2B/0x2C, 0x35.
- **Confirmed visually:** the full-screen fills and the combo-124 stripe pattern (red | 0 | 11111 | 00 | blue) displayed correctly. Colours are right **without** inversion (no 0x21 needed); MADCTL 0x36 = 0x00 gives portrait.
- **Clock speed:** works with bit-banging at about 250 kHz. A much faster bit-bang (around 25 ns pulses) did not work.

### Fast driver (working, confirmed on screen 7 Dec 2026)
- **Files:** `lcd_fast/LCD9.h` (driver class, built on Adafruit_GFX) and `lcd_fast/lcd_fast.ino` (demo).
- **How it works:** ESP32-S3 hardware SPI (SPI2_HOST) with DMA. 9-bit words are packed into a bit stream, and CS is driven by hand.
- **Usage:**

  ```cpp
  LCD9 tft(18 /*SCK*/, 17 /*SDA*/, 9 /*CS*/, 15 /*RST*/, 40000000);
  tft.begin();
  ```

  After that, every Adafruit_GFX call works, plus `pushImage()` and `setSpeed(hz)`.
- **Speed at 40 MHz (default, confirmed clean):** a full-screen fill takes about 35 ms, and full-screen animations run at about 25–27 fps. At 20 MHz the figures are about 70 ms and 14 fps; at 10 MHz, about 139 ms. The ESP32-S3 SPI clock can only be 80 MHz divided by a whole number (80, 40, 26.7, 20 ...). Asking for 60 MHz gives a real 40 MHz.
- **Gotcha 1:** the ESP32-S3 SPI refuses lengths of 8n+1 bits (for example a single 9-bit command). It also garbles DMA transfers that don't end on a byte boundary. The driver therefore pads the end of every CS frame with NOP commands (0x00) up to a whole byte.
- **Gotcha 2:** the glitches first seen at 20 MHz were caused by the unpadded frames, not by the wiring. Once frames were padded, 20 MHz was confirmed clean on screen. Send `m<MHz>` over serial to try other speeds.
- **Animations:** `startPixels()` / `pushPixel()` / `endPixels()` stream pixels with two DMA buffers (no frame buffer needed). The plasma, tunnel and fire effects are in `lcd_fast/anims.h`. The web page at the ESP32's IP (WiFi set in `lcd_fast/wifi_secrets.h`) has buttons for MHz and for the animation.
- **Video (confirmed on screen):** `lcd_fast/video.h` plays a JPEG stream sent over TCP port 5000. It decodes with the JPEGDEC library and draws in landscape (setRotation(1) = MADCTL 0x60, orientation confirmed correct). A core-0 task receives each frame into one of two buffers while core 1 decodes the other. The whole frame goes out in one CS frame, with the window commands inline in the stream. A 320x180 clip at 30 fps plays at about 17 fps; JPEG decoding (about 55 ms per frame) is the limit. Sender: `python video/stream_video.py <IP> <video file or folder of .jpg>`.
- **Library compatibility:**
  - Adafruit_ST7789 and TFT_eSPI can't drive this panel, because they need a DC pin.
  - Arduino_GFX with `Arduino_ESP32SPI(GFX_NOT_DEFINED, ...)` + `Arduino_ST7789` was tested and showed nothing on the S3.

## 3e. Power pins MEASURED with diode_map (7 Dec 2026)

This is an ESD-diode matrix: each pad is held LOW in turn while the others are read through a weak pull-up.

| Pad | Evidence | Role |
|---|---|---|
| 1 | No diode to any pad | NC |
| 2 | Pulled LOW by every pad 3–10 | **GND** |
| 3–7 | Diodes to pad 2 and pad 9; float when powered | Control inputs: CS, SCK, SDA, DC/RS, RESET (order unknown) |
| 8 | Diodes to pad 2 and pad 9; driven LOW by the panel when powered | Output, probably TE/FMARK (or SDO/ID) |
| 9 | Pulls pads 3–8 LOW | **IOVCC** (logic supply) |
| 10 | Diode to GND only | **VCI** (analog supply) |
| 11 | Backlight lights with 11 HIGH, 12–14 LOW | **LED+** |
| 12–14 | No diode to the driver | **LED−** |

Earlier "no response" results were caused by wrong power: pad 2 driven HIGH, or pad 9 held LOW.

## 3d. Closest published pinout found online

From the datasheet of a ZJH (Shenzhen Zheng Jing Hao) 2.4" 240×320 module. It has a 14-pin solder FPC, an ST7789V driver on the glass (COG), 4-wire SPI, and 4 white LEDs in parallel (3.1 V, 60 mA total):

| Pin | Signal | Note |
|---|---|---|
| 1 | GND | |
| 2 | RESET | Active low |
| 3 | SCL | SPI clock |
| 4 | RS (D/C) | Data/command select |
| 5 | CSX | Chip select, active low |
| 6 | SDA | SPI data in, latched on SCL rising edge |
| 7 | SDO | SPI data out (leave open if unused) |
| 8 | GND | |
| 9 | VDD | 2.8–3.3 V. VDDI and VDD may be tied together |
| 10 | LEDA | Backlight anode, 3.1 V typical |
| 11–14 | LEDK1–4 | Backlight cathodes |

A sibling ZJH/ZJY part with an ILI9341 uses the same order. A Hunan Future FUT0240QV140B 12-pin part uses a different order: LEDK, LEDA, GND, VDD, VDDIO, RS, SCL, CS, RESET, SDA, TE, GND.

**Our panel differs at the backlight end.** The LED lights with pad 11 as anode and pads 12–14 as cathode, so it may be this layout shifted by one pin. Tested on 7 Dec 2026 with 1 = GND, 2 = RESET, 3 = SCL, 4 = RS, 5 = CS, 6 = SDA, 7 = SDO, 8 = GND, 9 = VDD, and pad 10 both floating and HIGH. ID reads on SDO and SDA returned 0. Whether the colour fills appeared still needs checking by eye.

## 4. How to find the real pinout with a multimeter

Do this with the panel unpowered.

1. **Find GND:** use continuity mode. Usually 2 pins are connected to each other. One of them may also connect to the metal or shield parts.
2. **Find the backlight:** use diode-test mode on every pin pair. The pair that shows about 2.6–3.0 V forward (and the LEDs may glow faintly) is LED+ (red probe) and LED− (black probe). Those should be the two traces that branch to the right.
3. **Find the supply pins:** in diode mode with the red probe on GND, VCI and IOVCC show a lower reading (about 0.3–0.6 V) through the driver's protection diodes. They also connect to the larger traces.
4. **Find the signal pins:** the remaining pins (about 5–7) are RESET, CS, DC, SCK, SDA, and possibly TE or ID. They show similar diode readings to GND. Tell them apart by following the traces into the glass, or by trial on a microcontroller once power and GND are confirmed.
5. **Look for the ID pin:** it reads as a plain resistance (kΩ) to GND or VCC rather than a diode drop.

Then test with an ESP32, RP2040, or 3.3 V Arduino. Use level shifting or resistors if IOVCC turns out to be 1.8 V. Use a library such as TFT_eSPI or LovyanGFX: try the ST7789 driver first, then ILI9341 or GC9306, at 240×320 with SPI mode 0 or 3.

## 5. Where it came from and how to source another

- These panels are generic replacements for many unbranded 2.4" bar phones. The same panel is often sold under several phone model names.
- To find the datasheet or another unit, search Chinese marketplaces (1688, Taobao, AliExpress) for `LCM-244002-A1` or `24HS495-01`, or ask the seller for the 规格书 (specification sheet). Matching on 2.4寸 14PIN 焊接 (2.4", 14-pin, solder) is a good fallback search.

## Sources checked (none had this exact part)

- [Orient Display AFY240320A1 2.4" ST7789 spec](https://e2e.ti.com/cfs-file/__key/communityserver-discussions-components-files/196/AFY240320A1_2D00_2.4INTH_2D00_spec.pdf)
- [GC9306 driver datasheet](https://www.mikrocontroller.net/attachment/493502/GC9306_DS_V1.01.pdf)
- [KD024QVFMD012 2.4" 240×320 14-pin spec](https://e2e.ti.com/cfs-file/__key/communityserver-discussions-components-files/73/KD024QVFMD012_2D00_TP-SPEC-V1.2.pdf)
- [Espressif SPI LCD guide](https://docs.espressif.com/projects/esp-iot-solution/zh_CN/latest/display/lcd/spi_lcd.html)
