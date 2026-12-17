# HARDWARE — AKN ONE

Scope: the existing hardware inventory, the breadboard kit pin map, the parts to be added next,
and what is explicitly not owned. The physical inventory is owned by
[Baslangıc.md](Baslangıc.md) §3; **GPIO numbers live only in the board component**
(`board_devkitc1_kit.c` and its siblings). This document quotes that source and HARDWARE.md
never overrides it.

---

## 1. Physical inventory (current, single source: Baslangıc.md §3)

| Item | Qty | Notes / role |
| --- | --- | --- |
| ESP32-S3 N16R8 | 1 + 1 spare | 16 MB flash, 8 MB PSRAM; main board; spare for lab/swap |
| GMT130-V1.0 1.3" 240×240 ST7789 SPI TFT | 1 | Colour TFT (not OLED); CS tied low on module |
| 4-way + OK + BACK buttons | 6 | UP, DOWN, LEFT, RIGHT, OK, BACK |
| Passive buzzer | 1 | UI/audio feedback |
| Heartbeat LED | 1 | Status LED, 1 Hz blink |
| External-antenna ESP32-U | 1 | Auxiliary board; V2 ESP-NOW node candidate |
| ESP32-C3 Super Mini | 2 | Auxiliary boards; V2 ESP-NOW node candidates |
| MFRC522 / RC522 RFID reader | 1 | 13.56 MHz ISO14443A; SPI2; Type 2 NDEF + MIFARE Classic dictionary read/write/dump (no emulation; AKN-0013/0014) |
| RFID test cards / keyfobs | – | Card type must be verified before claiming coverage |
| HW-203 SPI SD-card module | 1 | SPI2; **microSD card is not owned yet** |
| IR remote receiver module | 1 | 38 kHz demodulating receiver; added next step |
| IR LED / transmitter | 1 | Driven through BC337-40; added next step |
| Flying Fish IR obstacle sensor | 2 | Obstacle sensor — **not** an IR remote receiver |
| CP2102 USB-TTL | 1 | Lab UART adapter; 3.3 V TTL only |
| Digital multimeter | 1 | Bench measurement |
| LM2596 power module | – | Voltage regulator/buck for bench power |
| HW-131 breadboard power module | – | Power distribution only; **not storage** |
| BC337-40 transistor | – | IR LED driver and bench switching |
| Resistors, capacitors | – | Decoupling, LED/driver, pull-ups |
| Breadboard, jumper wires, perfboards | – | Prototype assembly |

---

## 2. Current breadboard state

**Wired now (verified working prototype):**
- ESP32-S3 N16R8
- GMT130-V1.0 1.3" 240×240 ST7789 on its own SPI3 bus
- Four direction keys + OK + BACK (6 keys)
- Passive buzzer
- Heartbeat LED

**Added next step (not wired yet):** MFRC522/RC522, IR receiver module, IR LED/transmitter with
BC337-40 driver, HW-203 SD module (no card), ESP32-C3 boards, ESP32-U, CP2102 on lab UART,
power modules (LM2596/HW-131), and the remaining passive parts.

> Do not invent pin connections for parts whose model/pinout is unverified. Verify with a
> multimeter and module silkscreen before powering.

---

## 3. Board kit pin map (normative, quoted from board_devkitc1_kit.c)

Board variant `devkitc1-kit`, built with `scripts/build.sh --kit`
(`boards/devkitc1-kit/sdkconfig.defaults`). `board_devkitc1_kit.c` is the only place these
values are encoded.

| Signal | GPIO | Notes |
| --- | --- | --- |
| SPI2 SCLK / MOSI / MISO | 12 / 11 / 13 | Shared bus: SD + RC522 |
| TFT SPI3 SCLK / MOSI | 10 / 3 | Panel's own bus (`SPI3_HOST`), no MISO |
| TFT_CS | -1 | No CS on GMT130 module; CS tied low; SPI mode 3 |
| TFT_DC / RST / BL | 9 / 14 / 21 | Backlight PWM (LEDC) |
| TFT SPI clock | Kconfig | 20 MHz on breadboard (display SPI clock Kconfig option) |
| NFC_CS (RC522 SDA/SS) | 40 | `nfc_spi_cs`; RC522 on SPI2 |
| NFC_RST (RC522 RST) | 41 | `nfc_spi_rst`; active-low, held high to run |
| SD_CS | 8 | HW-203 on SPI2 (no card yet) |
| Keys UP / DOWN / LEFT / RIGHT / OK / BACK | 4 / 5 / 6 / 7 / 15 / 16 | Active-low, internal pull-ups |
| BUZZER | 17 | Passive piezo via LEDC |
| LED_STATUS | 18 | Heartbeat LED |
| I2C SDA / SCL | 1 / 2 | Nothing on it in the kit; reserved for lab/expansion |
| IR_TX | 47 | RMT TX → IR LED driver (BC337-40) |
| IR_RX | 48 | RMT RX ← 38 kHz IR receiver module |
| LAB_UART_TX / RX | 38 / 39 | UART1 lab console; 3.3 V TTL only |
| Module slots 0 / 1 | all -1 | Kit has no module connector or ID EEPROMs |

**Reserved / unavailable GPIO on the N16R8:**
- GPIO 19, 20: native USB D−/D+ (also needed for USB host in V2)
- GPIO 43, 44: UART0 console TX/RX
- GPIO 0, 3, 45, 46: strapping pins (GPIO 3 is used as TFT MOSI, sampled only at reset)
- GPIO 26–37: internal SPI flash + octal PSRAM (not on module pads)

**DevKitC-1 note:** the onboard addressable RGB LED sits on GPIO 48 (rev v1.0) or GPIO 38
(rev v1.1). GPIO 48 is `IR_RX` and GPIO 38 is `LAB_UART_TX` on the kit; any conflict is
cosmetic (LED flicker) and must be checked on the real board revision.

**Display:** ST7789 240×240, RGB565, SPI mode 3 (no CS), 20 MHz on breadboard, RGB order,
colour inversion on, no swap/mirror by default. Colour/gap defaults are unverified until kit
bring-up.

**Input:** six active-low switches to GND with internal pull-ups; 5 ms sampling, 20 ms
software debounce.

**Electrical rules:** 3.3 V logic only; pins are not 5 V tolerant. Latch-up/back-power hazards
must be avoided when the ESP32 is off. IR LED driver: BC337-40 with base resistor; IR receiver
module output is 3.3 V compatible.

**Kit lab rules (AKN-0019, ADR-0055):** the lab UART pins are declared `lab_uart_level_mv =
3300` in `board_devkitc1_kit.c`; a map naming any other level (5 V TTL) is refused by
`akn_board_validate()` and by the UART transport, and the UART app shows `pins not offered,
3.3 V only`. The kit has no module connector and no module ID EEPROMs (`eeprom_addr = 0`), so
nothing at 0x50/0x51 is reserved on the I2C bus, and 0x24 is not the PN532 (the RC522 is on
SPI2). Only 38/39 are offered to the GPIO/PWM/measurement tools; 40/41 belong to the RC522
and are never offered.

---

## 4. Later parts wiring (next step and beyond)

| Part | Connection | Notes |
| --- | --- | --- |
| RC522 | SPI2 CS 40, RST 41 (SCK/MOSI/MISO 12/11/13) | 4 MHz SPI; 3.3 V; hardware Crypto1 MFAuthent + dictionary auth/block R/W/dump (no emulation) |
| HW-203 SD module | SPI2 CS 8 (SCK/MOSI/MISO 12/11/13) | **No microSD card yet**; storage uses internal flash until a card is fitted |
| IR receiver module | IR_RX 48 | 38 kHz demodulating receiver; Flying Fish obstacle sensors cannot replace it |
| IR LED / transmitter | IR_TX 47 via BC337-40 | RMT TX; current-limited driver; own-device replay only |
| CP2102 USB-TTL | LAB_UART_TX 38 / RX 39 | 3.3 V TTL only; TX↔RX cross-connect; series 330 Ω recommended on breadboard |
| LM2596 / HW-131 | Power rails | Power only; verify output voltage before connecting |

**Storage and USB:**
- V1 persistent storage is a dedicated **wear-levelled FAT "storage" partition** (2 MB) in the
  ESP32-S3's 16 MB internal flash, behind the storage service and medium port (ADR-0050,
  ADR-0051). The Storage app's **USB export** action hands that partition to a PC as one
  removable USB drive through the native USB port (TASKS.md AKN-0003); it is never active at
  boot, and the HID keyboard cannot run while it is exported (same USB stack). The firmware-update
  `fwstage` volume keeps its own separate export path.
- When HW-203 + a microSD card are fitted, the same storage abstraction mounts the SD card
  first; with no card answering, it falls back to internal flash automatically.
- USB flash-drive **host** mode requires the ESP32-S3 native USB host on GPIO 19/20, 5 V VBUS
  and a USB-A female/OTG adapter. The adapter is not in the inventory → V2 option.

**Flash layout (16 MB dual-OTA table):** `nvs` 24 kB, `phy_init` 4 kB, `otadata` 8 kB,
`ota_0` 4 MB, `ota_1` 4 MB, `fwstage` 4 MB, `storage` 2 MB (≈14.1 MB used, ≈1.9 MB spare;
`partitions.csv`, validated at build time by `gen_esp32part.py`).

---

## 5. Not owned / not a V1 acceptance criterion

The following must not gate V1 acceptance, UI availability or HIL exit:
- microSD card (module exists, card does not)
- battery, charger, fuel gauge
- PN532 / PN7160
- nRF24, CC1101, SX1276
- SDR dongle
- USB OTG adapter / USB flash drive
- logic analyser / oscilloscope
- module bus connector / ID EEPROMs
- 2.8" ILI9341 display

Dormant components for these (Sub-GHz, LF, HID, module bus, fwupdate, power) remain in the
tree but are outside V1.

---

## 6. Wokwi simulation note

Wokwi is **optional** (ADR-0017) and models a generic DevKitC-1, not the owner's GMT130 panel,
RC522, HW-203 or Flying Fish/IR wiring. Espressif esp-emulator is the primary virtual target
and models ILI9341 only, so the kit image is build-verified and not asset-equivalent to the
physical kit. Simulation success never counts as HIL verification; no GPIO number is defined in
simulation files — the board component remains the only source.

## 7. Pin-map rule

Every GPIO number used by firmware lives in the board component (board kit file and its
siblings). Applications, drivers and tests refer to signals through the board API, never to raw
numbers. `scripts/check_pins.py` cross-checks simulator files against the board source. Any pin
change requires updating the board source, HARDWARE.md and the bring-up checklist together.
