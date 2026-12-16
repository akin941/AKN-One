# HARDWARE — STARK ONE

Scope: V0 (simulated + breadboard) through V1 (custom PCB). Pin assignments here are
normative — `components/stark_board` is the only place they may be encoded in firmware.

---

## 1. Target selection

| Stage | Hardware |
| --- | --- |
| V0 (simulation) | Wokwi `board-esp32-s3-devkitc-1` configured as the N16R8 SKU: flash 16 MB, PSRAM 8 MB octal — with PSRAM **unused by firmware** through V0.7 (ADR-0014); used, narrowly, by the Wi-Fi/BLE family since STARK-1007 (ADR-0031) |
| V0.x / V1 prototype | ESP32-S3-DevKitC-1 (N16R8 variant preferred) on breadboard |
| V1 hardware | ESP32-S3-WROOM-1-N16R8 module on custom 4-layer PCB |

**Why ESP32-S3** (full rationale in ADR-0001): dual-core 240 MHz, 512 kB SRAM, native
USB (CDC + DFU without a UART bridge), plenty of GPIO after the octal-PSRAM reservation,
excellent `esp_lcd` DMA path for SPI displays, first-class Wokwi simulation, and a
single vendor toolchain for the whole product life.

**Critical module constraint (N16R8):** the WROOM-1 N16R8 uses **octal** PSRAM. GPIO
**26–37 are consumed internally** by the flash/PSRAM interface and are not available on
the module pads. Every pin assignment below avoids that range, so the DevKitC-1
breadboard map and the future PCB map are identical.

Verified against Espressif's ESP32-S3 hardware design guidelines and ESP-IDF's own
`soc/spi_pins.h`: the functionally-required minimum is **GPIO 27–37** — the baseline
flash SPI0/1 IOMUX pins (27–32) plus octal PSRAM's extra DQ4–7/DQS lines (33–37). GPIO
26 is not itself wired to the flash/PSRAM interface. It is included in the reserved
range anyway as a one-pin safety margin, not a functional requirement — no signal in
this pin map needs it, so excluding it costs nothing and reduces the chance of a
mis-remembered "27" becoming a real bug later.

Additionally reserved:

| Pins | Reason |
| --- | --- |
| GPIO 19, 20 | USB D− / D+ |
| GPIO 43, 44 | UART0 TX/RX — the console (Wokwi serial monitor reads this) |
| GPIO 0, 3, 45, 46 | Strapping pins (boot mode, JTAG source, VDD_SPI, ROM msg) |
| GPIO 26–37 | Internal SPI flash + octal PSRAM |

That leaves GPIO 1–18, 21, 38–42, 47, 48 — 25 usable pins, which the map below spends
deliberately.

---

## 2. V0 pin map (normative)

### 2.1 Active in V0

| Signal | GPIO | Direction | Notes |
| --- | --- | --- | --- |
| `TFT_SCLK` | 12 | OUT | SPI2 (FSPI) bus clock |
| `TFT_MOSI` | 11 | OUT | SPI2 MOSI |
| `TFT_MISO` | 13 | IN | SPI2 MISO — unused by the panel, reserved for SD |
| `TFT_CS` | 10 | OUT | Panel chip select |
| `TFT_DC` | 9 | OUT | Data/command |
| `TFT_RST` | 14 | OUT | Hardware reset — **not modelled by Wokwi**, still driven |
| `TFT_BL` | 21 | OUT | Backlight, LEDC PWM — **not modelled by Wokwi** |
| `BTN_UP` | 4 | IN pull-up | Active low |
| `BTN_DOWN` | 5 | IN pull-up | Active low |
| `BTN_LEFT` | 6 | IN pull-up | Active low |
| `BTN_RIGHT` | 7 | IN pull-up | Active low |
| `BTN_OK` | 15 | IN pull-up | Active low |
| `BTN_BACK` | 16 | IN pull-up | Active low |
| `BUZZER` | 17 | OUT | Passive piezo via LEDC, 2–5 kHz |
| `LED_STATUS` | 18 | OUT | Discrete LED + 330 Ω to GND, active high |

### 2.2 Reserved for later milestones (do not reuse)

| Signal | GPIO | Milestone | Notes |
| --- | --- | --- | --- |
| `SD_CS` | 8 | V0.2 | microSD shares SPI2 with the panel |
| `I2C_SDA` | 1 | V0.4 | Shared I²C: NFC, module ID EEPROM, sensors, lab I²C |
| `I2C_SCL` | 2 | V0.4 | |
| `IR_TX` | 47 | V0.3 | RMT TX → IR LED driver — in `stark_board` since STARK-0303 |
| `IR_RX` | 48 | V0.3 | RMT RX ← 38 kHz demodulator (TSOP-class) — in `stark_board` since STARK-0303 |
| `SUBGHZ_CS` | 40 | V0.5/V0.6 | Slot 0 `MOD_CS` (§6); CC1101-class module on SPI2 |
| `SUBGHZ_GDO0` | 41 | V0.5/V0.6 | Slot 0 `MOD_IRQ0` |
| `SUBGHZ_GDO2` | 42 | V0.5/V0.6 | Slot 0 `MOD_IRQ1` |
| `LAB_UART_TX` | 38 | V0.7 | UART1, level-limited, series-protected; a lab pin (§2.4) — in `stark_board` since STARK-0701 |
| `LAB_UART_RX` | 39 | V0.7 | A lab pin (§2.4) — in `stark_board` since STARK-0701 |

**DevKitC-1 caveat:** the on-board addressable RGB LED sits on **GPIO 48** (board rev
v1.0) or **GPIO 38** (rev v1.1). Both are only used from V0.3/V0.7 onward, and in both
cases the conflict is cosmetic (stray LED flicker) rather than functional. On the
custom PCB the conflict disappears. V0 uses neither pin — `LED_STATUS` is a discrete
LED on GPIO 18 so the behaviour is identical in Wokwi and on hardware.

### 2.3 SPI bus policy

One bus, `SPI2_HOST`, shared by panel / SD / Sub-GHz with independent CS lines.

* `stark_board_init()` calls `spi_bus_initialize(SPI2_HOST, …)` once; devices attach
  afterwards.
* Max transfer size sized for one band: `STARK_DISPLAY_WIDTH × BAND_H × 2` bytes (default
  320 × 40 × 2 = 25 600; the panel width comes from the Kconfig panel choice). The breadboard
  kit's CS-less panel has a bus of its own, `SPI3_HOST`, sized the same way (§2.5).
* Clock: 40 MHz for the panel on PCB; **20 MHz on breadboard** — long jumper wires
  will not survive 40 MHz. Kconfig `STARK_DISPLAY_SPI_HZ`.
* SD runs at 20 MHz max and re-negotiates per transaction (the ESP-IDF SPI driver
  handles per-device clocks).
* Sub-GHz (CC1101) tops out at ~6.5 MHz; per-device clock again.

Mixing a display and an SD card on one bus is the known-awkward part: an SD access
during a panel DMA transfer must not interleave. ESP-IDF's `spi_master` bus lock keeps
each device's transactions atomic (and `sdspi` holds the bus across a multi-transaction
SD command); STARK adds no bus mutex, and only `stark_display`, `stark_storage_medium`
and a module driver holding a claim (`stark_module_spi.c`) issue SPI2 transactions
(ARCHITECTURE §8, ADR-0018 §4, ADR-0021).
`stark_board_init()` pulls `SD_CS` up so a card ignores panel traffic before
`stark_storage` attaches it; once attached, the card stays attached and its CS is
driven high whenever it is not addressed. How long an SD command can stall a band
flush, and whether a given breakout releases MISO when deselected, are measured on the
breadboard at V1 (ROADMAP V1 exit 8).

---

### 2.4 Lab pins and pin safety (V0.7, ADR-0023)

The lab tools (GPIO, frequency and duty, I²C, SPI, UART) may only touch pins that
`stark_board` classifies for them. The classification is derived from the pin map above in
`components/stark_board`, never listed elsewhere, and every other GPIO is `RESERVED`:
display, SD, buttons, buzzer, status LED, backlight, I²C, IR, USB, console, strapping and
flash/PSRAM pins are not offered in any mode, not even to read.

| Class | Pins | Offered |
| --- | --- | --- |
| `LAB` | 38, 39 (`LAB_UART_TX/RX`) | always; the UART tool owns them while it runs |
| `SLOT` | a slot's `MOD_CS` and `MOD_IRQ0/1`: 40, 41, 42 for slot 0; none for slot 1 | only while that slot reads `ABSENT` (no ID EEPROM answered); withdrawn at once, and driven to hi-Z, when a module appears or a driver leases the slot |
| `RESERVED` | everything else, and any number outside 0 to 48 | never |

The firmware names the offered pins `LAB_UART_TX`, `LAB_UART_RX`, `MOD0_CS`, `MOD0_IRQ0` and
`MOD0_IRQ1` (board-neutral: slot 0's lines are `SUBGHZ_CS` and `SUBGHZ_GDO0/2` in §2.2, but a lab
tool does not know what a slot carries). A pin that is not offered is refused by the lab service
and again by its transport, before any hardware is touched.

So the board offers two pins, or five with an empty slot 0. This board spends all 25 usable
GPIOs; a header of spare lab pins is a V1 hardware requirement.

* **Drive:** outputs need an explicit confirmation per pin; the firmware uses the weakest
  drive strength (`GPIO_DRIVE_CAP_0`, about 5 mA per ESP-IDF's driver documentation), reads the
  pad back after driving and goes to hi-Z on a mismatch (contention). Every pin is hi-Z, no
  pull, when its app stops. Internal pulls are weak (about 45 kΩ).
* **Levels:** 3.3 V logic only. The pins are **not 5 V tolerant**; RS-232 levels and
  5 V TTL need an external level shifter. The V1 PCB protects the lab UART with series
  resistors and a level limiter; on the breadboard add 330 Ω in series.
* **DevKitC-1 caveat:** GPIO 38 is the on-board RGB LED on board rev v1.1 (GPIO 48 on v1.0,
  which is not a lab pin): driving it lights the LED and the confirmation says "own hardware
  only".
* **Frequency and duty (STARK-0703)** are measured on an input pad from the timestamps of its
  edges, 1 Hz to 50 kHz at 3.3 V logic, with no output and no arm. A faster signal is reported as
  `> 50 kHz, not measured` after a 20 ms gate (the edge interrupt switches itself off after a few
  thousand edges, so a fast clock cannot stall the CPU, but the pad is still not 5 V tolerant), and
  the app measures one pin at a time: wiring `LAB_UART_TX` PWM into `LAB_UART_RX` needs a second tool
  or a signal generator (ADR-0023, 0703 addendum 10).
* **I²C scanner (STARK-0704)** sweeps 0x08 to 0x77 with address-only probes (5 ms each) and reads,
  dumps and writes registers on the shared bus (`I2C_SDA` 1, `I2C_SCL` 2) at 100 or 400 kHz, 3.3 V
  devices only, with the board's pull-ups; every dump and write is confirmed first and logged. Real
  devices, waveforms and bus recovery after a device is pulled are V1 checks.
* **UART tool (STARK-0705)** uses UART1 on `LAB_UART_TX` 38 and `LAB_UART_RX` 39, 3.3 V TTL only (not 5 V
  tolerant: RS-232 and 5 V TTL need a level shifter; on the breadboard put 330 Ω in series with each line), at
  1 200 to 921 600 baud in 8N1, 8E1, 8O1, 8N2 or 7E1. The **monitor never touches the TX pad**; the first send
  or loopback test in a view asks a confirmation naming `LAB_UART_TX` ("own hardware only"), and the line is then
  driven at the weakest drive strength. Both pins belong to the tool while it runs, so the GPIO app cannot drive
  them, and both are hi-Z on leaving. Changing the format while TX is on installs the driver again, which
  releases and routes the TX pad once (a glitch on a wired line: a V1 check). Auto-baud listens to the RX pad
  for up to 2 s. Real baud, levels, an adapter on the other end and the highest baud the edge capture can follow
  (a bit at 921 600 is 1.09 µs) are V1 checks (ROADMAP V1 exit 13).
* **SPI probe (STARK-0706)** talks to a module slot through `stark_module`'s lease, on the slot's own `MOD_CS`
  (slot 0: GPIO 40) over the shared SPI2 bus (MOSI, MISO and SCK as the panel and the card use them), at 100 kHz
  to 4 MHz, SPI mode 0 to 3, 1 to 32 bytes per transaction. It is offered only for a module whose descriptor
  declares `MOD_SPI` and no function bit; a slot with a Sub-GHz, NFC or unknown module is refused, and slot 1
  has no `MOD_CS` at all, so it is refused too. The panel's and the card's chip selects cannot be named by the
  probe. 3.3 V logic only; a SPI breakout's own pull-ups and levels are the user's to check. A real flash's
  JEDEC ID, the panel and the card staying intact while the probe runs (no display corruption, a logic-analyser
  capture of the transaction) and the refusal on a real Sub-GHz module are V1 checks (ROADMAP V1 exit 13).
* **Self-test (STARK-0707)** touches no lab pin. Its module-bus check sends an address-only probe to 0x50 and 0x51 on the shared I²C bus
  (5 ms each, never a write), its storage check writes and deletes one 4 kB file on the card, its RAM check tests one transient block of
  at most 32 kB and its flash check only reads the running image. The display, buzzer and status LED checks are answered by the
  operator. On the breadboard (ROADMAP V1 exit 13): each of the three really observed, the flash and RAM checks on silicon, and the
  report read from a real card.
* **Module ID EEPROMs (0x50, 0x51) are never written** by the I²C tool (ADR-0021 §2; a 16-bit
  register read of one is refused too, since its second byte would be written), the PN532 is not
  touched at all while NFC is confirmed, and the SPI probe is refused on any slot whose module declares a function (ADR-0023 §6).
* The measured current, drive and measurement accuracy are V1 checks
  (`docs/bringup/v1-labtools.md`, ROADMAP V1 exit 13).

---

### 2.5 Breadboard kit (ADR-0045)

A second board variant, Kconfig `STARK_BOARD_DEVKITC1_KIT` (`stark_board_name()` =
`devkitc1-kit`), for the owner's breadboard kit: an ESP32-S3-DevKitC-1 N16R8 with a GMT130-V1.0
1.3" IPS 240x240 ST7789 panel (no CS pin: CS is tied low on the module), an RC522 NFC reader
and an HW-203 SD module on SPI, a 38 kHz IR receiver, an IR LED through a BC337-40, six
buttons, a passive buzzer and an LED with 330 Ω. No PN532, CC1101 or module ID EEPROMs. The
default board (§2.1–§2.4) and the production and emulator images are unchanged. The map lives
in `components/stark_board/board_devkitc1_kit.c`; built by `scripts/build.sh --kit`
(`boards/devkitc1-kit/sdkconfig.defaults`, docs/DEVELOPMENT.md).

| Signal | GPIO | Notes |
| --- | --- | --- |
| SPI2 SCLK / MOSI / MISO | 12 / 11 / 13 | shared bus: SD + RC522 (unchanged pins) |
| SD_CS | 8 | unchanged |
| NFC_CS (RC522 SDA/SS) | 40 | `nfc_spi_cs`; pulled up at boot like `SD_CS` |
| NFC_RST (RC522 RST) | 41 | `nfc_spi_rst`; active-low reset, driven high from boot |
| TFT on SPI3: SCLK / MOSI | 10 / 3 | `tft_sclk`, `tft_mosi`: the panel's own bus, `SPI3_HOST`, no MISO |
| TFT_DC / TFT_RST / TFT_BL | 9 / 14 / 21 | unchanged |
| TFT_CS | -1 | no CS on the GMT130: SPI mode 3, which is why the panel needs a bus of its own |
| Keys UP DOWN LEFT RIGHT OK BACK | 4 5 6 7 15 16 | unchanged |
| BUZZER / LED_STATUS | 17 / 18 | unchanged |
| I2C SDA / SCL | 1 / 2 | unchanged (nothing on it in the kit) |
| IR_TX / IR_RX | 47 / 48 | unchanged |
| LAB_UART TX / RX | 38 / 39 | unchanged |
| module slot 0 / 1 | all -1 | the kit has no module connector or ID EEPROMs |

* **Panel:** `STARK_DISPLAY_PANEL_ST7789_240` (240x240, ESP-IDF's built-in
  `esp_lcd_new_panel_st7789`), 20 MHz on the breadboard. The ST7789 defaults are RGB order,
  colour inversion on, no swap or mirror, X/Y gap 0 (`STARK_DISPLAY_X_GAP`/`_Y_GAP`; a mirrored
  orientation needs an 80-pixel gap). They are the usual values for this module and are
  **unverified** until the kit's bring-up.
* **SPI clocks:** panel 20 MHz on SPI3, RC522 4 MHz on SPI2, SD as §2.3.
* **Lab pins:** the kit offers `LAB_UART_TX/RX` only (§2.4); with no module slot, 40 and 41 belong
  to the RC522 and are `RESERVED`. GPIO 3 (`TFT_MOSI`) is a strapping pin (JTAG source select),
  sampled only at reset, so driving it afterwards is harmless.
* **Emulator:** esp-emu models an ILI9341 only, so the kit image is build-verified (CI
  `firmware-kit`) and never run in the emulator. Its hardware behaviour is unverified until the
  owner's bring-up.

---

## 3. V0 bill of materials (breadboard)

| # | Item | Qty | Note |
| --- | --- | --- | --- |
| 1 | ESP32-S3-DevKitC-1-N16R8 | 1 | USB-C, on-board USB-Serial-JTAG |
| 2 | 2.8" ILI9341 SPI TFT, 320×240 | 1 | Non-touch variant is sufficient; 3.3 V logic |
| 3 | Tactile push buttons 6×6 mm | 6 | To GND, internal pull-ups |
| 4 | Passive piezo buzzer | 1 | Driven by LEDC; series 100 Ω optional |
| 5 | 5 mm LED + 330 Ω | 1 | Status LED |
| 6 | 100 nF decoupling caps | 2–3 | Across panel and buzzer supply |
| 7 | Breadboard + jumpers | – | Keep SPI wires < 10 cm |

Later milestones add: microSD breakout (V0.2), TSOP38238 + IR LED + NPN driver (V0.3),
PN532 or ST25R-class NFC module (V0.4), CC1101 433 MHz module + SMA antenna (V0.6),
Li-ion cell + TP4056-class charger + gauge (V1).

The full V1 prototype list, with quantities, the procedure that needs each part, the
instruments and the prototype circuit values (IR driver, receiver filter, card breakout,
I²C pull-ups, ID EEPROM straps), is [docs/bringup/v1-parts.md](docs/bringup/v1-parts.md)
(STARK-0802, ADR-0024).

### 3.1 Power notes (breadboard)

* Panel backlight draws 60–100 mA — feed it from the DevKit's 3V3 only if the USB
  supply is solid; otherwise a separate LDO. Backlight PWM helps.
* ESP32-S3 Wi-Fi TX peaks ~350 mA; Wi-Fi is off in V0, but the PCB regulator must be
  sized for it regardless (≥ 1 A).
* Total V1 budget estimate: 120 mA idle-with-backlight, 250 mA active, < 1 mA deep
  sleep (V2 work). A 2000 mAh cell targets ≥ 8 h of active use.

---

## 4. Display details

| Property | Value |
| --- | --- |
| Controller | ILI9341 |
| Resolution | 320 × 240, landscape (rotation 1) |
| Colour | RGB565, 16-bit |
| Interface | 4-wire SPI (SCLK/MOSI/CS/DC) + RST + backlight |
| Driver | `espressif/esp_lcd_ili9341` pinned `==2.1.0` (fallback `==2.0.2`, ADR-0004) on top of `esp_lcd_panel_io_spi` |
| Band buffer | 320 × 40 × 2 B = 25 600 B, ×2 for ping-pong DMA |
| Expected full-screen refresh | ~25 ms at 40 MHz SPI (theoretical 153.6 kB ≈ 31 ms wire time) |

Rotation, colour inversion and BGR order differ between ILI9341 panel batches. The
driver exposes Kconfig for `swap_xy` / `mirror_x` / `mirror_y` / `bgr` so a wrong-looking
panel is a config change, not a code change. Wokwi's part uses the canonical
configuration, so the defaults must match Wokwi, with a documented note that a physical
panel may need adjustment at bring-up.

---

## 5. Input details

Six momentary switches to GND, internal pull-ups enabled, sampled at 5 ms (no
interrupts, no external RC). Debounce 20 ms in software (ARCHITECTURE §6.6).

Physical layout (V1 enclosure): D-pad diamond (UP/LEFT/RIGHT/DOWN) with OK at the
centre and BACK to the lower-right of the cluster. In V0 the Wokwi diagram mirrors this
arrangement visually so muscle memory transfers.

Future: a `BOOT` button (GPIO 0) exists on the DevKit and is *not* used as a UI key —
holding it at reset must keep its firmware-download meaning.

---

## 6. Expansion / module bus (V0.5; pinout frozen by STARK-0501, ADR-0021)

A single 12-pin connector carrying:

| Pin | Signal | Note |
| --- | --- | --- |
| 1, 2 | 3V3, GND | 300 mA budget per module |
| 3, 4 | I²C SDA/SCL | Module identification EEPROM lives here |
| 5–7 | SPI SCLK/MOSI/MISO | Shared SPI2 |
| 8 | MOD_CS | Per-slot chip select |
| 9, 10 | MOD_IRQ0/1 | GPIO interrupts (e.g. CC1101 GDO0/GDO2) |
| 11 | MOD_EN | Module power enable / reset |
| 12 | VBAT | Raw battery for modules needing > 3V3 headroom |

Identification: a 24C02-class EEPROM at a fixed I²C address per slot holding a small
descriptor (module ID, revision, capability bits). `stark_module` reads it at boot and
publishes capabilities; apps enable themselves accordingly. This is what makes "plug in
a Sub-GHz module and the radio apps light up" work without firmware edits.

GPIO allocation (ADR-0021 §5):

| Slot | ID EEPROM | `MOD_CS` | `MOD_IRQ0` | `MOD_IRQ1` | `MOD_EN` |
| --- | --- | --- | --- | --- | --- |
| 0 | 0x50 | 40 (`SUBGHZ_CS`) | 41 (`SUBGHZ_GDO0`) | 42 (`SUBGHZ_GDO2`) | none: tied high on the prototype |
| 1 | 0x51 | none: identification only | none | none | none |

**The CC1101 module (ADR-0022, STARK-0601).** Slot 0's EEPROM declares `SUBGHZ | MOD_SPI |
MOD_IRQ` (`0x38`). `MOD_CS` is the chip's `CSn`; `MOD_IRQ0` carries `GDO0` and `MOD_IRQ1`
carries `GDO2`. The chip runs in asynchronous serial mode: `GDO2` is the demodulated data
out of the chip (`IOCFG2` 0x0D) and `GDO0` is the data into the chip while transmitting
(`IOCFG0` 0x2D; high impedance, 0x2E, while receiving). The clock is the module's 26 MHz
crystal, which the frequency and data-rate registers assume. The firmware reads `PARTNUM`
(0x00) and `VERSION` (0x14, or 0x04 on early silicon) before it believes the module is a
CC1101. After chip select the CC1101 pulls `MISO` low when its crystal is stable
(`CHIP_RDYn`); the firmware does not yet wait for that edge, so the module's real reset
and start-up timing is a V1 measurement (`docs/bringup/v1-subghz.md`, STARK-0606).

**The LF lab module (ADR-0034, ADR-0035, STARK-1104).** Slot 0's EEPROM declares `LF125 |
ONEWIRE | MOD_SPI | MOD_IRQ` (`0x318`, id `0x0C01`). `MOD_IRQ0` drives the 125 kHz carrier
(LEDC channel 3, a steady 50 % square wave into the module's coil driver, on only during a read);
`MOD_IRQ1` takes the envelope comparator's output into an RMT receive channel; `MOD_CS` is the
1-Wire data line, open drain, with the module's 4.7 kΩ pull-up (`MOD_SPI` here means only that the
module uses its chip-select line: nothing attaches it to SPI2). Read-only: no tag is emulated or
written, and only read and convert commands reach the 1-Wire bus. The coil, driver, detector and
comparator values are a V1 parts task; until then this is the wiring the firmware assumes, checked at
bring-up.

All 25 usable GPIOs are already allocated (§1, §2), and the connector has no presence
pin. `MOD_EN` and the lines of a second wired slot are open until the V1 board. IR stays
onboard on its own pins; the PN532 is a bus device at 0x24 with no EEPROM of its own.

---

## 7. RF / regulatory notes

* Sub-GHz work targets the **433.05–434.79 MHz** SRD band. In Turkey and the EU this
  band carries duty-cycle and ERP limits (commonly ≤ 10 mW ERP and ≤ 10 % duty cycle
  for the general SRD sub-band). Transmit features must be rate-limited in firmware and
  must default to **receive-only**. The firmware's fixed limits (ADR-0022 §5–6):
  433.05–434.79 MHz only, `PATABLE` 0x60 (about 0 dBm conducted), at most 360 s of
  transmission per rolling hour plus an off-time of 9× each transmission, ≤ 2 s and
  ≤ 2048 symbols per transmission, one transmission per confirmation (`subghz_txpolicy.c`,
  STARK-0605). The data line (GDO0) is driven only during a transmission and ends low, which in
  OOK means no carrier; the first transmission after a boot waits out an 18 s off-time. Power and on-air time are measured on a spectrum analyser at V1
  (docs/bringup/v1-subghz.md).
* IR emission is unregulated but line-of-sight; IR TX is limited to our own devices.
* NFC operates at 13.56 MHz with a compliant reader module; no custom antenna design
  before V1 hardware.
* Antenna choice, matching and any conducted/radiated testing are V1-hardware concerns.
  Until then all RF modules are off-the-shelf certified modules.

See [docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md) for the *use* policy that sits on
top of these technical limits.

---

## 8. Flash layout (16 MB, dual-OTA)

The N16R8's 16 MB flash carries a dual-OTA partition table (`partitions.csv`,
ADR-0040), replacing the single `factory` slot used through V1. Offsets are left
blank so `gen_esp32part.py` packs them and aligns the two app slots to 64 kB.

| Partition  | Type | SubType | Size  | Role |
| ---        | ---  | ---     | ---   | --- |
| `nvs`      | data | nvs     | 24 kB | Non-volatile settings store |
| `phy_init` | data | phy     | 4 kB  | RF calibration data |
| `otadata`  | data | ota     | 8 kB  | Boot-slot selector (two sectors) |
| `ota_0`    | app  | ota_0   | 4 MB  | Application slot A |
| `ota_1`    | app  | ota_1   | 4 MB  | Application slot B |
| `fwstage`  | data | fat     | 4 MB  | FAT volume for a USB-staged image |

≈ 12 MB of the 16 MB part is used; the rest is spare. The bootloader selects the
running app through `otadata`. A freshly applied image boots `ESP_OTA_IMG_PENDING_VERIFY`
and must self-confirm (`esp_ota_mark_app_valid_cancel_rollback`, wired in STARK-1503) or
the bootloader rolls back to the other slot on the next reset
(`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`). Anti-rollback
(`CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK`) refuses an image whose secure version is below
the running one; the secure version starts at 0 and boot only reads it, so a normal flash
always boots. Secure boot stays a later V1-fuse decision (ADR-0040 revisit trigger).

`fwstage` is the FAT volume the armed USB MSC interface exposes so the owner can copy
`firmware.bin` onto it from any OS with no host driver (ADR-0040 §4). Every emulator image
is built from this production table and appends its own `emufat` row (the test `/sd`
volume, ADR-0037) and nothing else; `scripts/check_emu_image.py` enforces that.

## 9. Path to the custom PCB (V1 hardware)

1. Freeze the V0.7 pin map (this document) — no further pin churn.
2. KiCad schematic: MCU module, USB-C + ESD + CC resistors, 3V3 regulator, Li-ion
   charger + protection + fuel gauge, panel FPC connector, button matrix (direct GPIO),
   buzzer driver, microSD, IR front-end, module connector, test points.
3. Design rules: 4 layers (SIG/GND/PWR/SIG), 50 Ω single-ended for USB, keep SPI < 50 mm,
   ground pour under the panel flex, no traces under the module antenna keep-out.
4. DFM: JLCPCB-class 4-layer, 0.2 mm/0.2 mm, assembled where practical.
5. Bring-up order: power rails → USB enumeration → flash/boot → display → buttons →
   SD → radios. Each step is a line item in the hardware test checklist ([TESTING.md]).

## 10. Enclosure (V1 enclosure)

Two-part clamshell, M2 heat-set inserts, silicone or PCB-mounted tactile keycaps,
light-pipe for the status LED, microSD and USB-C access cutouts, module bay on the top
edge. First iteration is FDM-printed for fit, second is resin for finish. Mechanical
constraints (board outline, connector positions, button heights) must be exported from
KiCad *before* the enclosure work starts.
