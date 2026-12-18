# HARDWARE — AKN ONE

Scope: the owner's V1 hardware inventory, the breadboard kit pin map, wiring notes for the
kit and what is explicitly absent. The physical inventory is owned by
[Baslangıc.md](Baslangıc.md) §3; **GPIO numbers live only in the board component**
(`board_devkitc1_kit.c` and its siblings). This document quotes that source and HARDWARE.md
never overrides it. Physical bring-up order: [docs/HIL_CHECKLIST.md](docs/HIL_CHECKLIST.md).

---

## 1. V1 hardware inventory (owner inventory, single source: Baslangıc.md §3)

### 1.1 Owned and used for V1

| Item | Qty | Notes / role |
| --- | --- | --- |
| ESP32-S3-DevKitC-1 N16R8 | 1 | 16 MB flash, 8 MB PSRAM; main board on breadboard (also 1 spare N16R8) |
| GMT130-V1.0 1.3" 240×240 ST7789 SPI TFT | 1 | Colour TFT (not OLED); SPI3, CS tied low on module; SPI mode 3 |
| 6 keys: UP / DOWN / LEFT / RIGHT / OK / BACK | 6 | Active-low switches to GND with internal pull-ups; wired |
| Passive buzzer | 1 | UI/audio feedback on GPIO 17 (LEDC) |
| Heartbeat LED | 1 | Status LED on GPIO 18, 1 Hz blink |
| MFRC522 / RC522 RFID reader set | 1 | 13.56 MHz ISO14443A on SPI2 (CS 40, RST 41, 3.3 V); **no card emulation**; Type 2 NDEF + MIFARE Classic dictionary read/write/dump (AKN-0013/0014) |
| RFID test cards / keyfobs | – | Owned test cards; card types/UIDs recorded during HIL |
| IR remote receiver module (38 kHz demodulating) | 1 | IR_RX GPIO 48; receiver model/silkscreen recorded in HIL notes; Flying Fish obstacle sensors are **not** IR remote receivers |
| IR LED / transmitter + BC337-40 driver | 1 | IR_TX GPIO 47 via BC337-40 base resistor; RMT TX |
| ESP32-C3 Super Mini | 2 | Auxiliary boards; V2 ESP-NOW helper candidates, not V1-required |
| HW-131 USB power board | 1 | USB power distribution only; **not storage and not a battery** |
| CP2102 USB-UART | 1 | Lab UART adapter; **3.3 V TTL only** on LAB_UART 38/39 |
| Digital multimeter | 1 | Bench measurement |
| LM2596 power module, BC337-40, resistors, capacitors | — | Bench power/spares |
| Breadboard, jumper wires, perfboards | — | Prototype assembly |

### 1.2 Explicitly absent / not owned (none required by V1)

| Item | Status | Consequence for V1 |
| --- | --- | --- |
| **microSD card** | **NONE** (HW-203 module may be on hand, no card) | **SD card is not required in V1.** No card → internal-flash FAT `storage` partition (2 MB) is used; SD path stays selectable when a card is fitted later. HIL item is recorded `BLOCKED` (no card). |
| **Battery / charger / fuel gauge** | **NONE** | **No battery in V1; not required.** The board is USB powered (HW-131 / DevKit USB); battery operation is V4. |
| CC1101 Sub-GHz module | NONE | Sub-GHz app is dormant/absent state; not a V1 feature. |
| PN532 / PN7160 | NONE | No PN532; RC522 is the V1 reader and cannot emulate cards. |
| HW-203 SPI SD module | module only, **no card** | Same storage abstraction; no card answering falls back to internal flash. |
| Flying Fish IR obstacle sensors | 2 | Obstacle sensors only — **never** used as IR remote receivers. |
| External-antenna ESP32-U; spare ESP32-S3 N16R8 | auxiliary | V2 ESP-NOW/lab candidates; not required for V1. |
| nRF24, SX1276, SDR dongle, USB OTG adapter/flash, logic analyser/oscilloscope, module-bus connector/ID EEPROMs, 2.8" ILI9341 | NONE | Must not gate V1 acceptance, UI availability or HIL exit. |

> **Honest storage/power lines:** **there is no SD card → internal FAT storage is used; there is
> no battery → V1 is USB powered. Neither SD card nor battery is required in V1.** The HW-131
> is a USB power board, not storage and not a battery.

---

## 2. Current breadboard state and wiring notes

**Wired / verified prototype:** ESP32-S3 N16R8, GMT130-V1.0 1.3" 240×240 ST7789 on its own SPI3
bus, six keys (UP/DOWN/LEFT/RIGHT/OK/BACK), passive buzzer and heartbeat LED.

**To wire/verify for V1 HIL (3.3 V logic only):**

- **RC522/MFRC522:** SPI2 SCLK/MOSI/MISO = 12/11/13, **CS 40**, **RST 41**, 3.3 V supply;
  4 MHz SPI; RST active-low held high to run. Never 5 V. (HW-203 SD module shares SPI2, CS 8,
  no card fitted.)
- **IR receiver (38 kHz):** output to **IR_RX 48**; 3.3 V compatible; record the actual module
  model/silkscreen. Flying Fish obstacle sensors are not IR receivers.
- **IR LED/transmitter:** **IR_TX 47** → base resistor → **BC337-40** → IR LED with
  current-limiting resistor; own-device replay only.
- **Display:** GMT130 ST7789 on SPI3 SCLK/MOSI 10/3, DC 9, RST 14, BL 21, CS tied low (-1),
  SPI mode 3, 20 MHz breadboard clock; 240×240 RGB565, RGB order, colour inversion on.
- **CP2102 USB-UART:** 3.3 V TTL only to LAB_UART_TX 38 / RX 39, TX↔RX cross-connect, common
  GND, 330 Ω series recommended; never 5 V. Use the **native USB port** (GPIO 19/20) for USB
  MSC storage export and USB-Serial/JTAG, not CP2102.
- **HW-131 USB power board:** power rails only; verify 3.3 V/5 V rails with the multimeter
  before connecting the board. No battery is fitted or required.

> Do not invent pin connections for parts whose model/pinout is unverified. Verify with a
> multimeter and module silkscreen before powering. GPIO numbers live only in the board source.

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

## 4. Wiring summary and storage/USB notes (HIL reference)

| Part | Connection | Notes |
| --- | --- | --- |
| RC522 | SPI2 CS 40, RST 41 (SCK/MOSI/MISO 12/11/13) | 4 MHz SPI; 3.3 V; hardware Crypto1 MFAuthent + dictionary auth/block R/W/dump (no emulation) |
| HW-203 SD module | SPI2 CS 8 (SCK/MOSI/MISO 12/11/13) | **No microSD card owned: blocked for HIL; V1 uses internal FAT storage; not required in V1** |
| IR receiver module | IR_RX 48 | 38 kHz demodulating receiver; Flying Fish obstacle sensors cannot replace it |
| IR LED / transmitter | IR_TX 47 via BC337-40 | RMT TX; current-limited driver; own-device replay only |
| CP2102 USB-TTL | LAB_UART_TX 38 / RX 39 | 3.3 V TTL only; TX↔RX cross-connect; series 330 Ω recommended on breadboard |
| LM2596 / HW-131 | Power rails | **USB power only, no battery in V1**; verify output voltage before connecting |

**Storage, SD and battery (explicit):**
- **No microSD card → internal FAT storage; no battery → USB powered. Neither SD card nor
  battery is mandatory in V1.**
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

### 4.1 V2 ESP32-C3 Super Mini helper node (wiring and power notes)

The node firmware (`node/`, AKN-0029, ADR-0076; optional RC522/IR AKN-0036, ADR-0084)
configures **no GPIO at boot** (SPI/RMT open lazily on the first NFC/IR command). The optional
backup peripherals use seven free C3 pins; their numbers live only in
`node/components/akn_node/include/node_pins.h` (the node is a separate target and does not
include `akn_board`). The notes below are for powering, flashing and logging the C3 board on
the bench (HIL-39). Exact pad silkscreen differs between Super Mini clones: read the board
before wiring; the pin-map rule (§7) applies to AKN main-firmware GPIO definitions, not to
these bench wiring notes.

| Part | Connection | Notes |
| --- | --- | --- |
| ESP32-C3 Super Mini (node) | USB-C port (5 V) **or** 5 V pad from HW-131 | 3.3 V logic. **Never feed 5 V into the 3.3 V pad or a 3.3 V signal pin.** USB-C also gives native USB serial/JTAG for flashing and logs |
| HW-131 USB power board | 5 V rail → C3 5 V pad (or USB-A cable → USB-C) | **Power only**, not a battery and not storage. Share **GND** with the S3/HW-131 rail. Verify the rail with a multimeter before connecting (5 V, not 3.3 V) |
| C3 3V3 pad | 3.3 V output/input of the board's regulator | Use only with a regulated 3.3 V source; the HW-131 5 V rail goes to **5 V**, never to 3V3 |
| CP2102 USB-UART | CP2102 TX → C3 U0RXD, CP2102 RX → C3 U0TXD, GND → GND | **3.3 V TTL only**; cross-connect TX/RX; 3.3 V from CP2102 only if the board is not otherwise powered; do not use CP2102 and USB-C serial at the same time |
| Flashing (USB-C) | `esptool.py --chip esp32c3 -p <port> -b 460800 write_flash @node/build/flash_args` | From `node/build`; hold BOOT + tap RESET if the board does not enter download mode. Serial log usually 115200 baud |
| RC522 (C3, optional, AKN-0036) | 3.3 V supply (board 3V3 pad, **never 5 V**); SCK 4, MOSI 6, MISO 5, CS/SDA 7, RST 3; common **GND** | Read-only identification (UID/ATQA/SAK, no card emulation). 4 MHz SPI2, 3.3 V logic only; MFRC522 modules are **3.3 V-only** — a 5 V supply damages the chip or level-shifts its SPI lines above the C3's 3.3 V pins. Verify the module's VCC silkscreen and use the 3V3 pad |
| IR receiver module (C3, optional, AKN-0036) | RX output → C3 GPIO 1; VCC to 3V3 (**not 5 V**), GND common | 38 kHz demodulating receiver (same class as the V1 module); 3.3 V logic; the existing Flying Fish obstacle sensors are **not** IR remote receivers |
| IR LED + BC337-40 (C3, optional, AKN-0036) | C3 GPIO 0 → 100–330 Ω base resistor → BC337-40 base; collector → IR LED cathode via 100–330 Ω current-limiting resistor; emitter/return → GND; LED anode → 3.3 V | Active-high RMT TX, 38 kHz carrier; external driver is assumed (do not drive the LED directly from the GPIO). Common **GND** with the C3 and the receiver; verify current/range on the bench (calibration note in V2_PLAN §9) |

**C3 Super Mini pin selection (AKN-0036).** Chosen from the clean free pins 0, 1, 3, 4, 5, 6,
7, 10 (seven used, GPIO10 left free):

| Signal | C3 GPIO | Notes |
| --- | --- | --- |
| RC522 SCK / MOSI / MISO | 4 / 6 / 5 | SPI2 at 4 MHz, mode 0, 3.3 V only |
| RC522 CS (SDA/SS) | 7 | Chip select (GPIO7) |
| RC522 RST | 3 | Active-low reset, held high to run |
| IR RX | 1 | RMT RX from the 38 kHz receiver module |
| IR TX | 0 | RMT TX through the BC337-40 driver |
| Free | 10 | Spare clean GPIO |

**Pins that must not be used on the C3 Super Mini:** GPIO2, GPIO8, GPIO9 are strapping/boot
pins (GPIO9 is usually the BOOT button, GPIO8 often carries the onboard LED and samples a
boot strap); GPIO18/19 are native USB D−/D+ (flashing/log console — only reusable if USB is
given up); GPIO20/21 are UART0 RX/TX (the CP2102 console — only reusable if the UART log is
given up); GPIO11–17 are not present on the ESP32-C3. The chosen pins avoid all of these.
Alternatives within the same clean set are noted in V2_PLAN §9 (any assignment must be
changed in `node_pins.h` and this document together).

**Power honesty:** the C3 node is USB/HW-131 powered; there is no battery in V2. The S3 and
the C3 board do not need a shared supply for RF — only the common ground is required when the
CP2102 is used for UART/logs.

---

## 5. Not owned / not a V1 acceptance criterion

The following must not gate V1 acceptance, UI availability or HIL exit:
- microSD card (module exists, **card not owned**; internal FAT storage is the V1 path; HIL
  item recorded `BLOCKED`, not a V1 blocker)
- battery, charger, fuel gauge (**no battery in V1**; USB powered; battery is V4)
- PN532 / PN7160
- nRF24, CC1101, SX1276
- SDR dongle
- USB OTG adapter / USB flash drive
- logic analyser / oscilloscope
- module bus connector / ID EEPROMs
- 2.8" ILI9341 display

Dormant components for these (Sub-GHz, LF, HID, module bus, fwupdate, power) remain in the
tree but are outside V1. The physical checklist ([docs/HIL_CHECKLIST.md](docs/HIL_CHECKLIST.md))
records the owner inventory, wiring (RC522 SPI2 CS 40/RST 41 3.3 V, IR TX 47 / RX 48, ST7789,
CP2102 3.3 V, native USB export), the blocked SD card, no battery and every result box blank
until HIL is actually run.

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
**Separate-target exception:** the ESP32-C3 node firmware (`node/`) is its own ESP-IDF project
and does not include `akn_board`; its optional RC522/IR pin numbers live in one node-side
header, `node/components/akn_node/include/node_pins.h`, used only by `node_nfc.c` (SPI/GPIO)
and `node_ir.c` (RMT), and pinned by `scripts/check_node_policy.py`.
