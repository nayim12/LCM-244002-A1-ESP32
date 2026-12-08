# LCM-244002-A1 2.4" feature-phone LCD on ESP32-S3

This project reverse-engineers a 2.4" 240×320 TFT LCD from a keypad ("button") mobile phone and drives it from an **ESP32-S3-DevKitC-1**. The module has a 14-pin solder FPC marked LCM-244002-A1, 24HS495-01, date code 24.12.

- **Controller:** ST7789V, confirmed by reading the ID back (0x85 0x85 0x52).
- **Interface:** 3-wire 9-bit SPI. Each byte carries its D/C flag as a 9th bit, so the panel has no DC pin.
- **Speed:** hardware SPI with DMA at 40 MHz. A full-screen fill takes about 35 ms; the PC monitor redraws its whole 320x240 frame in about 80 ms.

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
| `lcd_fast/` | **Main firmware.** `LCD9.h` is the driver, built on Adafruit_GFX. `video.h` handles WiFi video streaming and PSRAM clip playback. `wifi_setup.h` handles saved WiFi and the setup hotspot with QR codes. `webpage.h` is the control page. `pc_script.h` is `pc_monitor.py` embedded so the display can serve it (rebuild it with `python tools/embed_pc_script.py`). |
| `pc_monitor/` | `pc_monitor.py` sends this PC's CPU, GPU, RAM, VRAM, network and disk stats to the display over WiFi (UDP port 5002); double-click it to install it. The firmware's `monitor.h` draws them. |
| `video/` | PC scripts: `stream_video.py` streams any video over WiFi; `upload_psram.py` stores a clip in PSRAM so the ESP32 plays it alone; `make_test60.py` makes a 60 fps test clip. |
| `pad4_test/` | Reads the controller ID and status registers back over SDA. |
| `lcd_visual_scan/`, `diode_map/`, `led_finder/`, `gpio_web/`, `lcd_probe/`, `hyp_test/` | Tools used to find the pinout: the TE-pulse scan, the ESD-diode map, the backlight finder and a GPIO web panel. |
| `st7789_gfx/` | Attempt with the stock Arduino_GFX library. It shows nothing on the S3 in 9-bit mode; kept for reference. |
| `LCM-244002-A1_display_notes.md` | Full notes: markings, measurements, pinout and driver details. |

`ESP32-S3_wiring.md` is an early wiring guide and is out of date; the table above is correct.

## Build

- Arduino IDE / arduino-cli, board **ESP32S3 Dev Module**, `PSRAM = OPI PSRAM`. The FQBN is `esp32:esp32:esp32s3:PSRAM=opi`.
- Libraries: **Adafruit GFX** and **JPEGDEC**.
- Copy `lcd_fast/wifi_secrets.example.h` to `lcd_fast/wifi_secrets.h`. It holds the first WiFi network to try; you can leave it empty and set the WiFi from the setup hotspot instead.
- The picture is flipped 180° by `tft.turn = 2;` in `setup()` of `lcd_fast.ino`. Set it to `0` for the other way up. The flip is done in the panel itself, so every screen and the video stream follow it.

## WiFi setup

On boot the display joins the network saved from the web page, or else the one in `wifi_secrets.h`. If it can't connect within 20 seconds, or no network is saved, it starts its own hotspot, `LCD-Monitor-XXXX`, and shows two QR codes:

1. **Scan to join** connects your phone to the hotspot. The hotspot name and password are also printed on the screen.
2. **Open setup** opens `http://192.168.4.1`. Any address you open while on the hotspot also goes to the setup page.

Pick your network, enter its password and press **Connect**. The display saves it, restarts and joins. While the hotspot is on, the display tries the saved network again every 60 seconds whenever no phone is connected, and turns the hotspot off once it gets back on.

Over USB serial (115200 baud) you can send `w<ssid>;<pass>` (for an open network just `w<ssid>`) to save a network and restart.

## Web page

Open the IP address shown on the display or in the serial log. The page has four cards:

| Card | What it does |
|---|---|
| SPI clock | Type a speed in MHz and press Set. The real clock is 80 MHz / n. |
| Monitor theme | Picks one of the five PC monitor themes. |
| WiFi | Scans for networks; you enter a name and password and press Connect. |
| PC install | Downloads `pc_monitor.py`; open it on the PC to install (see below). |

## Notes on the ESP32-S3 SPI

- The SPI peripheral refuses transfers of 8n+1 bits, and it garbles DMA transfers that don't end on a byte boundary. `LCD9.h` therefore pads the end of every CS frame with NOP commands (0x00) up to a whole byte.
- The SPI clock is 80 MHz divided by a whole number, so asking for 60 MHz gives 40 MHz. 40 MHz is the fastest speed within the panel's write-clock limit (about 62 MHz).

## Video

```
python video/stream_video.py <ESP32-IP> <video file>     # live over WiFi, ~17 fps at 320x180
python video/upload_psram.py <ESP32-IP> <video file>     # store in PSRAM, plays alone, ~28 fps
```

## PC performance monitor

`pc_monitor.py` is a single file that installs itself. Download it from the web page's **PC install** card (or take it from `pc_monitor/`) and double-click it. It needs Python 3 from python.org. It:

- installs `psutil` with pip,
- copies itself to `%LOCALAPPDATA%\LCDMonitor`,
- adds "LCD Monitor" to Windows startup,
- starts sending in the background, with no window (`pythonw`).

Double-click it again to **update** (it stops the running copy and starts the new one) or **remove** it.

From a terminal:

```
python pc_monitor/pc_monitor.py --run          # run here without installing (broadcasts on the local network)
python pc_monitor/pc_monitor.py <ESP32-IP>    # run here, sending to one address
python pc_monitor/pc_monitor.py --install      # install without the menu
python pc_monitor/pc_monitor.py --uninstall    # stop it, remove the startup entry and the folder
```

The display switches to the monitor screen as soon as data arrives. It shows CPU and GPU load, power draw (CPU package power from the Windows RAPL energy counter, GPU from `nvidia-smi`), clocks, GPU temperature, per-core load, load history, RAM and VRAM use, network speed (in bits: kb/s, Mb/s) and disk speed, plus the PC and ESP32 IP addresses. If the PC stops sending for 5 seconds, the screen shows "LINK LOST". Only one copy of the sender runs at a time; a second copy exits with "pc_monitor is already running.".

Five themes, picked on the web page (**PC monitor theme** card) and saved on the ESP32:

| Theme | Look |
|---|---|
| 1 Classic | Plain cards with graphs |
| 2 Neon | Segmented ring gauges, core grid, glowing graph |
| 3 HUD | Hexagon grid and cores, 3-colour ring gauges, power rings |
| 4 Reactor | Amber/teal concentric rings, radar sweep, core equalizer (default) |
| 5 Quantum | Rotating 3D core sphere, orbit ring, synthwave grid floor |

The web route is `/theme?t=<n>` (0 HUD, 1 Reactor, 2 Quantum, 3 Classic, 4 Neon). Over serial, `t0` to `t4` pick the same themes. The monitor is the home screen: it shows "AWAITING" / "WAITING FOR PC" until the first packet arrives.
