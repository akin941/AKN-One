# AKN ONE

An attack-oriented cyberdeck for cybersecurity testing and penetration analysis.

AKN ONE is an ESP32-S3 based handheld security tool: a colour TFT UI, a 6-key navigation
cluster, and a comprehensive suite of **attack applications** (Wi-Fi deauth/jamming/evil-portal,
network spoofing, Bluetooth flooding, RFID/NFC cloning/emulation, RF jamming) built on a clean,
extensible firmware architecture. It is designed for offensive security testing — not just
detection or education — maximizing the use of every available component across all versions.

> **Status: V0.7 complete (software / lab-protocol-verified; no pad has been driven, no wire measured and no real peripheral has answered on real hardware, physical lab-tool checks at V1)**
> (STARK-0701 … 0708, ADR-0023; V0.6: STARK-0601 … 0606, ADR-0022; V0.5: STARK-0501 … 0505, ADR-0021;
> V0.4: STARK-0401 … 0405, ADR-0020; V0.3: STARK-0301 … 0307, ADR-0019; V0.2: STARK-0201 … 0207,
> ADR-0018; V0.1: STARK-0100 … 0110; V0: STARK-0001 … 0021). On top of V0.6's Sub-GHz module, V0.7
> adds the everyday bench tools, behind one pin-safety service:
> - **GPIO**: read, drive, toggle, pulse, pull and PWM out on the pins `stark_board` offers (the two
>   lab UART pins, and an empty module slot's three), with weakest drive strength, a confirmation
>   before any drive, a read-back that releases a contended pin, and frequency and duty measured
>   from timestamped edges (1 Hz to 50 kHz);
> - **I2C**: an address-only scanner with known-device hints, register read, a confirmed dump and
>   confirmed writes, and refusals for the module ID EEPROMs and the NFC reader;
> - **SPI**: a one-transaction probe on a leased module slot, refused on any slot a driver owns;
> - **UART**: a hex/ASCII monitor, send, a 64-byte loopback test, auto-baud and logging to the card;
> - **Self-Test**: automated RAM, flash, settings, storage, module-bus and event checks, four
>   operator-attested checks recorded as `attested` and never `pass`, and a bounded report to the card.
>
> Eighteen apps. Validation is free and local: host tests with spec-derived vectors from an
> independent Python reference, the production services run against a **test-only pad, bus, SPI and
> UART model** at one transport seam, the pinned ESP-IDF build, and the firmware in Espressif's
> esp-emulator. Neither the model nor the emulator has a pad that moves, a drive strength, a clock edge
> or a real device. The offered pins on the board, drive and contention, PWM and measurement accuracy
> against a reference, real I²C and SPI parts, the UART against an adapter and the self-test on silicon
> are V1 hardware gates (`docs/bringup/v1-labtools.md`, ROADMAP V1 exit 13), alongside the Sub-GHz module
> (`docs/bringup/v1-subghz.md`), the PN532 and antenna (`docs/bringup/v1-nfc.md`), the module connector
> (`docs/bringup/v1-modules.md`), the IR front-end (`docs/bringup/v1-ir.md`) and the real microSD card
> (docs/measurements.md). Earlier milestones: V0.6 added the Sub-GHz module (RSSI meter, band scan,
> capture, decoders, and replay of our own captures behind fixed transmit limits); V0.5 the module bus;
> V0.4 NFC; V0.3 infrared; V0.2 storage and settings.
>
> **V2 Wi-Fi/BLE analysis: complete (software / emulator-verified, 2026-12-04; STARK-1001 … 1009,
> ADR-0027 … 0033).** A receive-only instrument on the ESP32-S3's own radios: promiscuous 802.11 and
> passive BLE discovery, a channel/RSSI survey, the AP and device lists with each one's dissected
> header fields, and the survey saved to the card (`docs/wifi-format.md`). There is no transmit
> path in the tree, and `scripts/check_radio_rx.py` fails CI if one appears. esp-emu runs neither
> radio, so the app path runs on a radio test image with fake transports; real scanning, the real
> stacks' memory, PSRAM stacks under flash writes and RF are V1 gates (`docs/bringup/v1-radio.md`,
> ROADMAP V1 exit 14).
>
> **V2 RFID/1-Wire: complete (software / emulator-verified, 2026-12-05; STARK-1100 … 1108,
> ADR-0034, ADR-0035).**
> * **What it does.** An LF lab module reads our own 125 kHz EM4100 tags and HID Prox cards,
>   scans its 1-Wire bus for iButtons and DS18B20 thermometers, and saves a read to the card
>   (`docs/lf-format.md`).
> * **Read-only by construction.** The firmware cannot emulate, clone or write a tag or a device,
>   and `scripts/check_lf_ro.py` fails CI if that changes.
> * **How it was tested.** esp-emu has no coil and no bus, so the path runs on an LF test image
>   with a fake transport.
> * **What is left for V1.** Real tags, the coil, the 1-Wire timing and the card are V1 gates
>   (`docs/bringup/v1-lf.md`, ROADMAP V1 exit 15).
>
> **V2 USB-HID: complete (software / emulator-verified, 2026-12-05; STARK-1200 … 1208,
> ADR-0036, ADR-0037).**
> * **What it does.** A keyboard on the native USB port types the user's own `stark-hid v1`
>   scripts from the card into the user's own computer (`docs/hid-format.md`).
> * **The limits.** It is armed only from the HID Keyboard app and needs a confirmation for each
>   run. It is visible while it types, any key aborts, and it runs under fixed limits
>   (SECURITY_SCOPE §4.8). `scripts/check_hid_policy.py` fails CI if any of that changes.
> * **How it was tested.** esp-emu has no USB device, so the path runs on a USB test image whose
>   host is a fake.
> * **What is left for V1.** Real hosts, typing accuracy and abort latency are V1 gates
>   (`docs/bringup/v1-hid.md`, ROADMAP V1 exit 16).
>
> **V2 power management, part 1: complete (software / emulator-verified, 2026-12-06; STARK-1300 …
> 1305, ADR-0038).**
> * **The screen.** It dims, then turns off when idle (Settings → "Screen off", 2 min by
>   default). The key that wakes a dark screen is consumed, so a dark screen never acts on a key.
> * **Visible work.** A running app worker, such as a HID run, a save or a scan, holds the screen
>   on.
> * **Light sleep.** Automatic light sleep was evaluated and left off: its internal-RAM cost
>   breaks the 200 kB floor on a test image.
> * **What is left for V1.** The battery waits for the V1 parts. The backlight current and the
>   timings on hardware are V1 gates (`docs/bringup/v1-power.md`, ROADMAP V1 exit 17).
>
> **V1 breadboard kit: software complete (2026-12-13; STARK-1600 … 1605, ADR-0045).** The
> owner's parts run the same firmware as a board variant (`scripts/build.sh --kit`):
> * a DevKitC-1 N16R8;
> * a 1.3" ST7789 240×240 panel on its own SPI bus;
> * an RC522 reader beside the PN532 path.
>
> Every screen lays out at 240 px. The build guide, in Turkish with a PDF, is in
> [docs/bringup/kit/](docs/bringup/kit/). Nothing on the kit's hardware is verified yet.
>
> **V2 USB firmware update: complete (software / emulator-verified, 2026-12-12; STARK-1500 … 1507,
> ADR-0040 … ADR-0044).**
> * **What it does.** The owner arms Update firmware, and the device shows one removable disk on
>   its native USB port. They copy a released `firmware.bin` onto it. The device verifies the
>   image (project, version, size, SHA-256) and shows it, and writes it to the other slot only
>   after a confirmation that names the hash.
> * **Recovery.** The new slot boots pending and confirms itself once the UI runs. An image that
>   never gets there is rolled back by the bootloader. Anti-rollback is on.
> * **The limits.** The USB stack is installed only while the app is armed. Nothing is written
>   before the whole image verifies. A wired `idf.py flash` is unchanged and always the way back.
> * **How it was tested.** The core is host-tested. The whole path runs on a fwupdate test image
>   whose host is a fake: a good image applied and confirmed, bad ones refused, and three applies
>   in a soak.
> * **What is left for V1.** Real enumeration, the copy, flash timing and a power loss during the
>   apply are V1 gates (`docs/bringup/v1-fwupdate.md`, ROADMAP V1 exit 18).
>
> **V2 host tools: complete (2026-12-10; STARK-1400 … 1404, ADR-0039).** `tools/starkcard`, a
> standard-library-only, read-only Python tool: `check`, `show` and `export --json` over every
> file the device writes to the card (the ir, rf and nfc captures, the Wi-Fi/BLE survey, the LF
> read, the HID record and HID scripts). A file is recognised by its header line. It is held to
> the firmware by `test/host/gen_card_fixtures.c`, which writes one file of each kind with the
> firmware's own writers for the host test to check (`docs/host-tools.md`).

## Documents

| Document | Purpose |
| --- | --- |
| [PROJECT.md](PROJECT.md) | Product definition, scope, goals, non-goals, glossary |
| [ARCHITECTURE.md](ARCHITECTURE.md) | Firmware layering, components, APIs, threading & memory model |
| [HARDWARE.md](HARDWARE.md) | Target hardware, pin map, electrical constraints, BOM, PCB path |
| [docs/host-tools.md](docs/host-tools.md) | `starkcard`: read, check and export the card's files on a PC |
| [WOKWI.md](WOKWI.md) | Simulation as a first-class dev environment: setup, `diagram.json`, limits |
| [ROADMAP.md](ROADMAP.md) | Milestones V0 → V2 with entry/exit criteria |
| [TASKS.md](TASKS.md) | Implementation backlog — small, testable, dependency-ordered tasks |
| [DECISIONS.md](DECISIONS.md) | Architecture Decision Records (ADR-0001 …) with rejected alternatives |
| [TESTING.md](TESTING.md) | Test strategy, quality gates, CI pipeline definition |
| [docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md) | Authorised-use policy: what this device will and will not do |
| [AGENTS.md](AGENTS.md) | Working agreement for coding agents (OpenCode) and humans |

## Quick orientation

* **MCU:** ESP32-S3 (DevKitC-1 for V0, ESP32-S3-WROOM-1 N16R8 on the custom PCB)
* **Framework:** ESP-IDF v6.1 (pinned), C11, CMake
* **Display:** ILI9341 2.8" 320×240 SPI, driven through `esp_lcd`
* **UI:** in-house `stark_gfx` + `stark_ui` (LVGL deliberately deferred — see ADR-0005)
* **Validation:** host tests + Espressif's esp-emulator running the *same* build
  artifact as real hardware, locally and in CI; Wokwi optional (ADR-0017)
* **First milestone (V0):** boot → display → 6 buttons → menu → buzzer, in Wokwi

## Where to start

Read [PROJECT.md](PROJECT.md), then [ARCHITECTURE.md](ARCHITECTURE.md), then
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) to build, test and simulate. New work starts
from the next unfinished task in [TASKS.md](TASKS.md).

## Use policy

AKN ONE is developed for use on hardware we own, our own RF/NFC/IR test rigs,
lab environments, CTF systems, and systems we are explicitly authorised to test or attack.
See [docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md) — it defines the boundaries of
attack tool design, not a disclaimer.
