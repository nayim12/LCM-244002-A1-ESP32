# Connecting LCM-244002-A1 to an ESP32-S3-DevKitC-1

The panel's pinout is unknown, so this goes in three stages: find the power pads with a multimeter, find the signal pads automatically with `lcd_probe`, then run a colour test.

## GPIOs used, and why

| Use | GPIO | Notes |
|---|---|---|
| Signal candidates | 4, 5, 6, 7, 15, 16, 17, 18 | Plain GPIOs. None are strapping, USB, flash or PSRAM pins |
| Avoid | 0, 3, 45, 46 | Strapping pins (boot mode) |
| Avoid | 19, 20 | USB D−/D+ |
| Avoid | 35, 36, 37 | Used by octal PSRAM on N8R8/N16R8 boards |
| Avoid | 48 | Onboard RGB LED |
| Later, for speed | 11 = MOSI/SDA, 12 = SCK, 10 = CS | These pins can be routed to the ESP32's hardware SPI (FSPI) for full speed later. DC and RST can go on any of 4–9 |

## Stage 1: find the power pads with a multimeter

Do this with the panel unpowered. The full method is in section 4 of `LCM-244002-A1_display_notes.md`.

1. **GND:** usually 2 pads that are connected to each other.
2. **LED+ and LED−:** the pair that gives about 2.6–3.0 V in diode-test mode. Most likely the two traces that branch off to the right on the ribbon.
3. **VCI and IOVCC:** they read low (about 0.3–0.6 V) in diode mode with the red probe on GND, and run on the wider traces.

Write down which pad number (1–14) is which.

## Stage 2: wire it up

```
Panel pad          ESP32-S3-DevKitC-1
---------          ------------------
GND (both)    ->   GND
VCI, IOVCC    ->   3V3            (most feature-phone panels run at 2.8 V and tolerate 3.3 V; never 5 V)
LED+          ->   5V0 through a 47 ohm resistor  (about 40 mA total; check it lights)
LED-          ->   GND
every other   ->   one GPIO each from 4,5,6,7,15,16,17,18, each through a 1 kohm resistor
```

- The 1 kΩ series resistors protect both sides. During the scan the sketch drives pads that may be outputs (TE, SDO, ID).
- Turn the backlight on first, on its own. If it lights evenly, you have found LED+ and LED−.
- Solder thin wire, for example 30 AWG wire-wrap, to the castellated pads. A small piece of perfboard or a 0.8 mm breakout makes this easier.

## Stage 3: run the probe

1. Open `lcd_probe/lcd_probe.ino` in Arduino IDE.
2. Select the board **ESP32S3 Dev Module** (FQBN `esp32:esp32:esp32s3`). Plug into the **USB** port (the right-hand one) and set USB CDC On Boot to *Enabled*. Alternatively, plug into the UART port.
3. Upload the sketch, then open Serial Monitor at 115200.
4. Send `s`. This tries every assignment of CS/SCK/SDA/DC/RST to the GPIOs, in 4-wire and 3-wire SPI, and prints lines like:
   `HIT 4-wire: CS=6 SCK=15 SDA=4 DC=7 RST=17`
   - It takes about 1–2 minutes.
   - Some hits may differ only in RST. That is fine: try each one.
   - The RDDID value it prints identifies the driver chip. For example, `85 85 52` means ST7789V and `00 93 41` means ILI9341.
5. Copy the hit into `TEST_*` at the top of the sketch and set `TEST_3WIRE` to match. Upload again, then send `t`. The screen should go red → green → blue → white, then show colour bars.
   - If the colours look negative, send `n`.
   - If the picture is mirrored or rotated, change the `0x36` value in `initPanel()`.

## After it works

Once the pins and driver chip are known, switch to a proper library for full speed: TFT_eSPI or LovyanGFX on hardware SPI. Move the signal lines to GPIO 10/11/12 and remove the 1 kΩ resistors. Send me the scan output and I can set the library up.
