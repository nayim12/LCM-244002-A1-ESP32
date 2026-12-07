# LCM-244002-A1 2.4" feature-phone LCD on ESP32-S3

This project reverse-engineers a 2.4" 240×320 TFT LCD from a keypad ("button") mobile phone and drives it from an **ESP32-S3-DevKitC-1**. The module has a 14-pin solder FPC marked LCM-244002-A1, 24HS495-01, date code 24.12.

- **Controller:** ST7789V, confirmed by reading the ID back (0x85 0x85 0x52).
- **Interface:** 3-wire 9-bit SPI. Each byte carries its D/C flag as a 9th bit, so the panel has no DC pin.
- **Speed:** hardware SPI with DMA at 40 MHz. A full-screen fill takes about 35 ms, and full-screen animations run at about 27 fps.

## Wiring (minimum)

| Pad | Signal | ESP32-S3 |
|---|---|---|
| 2 | GND | GND |
| 3 | CS | GPIO4 |
| 5 | SCK | GPIO5 |
| 6 | SDA (data in/out) | GPIO6 |
| 7 | RESET | GPIO7 |
| 9, 10, 11 | IOVCC, VCI, LED+ | 3V3 |
| 12–14 | LED− | GND (or GPIO10 held LOW) |

Pads 1 (NC), 4 (D/C, ignored in 3-wire mode) and 8 (TE frame-sync output) can stay unconnected. Pad 1 is on the right as seen from the front.

## Folders

| Folder | What it is |
|---|---|
| `lcd_fast/` | **Main firmware.** `LCD9.h` is the driver, built on Adafruit_GFX. `anims.h` holds the plasma, tunnel and fire animations. `video.h` handles WiFi video streaming and PSRAM clip playback. The sketch also serves a web page with MHz and animation buttons. |
| `pc_monitor/` | `pc_monitor.py` sends this PC's CPU, GPU, RAM, VRAM, network and disk stats to the display over WiFi (UDP port 5002). The firmware's `monitor.h` draws them. |
| `video/` | PC scripts: `stream_video.py` streams any video over WiFi; `upload_psram.py` stores a clip in PSRAM so the ESP32 plays it alone; `make_test60.py` makes a 60 fps test clip. |
| `pad4_test/` | Reads the controller ID and status registers back over SDA. |
| `lcd_visual_scan/`, `diode_map/`, `led_finder/`, `gpio_web/`, `lcd_probe/`, `hyp_test/` | Tools used to find the pinout: the TE-pulse scan, the ESD-diode map, the backlight finder and a GPIO web panel. |
| `st7789_gfx/` | Attempt with the stock Arduino_GFX library. It shows nothing on the S3 in 9-bit mode; kept for reference. |
| `LCM-244002-A1_display_notes.md` | Full notes: markings, measurements, pinout and driver details. |

`ESP32-S3_wiring.md` is an early wiring guide and is out of date; the table above is correct.

## Build

- Arduino IDE / arduino-cli, board **ESP32S3 Dev Module**, `PSRAM = OPI PSRAM`. The FQBN is `esp32:esp32:esp32s3:PSRAM=opi`.
- Libraries: **Adafruit GFX** and **JPEGDEC**.
- Copy `lcd_fast/wifi_secrets.example.h` to `lcd_fast/wifi_secrets.h` and enter your WiFi details.

## Notes on the ESP32-S3 SPI

- The SPI peripheral refuses transfers of 8n+1 bits, and it garbles DMA transfers that don't end on a byte boundary. `LCD9.h` therefore pads the end of every CS frame with NOP commands (0x00) up to a whole byte.
- The SPI clock is 80 MHz divided by a whole number, so asking for 60 MHz gives 40 MHz. 40 MHz is the fastest speed within the panel's write-clock limit (about 62 MHz).

## Video

```
python video/stream_video.py <ESP32-IP> <video file>     # live over WiFi, ~17 fps at 320x180
python video/upload_psram.py <ESP32-IP> <video file>     # store in PSRAM, plays alone, ~28 fps
```

## PC performance monitor

```
pip install psutil
python pc_monitor/pc_monitor.py              # broadcasts on the local network, no IP needed
python pc_monitor/pc_monitor.py <ESP32-IP>   # or send to one address
```

The display switches to the monitor screen as soon as data arrives. It shows CPU and GPU load, power draw (CPU package power from the Windows RAPL energy counter, GPU from `nvidia-smi`), clocks, GPU temperature, per-core load, load history, RAM and VRAM use, network speed (in bits: kb/s, Mb/s) and disk speed, plus the PC and ESP32 IP addresses. If the PC stops sending for 5 seconds, the screen shows "LINK LOST".

Five themes, picked on the web page (**PC monitor theme** card) and saved on the ESP32:

| Theme | Look |
|---|---|
| 1 Classic | Plain cards with graphs |
| 2 Neon | Segmented ring gauges, core grid, glowing graph |
| 3 HUD | Hexagon grid and cores, 3-colour ring gauges, power rings |
| 4 Reactor | Amber/teal concentric rings, radar sweep, core equalizer (default) |
| 5 Quantum | Rotating 3D core sphere, orbit ring, synthwave grid floor |

The web route is `/theme?t=<n>` (0 HUD, 1 Reactor, 2 Quantum, 3 Classic, 4 Neon). Serial `a7`, `a8`, `a9` select HUD, Reactor and Quantum.
