# PLATFORM — the port seam and the capability matrix

**Scope:** this document is the inventory [ADR-0025](../DECISIONS.md) calls for: where the
hardware seam is today, which code is behind it (the ports) and which is in front of it (the
pure cores), and the capability matrix that decides, per board, which features a build offers.
It describes AKN ONE **as built** — one firmware, one port (ESP32-S3). It adds no code and
changes no behaviour; it is the map a second port (AKN-0903, a later milestone) would be
designed against.

Two live checks keep this document honest, so it never drifts into a hand-maintained list that
rots:

* **`scripts/check_layers.py`** enforces the component layer rules (ARCHITECTURE §2, §10): a
  *pure* component may require no platform (ESP-IDF) component, and every `akn_*` component
  must be classified. A core that reaches for ESP-IDF fails the lint job.
* **The host test build** (`test/host`, `scripts/test_host.sh`) compiles the pure cores — and
  only the pure cores — with no ESP-IDF in the include path. A file that needs ESP-IDF cannot
  be host-compiled, so the split below is not an opinion: it is what each build can and cannot
  do.

---

## 1. The seam

The split is **per file**, not per component: a component such as `akn_ir` holds pure codec
cores (`ir_nec.c`, `ir_rc5.c`, …) *and* its ESP-IDF port (`akn_ir.c`) side by side.

### 1.1 Ports — the files that bind ESP-IDF

These include an ESP-IDF header directly (`driver/*`, `esp_*`, `freertos/*`, `nvs`, `sdmmc`,
…). They are the entire surface a new architecture would have to re-provide. Verifiable with:

```bash
grep -rlE '#include[ ]+[<"](driver/|esp_|freertos/|hal/|soc/|nvs|sdmmc|esp_private|sdkconfig)' \
  components/ apps/ main/ --include='*.c'
```

| Concern | Port file(s) |
| --- | --- |
| Board pin map, clocks, `board_init`, status LED | `akn_board/board_devkitc1.c`, `akn_board/akn_led.c` |
| HAL: time, task, GPIO, SPI, I²C, PWM | `akn_hal/akn_hal_esp.c` |
| Event loop (FreeRTOS primitives) | `akn_event/akn_event.c` |
| Logging sink | `akn_log/akn_log.c` |
| Display panel (SPI driver) | `akn_display/display_panel.c` |
| Input service (GPIO/timer) | `akn_input/input_service.c` |
| Buzzer (LEDC/RMT) | `akn_buzzer/buzzer.c` |
| Diagnostics (heap, timing) | `akn_diag/akn_diag.c` |
| App worker task | `akn_app/app_worker.c` |
| UI stack timing | `akn_ui/ui_stack.c` |
| Storage task + SD medium | `akn_storage/akn_storage.c`, `akn_storage_medium/medium_sdspi.c` |
| Settings over NVS | `akn_settings/akn_settings.c` |
| IR RMT RX/TX port | `akn_ir/akn_ir.c` |
| NFC task + I²C transport | `akn_nfc/akn_nfc.c`, `akn_nfc_transport/nfc_transport_i2c.c` |
| Module bus: enumeration, SPI/CS arbitration, I²C ID EEPROM | `akn_module/akn_module.c`, `akn_module/akn_module_spi.c`, `akn_module_transport/module_transport_i2c.c` |
| Sub-GHz service + hardware transport | `akn_subghz/akn_subghz.c`, `akn_subghz_transport/subghz_transport_hw.c` |
| Lab tools: service + I²C/UART transports | `akn_lab/akn_lab.c`, `akn_lab_transport/lab_transport_i2c.c`, `akn_lab_transport/lab_transport_uart.c` |
| Wi-Fi analysis service + esp_wifi promiscuous port (receive-only, lazy) | `akn_wifi/akn_wifi.c`, `akn_wifi_transport/wifi_transport.c` |
| BLE analysis service + NimBLE observer port (receive-only, lazy) | `akn_ble/akn_ble.c`, `akn_ble_transport/ble_transport.c` |
| USB-HID keyboard port: `espressif/esp_tinyusb` `==3.0.1` (Apache-2.0, carrying TinyUSB, MIT), one boot-keyboard interface, installed only when the HID app arms it (ADR-0036, AKN-1204) | `akn_usb_transport/usb_transport_hw.c` |
| USB-HID service: the stack's one owner, the run on an app worker, the status LED held on while typing (AKN-1205) | `akn_hid/akn_hid.c` |
| Power service: the backlight's idle level, the waking-key filter (AKN-1302, ADR-0038) | `akn_power/akn_power.c` |
| Composition root, settings appliers, target self-test | `main/akn_main.c`, `main/settings_apply.c`, `main/selftest_target.c` |
| About / Hello apps (firmware description) | `apps/app_about/app_about.c`, `apps/app_hello/app_hello.c` |

### 1.2 Pure cores — in front of the seam

Everything the host build compiles: the protocol codecs (IR NEC/RC5/RC6/SIRC, NDEF, PN532
framing, CC1101 register logic, Manchester/OOK decoders, the `akn_wifi` 802.11 frame
dissector, its survey/analysis step and the survey file's lines (`wifi_log`), and the
`akn_ble` advertising-PDU dissector with its device-list step —
AKN-1001…1004, 1008, ADR-0027; the `akn_lf` 125 kHz Manchester demodulator, EM4100
decoder, HID Prox FSK decoder, LF module-owner decision (`lf_mod`), the read and scan sessions
(`lf_session`) and the read file (`lf_log`), and the `akn_onewire`
CRC-8, ROM search and DS18B20 core, AKN-1101…1104, ADR-0034/0035; the `akn_hid` US key map,
boot-keyboard reports, `akn-hid v1` parser, output policy and runner, AKN-1201…1203, ADR-0036), the UI model, `akn_gfx`,
`akn_input_core`, the event model, `akn_err`, and each service's pure logic that receives
its hardware by **injected transport** (`test/fake/*` in tests, the real port on the device).
These include no ESP-IDF header and are tested on the host under ASan/UBSan. The seam is the
*transport* interface each core is handed — this is exactly how a second port would slot in:
keep the cores, write a new transport + board package.

---

## 2. The capability surface

A feature's presence is decided at **run time**, never by a build flag (ADR-0010, ADR-0025).
Two mechanisms carry it:

**(a) Board pin presence — `akn_board` (L0).** The active board's pin map (`board_devkitc1.c`,
selected by Kconfig) sets a line to `-1` when the board does not wire it; a service degrades
rather than failing the boot (ARCHITECTURE §6.1). The gating lines are `sd_cs`, `i2c_sda/scl`,
`ir_tx/rx`, `lab_uart_tx/rx`, and each module slot's `cs`/`irq`.

**(b) Runtime capability bits — `components/akn_module/include/akn_caps.h` (ADR-0009/0021).**
A bit is **declared** by a module descriptor (I²C ID EEPROM) and becomes **effective only once a
driver confirms it**. An app names what it needs in `caps_required`; `akn_app_set_caps()` dims a
row whose bits are missing and `akn_app_launch()` refuses it.

| Bit | Meaning |
| --- | --- |
| `AKN_CAP_IR_TX` | onboard IR LED driver |
| `AKN_CAP_IR_RX` | onboard IR demodulator |
| `AKN_CAP_NFC` | a PN532-class reader answers on the shared I²C bus |
| `AKN_CAP_MOD_SPI` | slot module uses `MOD_CS` on shared SPI2 |
| `AKN_CAP_MOD_IRQ` | slot module uses `MOD_IRQ0/1` |
| `AKN_CAP_SUBGHZ` | a CC1101-class radio answers on a claimed slot |

---

## 3. The capability matrix — one board today

The 22 registered apps, and what each needs. Only four are capability-gated; the rest require
nothing and are present on any board with a panel and keys. For the one board that exists
(ESP32-S3-DevKitC-1), the right column is the bare breadboard ("bench E", no card, no modules);
fitting the part named in `caps_required` turns the row on.

| App (`id`) | Category | `caps_required` | On the bare board |
| --- | --- | --- | --- |
| `about`, `diagnostics`, `selftest` | System | 0 | present |
| `settings`, `modules` | Device | 0 | present |
| `storage` | Device | 0 | present (mounts a card only when `sd_cs` is wired and a card is in) |
| `hello` | Examples | 0 | present |
| `displaytest`, `inputtest`, `buzzertest`, `apptest` | Tests | 0 | present |
| `hid`, `fwupdate` | USB | 0 | present (dormant in V1: HID typing and USB firmware update) |
| `gpio`, `i2c`, `uart` | Lab | 0 | present (lab pins always offered) |
| `spi` | Lab | 0 | present; a probe needs an **empty** module slot |
| `ir` | Lab | `AKN_CAP_IR_TX \| AKN_CAP_IR_RX` | **absent** until the IR driver + receiver are fitted and confirmed |
| `nfc` | Lab | `AKN_CAP_NFC` | **absent** until a PN532 answers on I²C |
| `subghz` | Lab | `AKN_CAP_SUBGHZ` | **absent** until a CC1101 module is in a claimed slot |
| `wifi` | Lab | 0 | present — the radios are onboard on the ESP32-S3 (ADR-0030); a radio that does not come up is an in-app state |
| `lf` | Lab | `AKN_CAP_LF125` | **absent** until an LF module is fitted (dormant in V1) |

This is the shape ADR-0025's new feature families (Wi-Fi/BLE analysis, 125 kHz RFID + 1-Wire,
USB-HID) join: each adds a pure core behind a transport seam and an app, gated by a capability
bit where the part can be absent. Wi-Fi/BLE is onboard and unconditional on this board, so its
app is ungated and its bits wait for the first board without the radios (ADR-0030); the others
add a capability bit and one gated app — present on a build whose
board declares the capability, dimmed and unlaunchable on one that does not. No feature is ever
compiled out of the shared logic.

`scripts/check_caps.py` (CI lint, AKN-0902) is the machine guard for this section: it derives
the matrix from the code — never a second copy of it — and fails if `AKN_CAPS_KNOWN` and the
defined bits disagree, if an app's `caps_required` names an unknown bit, or if any source gates
code with a per-feature/per-target `#if[def]` (WIFI / STM32 / RP2350 / LINUX). `check_caps.py
--list` prints the app → capabilities view. A written analysis of what a second architecture
(STM32 / RP2350 / Linux) would satisfy or lack behind this seam is AKN-0903.

---

## 4. A second port — the open questions (no port implemented)

AKN-0903. This section does not port anything and decides nothing; it records what a second
architecture would have to satisfy behind the seam of §1, and the open question each one raises,
so the seam is designed against real constraints. Multi-architecture work is a **milestone of its
own**, gated on the seam being clean and the matrix machine-checked (AKN-0901, AKN-0902).
ADR-0001 chose the ESP32-S3 and rejected these same candidates for the V0 device; the reasons
below are from that ADR, re-read through ADR-0025's "features follow the board" lens.

**What a port must provide** (from §1.1): a board package (pin map, clocks, `board_init`,
capability declaration), the HAL (time, task, GPIO, SPI, I²C, PWM), the event loop, the log sink,
and the transports the features need (display, input, storage/SD, and per feature IR / NFC /
module bus / Sub-GHz / lab / — under ADR-0025 — Wi-Fi/BLE, 125 kHz, 1-Wire, USB-HID). The pure
cores (§1.2) move unchanged; only these ports are rewritten.

| Candidate | Satisfies natively | Lacks / costs | Open question |
| --- | --- | --- | --- |
| **STM32 (H7-class)** | MCU model, FreeRTOS, deterministic GPIO/SPI/I²C/PWM and good analogue — the whole HAL and the wired transports map cleanly | **No integrated radio** (ADR-0001): Wi-Fi/BLE analysis would need an external part or be absent on that board — which the capability matrix already expresses. Loses the esp-emulator simulation-first flow (ADR-0017) | What replaces `esp-emulator` as the Tier-3 gate for an STM32 build? Without it, the host tests (§1.2) carry more of the weight |
| **RP2350** | Dual-core, USB, and PIO — PIO is an excellent fit for the lab-tool and IR timing the RMT port does today | **No radio** (ADR-0001): Wi-Fi needs a companion (CYW43-class); weaker vendor RTOS story. Every radio capability becomes a companion-chip capability | Does the existing **module bus** (ADR-0009/0021) already model "radio lives on a companion", so an RP2350 board simply declares its radios as modules? |
| **Linux SoC (RK3576-class)** | The pure cores are plain C and run as a Linux process; the ports become userspace drivers (`spidev`, `i2c-dev`, GPIO char dev, `libusb`) | **Not an MCU**: no FreeRTOS, no bare-metal timing. Hard-real-time IR/Sub-GHz capture and the UI frame budget do not survive a general-purpose scheduler (ADR-0001 "destroys the real-time story") | Does AKN's real-time story demand a **two-processor topology** (a Linux brain + an MCU for timing), i.e. exactly the split comparable Linux tools use? If so, the "port" is really two ports and a link protocol |

**Plainly:** no second port exists or is started here. The value of this track is the seam and
the matrix (AKN-0901/0902), which make a future port a bounded, well-posed task instead of a
fork. When a specific second target is chosen, it opens its own milestone and — where it forces a
structural choice such as the Linux two-processor question above — its own ADR (ADR-0001's revisit
trigger: "if the module bus grows beyond what one SPI + one I²C can serve, or if power targets
fail badly at V2").
