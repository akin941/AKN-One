# AKN ONE — Development Guide

This document describes how to set up the development environment, build the
firmware, flash it to hardware, and use the Docker-based reproducible build path.

## Pinned Versions (verified 2026-09-15)

| Component          | Version / Tag    | Notes |
|--------------------|------------------|-------|
| ESP-IDF            | **v6.1**         | Latest stable minor release; Docker image `espressif/idf:v6.1` |
| ILI9341 component  | **==2.1.0**      | Pinned in `components/akn_display/idf_component.yml` (fallback `==2.0.2`, ADR-0004); 2.1.0 builds and runs on v6.1 (AKN-0015), no fallback needed |
| Unity (host tests) | **2.5.2**        | Vendored in `test/host/unity/` |
| clang-format       | **17+**          | Matches `.clang-format` style |

ESP-IDF v6.1 was released 2026-08-27 (commit `fff9895`). The `.idf-version` file in the
repository root records the pinned tag. `scripts/setup.sh` enforces this version.

---

## 1. Local ESP-IDF Installation (macOS / Linux)

### 1.1 Prerequisites

- **macOS**: Homebrew (`brew`), Python 3.10+
- **Linux**: `build-essential`, `python3`, `python3-venv`, `git`

### 1.2 Install ESP-IDF v6.1

```bash
# Clone ESP-IDF v6.1 with submodules
git clone -b v6.1 --recursive https://github.com/espressif/esp-idf.git ~/esp/v6.1

# Install tools and dependencies
cd ~/esp/v6.1
./install.sh esp32s3

# Source the environment (add to ~/.zshrc / ~/.bashrc for persistence)
. ./export.sh
```

Verify:
```bash
idf.py --version
# Expected: ESP-IDF v6.1
```

### 1.3 Verify with the project check script

```bash
cd /path/to/akn-one
scripts/setup.sh
scripts/check.sh
```

---

## 2. Docker Build (Reproducible, No Local Install Required)

The Docker path uses the official Espressif image pinned to v6.1. This is the
exact environment used by CI.

```bash
# One-time: pull the image (also done automatically on first build)
docker pull espressif/idf:v6.1

# Build
scripts/build.sh --docker
```

The script mounts the project at `/p` inside the container and runs `idf.py build`.

### 2.1 Interactive Docker Shell

```bash
docker run --rm -it \
    -v "$PWD:/p" \
    -w /p \
    espressif/idf:v6.1 \
    bash
```

Inside the container, `idf.py`, `wokwi-cli`, and all ESP-IDF tools are available.

---

## 3. Build

### 3.1 Local Build

```bash
# First time only: configure target and load defaults
idf.py --target esp32s3 build
# Subsequent builds
idf.py build
```

### 3.2 Docker Build (Recommended for Reproducibility)

```bash
scripts/build.sh --docker
```

### 3.3 Breadboard Kit Build (ADR-0045)

The owner's breadboard kit (HARDWARE.md §2.5: 240x240 ST7789 on its own SPI3 bus, RC522 + SD on
SPI2) is the production firmware with one more defaults file,
`boards/devkitc1-kit/sdkconfig.defaults` (kit board, ST7789 panel, 20 MHz panel clock):

```bash
scripts/build.sh --docker --kit     # -> build/kit/ (its own build/kit/sdkconfig)
```

The root `sdkconfig` and `build/` of the production build are not touched. Docker on macOS
cannot reach the USB port, so flash with a local esptool (`python3 -m pip install esptool`),
from `build/kit`, where `flash_args` lists the bootloader, partition table, OTA data and app
at their offsets:

```bash
cd build/kit && python3 -m esptool --chip esp32s3 -p PORT -b 460800 write_flash @flash_args
```

`PORT` is the DevKitC-1's serial port (`/dev/cu.usbserial-*` or `/dev/cu.usbmodem*` on macOS).
CI (`firmware-kit`) builds the kit with zero warnings and uploads these files as
`akn-one-kit-firmware`. The emulator never runs this image (esp-emu models an ILI9341
only): its hardware behaviour is unverified until bring-up. For the full physical sequence
(kit build, esptool venv `erase_flash` + `write_flash @flash_args`, first boot and every
V1 check) use [HIL_CHECKLIST.md](HIL_CHECKLIST.md); HIL has not been run yet.

### 3.4 Build Output

- ELF: `build/akn-one.elf`
- Binary images: `build/flash_*_40m.bin`, `build/partition_table.bin`
- `flasher_args.json` (used by Wokwi)
- Size report: `idf.py size`

---

## 4. Flash to Hardware

### 4.1 DevKitC-1 (ESP32-S3-DevKitC-1-N16R8)

Connect the board via USB-C. It enumerates as a USB-Serial-JTAG device (CDC/ACM).

```bash
# Find the port (macOS: /dev/cu.usbserial-*, Linux: /dev/ttyUSB* or /dev/ttyACM*)
ls /dev/tty.*

# Flash all partitions
idf.py -p /dev/tty.usbserial-XXXX flash
# Or with Docker:
docker run --rm -v "$PWD:/p" -w /p --device /dev/tty.usbserial-XXXX \
    espressif/idf:v6.1 idf.py -p /dev/tty.usbserial-XXXX flash
```

The bootloader, partition table, and application are flashed in one step.

### 4.2 Updating over USB (V2, ADR-0040)

The owner can also update without a wired flash: open **Update firmware**, choose **Arm**, and copy
`build/akn-one.bin` onto the removable disk that appears, as `firmware.bin`. Eject it, choose
**Check**, then **Apply**, and confirm the SHA-256. The image goes to the other OTA slot, boots
pending, and confirms itself, or the bootloader rolls it back.

Status: software / emulator-verified (2026-12-12). Real USB, real flash timing and power-loss
recovery are **UNVERIFIED** until `docs/archive/legacy-bringup/v1-fwupdate.md` is run. A wired `idf.py flash`
writes `ota_data_initial.bin` too, so it always boots `ota_0` again: it is the recovery path.

---

## 5. Serial Monitor

### 5.1 Local

```bash
idf.py -p /dev/tty.usbserial-XXXX monitor
# Exit: Ctrl+]
```

### 5.2 Docker

```bash
docker run --rm -it \
    -v "$PWD:/p" \
    -w /p \
    --device /dev/tty.usbserial-XXXX \
    espressif/idf:v6.1 \
    idf.py -p /dev/tty.usbserial-XXXX monitor
```

Baud rate is 115200 (UART0, GPIO 43/44) as per `CONFIG_ESP_CONSOLE_UART_DEFAULT=y`.

---

## 6. Wokwi Simulation

The simulator runs the **same build artifact** as real hardware (ADR-0010).
There is **no separate simulator firmware** — the production ESP-IDF build is used directly.

### 6.1 Expected Serial Boot Banner

When the simulation starts, the serial monitor (UART0, 115200 baud) will show:

```
boot: akn-one <version> idf=v6.1 heap=<bytes>
boot: build: <timestamp> chip: esp32s3 rev: <n>
```

Where:
- `<version>` = git describe tag (e.g., `d090530-dirty`) or `dev`
- `<bytes>` = free internal heap at boot (typically ~200 KB+ with PSRAM disabled)
- `<timestamp>` = UTC build timestamp (ISO 8601)
- `<n>` = chip revision (0 for rev 0, etc.)

This output comes from `main/akn_main.c` via `akn_log` and is the **same binary** flashed to hardware.

### 6.2 VS Code Extension (Interactive)

1. Install the "Wokwi for VS Code" extension.
2. Open the repository root (contains `diagram.json`, `wokwi.toml`).
3. Press `F1` → **Wokwi: Start Simulator**.
4. The simulator loads `build/flasher_args.json` (bootloader + partition table + app) and `build/akn-one.elf`.
5. Serial output appears in the Wokwi terminal pane.

### 6.3 Headless CLI (CI / Automation)

```bash
# One-time
npm install -g wokwi-cli

# Build first, then run
scripts/build.sh --docker
wokwi-cli . --timeout 20000 --scenario test/scenarios/v0-boot-and-menu.yaml
```

The CI workflow (`.github/workflows/ci.yml`) runs scenarios via the GitHub Action
`wokwi/wokwi-ci-action`.

### 6.4 Circuit Diagram (AKN-0003 baseline)

`diagram.json` contains only the board (`board-esp32-s3-devkitc-1`) configured as the
target SKU **ESP32-S3-WROOM-1-N16R8**:

```json
{
  "type": "board-esp32-s3-devkitc-1",
  "id": "esp",
  "attrs": { "flashSize": "16", "psramSize": "8", "psramType": "octal" }
}
```

Plus a status LED on GPIO 18, driven by the AKN-0008 heartbeat (1 Hz, 10 % duty —
a 100 ms blink once a second).
Plus the six keys (AKN-0012): `btn_up`/`btn_down`/`btn_left`/`btn_right`/`btn_ok`/`btn_back`
push buttons, D-pad layout, `bounce: "1"`, each wired from its GPIO to GND. Pressing
one logs `key: <NAME> press`, then `release` and `short`/`long` (plus `repeat` while a
direction key is held).
Plus the ILI9341 panel (AKN-0015): `lcd`, `wokwi-ili9341`, rotated 90° so the 320×240
landscape image reads upright; SCK/MOSI/MISO/CS/D-C/VCC/GND wired, RST and LED left
unconnected (Wokwi models neither; firmware still drives them). Boot draws the colour-bar
test pattern: red, green, blue, yellow, cyan, magenta, white, black left to right, a 1 px
white border and a white marker top-left.

> **Display SPI clock:** `CONFIG_AKN_DISPLAY_SPI_HZ` defaults to 40 MHz (production
> PCB, ARCHITECTURE §9). On a **breadboard, set it to 20 MHz**
> (`idf.py menuconfig` → AKN → Display SPI clock = `20000000`): long jumper wires do
> not survive 40 MHz. Wokwi runs at either.

Plus the passive buzzer (AKN-0020): `bz`, `wokwi-buzzer` (`volume: "0.1"`) from GPIO 17
to GND, driven by `akn_buzzer` on LEDC channel 0 — a 20 ms click on each menu
selection change, a 60 ms low buzz on BACK at the root.

The two-level launcher ("AKN ONE") lists categories first; OK opens a category's app
list, OK launches, BACK returns and keeps the category/app selection.

### 6.5 PSRAM Note

The diagram declares `psramSize: "8"` and `psramType: "octal"` to match the physical
N16R8 module. However, the firmware builds with `CONFIG_SPIRAM` **off** (ADR-0014).
This proves V0 runs on the production SKU without using PSRAM.
`psramType` is set but **not confirmed** in Wokwi's public docs — if the simulator
ignores or rejects it, the attribute will be dropped and the result recorded in
[WOKWI.md §4](../WOKWI.md).

### 6.6 Production vs. akn-one-lab

This repository contains the **production ESP-IDF firmware**. The separate
`akn-one-lab` (if it exists) uses Arduino/PlatformIO for rapid hardware
bring-up experiments. They share no source code, no build system, and no
configuration. Do not copy code or config between them.

---

## 7. Code Quality Gates

All scripts use `set -euo pipefail` and return non-zero on errors.

| Script            | Purpose |
|-------------------|---------|
| `scripts/setup.sh`   | Verify ESP-IDF version matches `.idf-version` |
| `scripts/build.sh`   | Build locally or via `--docker`; `--kit` builds the breadboard kit into `build/kit` (§3.3, ADR-0045) |
| `scripts/fmt.sh`     | Format sources with clang-format (`--check` for CI) |
| `scripts/check.sh`   | Repository structure, shell syntax, ADR-0010 compliance, layer rules, script unit tests |
| `scripts/check_layers.py` | Component dependency layer rules (ARCHITECTURE §10, AKN-0100) |
| `scripts/test_host.sh` | Host unit tests (added by AKN-0005) |
| `scripts/test_emu.sh` | Emulator scenarios (`test/emu/*.toml`) on the production image — mandatory, free (docs/VALIDATION.md); `--image storage` runs `test/emu/storage/*.toml` on the storage test image (`scripts/build.sh --docker --emu-storage`, ADR-0018); `--image radio` runs `test/emu/radio/*.toml` on the radio test image (`--emu-radio`, ADR-0032); `--image lf` runs `test/emu/lf/*.toml` on the LF test image (`--emu-lf`, ADR-0035); `--image usb` runs `test/emu/usb/*.toml` on the USB test image (`--emu-usb`, ADR-0037); `--image fwupdate` runs `test/emu/fwupdate/*.toml` on the firmware-update test image (`--emu-fwupdate`, ADR-0044); `scripts/test_emu.sh test/emu/power/*.toml` runs the power scenes on production (minutes of idle each, ADR-0038) |
| `scripts/check_emu_image.py` | Proves a test image differs from the production build only by its own contract: `--image storage` (five substitutions, ADR-0023) or `--image radio` (the two radio transports and the storage medium, ADR-0032/0033) or `--image lf` (the LF transport, the module EEPROM transport and the storage medium, ADR-0035) or `--image usb` (the USB transport and the storage medium, ADR-0037) or `--image fwupdate` (the staging volume's MSC component, with production's partition table exactly, ADR-0044) |
| `scripts/install_esp_emu.sh` | Fetch the pinned esp-emulator and verify its SHA-256 |
| `python3 -m akncard …` | From `tools/`: read, `check`, `show` or `export --json` the card's files (ADR-0039, docs/host-tools.md). Standard library only, read-only. Held to the firmware by the host test `akn_akncard_fixtures` |
| `scripts/test_wokwi.sh` | Headless Wokwi scenarios — optional (ADR-0017) |

Run locally before pushing:
```bash
scripts/check.sh
scripts/fmt.sh --check
scripts/build.sh          # or scripts/build.sh --docker
```

**Host tools without a system install (AKN-0801).** The host tests need CMake and,
for `--coverage`, gcovr; a git-ignored virtual environment at the repository root
provides both:
```bash
uv venv --seed .venv && .venv/bin/python -m pip install cmake gcovr
PATH=.venv/bin:$PATH scripts/test_host.sh
```
`scripts/fmt.sh` skips `.venv/` (the bundled Python headers are not ours) and runs on
macOS's bash 3.2. The formatter must be clang-format 18.x, the version CI's
ubuntu-24.04 lint job installs; where the host has another version, run it from an
`ubuntu:24.04` container with `clang-format` installed, mounting the tree at `/p`
(`docker run --rm -v "$PWD":/p -w /p <image> scripts/fmt.sh --check`). Such an image is
a local convenience and is not part of the repository.

---

## 8. Project Structure Overview

```
akn-one/
├── .idf-version              # Pinned ESP-IDF tag (v6.1)
├── CMakeLists.txt            # ESP-IDF project root
├── sdkconfig.defaults        # Shared Kconfig defaults
├── sdkconfig.defaults.esp32s3 # ESP32-S3 target-specific defaults
├── partitions.csv            # V2 dual-OTA: nvs, phy_init, otadata, ota_0/1, fwstage (ADR-0040)
├── main/
│   ├── CMakeLists.txt        # Main component registration
│   └── akn_main.c          # Minimal app_main (AKN-0001)
├── components/               # Firmware components (AKN-0002+)
├── apps/                     # Application modules (AKN-0019+)
├── test/
│   ├── host/                 # Host unit tests (AKN-0005+)
│   └── scenarios/            # Wokwi CI scenarios (AKN-0021+)
├── scripts/                  # Build & check automation
├── docs/                     # Documentation
└── wokwi.toml, diagram.json  # Wokwi config (AKN-0003+)
```

---

## 9. Troubleshooting

| Symptom | Resolution |
|---------|------------|
| `scripts/setup.sh` fails with version mismatch | Install ESP-IDF v6.1 or use `--docker` |
| `idf.py build` fails with "No such file" | Run `idf.py --target esp32s3 set-target` first |
| Docker build: "permission denied" on output files | Script uses `-e HOST_UID=$(id -u) -e HOST_GID=$(id -g)` |
| `clang-format` not found | `brew install clang-format` (macOS) or `apt install clang-format-17` (Linux) |
| Wokwi: "flash size mismatch" | Verify `CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y` in `sdkconfig.defaults` |
| Serial monitor shows garbled text | Ensure 115200 baud, 8N1, no flow control |

---

## 10. Useful Commands Cheat Sheet

```bash
# Clean build
idf.py fullclean

# Size report
idf.py size

# Menuconfig (interactive Kconfig)
idf.py menuconfig

# Generate compile_commands.json for clangd
idf.py reconfigure

# Run only host tests (when available)
scripts/test_host.sh

# Run the emulator scenarios (mandatory, free)
# test_emu.sh passes each image's ELF via --elf: esp-emu 1.5 needs it to intercept the
# BLE controller (otherwise btController spins to the task watchdog). esp-emu's own
# [INFO]/[WARN] host diagnostics are filtered from scenario logs; `Firmware abort` is
# forbidden. Boot internal heap floor 200 000 B; current production baseline 212 952 B
# (diag: mem boot int=212916 int_min=212800; large zero-init statics in PSRAM via
# EXT_RAM_BSS_ATTR, ADR-0080, ADR-0083).
scripts/test_emu.sh

# The storage test image and its scenarios (ADR-0018)
scripts/build.sh --docker --emu-storage
python3 scripts/check_emu_image.py
scripts/test_emu.sh --image storage

# The radio test image and its scenarios (ADR-0032, ADR-0033)
scripts/build.sh --docker --emu-radio
python3 scripts/check_emu_image.py --image radio
scripts/test_emu.sh --image radio

# The LF test image and its scenarios (ADR-0035)
scripts/build.sh --docker --emu-lf
python3 scripts/check_emu_image.py --image lf
scripts/test_emu.sh --image lf

# The USB and firmware-update test images (ADR-0037, ADR-0044)
scripts/build.sh --docker --emu-usb
scripts/test_emu.sh --image usb
scripts/build.sh --docker --emu-fwupdate
scripts/test_emu.sh --image fwupdate
# fwupdate image: stage.py seeds one good.bin on the 4 MB fwstage volume and the fake
# host derives badhash/other in place (ADR-0083); production's partition table is unchanged.

# Soaks and power scenes on their named images (run in chunks under a long wall limit)
scripts/test_emu.sh --image storage test/emu/soak/v01-soak.toml test/emu/soak/v02-soak.toml
scripts/test_emu.sh test/emu/soak/v13-soak.toml
scripts/test_emu.sh test/emu/power/v13-power-dim.toml test/emu/power/v13-power-idle.toml test/emu/power/v13-power-setting.toml

# check_emu_image.py on a pre-existing build reports only the documented
# SPIFFS_OBJ_NAME_LEN sdkconfig difference (root 64 vs fresh image defaults 32;
# docs/VALIDATION.md §3.16, §3.28); no component/partition contract drift.

# Optional: Wokwi, only while free quota lasts
scripts/test_wokwi.sh
```

---

## 11. Updating the Pinned ESP-IDF Version

Version bumps are a deliberate task (ADR-0003 revisit trigger). To update:

1. Verify the new tag on [espressif/esp-idf/releases](https://github.com/espressif/esp-idf/releases).
2. Update `.idf-version` with the new tag (e.g. `v6.2`).
3. Update `scripts/build.sh` and CI workflow Docker image tag.
4. Run `scripts/build.sh --docker` to verify the build passes.
5. If component dependencies exist, run `idf.py add-dependency` and commit the updated `dependencies.lock`.
6. Record the change and date in this document (`Pinned Versions` table).

---

*Last verified: 2026-09-15. Pinned versions updated with each version bump task.*