# TESTING & QUALITY GATES — AKN ONE

> **Scope note (AKN ONE V1).** This document describes the V0.x infrastructure period and
> remains valid for infrastructure (UI/event/storage/board) verification. The attack-oriented
> direction and the 12-feature V1 scope are in [README.md](README.md), [PROJECT.md](PROJECT.md),
> [TASKS.md](TASKS.md) and [docs/V1_PLAN.md](docs/V1_PLAN.md). Archived bring-up checklists
> now live under `docs/archive/legacy-bringup/` and are not current requirements.

Testing is structured so that the **fastest loop catches the most bugs**: pure logic on
the host in milliseconds, the production firmware in Espressif's free emulator in
seconds, hardware reality on a checklist. Every mandatory tier is free and local
(ADR-0017); the tier model, emulator limits and the coverage matrix are in
[docs/VALIDATION.md](docs/VALIDATION.md).

---

## 1. Test levels

| Level | What it covers | Where it runs | Speed | Gate |
| --- | --- | --- | --- | --- |
| L1 Host unit | Pure cores: event bus, gfx primitives/text, input FSM, menu model, protocol codecs, parsers | Host (macOS/Linux), CMake + Unity | < 2 s | Every commit |
| L2 Build | Compilation of the whole firmware, warnings-as-errors, layer rules | Docker `espressif/idf:v6.1` | ~2 min | Every commit |
| L3 Emulator | The production image: boot, FreeRTOS, timers, input→event→UI→app flow, logs, heap, panics | esp-emulator (pinned), local + CI | ~15–50 s/scenario | Every commit |
| (optional) Wokwi | Extra confidence, e.g. a simulated ILI9341 | Wokwi, free quota only | ~20 s/scenario | Never required (ADR-0017) |
| L4 Hardware | Panel config, SPI integrity, bounce, SD reliability, RF/IR/NFC behaviour, **all performance gates**, power | Bench, checklist | manual | Per hardware milestone |

Nothing is tested twice at two levels without reason: if a behaviour is host-testable,
it does not get an emulator scenario.

## 1.1 What each level is allowed to assert

This split is normative (ADR-0011) and exists because the most common way to get a
false green is to gate on a number the environment cannot produce honestly.

| Property | Host | Emulator | Hardware |
| --- | --- | --- | --- |
| Logic correctness, ordering, state transitions | ✅ gate | ✅ gate | ✅ |
| Output values, log lines | ✅ gate | ✅ gate | ✅ |
| External pin levels (LED, buzzer, CS) | ✅ gate on a test port | ❌ not observable (docs/VALIDATION.md §2) | ✅ gate |
| Memory: free heap, leak deltas, buffer sizes | ✅ gate | ✅ gate | ✅ gate |
| Counters: dropped events, error counts, retries | ✅ gate | ✅ gate | ✅ gate |
| Rendering correctness (clipping, seams, regions, screen pixels) | ✅ gate | ❌ no panel model | ✅ glass |
| **Boot time (ms), FPS, refresh duration, latency, throughput** | ❌ | 📊 **log only, never a gate** | ✅ **gate** |
| RF/IR/NFC physical behaviour | ❌ | ❌ | ✅ gate |

Optional Wokwi runs may assert the same functional properties as the emulator (and pin
levels, screenshots); they never gate and never stand alone as evidence.

📊 = recorded in `docs/measurements.md` as informational trend data. A simulated
figure moving is worth a look; it is never a build failure.

---

## 2. L1 — host unit tests

**Project:** `test/host/` is a standalone CMake project (not an ESP-IDF project) that
compiles the pure core sources directly:

```
test/host/
├── CMakeLists.txt          # C11, -Wall -Wextra -Werror, sanitizers on by default
├── unity/                  # pinned Unity, vendored or FetchContent with a fixed tag
├── support/
│   ├── akn_hal_host.c    # fake clock + fake GPIO array
│   └── ppm_dump.c          # writes a surface to .ppm for eyeball inspection
└── test_event.c  test_gfx.c  test_text.c  test_input_core.c  test_menu_model.c
```

**Host UI test port.** Beside the pure-core tests, `test/host/port/` is an integration
harness (Tier 4B, [docs/VALIDATION.md §3.3](docs/VALIDATION.md)): production
`akn_ui`/`akn_app`/`akn_gfx` sources on test backends of `akn_display`
(framebuffer, production band walk), `akn_event`, `akn_buzzer` and `esp_log`.
It is where screen pixels, render areas and UI log lines are asserted. Its two shim
headers (`esp_log.h`, `sdkconfig.h`) are not ESP-IDF and are visible only to its
targets, so rule 1 below still holds for every core.

**Rules**

1. Host tests must compile **without ESP-IDF on the include path**. This is the
   mechanical enforcement of "cores are pure" (ARCHITECTURE §10).
2. No test sleeps. Time is injected: `hal_host_set_now_us()` advances the fake clock.
3. Tests are deterministic and order-independent; no globals leak between cases.
4. Build with `-fsanitize=address,undefined` locally and in CI.
5. Graphics tests assert on pixel values in a memory surface, plus a `.ppm` artifact on
   failure so a human can look at what went wrong.

**Coverage target:** ≥ 80 % lines over `akn_event`, `akn_gfx`, `akn_input_core`,
`akn_ui_model` by the end of V0; ≥ 90 % over any protocol codec (IR/NFC/Sub-GHz) at
its milestone. Coverage is measured with `--coverage` + `gcovr` and reported, not
enforced as a hard gate below the target (a hard gate on a young codebase produces
test-shaped noise).

**Representative cases to write**

* *Event bus:* publish/dispatch ordering; capacity overflow drops the oldest and counts
  it; type-mask filtering; subscribe during dispatch; empty dispatch is a no-op.
* *Input FSM:* bounce shorter than 20 ms is ignored; press→release < 500 ms = SHORT;
  hold ≥ 500 ms = exactly one LONG; repeats start at 400 ms and recur every 120 ms;
  two keys tracked independently; OK/BACK never repeat.
* *gfx:* clipping at all four edges; zero/negative sizes; `origin_x/y` translation puts
  pixels in the right band; fill/rect/hline/vline boundary pixels; blit with and
  without transparency.
* *text:* width matches rendered extent; UTF-8 multi-byte decode; unmapped code point
  renders the fallback glyph; clipping mid-glyph.
* *menu model:* selection wrap; scroll window follows selection; paging at list
  boundaries; empty list; list shorter than the window; disabled items are skipped.

---

## 3. L2 — build & static quality gates

Run in CI on every commit, and locally via `scripts/check.sh`:

| Gate | Tool | Policy |
| --- | --- | --- |
| Clean build | `idf.py build` in `espressif/idf:v6.1` | Zero warnings. ESP-IDF v6 treats warnings as errors by default; we additionally enable `-Wshadow -Wconversion -Wdouble-promotion` on our own components only — everything under `components/`, `apps/`, `main/`, never a vendor component (root `CMakeLists.txt`, AKN-0100). `-Wundef` runs in the host build over every pure core but not in the firmware build: ESP-IDF's public headers test unset `CONFIG_` symbols with `#if`, and enabling it produced 1 026 diagnostics, all inside vendor headers (e.g. `esp_common/include/esp_compiler.h:19: 'CONFIG_COMPILER_OPTIMIZATION_PERF' is not defined`), none in our sources (AKN-0100 evidence) |
| Formatting | `clang-format` 18.x (config committed; CI lint pinned to ubuntu-24.04 to match) | `scripts/fmt.sh --check` must produce no diff |
| Layer rules | `scripts/check_layers.py` | Component `REQUIRES` must respect the layer table and allowlist in ARCHITECTURE §10 (AKN-0100) |
| Pin-map consistency | `scripts/check_pins.py` | `diagram.json` connections must match `akn_board` pins |
| Static analysis | `clang-tidy` (bugprone-*, cert-*, readability-* subset) over the pure cores, via `scripts/tidy.sh` in the lint job | Findings fail CI; a suppression is `/* NOLINTNEXTLINE(<check>): <reason> */` — the check named and a reason given, never a bare `NOLINT` (ADR-0026, AKN-0808). The disabled families and why are in `.clang-tidy` |
| Secrets | `gitleaks` | Any hit fails; no exceptions |
| Binary size | `idf.py size` recorded per build | Recorded per build; the ±10 % regression flag in the PR is **not yet active** (TASKS.md infrastructure debt register) — sizes are tracked in `docs/measurements.md` |
| Dependency lock | `dependencies.lock` committed | CI fails if `idf.py build` modifies it |

**Warnings policy, explicitly:** a warning is a bug we have not read yet. No
`#pragma GCC diagnostic ignored` without a comment naming the vendor issue it works
around. No `-Wno-*` added to our own components.

---

## 4. L3 — emulator scenarios (and optional Wokwi)

Mandatory scenarios live in `test/emu/*.toml` and run the production merged image in
the pinned esp-emulator (`scripts/test_emu.sh`; harness `scripts/test_emu.py`, format
in its docstring and [docs/VALIDATION.md §2](docs/VALIDATION.md)). They assert on:

* **serial output** — the primary surface, in order. UI and app state transitions log
  terse, stable lines at INFO level specifically so CI can assert on them;
* **heap** — the first `diag: heap=` against a scenario's `heap_min`;
* **forbidden output** — `panic:`, Guru Meditation, `ui: render failed`, aborts,
  `Firmware abort`.

The harness passes each image's application ELF to esp-emu (`--elf`). esp-emu 1.5 needs it to
intercept the BLE controller symbols and model the radio; without it the BT controller task
spins until the task watchdog fires (`btController`). This is an emulator requirement, not a
firmware conditional: the production BLE/NimBLE path is linked and starts normally under the
emulator, while RF behaviour that esp-emu does not model is still covered by the test images'
substituted transports. esp-emu writes its own `[INFO  module]` / `[WARN  module]` host
diagnostics to the same stream as UART; the harness drops those bracketed lines before
assertions, whereas a runtime abort still emits unbracketed `Firmware abort:` and `Backtrace:`
(the default forbidden output). Boot internal heap is gated at ≥ 200 000 B (ADR-0031); the
current production baseline is 211 452 B at boot / int_min 211 300 B after large zero-initialised
statics moved to PSRAM with `EXT_RAM_BSS_ATTR` (ADR-0080). Without PSRAM the IDF macro is empty
and the build still compiles, with those statics back in internal `.bss`.

Key presses enter at the input core's sampling boundary (GDB, emulated milliseconds);
pixels and pin levels are not observable in the emulator and are covered on the host
or deferred to HIL. The Wokwi YAML scenarios in `test/scenarios/` remain for optional
runs ([WOKWI.md §6](WOKWI.md)).

**Timing rule:** a scenario may assert that `boot: ui_ready in 412 ms` *appeared*, and
that it appeared after `display: init` and before the first `menu:` line. It may not
assert anything about `412`. The same applies to FPS, refresh durations and any other
wall-clock figure (§1.1).

**Contract:** log lines asserted by a scenario are part of that task's public contract.
Changing the wording is a breaking change and must update the scenario in the same
commit. Reserved prefixes:

| Prefix | Emitted by | Example |
| --- | --- | --- |
| `boot:` | `akn_main` | `boot: ui_ready in 412 ms` |
| `menu:` | `akn_ui` | `menu: sel=2 "Input Test"` |
| `app:` | `akn_app` | `app: start inputtest` / `app: stop inputtest` |
| `key:` | `akn_input` (DEBUG) | `key: OK short` |
| `diag:` | `akn_diag` | `diag: heap=228412 min=224000 fps=30.0 drops=0 overruns=0` (AKN-0109; `heap=` stays first) |
| `dialog:` | `akn_ui` dialogs | `dialog: open "Confirm"` / `dialog: ok` / `dialog: cancel` (AKN-0105) |
| `storage:` | `akn_storage` | `storage: no card` / `storage: mounted sdspi total=<kB> free=<kB>` / `storage: card removed` / `storage: ejected log=<bytes>` (AKN-0201/0202/0206; one line per state change) / `storage: logging to logs/akn.log` (once per mount, AKN-0206) |
| `settings:` | `akn_settings`, `main/settings_apply.c` | `settings: loaded brightness=100 volume=3 repeat=1 loglvl=2 (nvs)` / `settings: brightness=80` / `settings: committed n=2` / `settings: applied brightness=80` (AKN-0204) |
| `ir:` | `akn_ir` | `ir: init rx=48 tx=47` / `ir: rx on` / `ir: rx NEC addr=0x10 cmd=0x12` / `ir: rx RAW n=67` (AKN-0303) / `ir: tx NEC addr=0x00 cmd=0x12 carrier=38000 dur=68 repeats=0` / `ir: tx done` (AKN-0304) |
| `irapp:` | IR app | `irapp: view NEC 00/12` / `irapp: saved ir_0001.ir` / `irapp: save refused: no card` (AKN-0305) |
| `storageapp:` | Storage app | `storageapp: status mounted` / `storageapp: eject requested` / `storageapp: mount requested` (AKN-0202) / `storageapp: wtest ok bytes=102400 crc=<hex> frames=<n>` / `storageapp: wtest failed: <err> at <offset>` (AKN-0203) |
| `lab:` | `akn_lab` | `lab: pins 38 39` / `lab: pin 40 withdrawn (slot 0)` / `lab: contention pin 38` (AKN-0701; `pins` lists the offer at boot and after each change) / `lab: armed pin 38` / `lab: pwm pin 38 1000 Hz 25 %` / `lab: pwm stopped` / `lab: pulse pin 38 low 100 us` / `lab: released pin 38` / `lab: released all` (AKN-0702) / `lab: measure 1000.0 Hz duty 25.0 %` / `lab: measure too fast` / `lab: measure no signal (high)` (AKN-0703) / `lab: i2c scan found 0x23 0x3c 0x48 0x68 0x76` / `lab: i2c scan bus error found none` / `lab: i2c read 0x68 reg 0x75 68` / `lab: i2c write 0x68 reg 0x6b 01 ok` / `lab: i2c dump 0x68 ok` / `lab: i2c write refused: module eeprom` / `lab: i2c read refused: nfc reader` (AKN-0704) / `lab: uart open 115200 8N1` / `lab: uart tx on` / `lab: uart send 4 bytes` / `lab: uart loop 64/64 ok` (or `mismatch first 0`, `errors 2`, `0/64 no data`) / `lab: autobaud 38400` (or `unknown`) / `lab: uart closed` / `lab: uart failed: I/O error` (AKN-0705; counts and settings only, never received bytes) / `lab: spi slot 0 1 MHz mode 0 tx 9f 00 00 00 rx 00 ef 40 18` / `lab: spi slot 0 1 MHz mode 0 tx 9f 00 00 00 failed: I/O error` / `lab: spi slot 0 busy` / `lab: spi request refused: owned by Sub-GHz` / `lab: spi send refused: not confirmed` (or `changed`, `no module`, `owned by Sub-GHz`) (AKN-0706; every transaction with its MOSI and MISO) |
| `gpioapp:` | GPIO app | `gpioapp: home 38 39` / `gpioapp: open pin 38 LAB_UART_TX` / `gpioapp: pin 38 IN H` / `gpioapp: confirm pin 38 reads floating` / `gpioapp: cancelled pin 38` (AKN-0702; the full list is ADR-0023's 0702 addendum) / `gpioapp: pin 39 measuring` / `gpioapp: pin 39 measure 1.000 kHz duty 25.0 %` / `gpioapp: pin 39 not measured: <err>` (AKN-0703) |
| `i2capp:` | I2C app | `i2capp: home` / `i2capp: scan 5 found` / `i2capp: open 0x68` / `i2capp: read 0x68 reg 0x75 len 1: 68` / `i2capp: confirm write 0x68` / `i2capp: cancelled write 0x68` / `i2capp: write 0x68 reg 0x6b: 01 ok` / `i2capp: dump 0x68 ok` / `i2capp: Write refused: module eeprom` / `i2capp: speed 400 kHz` (AKN-0704; the full list is ADR-0023's 0704 addendum) |
| `uartapp:` | UART app | `uartapp: home` / `uartapp: monitor 115200 8N1` / `uartapp: monitor closed` / `uartapp: confirm tx` / `uartapp: sent 2 bytes` / `uartapp: loop 64/64 ok` / `uartapp: autobaud 38400` / `uartapp: log started uart_0001.log` / `uartapp: log closed uart_0001.log 1300 bytes crc 0xdd1ba36f` / `uartapp: log refused: no card` / `uartapp: file rejected: too long` (AKN-0705; the full list is ADR-0023's 0705 addendum) |
| `selftest:` | `akn_diag` self-test | `selftest: ram pass 32768 B` / `selftest: flash pass 16 MB, image 572000 B, sha a4a96d69` / `selftest: storage skip no card` / `selftest: storage fail removed` / `selftest: module bus fail probe 0x50 failed: Timeout` / `selftest: display attested operator: bars and ramp look right` / `selftest: summary 6 pass  3 attested  0 fail  1 skip` (the name in lower case, the result, the evidence; clearing a row logs nothing) / `selftest: export report_0001.txt 1447 B` / `selftest: export skipped (no card)` / `selftest: export failed: I/O error` (AKN-0707; counts and names only, never a setting value or a file's content) |
| `selftestapp:` | Self-Test app | `selftestapp: home` / `selftestapp: run all` / `selftestapp: walk start` / `selftestapp: walk done` (or `walk ended`: BACK on a question) / `selftestapp: export` / `selftestapp: worker not started: <err>` (AKN-0707) |
| `spiapp:` | SPI app | `spiapp: home` / `spiapp: open slot 0` / `spiapp: slot 0 refused: owned by Sub-GHz` / `spiapp: preset Read status` / `spiapp: confirm slot 0 1 MHz mode 0` / `spiapp: cancelled slot 0` / `spiapp: sent slot 0: rx 00 ef 40 18` / `spiapp: send slot 0 failed: Busy` / `spiapp: request slot 0 refused: Not supported` (AKN-0706) |

**Scenario budget:** ≤ 20 s of emulated time each. Emulator scenarios are free and
all run on every push and pull request. (Wokwi's quota once forced a push-only smoke
subset; with Wokwi optional that constraint is gone.) The one exception is the V0.1 soak
(60 s emulated, ROADMAP V0.1 exit 3, `test/emu/soak/v01-soak.toml`): outside the default
set, it runs in its own `esp-emulator-soak` CI job on every pull request (and manual
dispatch) — about eight minutes of wall time, in parallel, and free. Since AKN-0207 the
same job also builds the storage test image and runs the V0.2 soak
(`test/emu/soak/v02-soak.toml`: write tests, eject/mount, settings, a pull and
reinsertion), and since AKN-0307 the V0.3 soak (`test/emu/soak/v03-soak.toml`, with the
RMT loopback: ten confirmed replays across every protocol, saves, browse, App Test's IR
self-test, a write test and settings), and since AKN-0405 the V0.4 soak
(`test/emu/soak/v04-soak.toml`, with the fake PN532 transport: ten tag arrivals, two
confirmed writes, two dumps, a module loss and recovery, an IR replay and a write test), since AKN-0505 the V0.5 soak (module churn with the
inspector open), and since AKN-0606 the V0.6 soak (`test/emu/soak/v06-soak.toml`, with the fake
CC1101 transport: two passes of meter, scan, capture, save, decode, one confirmed replay and
one refusal, the module lost and replugged in each), and since AKN-0708 the V0.7 soak (`test/emu/soak/v07-soak.toml`, with the fake lab
transport: two passes of Self-Test with an export, a confirmed GPIO drive, a contention, PWM, a pulse, a
measurement and a slot pin withdrawn by a hot-plug, the I²C scan with a confirmed write and a refused
EEPROM write, the SPI probe and its refusal on the Sub-GHz module, and UART loopback with a log). Each soak is a
matrix entry of the `esp-emulator-soak-run` job; the test-image scenarios run in four parallel shards
(`scripts/emu_shards.py`, section 7).

**Planned scenarios by milestone**

Emulator scenarios are `test/emu/<name>.toml`; the V0 Wokwi YAML files remain for
optional runs. Planned emulator capabilities for later milestones are confirmed at
that milestone before a scenario depends on them.

| Milestone | Scenario | Asserts |
| --- | --- | --- |
| V0 | `v0-boot.toml` | Boot lines appear in order, `boot: ui_ready` present, `diag: heap=` above the threshold, first full refresh completes |
| V0 | `v0-boot-and-menu.toml` | Navigate, launch an app, BACK returns to menu |
| V0 | `v0-input-matrix.toml` | All six keys produce the expected `key:` lines |
| V0.1 | `v01-dialog.toml` | Modal confirm opens, OK/BACK behave, a key pressed before opening cannot confirm (overruns are reported, never asserted — ADR-0011) |
| V0.1 | `v01-navigation.toml` | Long-BACK unwinds dialog + app to the root; OK+BACK chord is reserved |
| V0.1 | `v01-app-lifecycle.toml` | Worker joined before `on_stop`; faults unwind to the launcher with an alert |
| V0.1 | `v01-diag.toml` | Diagnostics logs live heap and FPS (the screen's pixels: host render check) |
| V0.1 | `soak/v01-soak.toml` | 60 s of emulated use: `drops=0` throughout, root heap delta ≤ 1 kB |
| V0.2 | `v02-storage-boot.toml`, `v02-no-card.toml` | Production image (no SD card modelled): storage falls back to the internal-flash SPIFFS partition (`storage: mounted spiffs`, AKN-0002/ADR-0050), every app usable, the Storage app's write test works (`wtest ok bytes=102400`) |
| V0.2 | `v02-settings-store.toml`, `v02-settings-persist.toml` | Set in the Settings app, chip reset over the esp-emu control channel, value loaded and applied (NVS in emulated flash) |
| V0.2 | `storage/*.toml` (storage test image, ADR-0018) | `v02-storage-mount`, `v02-remove-insert`, `v02-eject`, `v02-files`, `v02-write-under-render`, `v02-remove-mid-write`, `v02-unusable-card`, `v02-log-file` — software logic only; the physical card and shared bus are V1 HIL |
| V0.2 | `soak/v02-soak.toml` (storage image) | 60 s of V0.2 use: `drops=0`, root heap delta ≤ 1 kB |
| V0.3 | `v03-ir-rx.toml`, `v03-ir-loopback.toml` (+ a no-loopback run) | Production image: RMT channels created; App Test's IR self-test encodes every protocol → RMT TX → esp-emu `--rmt-loopback 0:2` → RMT RX → decoded to the sent values. Baseband only: no carrier, no light (ADR-0019) |
| V0.3 | `storage/v03-*.toml`, `soak/v03-soak.toml` | Storage image + loopback: capture → save → browse → replay → captured again, every seeded protocol and a RAW signal; 60 s soak |
| V0.4 | `v04-nfc-boot.toml`, `v04-nfc-absent.toml`, `v02-no-card.toml` | Production image on an empty I²C bus: `nfc: no module`, the NFC app shows it and polls nothing (ADR-0020) |
| V0.5 | `v05-empty-bus.toml`, `v04-nfc-absent.toml`, `v02-no-card.toml` | Production image: slot 0 generic (esp-emu answers at 0x50 with zeros), slot 1 no ID, NFC dimmed and skipped, boot unaffected |
| V0.5 | `storage/v05-*.toml`, `soak/v05-soak.toml` | Test image with the fake-24C02 transport: discovery, hotplug through the launcher and inspector, the capability following the reader, SPI traffic on a claimed slot, 60 s of churn. Integration evidence, not connector or signal evidence |
| V0.6 | `v06-subghz-absent.toml` | Production image: slot 0 generic, no radio declared, Sub-GHz dimmed and skipped, boot heap above the gate |
| V0.6 | `storage/v06-*.toml`, `soak/v06-soak.toml` | Test image with the fake-CC1101 transport: detection, RSSI meter, band scan, capture, save, decode, gated replay with its refusals and the own-receiver round trip; the 60 s soak runs detect, meter, scan, capture, save, decode, a replay and a refusal, and the module lost and replugged, twice. Integration evidence, not RF |
| V0.4 | `storage/v04-*.toml`, `soak/v04-soak.toml` | Test image with the fake-PN532 transport: detection, identification, 20/20 reads, confirmed NDEF write + read-back, dumps, faults and recovery; 60 s soak. Not RF evidence |
| V0.7 | `v07-lab-boot.toml` | Production image: the lab offers exactly the two lab UART pins (`lab: pins 38 39`, slot 0 reads generic), nothing is driven, boot heap above the gate (AKN-0701) |
| V0.7 | `storage/v07-pins.toml` | Test image with the pad-model transport (the fifth and last substitution, ADR-0023): slot 0 empty offers `38 39 40 41 42`; a module appearing logs each slot pin withdrawn; it leaving offers them again. Integration evidence, not pad evidence |
| V0.7 | `v07-measure-prod.toml` | Production image: the Measure row on pin 38 (pull-up) takes the 20 ms gate and a 4 s window through the real GPIO interrupt service and the IRAM edge handler; nothing drives the pad, so the answer is `no signal (high)` and the interrupt is gone again (AKN-0703) |
| V0.7 | `storage/v07-measure.toml` | Test image with the pad-model transport: an external source on pad 39 measured at 1 kHz / 25 %, 40 kHz / 50 %, 80 kHz (`too fast` from the gate alone) and a steady high line (`no signal`, a 4 s window), the last measurement cut short by BACK. Integration evidence, not a signal on a pad |
| V0.7 | `v07-i2c-prod.toml` | Production image: the I2C scan through the real driver lists exactly esp-emu's built-in EEPROM (`0x50`), a read of it returns eight zeros, a write to it is refused by the service with no confirmation and no bus traffic (the emulator's EEPROM would accept it, so the refusal is the firmware's alone) and the register still reads zero (AKN-0704) |
| V0.7 | `storage/v07-i2c.toml` | Test image with the pad-model transport (its I²C bus of five known devices): the scan finds `0x23 0x3c 0x48 0x68 0x76` (the fake PN532 switched off), WHO_AM_I reads `0x68`, a write behind a confirmation (BACK writes nothing, a second OK arms exactly one write) reads back, and a second press asks again. Integration evidence, not a device on a wire |
| V0.7 | `storage/v07-i2c-bus.toml` | Test image: a module (24C02 at 0x50) and the fake PN532 (0x24) on the same bus as the five devices; reading the PN532 and writing the module EEPROM are refused with an alert and no traffic, a dump asks first, a stuck bus ends the sweep after three probes with `Bus error` and a rescan recovers |
| V0.7 | `v07-uart-prod.toml` | Production image with a host peer on esp-emu's `--uart1-tcp` bridge (`uart1_peer = "echo"`, which connects to the port the run opened and sends back every byte): the monitor opens receive-only, the loopback view asks the TX confirmation once, and the 64-byte pattern comes back 64/64 through the real ESP-IDF UART driver at 115 200, 230 400 and 230 400 8E1; both pins released on leaving. The S3 model has no baud timing, so this shows the driver and the service, never a baud or a level (AKN-0705) |
| V0.7 | `storage/v07-uart.toml` | Test image with the pad-model transport's UART peer: loopback 64/64 at 115 200, an echo peer at 9 600 reported as a mismatch whose first byte is 0, auto-baud names a peer at 38 400 and the Baud row follows, the monitor receives the scene, a send behind its confirmation. Integration evidence only |
| V0.7 | `storage/v07-uart-bauds.toml`, `storage/v07-uart-formats.toml` | Test image: the loopback at every baud of the list (1 200 to 921 600, 8N1) and in every format (8N1, 8E1, 8O1, 8N2, 7E1) |
| V0.7 | `storage/v07-uart-log.toml` | Test image: the 1 300-byte scene logged to `uart_0001.log` with the CRC-32 `scripts/gen_lab_vectors.py` computes, the binary scene as `uart_0002.log`, then the GPIO app opens pin 38 (both pins released on every exit) |
| V0.7 | `v07-spi-prod.toml` | Production image: esp-emu answers at 0x50, so slot 0 reads as a generic module and slot 1 has no chip select; the SPI app lists both with their reason, OK on either is an alert, no lease is claimed and no transfer made (AKN-0706) |
| V0.7 | `v07-selftest-prod.toml` | Production image: the Self-Test app's Run all executes the seven automated checks through the real services (RAM, flash against the emulated chip and two read-only SHA-256 passes over the running image, settings, storage 4 kB written/read/deleted on the internal-flash SPIFFS fallback, the module bus against address probes, events and stacks), the injected keys satisfy the Buttons check, three operator answers are `attested` (never `pass`), the summary reads `7 pass  3 attested  0 fail  0 skip`, and the heap after leaving the app equals the heap before it. The flash check passing shows its logic, not the chip's (AKN-0707) |
| V0.7 | `storage/v07-selftest.toml` | Test image with a card: Storage passes (a 4 kB file written, read back and deleted), `7 pass  3 attested  0 fail  0 skip`, then Export report twice: `report_0001.txt` and `report_0002.txt`, each read back and compared by the exporter, their size a bounded count. Integration evidence (AKN-0707) |
| V0.7 | `storage/v07-selftest-faults.toml` | Test image: the card pulled (`storage fail removed`) and every module probe timing out (`module bus fail probe 0x50 failed: Timeout`), the other four automated checks still pass, BACK on the display question records `display fail` and ends the walk (no summary: two rows not run), nothing panics. A card failing part-way through the write is host-only (AKN-0707) |
| V0.7 | `storage/v07-spi.toml` | Test image with the SPI device model: catalogue entry 34 (`SPI breakout`) in slot 0 and a JEDEC flash; BACK on the confirmation sends nothing, OK makes one transaction (`rx 00 ef 40 18`), a second press asks again, an echo device, then the module swapped for the CC1101 module (`owned by Sub-GHz`: refused with an alert, never claimed, the Sub-GHz detection unaffected) and an empty slot (`no module`). Integration evidence only (AKN-0706) |
| V0.7 | `soak/v07-soak.toml` (storage image) | Two passes of every V0.7 tool through the real apps over the fake lab transport: Self-Test with an export, GPIO (a confirmed drive, a contention, PWM wired to a pad, a pulse, a measured external source, a slot pin withdrawn by a module appearing), the I²C scan with a confirmed write and a refused module-EEPROM write, the SPI probe and its refusal on the Sub-GHz module, UART loopback and a logged monitor; `drops=0`, root heap delta ≤ 1 kB (AKN-0708). Integration evidence, not a pad, a wire or a device |
| V2 | every production scene, `v0-boot.toml` | Production image with both real radio libraries linked (ADR-0031): boot internal RAM ≥ 200 000 (`heap_min`, `mem_min` on `diag: mem boot`; PSRAM never counted; current production boot heap 211 452 B), the WiFi category and `WiFi: Survey` inside it (the two-level launcher; `app: registry n=32`). esp-emu 1.5 models the BLE controller when the harness passes the application ELF (`--elf`, automatic); 802.11 RF is not modelled |
| V2 | `radio/v10-*.toml` (radio test image, ADR-0032) | Fake Wi-Fi/BLE transports: scan with counters and refresh, a radio failing to come up, cancellation mid-stream, repeated entry/exit with open/close balance and no per-cycle leak, internal RAM ≥ 200 000 at open, start, scan, stop and close — that image's figures only |
| V2 | `radio/v10-radio-detail.toml`, `v10-radio-capture.toml`, `v10-radio-nocard.toml` (radio test image, ADR-0033) | AKN-1008: the AP and device lists (numbered rows, no identifier on the console) and the dissected header fields of AP 2's latest beacon (`ch=6 t=0/8 rssi=-47 seq=256`) and device 1; a confirmed save writes `logs/wifi_0042.txt` after the seeded `wifi_0041.txt`, reads it back with a matching length and FNV-1a hash, and a second save makes `wifi_0043.txt`; with the card pulled the save is refused (`wifi: capture refused (removed)`, a "No card" alert), and a cancelled confirmation writes nothing. `mem_min` on every `diag: mem` point, `wifi-save` after each write included — that image's figures only |
| V2 | `test_wifi_log.c`, `test_ble_svc.c`, `test_wifi_survey.c` (host) | The survey file's every line from the pure formatters (order, empty survey, a wrapped ring oldest first, worst-case widths), its names and numbering to 9999, the FNV-1a vectors, printable BLE names and addresses, `capture_latest` across a wrapped ring (AKN-1008) |
| V2 | `soak/v10-soak.toml` (radio image) | Twelve app entries with both radios streaming, two with a radio failing; `drops=0`, root heap delta ≤ 1 kB, stop-heap spread ≤ 512 B, `mem_min` everywhere (AKN-1007). Integration evidence, not RF and not the real stacks' memory |
| V2 | `test_em4100.c` (host; `scripts/gen_lf_vectors.py`) | AKN-1101: EM4100 from envelope edge durations — 50 spec-derived tags at RF/64 and RF/32, both polarities, ±10 % jitter and a partial first frame, read with their frame counts; every single-bit flip of a frame reported as header, stop, row or column failure; truncated captures and noise; the generator's independent reference agrees on every vector |
| V2 | `test_hid_prox.c` (host; `scripts/gen_lf_vectors.py`) | AKN-1102: HID Prox FSK2a — 30 spec-derived H10301 credentials at ±8 % jitter from either half-cycle, with facility, card and frame count; parity, missing preamble, truncation, a broken Manchester pair, a 30-bit format; the EM4100 and HID decoders refuse each other's vectors |
| V2 | `test_onewire.c` (host; `scripts/gen_onewire_vectors.py`, `test/fake/fake_onewire.c`) | AKN-1103: the 1-Wire CRC-8 against the application note and every generated code; Search ROM over modelled buses of 1, 2, 3 and 8 devices and two codes one bit apart, in the order application note 187 visits them, an empty bus, a line held low and a device leaving mid-search; Read ROM with two devices answering; DS18B20 scratchpads at every resolution; the read-only command table over all 256 bytes (nothing outside the six reaches the wire) |
| V2 | `lf/v11-lf-module.toml`, `v11-lf-line-low.toml`, `v11-lf-open-fails.toml` (LF test image, ADR-0035) | AKN-1104: the LF lab module (catalogue entry 35) claimed by `akn_lf`, LF125/ONEWIRE (0x300) confirmed and withdrawn as it comes and goes, the transport's open/close pairing, ONEWIRE withheld with the line held low, a failed open reported once and not retried until the module changes; the carrier never on without a read |
| V2 | `soak/v11-soak.toml` (LF image) | The V2 RFID/1-Wire exit soak (AKN-1108): three passes of open, EM4100 read, HID read, 1-Wire scan, save (`lf_0001` … `lf_0003`, read back matching) and leave, with a module hot-plug between passes 2 and 3; `drops=0`, root heap Δ ≤ 1 kB, `lf-stop` spread ≤ 512 B, `mem_min` with `mem_medium_transient`, no ID on the console |
| V2 | `scripts/check_hid_policy.py` (`check.sh` `hid-policy`; `test_check_hid_policy.py`, 17 tests) | AKN-1207: USB-HID exit 4 as a gate, failing when:
| V2 | `soak/v12-soak.toml` (USB test image, CI soak matrix `v12`) | AKN-1208: three passes, each of open, a whole hello.txt run (stream hash checked) and its record saved (`hid_0001`…`hid_0003`), long.txt ended by the abort key (passes 1–2) or an unplug (pass 3), and leave. The root heap within 1 kB (measured Δ 96 B), `int` ≥ 200 000 at all 28 `diag: mem` points with `int_min` the medium's transient, `hid-stop` spread 0 B, every run `last=up`, no script text on the console |
| V2 | `test_fw_image.c` (18), `test_fw_sha256.c` (4), `test_fw_update.c` (9), `test_fw_apply.c` (12) (host) | AKN-1502/1503: the stream verifier with every refusal (bad magic, malformed, wrong chip, wrong project, no SHA-256, short, oversize, older version, checksum, SHA-256 mismatch, trailing data) and nothing read after one; SHA-256 against FIPS 180-4 vectors; every state transition and side exit; verify-then-write with no slot call on a refusal, and a file changed between the check and the apply never selected |
| V2 | `soak/v15-soak.toml` (fwupdate test image, CI soak matrix `v15`) | AKN-1507: three applies in a row, alternating `ota_1`, `ota_0`, `ota_1`, each self-confirmed, then the app on CONFIRMED. `fw-open`, `fw-check` and `fw-apply` int each at spread 0 B over the passes; internal RAM ≥ 200 000 at 14 points |
| V2 | `fwupdate/v15-fw-apply.toml`, `v15-fw-refused.toml` (fwupdate test image; CI job `esp-emulator-fwupdate`); `scripts/test_check_emu_image.py` `FwupdateContract` (6 tests); `scripts/test_emu_harness.py` `SoftResets` (5 tests) | AKN-1506 (and AKN-1503's emulator acceptance): a good image is armed, verified, applied to `ota_1`, restarted into, loaded from 0x420000 and self-confirmed, and the app then opens on CONFIRMED. A SHA-256 mismatch and a wrong-project image are each refused before any OTA line, and after a reset the bootloader still loads `ota_0`. Internal RAM is ≥ 200 000 at every point (lowest 200 452 B, during the apply). The older-version refusal stays host-tested (ADR-0044 §3). |
| V2 | `test_power_idle.c` (host) | AKN-1301: the backlight's idle policy:
| V2 | `power/v13-power-idle.toml`, `v13-power-dim.toml`, `v13-power-setting.toml` (production; CI job `esp-emulator-power`) | AKN-1302:
| V2 | `usb/v13-power-hold.toml` (USB test image) | AKN-1303: a 70 s HID run (our own `slow.txt`), with no key pressed, holds the screen on: no dim between the run's start and its end, and the hold is released after. A run stopped by the app closing releases its hold. Every worker job holds and releases. |
| V2 | `soak/v13-soak.toml` (production, CI soak matrix `v13`) | AKN-1305: "Screen off" set to 1 min, then three passes:
* App Test's worker demo held 40 s with no key, and no dim while it runs;
* the app left, so the worker is joined and its hold released;
* 62 s idle, so the screen dims and turns off;
* an OK on the dark screen only wakes it, and the next OK opens the app.

The root heap Δ 0 B, `drops=0`. |
* untouched, the screen dims and turns off;
* the first key on the dark screen is consumed (the launcher does not move, the next key moves it one row);
* a key on the dimmed screen wakes and acts;
* "Screen off" set to 1 min dims and turns off sooner, and set to Off never dims again. |
* ACTIVE → DIM → OFF to the millisecond;
* a key from each state, consumed only from OFF;
* counted holds from each state, with the last release restarting the idle time;
* "Off" never dims;
* a timeout change in each state;
* the dim level never brighter than the brightness setting;
* the clock's wrap. |
* the USB stack is called or included outside `akn_usb_transport`, or that transport outside `akn_hid.c`;
* `akn_hid_arm()` is called outside `apps/app_hid`, or anything in `main/` touches the service;
* the descriptors declare a second interface or class (mass storage, CDC, mouse, vendor, ...), a VID other than 0x303A, or a serial number;
* `sdkconfig.defaults` enables another class;
* the limits differ from ADR-0036 §4;
* the parser gains a command beyond TEXT/ENTER/TAB/KEY/DELAY.

Comments and strings are ignored. |
| V2 | `scripts/check_lf_ro.py` (`check.sh` `lf-read-only`; `test_check_lf_ro.py`, 15 tests) | AKN-1107: RFID/1-Wire exit 4 as a gate — no emulation, cloning or tag-write identifier in the family's code; the LF transport called only by `akn_lf.c`, its 1-Wire bit writer only by the bus adapter, the carrier only in the transport; `akn_onewire`'s byte writer static and its command table exactly the six read and convert commands |
| V2 | `test_hid_keymap.c` (host; `scripts/gen_hid_vectors.py`) | AKN-1201: the US key map, with all 95 printable characters against a reference built from the HID Usage Tables' usage rows, every control byte and byte ≥ 0x7F refused, every key name and modifier in three spellings, unknown names refused, and boot-keyboard reports byte-exact (plain, shifted, one to four modifiers with a key, the release) |
| V2 | `test_hid_script.c` (host; `scripts/gen_hid_vectors.py`) | AKN-1202: the `akn-hid v1` parser and the output policy. 46 scripts are checked against an independent regular-expression reference: valid ones step by step, with counts and the duration estimate; every error kind with its line (header, unknown command (including REPEAT, LOOP, WHILE, INCLUDE, GOTO and STRING), argument, byte, combination, delay, long line). Each ADR-0036 §4 limit (4 096 bytes, 256 lines, 2 048 keystrokes, a 10 000 ms delay, a 120 000 ms run) is accepted at its value and refused one past it. A step-array overflow is refused as lines |
| V2 | `test_hid_run.c` (host; `scripts/gen_hid_vectors.py`) | AKN-1203, the runner:
| V2 | `usb/v12-usb-boot.toml` (USB test image); `scripts/test_check_emu_image.py` `UsbContract` (8 tests) | AKN-1204: the USB image boots with the fake host linked in and nothing installs the stack (no `emu-usb:` line), with internal RAM ≥ 200 000 at boot. The image's two-name contract (ADR-0037): the fake from its own directory, the medium from the storage image's, the stack present in both builds, a third name refused, and the other contracts unchanged |
| V2 | `test_hid_session.c` (host) | AKN-1205: the HID session over a fake port.
| V2 | `test_hid_record.c` (host) | AKN-1206: the run record's four lines byte-exact for a finished and an aborted run, a long script name cut at 32, the names `hid_0001` … `hid_9999` and every malformed one, FNV-1a against its published values, and refused arguments |
| V2 | `usb/v12-hid-run.toml`, `v12-hid-refused.toml`, `v12-hid-abort.toml`, `v12-hid-unplug.toml`, `v12-hid-suspend.toml`, `v12-hid-nocard.toml` (USB test image); `v12-hid-prod.toml` (production) | AKN-1206 through the HID Keyboard app.
* A whole run: the fake host decodes the 50 reports to the service's stream hash (0xeb8e85c5), with the keys up at the end and the record saved and read back.
* Every limit and a grammar error refused, and arming and running refused out of order. Arming and disarming with no run types nothing (`reports=0`).
* Ends by an abort key, an unplug and a suspend, each releasing the keys.
* No card.
* Production: the app with the stack linked; the internal-flash storage mount lists an empty scripts folder, and the install is unreachable without a script.
* The seed's marker never reaches the console. `mem_min` with `mem_medium_transient` on the USB image. |
* Every transition, with arming sending no report.
* Refused: arming without an accepted script, loading while armed, confirming without a host, starting unconfirmed, a confirmation lost with the host, and a second run on one confirmation.
* Each end (done, a key at every millisecond, an unplug and a suspend at many points, a disarm) leaves the keys released, the LED off and the stack uninstalled.
* The expected stream hash equals an independent host decode built from the generated US table.
* The console lines never carry the script's text. |
* four report sequences with their times against the reference;
* every accepted vector paced at ≥ 10 ms, with presses and releases alternating;
* an abort at every millisecond of a run, ending with exactly one release within one period (a delay cut short);
* a sink failure at every report, ending with an attempted release;
* a trailing delay waited out, and the clock's wrap;
* every refused vector, an overflowed step array and a missing sink or buffer, never started |
| V2 | `lf/v11-lf-read.toml`, `v11-lf-onewire.toml`, `v11-lf-save.toml`, `v11-lf-pulled.toml` (LF test image) | AKN-1105/1106 through the RFID/1-Wire app: EM4100, HID and an empty field read with the carrier on only inside each read; a 1-Wire scan of a DS18B20 and a DS1990A, the device list and both details, a held line refused; the read saved as `lf_0001`/`lf_0002`, read back matching, refused without a card; the module pulled mid-read handled when the read ends. No ID or ROM code on the console. `mem_min` with `mem_medium_transient` (ADR-0035 addendum) |
| V2 | `test_lf_log.c` (host) | AKN-1106: the LF read file's lines (EM4100, HID H10301 and other lengths, no tag, a scan with a thermometer, an iButton, negative and failed temperatures), names, numbering and FNV-1a |
| V2 | `test_lf_session.c` (host) | AKN-1105: a read over every built EM4100 capture and a HID capture stops at two agreeing frames with the carrier off afterwards; a quiet field times out; a tag after more noise than the buffer still reads; a reader that does not start; the 1-Wire scan finds a DS18B20 and a DS1990A, reads the temperature, sends only read commands, and reports an empty bus, a held line and a failed thermometer |
| V2 | `test_lf_mod.c` (host) | AKN-1104: the module-owner decision — claim, open, confirm, a stale lease let go, failures reported once, other modules and providers ignored |
| V2 | `soak/v10-exit-soak.toml` (radio image) | The V2 Wi-Fi/BLE exit soak (AKN-1009): four passes of the whole user path — open, the AP list and AP 2's detail, the device list and device 1's detail, a confirmed save (`wifi_0042` … `wifi_0045`, each read back and matching), leave; `drops=0`, root heap delta ≤ 1 kB, stop-heap spread ≤ 512 B, `mem_min` at every point including after each card write, no identifier on the console |
| V2 | `scripts/check_radio_rx.py` (`check.sh` `radio-receive-only`; `test_check_radio_rx.py`, 13 tests) | Exit 4 as a gate: every `esp_wifi_*`/`ble_gap_*` call on a receive-only list and inside its transport; no transmit, inject, advertise, connect, station/AP-mode, deauth/beacon-sending or jamming identifier anywhere in `components/`, `apps/`, `main/` (comments and strings excluded); the BLE discovery passive and the Wi-Fi radio in `WIFI_MODE_NULL` (AKN-1009) |

---

## 5. L4 — hardware verification

A written checklist per hardware milestone, stored at `docs/archive/legacy-bringup/<milestone>.md`,
filled in and committed with measurements — not ticked from memory.

**Performance gates live here.** Everything the simulated milestones logged but did not
gate is verified on hardware at V1 prototype, against the targets in
[ROADMAP.md](ROADMAP.md): `boot: ui_ready` ≤ 600 ms, first pixel ≤ 400 ms, ≥ 20 FPS at
the root menu, full-screen refresh ≤ 60 ms, key-to-pixel latency ≤ 50 ms, no frame
overruns over 60 s. Each figure is measured, recorded in `docs/measurements.md`
alongside its simulated counterpart, and is a pass/fail condition for the milestone.

**Breadboard bring-up checklist (V1 prototype), abbreviated** — written out as 35 numbered
checks in [docs/archive/legacy-bringup/v1-core.md](docs/archive/legacy-bringup/v1-core.md) (AKN-0804)

**Replaying emulator scenarios on the breadboard** (ROADMAP V1 exit 1, AKN-0805). Every
production-image scenario of §4 that needs no emulator-only feature can be replayed by hand:
`scripts/check_hw_log.py --list` says which; `--steps SCENARIO` prints the key sequence as
operator steps; `check_hw_log.py SCENARIO LOG` checks a console capture
(`idf.py monitor | tee LOG`, from before the reset) with the emulator's own rules — order,
forbids, heap gates, drops=0. The scenarios assume what esp-emu models, so they run on
"bench E": no card, no PN532, no radio, nothing on the IR pins, slot 0's ID EEPROM holding the
`zeroes` image (`gen_module_vectors.py --emit DIR zeroes`), nothing at 0x51. The procedure that
uses it is [docs/archive/legacy-bringup/v1-functional.md](docs/archive/legacy-bringup/v1-functional.md) (AKN-0806).


1. Power: 3V3 rail within ±3 %, current at idle recorded.
2. Boot: device enumerates, console at 115200, `boot:` lines appear; boot time measured.
3. Display: correct orientation, no mirroring, colours correct (red is red — if not,
   the BGR flag is wrong), no tearing at the band boundaries, full-screen refresh timed
   and compared against the ≤ 60 ms gate.
4. SPI integrity: works at 20 MHz; attempt 40 MHz and record whether it is stable.
5. Buttons: all six, no double-triggering, repeat timing feels right, bounce measured
   on a scope if anything is suspicious.
6. Buzzer: audible, tone range sane, no MCU brownout at max volume.
7. LED: heartbeat visible.
8. Thermals: module temperature after 15 minutes of use.
9. Longevity: 1 hour of continuous operation, then `diag:` heap unchanged (leak check).

V0.2 storage gates deferred here (ADR-0018, ROADMAP V1 exit 8): settings survive a
power cycle; 100 kB write test on a real microSD byte-identical while the UI renders,
with the worst band-flush stall during SD commands measured on a logic analyser; card
pulled mid-write → error surfaced, no panic, reinsertion remounts; boots with no card, a
non-FAT card and a faulty card stay usable; panel + SD stable on SPI2 at the chosen
clocks; SD MISO released when its CS is high.

V0.3 IR gates deferred here (ADR-0019, ROADMAP V1 exit 9, `docs/archive/legacy-bringup/v1-ir.md`): LED
drive and current; carrier frequency and 33 % duty per protocol on a logic analyser;
receiver demodulation; ≥ 20 vectors per protocol recorded from our own remotes; capture →
replay → own device responds; raw replay; range, angle, ambient light, noise, echo; GPIO
47/48 signal integrity.

Radio milestones add their own: IR range and protocol fidelity against our own remotes;
NFC read reliability over 20 attempts per tag; Sub-GHz RSSI versus distance, and a
verified duty-cycle limiter.

---

## 6. Reproducible development environment

| Aspect | Mechanism |
| --- | --- |
| Toolchain version | `.idf-version` file + `scripts/setup.sh` assertion + `espressif/idf:v6.1` in CI |
| Registry components | Exact versions in `idf_component.yml` for load-bearing components (`espressif/esp_lcd_ili9341` is pinned `==2.1.0`, fallback `==2.0.2` — ADR-0004); `dependencies.lock` committed; CI fails if the build changes it |
| Host test deps | Unity pinned by tag (vendored or FetchContent with an exact tag) |
| Build config | `sdkconfig.defaults` + `sdkconfig.defaults.esp32s3` committed; `sdkconfig` itself is **git-ignored** |
| Container | `docker run --rm -v $PWD:/p -w /p espressif/idf:v6.1 idf.py build` reproduces CI exactly |
| Wokwi | `diagram.json` + `wokwi.toml` committed; `wokwi-cli` version pinned in CI |
| Scripts | Everything CI does is a script in `scripts/` that a human can run identically |

**Secrets policy.** No tokens, keys, credentials, Wi-Fi passwords or capture files
containing real identifiers in the repository — ever. `WOKWI_CLI_TOKEN` lives in CI
secrets. Local overrides live in `local.env` / `sdkconfig.local`, both git-ignored.
`gitleaks` runs in CI. Any capture committed as a test vector must come from our own
hardware and must be documented as such in the test file.

---

## 7. CI pipeline

`.github/workflows/ci.yml`, as it runs today (items marked *planned* are owned by the
named task or the TASKS.md infrastructure debt register):

```
lint      (ubuntu-24.04, ~1-2 min)
  ├─ clang-format --check        (scripts/fmt.sh --check)
  ├─ clang-tidy                  (scripts/tidy.sh, pure cores; ADR-0026)
  ├─ check_layers.py
  ├─ check_pins.py
  ├─ check_caps.py               (capability matrix + no feature/target #ifdef; ADR-0025)
  ├─ script unit tests           (emulator harness, check_emu_image, shard partition, Wokwi gate)
  └─ gitleaks

host      (ubuntu-latest + macos-latest, ~1 min)
  └─ scripts/test_host.sh        (sanitised Unity suite)

firmware  (ubuntu-latest, espressif/idf:v6.1, ~2-3 min)
  ├─ idf.py build                (warnings-as-errors)
  ├─ idf.py size                 (log; PR comment + ±10 % flag planned: debt register)
  ├─ verify dependencies.lock unchanged
  └─ upload firmware artifact for the wokwi job

esp-emulator (needs firmware)
  ├─ scripts/install_esp_emu.sh  (pinned esp-emu, SHA-256 verified)
  └─ scripts/test_emu.sh         (every test/emu/*.toml on the production image)

emu-storage-image (needs firmware; ADR-0018)
  ├─ scripts/build.sh --docker --emu-storage   (test/emu/storage_image → build/emu-storage)
  ├─ verify its dependencies.lock unchanged
  ├─ scripts/check_emu_image.py  (differs from production only in the five substituted transports)
  ├─ scripts/emu_shards.py --check   (every scenario of the set is in exactly one shard)
  └─ upload the test image (merged binary + ELF) for the jobs below

esp-emulator-storage-shard (matrix of 4; needs emu-storage-image; AKN-0708)
  └─ scripts/test_emu.sh --image storage <shard's scenarios>   (scripts/emu_shards.py: longest
     first by emulated time, ties to the lowest shard; together the whole test/emu/storage/*.toml,
     which used to run serially in about an hour)

esp-emulator-storage (the required check: every shard and the image build succeeded)

esp-emulator-soak-run (matrix, one entry per soak; needs firmware + emu-storage-image; pull requests + manual dispatch)
  ├─ v01-soak.toml on the production image   (60 s: drops, heap delta)
  └─ v02 … v07-soak.toml on the test image   (storage, IR, NFC, module bus, Sub-GHz, lab tools; AKN-0207 … 0708)

esp-emulator-soak (the required check on pull requests: every soak entry succeeded)

wokwi.yml — OPTIONAL, never required (ADR-0017): manual dispatch or `wokwi` PR label
  ├─ scripts/wokwi_gate.py       (runtime-relevant change set? else "not applicable")
  └─ scripts/test_wokwi.sh

```

Merge rule: the mandatory, free jobs — `lint`, `firmware`, `host` (both OSes),
`esp-emulator`, `esp-emulator-storage` and, on pull requests, `esp-emulator-soak` — must be green before merge. The optional Wokwi workflow never gates a
merge; a red optional run is reported, not hidden. `main` has no GitHub branch protection configured; the rule is
enforced by the working agreement (AGENTS.md), not by the repository settings.
`main` is always releasable — if a milestone is mid-flight, it lives on a branch.

---

## 8. What we deliberately do not test

| Not tested | Why |
| --- | --- |
| Vendor components (`esp_lcd`, FATFS, NVS) | Espressif's job; we test our usage, not their code |
| Exact pixel output of every screen | Brittle; we test primitives exactly and screens by smoke/eyeball |
| Simulated timing / performance | Wokwi's timing is not the device's timing; every wall-clock gate is a hardware measurement (§1.1, ADR-0011) |
| Error paths of `malloc` at init | Init failure panics deliberately; testing every OOM branch is not worth the harness |
| UI aesthetics | Human review, with Wokwi screenshots in the PR |
