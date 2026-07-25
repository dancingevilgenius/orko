# Orko Eyes — Hardware Reference

Agent-facing hardware notes for the Orko cosplay eye display. Prefer this file over guessing pinouts or web-searching the vendor site.

| | |
| --- | --- |
| **Board used in this project** | Hosyond / LCDWiki **ES3C28P** |
| **Sibling SKU (no touch)** | ES3N28P |
| **Vendor page** | https://lcdwiki.com/2.8inch_ESP32-S3_Display |
| **Specification PDF** | https://www.lcdwiki.com/res/ES3C28P/ES3C28P_ES2N28P_Specification_V1.0.pdf |
| **User manual PDF** | https://www.lcdwiki.com/res/ES3C28P/2.8inch_IPS_ESP32-S3_ES3C28P_ES3N28P_User_Manual.pdf |
| **Firmware pin map** | [`include/BoardConfig.h`](../include/BoardConfig.h) |

This doc consolidates the vendor wiki + specification + user manual (retrieved 2026-07-25). Firmware only wires a subset today (display, touch, RGB LED, BLE eye-sync). Unused peripherals below are still present on the PCB.

---

## Quick capability matrix (animatronic-relevant)

| Capability | On board? | Notes |
| --- | --- | --- |
| Display (eye face) | Yes | 2.8" IPS 240×320 ILI9341V, SPI |
| Capacitive touch | Yes (ES3C28P) | FT6336G @ I2C `0x38` |
| Speaker / sound out | Yes | External mono speaker on 1.25 mm 2P; ES8311 codec + FM8002E amp |
| Microphone / sound in | Yes | On-board downward MEMS mic → ES8311 |
| Wi‑Fi | Yes | 2.4 GHz 802.11b/g/n (ESP32-S3) |
| Bluetooth Classic + BLE | Yes | Bluetooth 5.0 BR/EDR + BLE (ESP32-S3) |
| USB | Yes | Type‑C → native USB (CDC serial / download) |
| MicroSD | Yes | SDIO slot for fonts / images / audio files |
| Battery | Yes | 3.7 V LiPo connector + TP4054 charge management + ADC sense |
| RGB status LED | Yes | Single-wire addressable RGB on GPIO42 |
| Free GPIOs for servos / sensors | Limited | Expansion: GPIO2, 3, 14, 21; UART0 TX/RX if unused |
| Qwiic / external I2C | Yes | Shared bus with touch + audio codec |
| AI voice chat demos | Vendor claims | Wiki lists “Xiaozhi” AI voice chat support in examples |

---

## MCU / wireless / memory

| Item | Value |
| --- | --- |
| SoC | ESP32-S3 (N16R8 class module) |
| CPU | Xtensa LX7 dual-core, up to 240 MHz |
| ROM / SRAM | 384 KB ROM + 512 KB SRAM + 16 KB RTC SRAM |
| PSRAM | 8 MB internal OPI PSRAM |
| Flash | 16 MB external QSPI Flash |
| Wi‑Fi | 2.4 GHz, 802.11b/g/n |
| Bluetooth | v5.0 BR/EDR **and** Bluetooth LE |
| Core VDD | 3.0–3.6 V (module rails from 5 V Type‑C / battery via LDOs) |
| Antenna | On-board PCB antenna |

**Animatronic note:** Dual-eye sync in this repo uses BLE. Wi‑Fi is available for web controllers / OTA / streaming but is not required for basic eye animation. Classic BT and BLE share the radio; watch coexistence if you enable both HID gamepads and eye-pair sync heavily.

---

## Display

| Item | Value |
| --- | --- |
| Size / type | 2.8" IPS TFT |
| Resolution | 240 × 320 |
| Colors | Max 262K (RGB666); typical 65K (RGB565) |
| Driver | ILI9341V |
| Interface | 4-wire SPI |
| Active area | 43.20 × 57.60 mm |
| Typical luminance (spec) | 280 cd/m² |
| Backlight | 4× white LED; FET-driven; PWM-capable |

### LCD pins

| Signal | GPIO | Notes |
| --- | --- | --- |
| CS | 10 | Active low |
| DC | 46 | High = data, low = command |
| SCK | 12 | SPI clock |
| MOSI | 11 | SPI write data |
| MISO | 13 | SPI read data |
| RST | EN / CHIP_PU | Shared with ESP32 reset — **do not** drive a separate LCD reset GPIO |
| BL | 45 | High = on, low = off; PWM for brightness |

**Firmware note:** This IPS panel needs RGB565 channel inversion for correct colors; see `invert565` / `panelColor` in `BoardConfig.h`.

---

## Capacitive touch

| Item | Value |
| --- | --- |
| Controller | FT6336G |
| Bus | I2C (shared) |
| Address | `0x38` |
| Effective area | Same as LCD AA (~43.20 × 57.60 mm) |

| Signal | GPIO | Notes |
| --- | --- | --- |
| SDA | 16 | Shared with ES8311 + external I2C header |
| SCL | 15 | Shared with ES8311 + external I2C header |
| RST | 18 | Active low |
| INT | 17 | Active low on touch event |

---

## Audio — output (speaker)

Yes: the board can play sound. A speaker is **not** soldered on; plug a mono speaker into the **1.25 mm 2P** loudspeaker socket (JP3). Kit / accessory speakers are common.

| Stage | Part | Role |
| --- | --- | --- |
| Codec | **ES8311** | I2S DAC/ADC; I2C config address **`0x18`** |
| Amplifier | **FM8002E** | Class‑D mono amp; differential out to speaker |
| Connector | 1.25 mm 2P | External speaker |

| Limit | Value |
| --- | --- |
| Max drive | **1.5 W @ 8 Ω** or **2.0 W @ 4 Ω** (5 V supply) |
| Amp enable | GPIO1, **active low**; defaults **high (muted / shutdown)** |
| Amp supply note | Separate audio 5 V→3.3 V LDO path from system LDO |

### Audio / I2S pins

| Signal | GPIO | Direction / notes |
| --- | --- | --- |
| Amp SHUTDOWN / enable | **1** | Low = enable amp |
| I2S MCLK | **4** | Master clock |
| I2S BCLK | **5** | Bit clock |
| I2S DOUT | **6** | ESP32 → codec (playback) |
| I2S LRCLK / WS | **7** | High = right, low = left |
| I2S DIN | **8** | Codec → ESP32 (mic capture) |
| Codec I2C SDA | **16** | Shared with touch + Qwiic header |
| Codec I2C SCL | **15** | Shared with touch + Qwiic header |

**Gotchas for sound:**

1. Drive GPIO1 low before expecting audio out.
2. Initialize ES8311 over the shared I2C bus (`0x18`) without colliding with FT6336 (`0x38`) or Qwiic devices.
3. Oversized speakers / loads beyond the amp rating → no sound / damage risk (vendor FAQ).
4. Display + speaker + charging can draw ~560 mA; use a Type‑C cable/PSU that can handle >500 mA.

---

## Audio — input (microphone)

| Item | Value |
| --- | --- |
| Mic | On-board downward-facing MEMS silicon microphone |
| Path | Mic → filter → **ES8311** ADC → I2S DIN (GPIO8) |
| Use cases | Voice triggers, ambient level, vendor “Xiaozhi” AI voice demos |

No extra GPIO for mic power beyond the codec/mic support circuit already on the PCB.

---

## Expansion I/O (servos, sensors, actuators)

Free pins brought to a **1.25 mm 4P** expansion header:

| GPIO | Suggested uses |
| --- | --- |
| **2** | Digital I/O, PWM, SPI (with siblings) |
| **3** | Digital I/O, PWM, SPI |
| **14** | Digital I/O, PWM, SPI |
| **21** | Digital I/O, PWM, SPI |

Vendor notes these four can also be used as an SPI group for external peripherals.

### External I2C header (Qwiic-style accessories)

| Signal | GPIO | Notes |
| --- | --- | --- |
| SDA | 16 | **Same bus** as touch + ES8311 |
| SCL | 15 | **Same bus** as touch + ES8311 |

Connector: 1.25 mm 4P. Firmware already treats this as the shared I2C bus for Qwiic joystick / accessories (`PIN_I2C_SDA` / `PIN_I2C_SCL`).

**Conflict warning:** Touch, audio codec, and any Qwiic sensor all share GPIO15/16. Keep I2C addresses unique and avoid blocking the bus for long stretches if touch INT-driven UX matters.

### UART header

| Signal | GPIO | Notes |
| --- | --- | --- |
| TX0 | 44 | UART0; usable as GPIO if serial unused |
| RX0 | 43 | UART0; usable as GPIO if serial unused |

1.25 mm 4P socket; intended for external USB‑UART for debug/download when not using Type‑C CDC.

### USB

| Signal | GPIO |
| --- | --- |
| USB D− | 19 |
| USB D+ | 20 |

Type‑C: power + native USB serial / flashing (Windows 10+ CDC).

### Buttons

| Control | Pin | Notes |
| --- | --- | --- |
| BOOT | GPIO0 | Hold on power-up/reset → download mode; else usable as a user button |
| RESET | EN / CHIP_PU | Resets ESP32 **and** LCD |

---

## MicroSD

| Signal | GPIO |
| --- | --- |
| CLK | 38 |
| CMD | 40 |
| DATA0 | 39 |
| DATA1 | 41 |
| DATA2 | 48 |
| DATA3 | 47 |

SDIO (faster than SPI). Useful for WAV/MP3 assets, fonts, eye sprite sheets, or offline voice models.

---

## Power / battery

| Item | Value |
| --- | --- |
| Primary power | Type‑C ~5 V |
| Battery connector | 1.25 mm 2P for **3.7 V** Li‑polymer |
| Charger IC | **TP4054** |
| Charge voltage in | 4.2–6.5 V (typ 5 V) |
| Charge current | Max 500 mA; module ~290 mA |
| Saturation | ~4.24 V |
| Battery sense | **GPIO9** ADC via ÷2 divider → multiply ADC reading ×2 for pack voltage |
| System LDO | ME6217C33M5G 5 V→3.3 V (separate audio vs non-audio LDOs) |
| Display-only draw | ~140 mA / ~0.7 W |
| Display + speaker + charging | ~560 mA / ~2.8 W |

When Type‑C is plugged in, battery discharge path is cut off; battery charges. Off USB, FET path lets the pack power the module.

**Polarity:** battery 2P is polarity-sensitive — reverse connection is a common “won’t charge” failure mode.

---

## RGB LED

| Signal | GPIO | Notes |
| --- | --- | --- |
| RGB data | **42** | Single-wire RGB with built-in controller IC; 5 V powered |

Useful for pairing / BLE / battery / mic-activity status without burning display pixels.

---

## Mechanical / kit

| Item | ES3C28P (this project) |
| --- | --- |
| Module size | ~50 × 86 × ~5.6–10.6 mm (vendor tables vary by whether enclosure depth is included) |
| Mounting | 4× Ø3.2 mm holes (see outline drawing in spec) |
| Packaged weight | ~111 g |
| Typical accessories | Type‑C cable; 4P 1.25 mm→2.54 mm jumper (~20 cm); often a small speaker |

---

## Full GPIO allocation summary

| GPIO | Function |
| --- | --- |
| 0 | BOOT button |
| 1 | Audio amp enable (active low) |
| 2 | Expansion I/O |
| 3 | Expansion I/O |
| 4 | I2S MCLK |
| 5 | I2S BCLK |
| 6 | I2S DOUT (to codec) |
| 7 | I2S LRCLK |
| 8 | I2S DIN (from codec / mic) |
| 9 | Battery ADC |
| 10 | LCD CS |
| 11 | LCD MOSI |
| 12 | LCD SCK |
| 13 | LCD MISO |
| 14 | Expansion I/O |
| 15 | I2C SCL (touch + codec + header) |
| 16 | I2C SDA (touch + codec + header) |
| 17 | Touch INT |
| 18 | Touch RST |
| 19 | USB D− |
| 20 | USB D+ |
| 21 | Expansion I/O |
| 26–37 | Internal OPI PSRAM / Flash (do not use) |
| 38 | SD CLK |
| 39 | SD DATA0 |
| 40 | SD CMD |
| 41 | SD DATA1 |
| 42 | RGB LED |
| 43 | UART0 RX |
| 44 | UART0 TX |
| 45 | LCD backlight |
| 46 | LCD DC |
| 47 | SD DATA3 |
| 48 | SD DATA2 |
| EN | Reset (ESP32 + LCD) |

---

## On-board ICs (datasheet names from vendor pack)

| IC | Role |
| --- | --- |
| ESP32-S3 | MCU + Wi‑Fi + BT |
| ILI9341V | LCD controller |
| FT6336G | Capacitive touch |
| ES8311 | Audio codec (I2C `0x18`) |
| FM8002E | Speaker amplifier |
| TP4054 | LiPo charge management |
| ME6217C33M5G | 5 V → 3.3 V LDO (×2: audio / system) |
| BSS138 | Backlight FET drive |

Vendor resource pack also includes schematics, outline/3D drawings, Arduino / MicroPython / ESP-IDF demos (see wiki “Data pack download”).

---

## Firmware vs hardware gap

Recorded in code today (`BoardConfig.h` / firmware): LCD SPI, backlight, touch, shared I2C, RGB LED.

**Present on hardware but not yet pinned/driven in firmware:** audio (ES8311 + FM8002E + mic), MicroSD SDIO, battery ADC (GPIO9), expansion GPIOs 2/3/14/21, UART header usage beyond USB CDC.

When adding animatronic features (speech, SFX, jaw servo, extra sensors), start from this document and extend `BoardConfig.h` rather than re-deriving pins from the wiki.
