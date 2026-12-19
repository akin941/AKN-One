# Validation — tiers, the free emulator, and the coverage matrix

> **Scope note (AKN ONE V1).** Sections 1–2 and 3.1–3.15 record the infrastructure period
> (UI/event/storage/board) and remain valid for that infrastructure. The attack-oriented
> direction, the 12-feature V1 scope and operator flows are in [README.md](../README.md),
> [PROJECT.md](../PROJECT.md), [TASKS.md](../TASKS.md), [V1_PLAN.md](V1_PLAN.md) and
> [V1_USER_GUIDE.md](V1_USER_GUIDE.md). The **current physical checklist** is
> [HIL_CHECKLIST.md](HIL_CHECKLIST.md); archived checklists under `docs/archive/legacy-bringup/`
> are historical and not current requirements. The AKN-0001…0029 evidence matrix is §3.17
> (V2.0 evidence in §3.22, V2.1 evidence in §3.23).

**Status labels (AKN-0020/0021).** Every feature is labelled with the evidence it has:
`HOST_VERIFIED` (host tests pass — current snapshot **180/180**, `scripts/check.sh` **31/31**,
**31** apps in the launcher, **42** components), `EMU` (emulator scenarios written/remapped for
the two-level category/app layout — **not executed in this environment**; where an earlier task
recorded an emulator run, that historical result is named in the task status and is not
re-claimed here), and `HIL_OPEN` (physical hardware check not yet run; execute
[HIL_CHECKLIST.md](HIL_CHECKLIST.md), all result boxes blank). Historical **V0.x** sections
below record software-level verification of their milestone scope only — they are **not**
V1 completion claims, and every physical row remains **HIL_OPEN** until HIL is run.

**Owner decision (final): AKN ONE never depends on a paid Wokwi plan.** Every
mandatory check is free and runs both locally and in GitHub Actions. Wokwi remains an
optional, supplemental simulator. ADR-0017 records the decision; this document is the
working reference.

Two phrases are used precisely throughout:

* **logic verified** — the production code path was exercised and its observable
  behaviour asserted (on the host, or on the real firmware in the emulator);
* **physical peripheral verified** — a real device (panel glass, switch contact,
  piezo, LED) was observed doing the thing. Only hardware (HIL, V1) produces this.

---

## 1. Tiers

| Tier | What | Runs | Mandatory | Proves |
| --- | --- | --- | --- | --- |
| 1 | Host unit and integration tests (`scripts/test_host.sh`) | macOS + Linux, Unity, ASan/UBSan, coverage | yes | Pure cores, deterministic fakes (fake HAL clock/GPIO), rendering into memory surfaces, input logic, UI/app logic that can run on a test port |
| 2 | Real ESP-IDF build (`scripts/build.sh --docker`) | pinned `espressif/idf:v6.1` | yes | Target compilation, component graph, `sdkconfig`, partitions, warning policy, binary/resource accounting, the merged flash image |
| 3 | Espressif esp-emulator (`scripts/test_emu.sh`, `test/emu/*.toml`) | pinned esp-emu, locally and in CI | yes | The **production artifact** booting through the real mask ROM, 2nd-stage bootloader and `app_main` on a dual-core ESP32-S3 model: FreeRTOS, timers, event concurrency, the input → event → UI → app path, UART logs, heap, panics |
| 4 | External-peripheral behaviour | host fakes/test ports now; HIL at V1 | as each applies | A: host fake/model tests; B: an integration harness running production logic on a test port; C: physical HIL once hardware exists |
| 5 | Wokwi (`scripts/test_wokwi.sh`, `.github/workflows/wokwi.yml`) | manual dispatch or the `wokwi` PR label, free quota only | **no** | Extra confidence (e.g. a simulated ILI9341 screenshot) when minutes happen to be available |

Rules:

* **One artifact.** No simulator-specific production code: no `#ifdef WOKWI`, `QEMU`,
  `ESP_EMU` (ADR-0010; `scripts/check.sh` enforces it). Test adapters live outside the
  firmware — host test ports under `test/host/support/`, emulator control in
  `scripts/test_emu.py`.
* **Performance is never gated below hardware** (ADR-0011). The emulator's clock is
  modelled, not measured; its timings are informational at most.
* A Wokwi failure is never hidden and never blocks a merge; a Wokwi pass is never the
  only evidence for a mandatory criterion.

---

## 2. esp-emulator — what was verified, and what it cannot do

Pinned in `scripts/esp_emu.lock`: **esp-emu 1.5.0** since AKN-1501 (0.44.0 before; the bump
fixes an Xtensa register-window defect, esp-emulator GH #96, ADR-0017 addendum) (Apache-2.0,
<https://github.com/espressif/esp-emulator>), release artifacts for Linux x86_64,
Linux arm64 and macOS Apple Silicon, each with its SHA-256 (checked against the
release's `SHA256SUMS` and GitHub's asset digests). `scripts/install_esp_emu.sh`
re-verifies the checksum before every extraction and fails on a mismatch. A version
bump is a deliberate change with a full emulator run — never "latest".

**Verified with this project's firmware (AKN ONE, ESP-IDF v6.1, 2026-09-27):**

| Capability | Result |
| --- | --- |
| ESP32-S3 boot: real ROM → IDF bootloader → `app_main`, dual core | ✅ `Multicore bootloader`, `Multicore app`, both cores started |
| Flash size from the image header (16 MB) | ✅ `SPI Flash Size : 16MB` |
| UART0 console at the IDF log format | ✅ every `boot:`/`board:`/`display:`/`app:`/`diag:` line |
| FreeRTOS tasks, `esp_timer` (5 ms input sampling), event bus across tasks | ✅ key actions published by the timer task, dispatched by the UI task |
| GP-SPI + GDMA transfers complete (the band pipeline's DMA/ISR handshake) | ✅ `display: full refresh` returns — transfers finish, no timeout |
| Heap accounting | ✅ current production boot baseline `diag: heap=214108` (internal RAM; `heap_min`/`mem_min` gate ≥ 200 000 B, ADR-0031/ADR-0080); earlier builds reported 315352 |
| BLE controller model (esp-emu 1.5, AKN-0033) | ✅ with the application ELF (`--elf`, passed automatically by `scripts/test_emu.py`): `esp_bt_controller_*`/VHCI symbols are intercepted, so NimBLE starts and a WiFi app starts and stops without a task-watchdog hang (`v0-boot-and-menu`, `v1-smoke-core`). Without `--elf` the controller task spins and the WDT fires; no firmware conditional disables BT |
| Host diagnostics in the serial stream (AKN-0033) | ✅ bracketed esp-emu lines (`[INFO  cli::run]`, `[WARN  machine]`, `[INFO  host::net_user]`) are removed before scenario assertions, including when interleaved mid-UART-line (removing the host line rejoins the fragments); unbracketed `Firmware abort:` stays forbidden |
| GPIO controller: inputs with pull-ups read released | ✅ `GPIO_IN` reads `0xffd9ffff` with the six keys high; no spurious key events |
| GDB remote stub (breakpoint, `set var`, continue) on core 0 | ✅ used for key injection (below) |
| Emulated-time scheduling independent of host speed | ✅ presses land at the same `now_ms` on every run |
| SPI2 with a second device attached and nothing behind it (AKN-0201) | ✅ `sdmmc_card_init` fails at once: every production boot logs `storage: no card`, retries are silent, the UI stays responsive |
| Flash persistence across a reboot (AKN-0204) | ✅ `--save-state` writes the emulated flash (NVS included) back into the image when the run is terminated; booting it again loads `settings: … (nvs)`. A scenario's `control` "reset" therefore ends a phase and the next phase is a new esp-emu run over the same image |
| In-process chip reset over `--control-tcp` (AKN-0204) | ⚠️ the reset works, but the 0.44.0 GDB stub drops its connection, so key injection cannot continue across it — hence the phase-per-run mechanism above |
| `erase-region` over `--control-tcp` (AKN-0204) | ✅ `control: erased flash 24576 bytes at 0x9000` — the NVS partition wiped mid-run; sent fire-and-forget, because GDB holds the CPU while the command is written and the emulator answers only once it resumes |
| A "pulled" card's sector I/O failing (storage test image, AKN-0207) | ✅ the test medium re-registers the volume's diskio with WL calls gated on `emu_medium_present`: a pull mid-write fails the next sector write (`wtest failed: I/O error at 20480`) exactly as a removed card would |
| The production firmware through the RMT loopback (AKN-0304) | ✅ App Test's IR self-test: NEC, NECX, RC5, RC6, SIRC-12/15/20 each encoded → gated → RMT TX → loopback → RMT RX → decoded to the sent values, 7/7 (`v03-ir-loopback`); without the loopback each reports a timeout, no panic (`v03-ir-noloop`); heap Δ 0 over three runs. Baseband only — no carrier, no light |
| Saved signals replayed through the RMT loopback (storage test image, AKN-0306) | ✅ the FAT partition is seeded at build time with the spec-derived `lab_*.ir` files (ESP-IDF's `fatfs_create_spiflash_image`). IR → Browse → `lab_nec.ir` → confirm → `ir: tx NEC` → `ir: rx NEC addr=0x00 cmd=0x12`; that capture saved as `ir_0001.ir`, listed first and replayed; the RAW seed comes back as `ir: rx RAW n=13`; `lab_bad.ir` listed `(invalid)` and never sent; BACK on the confirm cancels; a send inside 1 s is refused (`v03-replay`). Baseband only |
| The production image on the empty bus (AKN-0402) | ✅ `nfc: no module (Not found)` right after `ir: init`; boot continues, no retry storm (`v04-nfc-boot`). Boot heap −2 428 B for the I²C driver and the PN532 state |
| The fake PN532 behind the test image's transport (AKN-0402) | ✅ `nfc: pn532 fw 1.6`: the production driver's detection sequence answered by `test/fake/fake_pn532.c` through the substituted `akn_nfc_transport` (`storage/v04-nfc-module`). Integration only, not RF |
| I²C master with nothing on the bus (V0.4 planning) | ✅ ESP-IDF's `i2c_basic` example on the esp32s3 model: `i2c_new_master_bus` succeeds and a transaction to an absent address returns `ESP_ERR_INVALID_RESPONSE` (0x108, ESP-IDF's address-NACK result) at once — no hang. esp-emu 0.44.0 has **no** external I²C device model, so the production image sees no PN532 (ADR-0020). **Corrected at AKN-0502:** the bus is not completely empty. `i2c_master_probe` and a read at **0x50** succeed and read all zeros; 0x10, 0x24, 0x51 and 0x52 NACK. The behaviour is undocumented and has no CLI option. A descriptor-less device at 0x50 is what the production image's slot 0 sees (`generic (bad magic)`) |
| RMT TX → RX loopback (`--rmt-loopback`, V0.3 planning) | ✅ `0:2` on esp32s3 with 0.44.0 (first TX → first RX channel): ESP-IDF's `ir_nec_transceiver` example decodes its own NEC frames; `0:4` delivered nothing there. Since 1.x the pair is `0:4` (RX channels 4-7). Baseband, exact durations, no carrier (ADR-0019 §2) |
| GDB writes to a RAM global (`pokes`, storage test image, AKN-0202) | ✅ `emu_medium_present` flips stick; removal and reinsertion land at the scheduled emulated time |
| GPIO output read back as an input (`GPIO_MODE_INPUT_OUTPUT`, AKN-0701 probe, 2026-11-24) | ✅ on pads 38, 39, 40 and 3: driven 0 reads 0, driven 1 reads 1; `gpio_set_drive_capability(GPIO_DRIVE_CAP_0)` then `gpio_get_drive_capability` returns `GPIO_DRIVE_CAP_0`. The lab's contention check (drive, wait, read back) therefore runs for real. The drive strength itself has no observable effect |
| GPIO any-edge interrupt from a pad the firmware itself toggles (AKN-0701 probe) | ✅ 20 software toggles of pad 38 gave 20 ISR calls on pad 38 and none on pad 39 (no wire joins two pads). Edge capture of a self-driven pad is available to a test image; an *external* signal is still not |
| I²C sweep 0x08 to 0x77 and register access (AKN-0701 probe) | ✅ 112 `i2c_master_probe` calls (5 ms timeout each, about 3.2 ms of emulated time in all): exactly **0x50** answers; a write to 0x51 at 400 kHz returns `ESP_ERR_INVALID_RESPONSE` (264, the address NACK). The built-in EEPROM at 0x50 reads zeros **and accepts writes**: A5 5A written at register 0x10 is read back from register 0x10 (a plain read after a write returned zeros). Correction to the "reads zeros" fact above: the bus does not refuse a write there, so AKN-0704's refusal of writes to 0x50 is firmware's, never the bus's |
| The GPIO interrupt service and an any-edge handler (AKN-0703, `v07-measure-prod`) | ✅ `gpio_install_isr_service(ESP_INTR_FLAG_IRAM)`, `gpio_set_intr_type(GPIO_INTR_ANYEDGE)`, `gpio_isr_handler_add` with an `IRAM_ATTR` handler and the removal again all return OK on the production image; an unconnected pull-up pad raises no interrupt in a 20 ms gate and a 4 s window (the pad reads high throughout), so the Measure row answers `no signal (high)`; no `gpio:` error line. A pad the firmware toggles itself raised 20 of 20 interrupts in the AKN-0701 probe, but the GPIO app never measures a pad it drives, so no edge is ever stamped in the production image |
| The I²C app on the production image (AKN-0704, `v07-i2c-prod`) | ✅ The scan (112 `i2c_master_probe` calls through the lab transport, 5 ms each) logs `lab: i2c scan found 0x50`: **the whole list is 0x50**, so 0x10, 0x24, 0x51 and 0x52 NACK as the AKN-0701 probe found. A register read of 0x50 (8 bytes from register 0, one `i2c_master_transmit_receive` on a device handle attached for the call and removed after it) returns eight zeros, and the handle coexists with the module task's own handle at the same address. A write to 0x50 is refused by the service before the bus is touched (the emulator's EEPROM would take it), no confirmation is asked, and a read after it is zero again. No second device and no waveform exist in the emulator, so this is the real driver and transport on the one thing the model has, never evidence of a device |
| UART1 bridged to a host peer, `--uart1-tcp` (AKN-0705 probe, 2026-11-24, throwaway task on the production image, not committed) | ✅ on the **S3 model** (upstream verified it on C3 and P4 only). `uart_driver_install(UART_NUM_1, 4096, 0, 0, NULL, 0)`, `uart_param_config` (115 200 8N1) and `uart_set_pin(38, 39)` return OK; the emulator listens and the host peer connects (the bridge does not depend on the pins). The device's 64-byte pattern `00..3f` reaches the peer intact; the peer's 1 000, 3 000 and 20 000 bytes in one burst come back through the device's echo task identical, **none lost** (the driver's 4 kB buffer is drained by the task as it fills); the first 256 bytes of the reply arrive 174 µs of emulated time after the device sent. **No baud timing**: 20 000 bytes make the round trip in 0.08 s of wall time where 115 200 baud needs 1.7 s each way, so bytes arrive at once whatever baud is configured, and framing, parity and noise cannot be produced. The emulated clock runs at about 0.3× wall time, so a peer that answers within a millisecond of wall time answers within microseconds of emulated time. With no client connected TX is discarded (the harness fails a scenario whose peer cannot connect) |
| The UART app on the production image (AKN-0705, `v07-uart-prod`) | ✅ A host peer on `--uart1-tcp` (`uart1_peer = "echo"`: it sends back every byte it receives and nothing of its own). The monitor opens the real driver receive-only (no TX pad routed; the peer is silent) and BACK removes it and releases both pins; the loopback view asks the confirmation once, routes TX, sends the 64-byte pattern as two writes of 32 and reads it back **64/64 ok** at 115 200, then at 230 400 (the driver's baud changes) and at 230 400 8E1 (the driver is installed again, TX still routed; ESP-IDF logs `GPIO 38 is not usable, maybe used by others` there: its own reservation of the previous install); leaving removes the driver and releases both pins. This is the real driver, transport and service on the one thing the model has: byte transport. It never shows a baud rate, a level or an error (the model produces none) |
| Wear-levelled FAT on an internal-flash partition (storage test image, AKN-0201) | ✅ formatted on first boot, mounted at `/sd`: `storage: mounted emu-flashfat total=972 free=972` (kB) |
| Production internal-flash FAT partition (AKN-0003) | ✅ the production `storage` partition is FAT (subtype `fat`, 2 MB) mounted by the wear-levelled FAT backend (`flash-fat`); `v02-storage-boot` and `v02-no-card` expect `storage: mounted flash-fat total=` (emulator run not repeated for this change; host tests cover the medium selection and export state machine) |

**Not available, and not faked:**

| Limitation | Consequence |
| --- | --- |
| No external-device models on GP-SPI — **the ILI9341 is not emulated**. Transfers complete into nothing. | The emulator proves the render pipeline runs, never what a panel would show. Pixels are validated on the host at the display-port boundary (Tier 1/4B); panel orientation, colour order and glass are HIL. |
| **No way to drive an external GPIO pad.** A GDB write to `GPIO_IN` does not stick (the model computes it from pad state); no CLI/API for pad stimulus. | Key presses are injected one step later — see "Input injection". The pad → key-bit step is host-tested; wiring and bounce are HIL. |
| GDB breakpoints in code running on **core 1** are never reported (0.44.0): the core stalls silently. | Injection uses the input service on core 0 (`esp_timer` task, default affinity). Nothing on the UI task (core 1) can be probed with breakpoints — so no frame capture in the emulator. Should the timer task move cores, every input scenario fails loudly (the schedule never completes), it cannot pass falsely. |
| LEDC/buzzer waveform, status-LED level and backlight are not observable from outside. | Buzzer/LED/backlight logic stays host- or HIL-verified (§3.2). |
| Timing is modelled. | Informational only; performance gates stay on hardware at V1 (ADR-0011). |
| **Pull resistors are not modelled** (AKN-0701 probe): an input configured with a pull-down, a pull-up or no pull reads **high** on every unconnected pad tried (38, 39, 40, 3), with the input buffer off or on, and a pad released after being driven low also reads high (floating = high) | The lab's pad-state probe (each pull for 2 ms, `akn_lab_state()`) can only report "driven high" for an unconnected pad on the production image, and a pull-down read never returns low. Host tests and the test image's pad model carry that logic; no acceptance criterion depends on it. The earlier fact stands: a pull-up read is high |
| **LEDC does not reach a pad** (AKN-0701 probe): a pad routed to LEDC (timer 2, channel 2, 10 bit) at 1 kHz 50 %, at 100 % duty and at 20 Hz read low in every sample (4 000 at 1 kHz, 40 000 at 20 Hz) with no pad interrupt, whether the input buffer was enabled by `gpio_set_direction` or not | The PWM output and the frequency and duty measurement of one pad against another (AKN-0702, 0703) are proven on the host and the test image only. LEDC itself configures (`ledc_timer_config`, `ledc_channel_config` return OK) |
| ESP-IDF, not the emulator (seen in the same runs): `gpio_config()` reserves a pad it makes an output and logs `gpio: conflict found for GPIO[n]` on every later output configuration of the pad, and LEDC logs `GPIO n is not usable, maybe conflict with others` for a reserved pad; `gpio_reset_pin()` revokes the reservation. A 20 Hz LEDC timer at 10 bit on an 80 MHz clock needs a divider above the 10-bit integer limit, and reconfiguring a configured timer for it fails with `timer clock conflict` | `akn_hal_gpio_*` lab pad calls track the pads they made outputs and reset them on release (no warning per drive); the PWM floor of 100 Hz in ADR-0023 §4 is the right one (80 MHz / (100 × 1024) = 781 < 1 024) |

**Input injection.** `scripts/test_emu.py` sets a breakpoint on the first statement of
`input_core_update()` and, while the emulated `now_ms` lies inside a scenario's press
window, ORs the key's bit into `raw_bitmap` before continuing. That value is exactly
what `input_sample_raw()` returns for a pressed key, so everything downstream is the
production artifact: debounce/long/repeat core, event publishing, `key:` logs, bus,
UI, menu, app lifecycle, rendering. The loop runs to the scenario's `end_ms`, so the
schedule is in emulated time; the harness then checks the serial log (ordered
`expect` lines, forbidden output, the heap gate) and fails if the schedule did not
reach its end.

---

## 3. Coverage matrix

### 3.1 The three V0 scenarios (previously mandatory in Wokwi)

Categories: **1** host test · **2** emulator · **3** host + emulator · **4** physical
peripheral, deferred to HIL.

**`v0-boot`** → `test/emu/v0-boot.toml`

| # | Wokwi assertion | Cat. | Replacement evidence |
| --- | --- | --- | --- |
| 1 | `board: devkitc1 pins ok spi2 ready` | 2 | emu `expect[0]`, production artifact |
| 2 | `display: init 320x240 band=40 bufs=2x25600` after it | 2 | emu `expect[1]` — the driver's init sequence and both DMA buffers; the ILI9341 accepting it is **4** (HIL, V1) |
| 3 | `app: registry n=<N> <ids>` (the current registry) | 2 | emu `expect[2]` |
| 4 | `boot: ui_ready in <N> ms` after the above (value not asserted) | 2 | emu `expect[3]` |
| 5 | `diag: heap=` after it | 2 | emu `expect[4]` |
| 6 | runner: first `diag: heap=` ≥ 200 000 | 2 | emu `heap_min = 200000` (315 352 B) |
| 7 | runner: no `panic:` / `Guru Meditation` / `ui: render failed` | 2 | emu default `forbid` list (plus `abort() was called`, `Backtrace:`) |
| + | (new) the first full refresh completes | 2 | emu `expect[5]` `display: full refresh` — the SPI/GDMA handshake finishes |

**`v0-boot-and-menu`** (ROADMAP V0 exit 2) → `test/emu/v0-boot-and-menu.toml`

| # | Wokwi assertion | Cat. | Replacement evidence |
| --- | --- | --- | --- |
| 1 | `boot: ui_ready in ` | 2 | emu `expect` |
| 2 | OK on the WiFi category opens its list; UP wraps to WiFi: Survey → `menu: sel=4 "WiFi: Survey"` | 3 | emu (injected at `input_core_update`, then core → bus → menu) + host `test_input_sample.c` (GPIO 4/15 low → UP/OK bits) + `check_pins.py` (diagram ↔ pin map) |
| 3 | OK short → `app: start wifi` | 3 | as #2 (GPIO 15); the SHORT semantics are also host-tested (`test_input_core.c`) |
| 4 | BACK short → `app: stop wifi` | 3 | as #2 (GPIO 16) |
| 5 | runner: heap, no panic | 2 | emu `heap_min`, default `forbid` |
| — | the simulated push-button pulling a real pad low | 4 | HIL, V1 (switch wiring, pull-up, bounce — TESTING §5 item 5) |

**`v0-input-matrix`** → `test/emu/v0-input-matrix.toml`

| # | Wokwi assertion | Cat. | Replacement evidence |
| --- | --- | --- | --- |
| 1 | From the WiFi category, UP wraps to Developer (row 6), OK opens its list, UP wraps to Input Test (row 4), OK → `app: start inputtest` | 3 | emu `expect` (`menu: sel=6 "Developer (5)"`, `menu: sel=4 "Input Test"`, `app: start inputtest`) + host pad test |
| 2–19 | for UP, DOWN, LEFT, RIGHT, OK, BACK: `key: <K> press`, `key: <K> release`, `key: <K> short` in order | 3 | emu `expect` (all 18 lines, in order, logged by the production input service) + host `test_input_sample.c` (each of GPIO 4/5/6/7/15/16 maps to its bit, active-low, pull-up idle) + host `test_input_core.c` (press/release/short semantics, 100 % lines) |
| 20 | `app: stop inputtest` after BACK | 3 | emu `expect` |
| 21 | runner: heap, no panic | 2 | emu `heap_min`, default `forbid` |
| — | six physical switches, electrically | 4 | HIL, V1 |

Every assertion that was mandatory in Wokwi now has free replacement evidence or is
explicitly deferred to HIL. Mutation checks when the tier was introduced: five broken
scenarios (missing line, wrong order, missing press, forbidden output, heap gate)
all fail with a precise message, and a real firmware regression (UP/DOWN swapped in
`ui_menu.c`) fails `emu-v0-boot-and-menu` (`menu: sel=1 "WiFi: Beacon/Probe"` instead of
`sel=4`).

### 3.2 V0 evidence that was gathered manually in Wokwi (task-level, never in CI)

| Evidence (task) | Now |
| --- | --- |
| Screenshots decoded against a pattern model: seams, partial = requested region, full ≡ partial (AKN-0016) | Band arithmetic host-tested (`test_display_bands.c`), primitives pixel-exact (`test_gfx.c`), and the real launcher on the host UI test port (§3.3): frame golden, every pixel drawn, identical frames at band heights 7 / 40 / 240, exact render area per interaction. Glass: **4** |
| Panel orientation / mirror / BGR (AKN-0015) | **4** — HIL checklist (TESTING §5 item 3) |
| Status LED heartbeat on GPIO 18 (AKN-0008 `expect-pin`) | Not observable in the emulator; **4** at V1. Logic is a thin `esp_timer` port |
| Buzzer notes start and stop (AKN-0020 VCD) | Not observable in the emulator; the deadline logic is a candidate for a host test port; audible output **4** |
| Heap after 10× launch/exit per app (AKN-0020) | Repeatable as an emulator scenario (heap lines), no longer Wokwi-only |

### 3.3 The host UI test port (Tier 4B)

`test/host/port/` runs the production `akn_ui`, `akn_app` launcher, list menu,
status bar and `akn_gfx` on the host against test backends: `akn_display` over a
320×240 RGB565 framebuffer, filled band by band with the production `display_bands()`
walk into poisoned band buffers (an undrawn pixel shows as magenta); `akn_event` over
the production core without locks; a `akn_buzzer` recorder; an `esp_log` capture;
the fake HAL clock. Shim headers (`esp_log.h`, `sdkconfig.h`) are visible only to
these targets, never to pure-core tests. Tests drive key events and assert on pixels,
render areas, captured log lines and buzzer calls — exactly what the firmware hands
to `akn_display_render()`, not what a panel shows.

`test_ui_launcher.c` (the V0 launcher): registry log; first frame is one full-screen
render with no undrawn pixel and matches its reviewed golden hash; an idle tick renders
nothing; DOWN repaints rows 0–1 with a click; the UP wrap repaints rows 0–3 (V0's
bounding-box damage, refined by AKN-0101); OK launches, BACK stops and restores the
selection; the launcher redrawn at band heights 7 and 240 is pixel-identical; BACK at
the root rejects with no render; a failed render is logged, not fatal. Building it
also exposed a latent defect — `ui_statusbar.c` used `NULL` without `<stddef.h>`,
compiling on target only through an ESP-IDF header — fixed with the port.

`test_ui_apps.c` pins the real Input Test (idle and key held), Buzzer Test and Display
Test frames; they proved AKN-0103's theme refactor pixel-identical.

A golden is recorded only after the rendered frame (`build-host/*.ppm`) was looked at;
a deliberate visual change updates it in the same commit. A one-pixel shift of the
menu text inset fails it.

The breadboard kit's 240×240 panel (AKN-1602, ADR-0045): `ui_port_set_width()` narrows
the fake panel, keeping the 320-px framebuffer stride, so the columns right of it stay
poisoned. Thirteen `test_ui_narrow*.c` suites, each linking what its 320-px suite links
(`akn_narrow_ui_test()` in `test/host/CMakeLists.txt`), run the launcher, status bar,
dialog, the V0 screens and the Settings, IR, NFC, Sub-GHz, Storage, Modules, Diagnostics,
Self-Test, GPIO, I2C, SPI and UART screens at 240 px with `ui_port_narrow.h`: nothing drawn
right of the panel and every pixel on it drawn; each value-carrying text compared glyph for
glyph with a reference `gfx_text()` where the layout puts it, ending on the panel; a menu
row's right inset left blank; the scroll bar in the last four columns; and the lists keeping
nine rows, moving and scrolling their selection as at 320 px. About, Hello, Wi-Fi, HID,
125 kHz and Firmware Update have no host UI port; they build for the kit and their layouts
were reviewed by reading. The 320-px pins are unchanged.

### 3.4 V0.1 and later

TASKS.md V0.1 reads with this mapping (ADR-0017): a "Wokwi scenario" is an emulator
scenario `test/emu/<name>.toml` asserting the same log lines; a "screenshot" is a host
render check at the display-port boundary; anything needing a real peripheral is
labelled **physical, deferred to HIL** in the task's evidence.

### 3.5 V0.2 — storage and settings (ADR-0018)

V0.2 status: **HOST_VERIFIED / EMU_VERIFIED** (storage and settings software logic); **HIL_OPEN** — physical
microSD behaviour is never claimed below V1. Per exit criterion:

| Exit criterion | Host (Tier 1/4A) | Emulator, production image (Tier 3) | Emulator, storage test image (Tier 4B) | Physical, deferred to HIL (V1) |
| --- | --- | --- | --- | --- |
| 1. Settings survive reboot | settings core over a fake NVS with every failure switch | set in the app → control-channel reset → loaded and applied | — | power cycle on the breadboard |
| 2. 100 kB write/read-back while rendering | helpers on real POSIX I/O in a temp dir, streaming, CRC | — (no SD model) | worker streams 100 kB, byte compare + CRC-32, UI renders and handles a key meanwhile | real card on shared SPI2; band-flush stall measured |
| 3. Removal mid-write degrades | `EIO`/short write/`ENOSPC`/rename/fsync faults at every step | — | medium removed mid-write over GDB → error, alert, no panic, remount, temp swept | real pull and reinsertion; detection latency |
| 4. Mount failure leaves device usable | every mount result in the state machine, medium-selection policy (`test_medium_select.c`) | no SD card answers → internal-flash FAT fallback mounts (`storage: mounted flash-fat`, ADR-0050/0051): all apps usable, write test works | unformatted medium → `unusable card` | non-FAT / faulty SD card; internal-flash format failure |

**The storage test image** (`test/emu/storage_image/`) builds the repository's `main`,
apps and components with only `akn_storage_medium` replaced by an internal-flash FAT
volume (wear-levelled partition, mounted at `/sd`) whose presence and "formatted" flags
the harness flips with GDB (`pokes`). Its partition table adds that FAT partition.
`scripts/check_emu_image.py` proves in CI that it differs from the production build in
exactly that component and the partition-table keys. It is the only firmware other than
the production merged image that CI runs, and production code contains no reference to
it (no conditional, no fake path, no test symbol).

### 3.6 V0.3 — infrared (ADR-0019)

V0.3 status: **HOST_VERIFIED / EMU_VERIFIED** (IR software / protocol); **HIL_OPEN** — optical IR is not claimed
below V1.

**The esp-emu RMT loopback, exactly.** `--rmt-loopback 0:4` on the esp32s3 model feeds
the first RMT TX channel's symbols into the first RX channel. Since esp-emu 1.x the pair
is the TRM's channel numbering (RX channels are 4-7; `0:2` is rejected at start-up). On
0.44.0 it was `0:2`, verified with ESP-IDF's `ir_nec_transceiver` example, and `0:4`
delivered nothing there. What arrives is the **pre-carrier baseband** with exact
durations. It proves the production firmware's encoder, RMT TX, RMT RX, symbol
conversion, decoder, events, app and storage work together. It does **not** prove a
carrier was generated, light left an LED, a receiver demodulated it, or that timings
survive real hardware — tolerance is proven on the host with jittered spec-derived
vectors.

**Status (AKN-0307): software half HOST_VERIFIED / EMU_VERIFIED; HIL_OPEN** — evidence in docs/measurements.md
"V0.3 exit criteria"; every physical half open in `docs/archive/legacy-bringup/v1-ir.md`.

| Exit criterion | Host | Emulator (production / storage image, loopback) | Physical, deferred to HIL (V1) |
| --- | --- | --- | --- |
| 1. ≥ 20 vectors per protocol | ≥ 20 spec-derived vectors per protocol, tolerance edges, malformed frames, exhaustive round trips | every protocol encoded → loopback → decoded | ≥ 20 vectors recorded from our own remotes |
| 2. Capture, save, replay | name generation, raw format | capture → save → browse → replay → captured again; transmit gated, confirmed, logged | own remote → receiver → save → LED → own device responds |
| 3. Raw replay | raw format round trip + fuzzing | RAW seed replayed and captured back | an unsupported own remote |

### 3.7 V0.4 — NFC (ADR-0020)

V0.4 status: **HOST_VERIFIED / EMU_VERIFIED** (NFC software / protocol); **HIL_OPEN** — reading a real tag is not
claimed below V1.

**What runs where.**
* **Host:** the pure NFC core (NDEF, PN532 framing and protocol, Type 2, identification,
  polling, reader, writer, dump format) against spec-derived vectors, and the
  production driver against the fake PN532 (`test/fake/fake_pn532.c`). The fake answers
  I²C transactions like the chip, including the ready byte, ACK/NACK, checksums, the
  application-error frame and a simulated tag's memory. It injects NACKs, checksum
  errors, truncation, timeouts, bus errors, wrong response codes and tags appearing,
  disappearing or vanishing mid-transaction.
* **Emulator, production image:** an empty I²C bus, so the evidence is the no-module
  path only.
* **Emulator, test image:** `akn_nfc_transport` is substituted by one built on the
  same fake (as `akn_storage_medium` is, ADR-0018 §3); GDB pokes choose the tag
  (`emu_nfc_tag`) and faults (`emu_nfc_fault`). This proves the production driver, NFC
  task, app, UI and storage work together over a modelled PN532.
* **Not proven anywhere before V1:** PN532 electrical I²C, the RF field and antenna,
  ISO 14443 timing, range and orientation, real tags.

**Status (AKN-0405): software half HOST_VERIFIED / EMU_VERIFIED; HIL_OPEN** — evidence in docs/measurements.md
"V0.4 exit criteria"; every physical half open in `docs/archive/legacy-bringup/v1-nfc.md`.

| Exit criterion | Host | Emulator (production / test image) | Physical, deferred to HIL (V1) |
| --- | --- | --- | --- |
| 1. UID and technology, ≥ 20/20 reads | ≥ 20 tag vectors identified; 20/20 consecutive reads through driver + fake | 20/20 arrive/leave cycles per Type 2 tag over the fake transport | 20/20 reads of each of our own tag types |
| 2. NDEF URI write + read-back | writer + driver + fake: written, read back byte-identical, parsed; refusals | confirmed write → read back → same URI over the fake transport | our own NTAG, read back by the device and a phone |
| 3. Module absence | absent, silent, NACKing, corrupt modules; recovery | production image on an empty bus: `nfc: no module`, app disabled | board without the module; unplugged while running |

---

### 3.8 V0.5 — module bus (ADR-0021)

V0.5 status: **HOST_VERIFIED / EMU_VERIFIED** (software / module-protocol); **HIL_OPEN** — a real module, connector
or shared-SPI signal is not claimed below V1.

**What runs where.**
* **Host:** the pure descriptor parser and discovery core against catalogue vectors from
  an independent encoder, and production discovery against the fake 24C02
  (`test/fake/fake_24c02.c`), which models address ACK/NACK and the word-address pointer
  and injects NACKs, timeouts, bus errors, mid-read removal and bit flips. Arbitration
  runs on an injected table with two wired slots, which this board does not have.
* **Emulator, production image:** esp-emu acknowledges 0x50 and reads a blank EEPROM (0xFF
  since 1.x; zeros on 0.44.0), and NACKs
  the other addresses tried (§2), so slot 0 is an unknown EEPROM and slot 1 has none.
* **Emulator, test image:** `akn_module_transport` is substituted with one built on
  the same fake; GDB pokes choose modules (`emu_mod_slot0/1`) and faults
  (`emu_mod_fault`). A test-only stand-in driver (`emu_mod_traffic`) runs real
  `spi_device` transfers on `MOD_CS`, with nothing on the other end.
* **Not proven anywhere before V1:** real 24C02 communication, pull-ups, the connector,
  supply limits, insertion and removal, hotplug safety, bus recovery, two modules on SPI
  with the panel, chip-select isolation, contention and timing, module power-up.

**Status (AKN-0505): exits 1 and 2 HOST_VERIFIED / EMU_VERIFIED; exit 3 is HIL_OPEN (V1 gate).** Evidence in
docs/measurements.md "V0.5 exit criteria"; every physical half is open in
`docs/archive/legacy-bringup/v1-modules.md`.

| Exit criterion | Host | Emulator (production / test image) | Physical, deferred to HIL (V1) |
| --- | --- | --- | --- |
| 1. Plugging changes the app list | insertion, removal, replacement; launcher dims and restores | same image: reader and EEPROM change, NFC row follows, inspector follows | a real module plugged in |
| 2. Unknown/absent EEPROM | every corrupt vector generic, no capabilities; absent "no ID" | production: slot 0 generic, slot 1 no ID, boot unaffected | blank and absent chips on a connector |
| 3. Two modules share SPI | claims, chip selects never crossed, stale leases, two wired slots | one stand-in driver alongside rendering | **the gate itself**: two modules and the panel on a logic analyser |

### 3.9 V0.6 — Sub-GHz laboratory module (ADR-0022)

V0.6 status: **HOST_VERIFIED / EMU_VERIFIED** (software / RF-protocol); **HIL_OPEN** — a radio transmitting or
receiving is not claimed below V1.

**What runs where.**
* **Host:** the pure cores (CC1101 register profiles, the RSSI conversion and scan, the
  `rf` file format, the three OOK decoders, the transmit policy) against vectors from
  `scripts/gen_subghz_vectors.py`, an independent Python implementation; the production
  driver and service against the fake CC1101 (`test/fake/fake_cc1101.c`), which models the
  chip as seen over SPI (status byte, registers, `PATABLE`, strobes, `MARCSTATE`, an RSSI
  from an injected air, scenes played on GDO2, GDO0 recorded and optionally fed back);
  the app on the host UI port. Fault injection reaches every transfer of a send.
* **Emulator, production image:** slot 0 reads as an unknown EEPROM, so the radio is
  never declared, the row is dimmed and the boot is unaffected (`v06-subghz-absent`).
* **Emulator, test image:** `akn_subghz_transport` is substituted by one built on the
  fake (the fourth and last allowed substitution); GDB pokes choose the module
  (`emu_mod_slot0 = 32`), the chip, the air (`emu_sg_carrier_khz`, `emu_sg_level`), the scene
  (`emu_sg_scene`), the own receiver (`emu_sg_own_rx`) and faults (`emu_sg_fault`).
  `storage/v06-detect`, `-scan`, `-capture`, `-decode` and `-replay` each prove one stage
  through the production service, app, policy and storage; `soak/v06-soak` runs all of them,
  in order, twice, with the module lost and replugged in between.
* **Not proven anywhere before V1:** the CC1101 itself (SPI timing, `CHIP_RDYn`, the
  analogue register values), the production RMT receive and transmit paths on GDO2 and
  GDO0, RSSI against a real level, timing of a real remote, power, on-air time, spurious
  emissions, antenna and matching, the shared SPI bus with a real chip.

**Status (AKN-0606): software half HOST_VERIFIED / EMU_VERIFIED; HIL_OPEN** — evidence in docs/measurements.md
"V0.6 exit criteria"; every physical half open in `docs/archive/legacy-bringup/v1-subghz.md`.

| Exit criterion | Host | Emulator (test image) | Physical, deferred to HIL (V1) |
| --- | --- | --- | --- |
| 1. RSSI/scan shows our own transmitter, tracks distance | RSSI conversion vectors; the sweep finds the injected carrier's channel | `v06-scan`: the meter follows `emu_sg_level`, the scan peaks at the carrier's channel | our own transmitter at its frequency, the level falling with distance |
| 2. Raw capture reproduces documented timing | spec-derived scenes captured, saved, parsed back, measured within ±1 symbol tick, decoded | `v06-capture`, `v06-decode`: fingerprints equal the generator's | a capture of our own remote against its datasheet |
| 3. Replay triggers our own receiver | the replay leaves GDO0 symbol for symbol; the own receiver captures it back | `v06-replay`: 192 symbols with the file's fingerprint | our own receiver reacts |
| 4. TX impossible without confirmation, duty cap respected | every refusal path; `PATABLE` only ever 0x60; two simulated hours of a greedy sender | `v06-replay`: boot lock, cancel, one send, off-time refusal | power and on-air time on a spectrum analyser |

### 3.10 V0.7 — lab tools (ADR-0023)

V0.7 status: **HOST_VERIFIED / EMU_VERIFIED** (software / lab-protocol); **HIL_OPEN** — a pad driven, a wire measured or a
real peripheral answering is not claimed below V1 (ROADMAP V1 exit 13). Landed so far:
AKN-0701 (pin safety and the lab seam), AKN-0702 (the GPIO app), AKN-0703 (frequency and duty
measurement), AKN-0704 (the I²C scanner), AKN-0705 (the UART tool), AKN-0706 (the SPI probe), AKN-0707 (the self-test and the report) and AKN-0708 (the exit: the soak, the
measurements, the restated budget and the V1 checklist). **V0.7 software/lab-protocol checks are HOST_VERIFIED and EMU_VERIFIED; physical checks remain HIL_OPEN.**

**What runs where (AKN-0701).**
* **Host:** the board's pin classes for every number from -1 to 64 and the offer table derived
  from the pin map (`test_board_pins`); the test-only pad model (`test_fake_lab`: hi-Z, pulls,
  outputs, external sources, wires, faults); the pure pad decisions over the real module core and
  the fake 24C02 (`test_lab_pins`: the offer for each slot state, acquire, the arm, contention,
  the state probe, hot-plug withdrawal, a sweep of every service call against every number); the
  production transport over the fake HAL (`test_lab_service`: the sweep again at the transport).
  `lab_pins.c`, `lab_transport_hal.c`, `fake_lab.c` and the new part of `akn_board.c` run at
  100 % lines under ASan and UBSan.
* **Emulator, production image:** the lab starts after the module table and logs the offer:
  slot 0 reads generic (esp-emu answers at 0x50), so exactly `lab: pins 38 39`
  (`v07-lab-boot`). Nothing is driven.
* **Emulator, test image:** `akn_lab_transport` is substituted by the pad model (the fifth and
  last allowed substitution, checked by `scripts/check_emu_image.py`); the offer follows slot 0
  through production code and a pulled module logs each withdrawn pin (`storage/v07-pins`).
* **Probes** (docs/VALIDATION.md §2): the output pad reads back and a self-driven pad raises its
  GPIO interrupt on esp-emu 0.44.0; pull-down reads and LEDC on a pad do not work there, so the
  tests that need them run on the host and the test image only.
* **Not proven anywhere before V1:** that the offered pins are the only reachable ones, drive
  strength, hi-Z on the board, the current into or out of a pin, 3.3 V tolerance.

**What runs where (AKN-0702).**
* **Host:** the PWM and pulse rules and the LEDC arithmetic swept over every frequency from 100 to
  40 000 Hz (`test_lab_pwm`: divider in range, error at most 0.2 %, 997 ppm worst); the pure core's new
  calls (`test_lab_pins`: toggle, info, hi-Z, one PWM at a time, every exit path stopping it, a pulse
  restoring the pad's mode, contention and faults ending in hi-Z, the sweep of every number against
  every call); the transport over the fake HAL (`test_lab_service`: the sweep again for PWM and
  pulse, LEDC channel 2 only with the buzzer's and backlight's untouched, pulse widths and the
  cancel); the pure pin view (`test_gpio_views`); and the real app on the UI port over the real pad
  decisions and the pad model (`test_ui_gpio`: the home list, each mode, the confirmation with BACK
  touching nothing, the contention alert, the hot-plug withdrawing a driven slot pin, one pulse per
  press, every exit path leaving every pad in hi-Z; 20 frames pinned after inspection).
  `lab_pins.c`, `lab_pwm.c`, `lab_transport_hal.c`, `fake_lab.c` and `gpio_views.c` run at 100 % lines.
* **Emulator, production image:** `v07-gpio-prod` lists exactly pins 38 and 39, sets 38 to an input
  with a pull-up and reads it high (the emulator reads every unconnected input high, so this does
  not exercise a pull), opens no dialog, and the exit logs `lab: released all`.
* **Emulator, test image:** `storage/v07-gpio` (the confirmation, BACK on it, the toggle, a short
  to ground as a contention, a slot pin withdrawn by a module) and `storage/v07-gpio-pwm` (the
  PWM request with a wire from pad 38 to 39 checked by the pad model, a pulse, a pad-model fault).
  LEDC does not reach a pad in esp-emu, so no PWM waveform is claimed here.
* **Not proven anywhere before V1:** the PWM waveform on a logic analyser, a pulse's width, a
  short to the idle level during a pulse, a PWM against a driven pad, drive strength.

**What runs where (AKN-0703).**
* **Host:** the arithmetic (`test_lab_meas`: 79 edge sets from `scripts/gen_lab_vectors.py`, whose
  independent Python reference computes every expected result exactly; 49 of them are also held to the
  accuracy of ADR-0023 §4, ±0.5 % to 10 kHz and ±2 % to 50 kHz, ±2 and ±5 points of duty, with seeded
  jitter of up to ±2 µs; every status, a counter wrap, hostile input and 10 000 seeded random edge sets
  that never return a number outside their status); the window plan for every gate count; the service
  over the pad model (`test_lab_pins`: gate, window and ring bounds, a PWM wired to a measured pad at
  six frequency and duty pairs, a sweep of 40 frequency and duty pairs with jitter, too fast, steady
  lines, overflow, glitches, a cancel and a failure); the transport over the fake HAL
  (`test_lab_service`: every number from -1 to 64 against the capture, the interrupt on for the window
  only); the pad model's own edge synthesis (`test_fake_lab`); and the Measure row on the UI port
  (`test_ui_gpio`, frames pinned after inspection). `lab_meas.c`, `lab_pins.c`,
  `lab_transport_hal.c`, `fake_lab.c` and `gpio_views.c` run at 100 % lines.
* **Emulator, production image:** `v07-measure-prod` opens pin 38 as an input with a pull-up and
  measures it. The real GPIO interrupt service (installed with the IRAM flag), the IRAM edge handler,
  the cycle counter and the window wait run; nothing drives the pad, so no edge comes and the answer is
  `no signal (high)` after the 4 s window, with the interrupt removed again. That is all the emulator
  can show: it cannot stimulate a pad from outside, and a pad the firmware drives itself is not
  something the GPIO app measures.
* **Emulator, test image:** `storage/v07-measure` measures an external source on pad 39 through the app
  at 1 kHz / 25 %, 40 kHz / 50 %, 80 kHz (`too fast` from the gate) and a steady high line, and cuts one
  measurement short with BACK. The stamps are the pad model's, from the emulated clock.
* **Not proven anywhere before V1:** the interrupt latency, the accuracy of a real signal from 1 Hz to
  50 kHz (a signal generator, ROADMAP V1 exit 13), whether a flash operation during a window disturbs a stamp
  (the handler is in IRAM so it should not), and a PWM wired into another pad: the GPIO app holds one
  pin at a time, so that check needs a signal generator or another tool (ADR-0023, 0703 addendum 10).

**What runs where (AKN-0704).**
* **Host:** the sweep's rules (`test_lab_i2c`: 15 sweeps from `scripts/gen_lab_vectors.py` whose independent
  Python reference computes the list, the error count, the status and the number of probes: none, one, all
  112, the edges, one and two timeouts, a NACK or an ACK between errors, three in a row at the start, the
  middle and the end, every address timing out); the refusal table (112 vectors, the core and the transport's
  guard agree with the reference on every one); the 32-bit FNV-1a fingerprints (16 vectors, all distinct) and
  the hex text with its whole-bytes truncation (110 vectors); the bus model's five devices and faults
  (`test_lab_i2c`, `test_fake_lab`: WHO_AM_I, a write that reads back, a write to a read-only register that
  does not, auto-increment and wrap, a device that vanishes, a timeout at one address, a stuck bus, a NACK
  storm bounded at 112 probes); the arm (consumed, a different payload, stale, replaced, cleared, the clock
  wrapping); every length and address edge; no bus traffic for a refused write; the hints table (31 entries
  sorted, "may be", at most 30 characters, a lookup that probes nothing); the app's rows (`test_i2c_views`: every
  byte reachable by nibbles) and the app on the UI port (`test_ui_i2c`: scan, no devices, bus error and
  recovery, a crowded bus, read by nibbles, 16-bit registers, a vanished device, a dump and a write behind
  their confirmations, the refusals, an arm that dies with the screen; 33 frames pinned after inspection).
  `lab_i2c.c`, `lab_i2c_hints.c`, `i2c_views.c` and `fake_lab.c` run at 100 % lines.
* **Emulator, production image:** `v07-i2c-prod` (the row above): the real driver and transport find 0x50
  and nothing else, read 0xFF from it (zeros on esp-emu 0.44.0), and the service refuses a write to it.
* **Emulator, test image:** `storage/v07-i2c` (the five devices, WHO_AM_I `0x68`, a cancelled then a confirmed
  write of register 0x6b that reads back) and `storage/v07-i2c-bus` (the module's 24C02 and the fake PN532 on
  the same bus as the five, the refusals of both, a dump, a stuck bus and its recovery). The bus is the pad
  model's; the EEPROM and the PN532 answer through their own fakes.
* **Not proven anywhere before V1:** a real device at its address, pull-ups, the 100 and 400 kHz waveforms,
  bus recovery after a device is pulled mid-transaction, and the lab's temporary device handle sharing the
  bus with the NFC and module handles at the real clocks (ADR-0023, 0704 addendum 2).

**What runs where (AKN-0705).**
* **Host:** the data rules (`test_lab_uart`: wire times and the loopback window, the 4 kB ring and its loss count over 14
  sequences, the judgement of 21 loopbacks, 29 hex and ASCII rows, 41 send files against the strict grammar, the log
  names, zlib's CRC-32, and the fake peer's two scenes against the CRC-32 the generator computes), auto-baud
  (`test_lab_autobaud`: 72 edge sets from `scripts/gen_lab_vectors.py` whose independent Python estimator names the baud
  at every baud and format, with jitter, runs of identical bits, idle gaps and spikes, the 3 % snap from both sides, bauds
  that are not on the list, too few edges, glitches, a missing clock and stamps that go backwards; and the fake peer's own
  stream read back at every baud and format), the session over the real pin hold, the host shim of the production guard
  and the peer (`test_lab_uart_svc`: both pins held while open and free after every exit, TX off until armed, a new
  baud or format, the ring and its counters, errors and a buffer overrun counted and announced at most ten times a second,
  the loopback at every baud and format and against a matching, a garbling, a slow, a mute and a talking peer, every
  transport failure ending the session with the driver removed, auto-baud holding the RX pin only for the capture), the
  app's rows (`test_uart_views`), the card log over an in-memory `akn_storage` (`test_uart_log`: numbering, the 2 kB buffer,
  the sync every 4 kB, 1 MiB exactly, a card that goes away, every card error) and the app on the UI port
  (`test_ui_uart`: 37 frames pinned after inspection). `lab_uart.c`, `lab_autobaud.c`, `lab_uart_svc.c`, `uart_views.c`,
  `uart_log.c` and `fake_lab.c` run at 100 % lines; `scripts/test_emu_harness.py` covers the `uart1_peer` thread.
* **Emulator, production image:** `v07-uart-prod` (the row of §2 above): the real UART driver and transport carry the
  loopback pattern through a host peer; no baud, level or error is shown.
* **Emulator, test image:** `storage/v07-uart` (loopback 64/64, an echo peer at the wrong baud reported as a mismatch,
  auto-baud 38 400 applied to the Baud row, the monitor, a send behind its confirmation), `v07-uart-bauds` (every baud of
  the list), `v07-uart-formats` (every format) and `v07-uart-log` (the scene logged, its CRC-32 equal to the generator's,
  a second file, the GPIO app then opening the released pin 38). The peer is the pad model's, spec-derived.
* **Not proven anywhere before V1:** a baud on a wire (the S3 model has no timing, the pad model is arithmetic), framing and
  parity errors from a real line, levels and the 3.3 V limit, an adapter on the other end, the highest baud the edge
  capture can follow, the glitch when a format change routes TX again, a long log on a real card, and the interrupt
  handling at 921 600 baud with the driver's 2 kB buffer while the card or a flash write holds the CPU (ADR-0023, 0705
  addendum).

**What runs where (AKN-0706).**
* **Host:** the probe's rules (`test_lab_spi`, over the real module core and the fake 24C02, the host shim of the transport's
  SPI group and the test-only SPI devices): which slot may be probed and why not (220 vectors from `scripts/gen_lab_vectors.py`
  whose independent Python reference decides every state against 22 declared-bit mixes, with and without the chip select, and
  the transport's own predicate agreeing with it on every one), the request's fingerprint (14 vectors, all distinct), every
  clock, mode and length at its edges, a request consumed by success, failure, a bad argument and a cancel, stale at 30 s and
  not before (the clock's wrap included), any changed field or a different module in the slot, a module swapped for a radio or
  pulled before the send and between the claim and the transfer, a stale lease, a busy slot left alone, and the lease released
  after every outcome; and that **no path reaches a driver-owned slot**: with the CC1101 module in slot 0 and the fake chip bound
  behind the SPI model, a PATABLE burst, an `STX` strobe and 32 bytes of `ff` are refused at the request, at a hand-made send and
  at the transport with a lease the radio's own driver could hold, and the chip's transfer count, PATABLE writes, strobes and
  MARCSTATE do not move, while the same harness on an eligible slot does reach the chip (the control). The devices'
  answers (`test_fake_lab`: none, JEDEC flash, echo, `SPI_ERROR`, `NO_ANSWER`, a bound chip) match a second independent Python
  model (54 vectors); the app's rows (`test_spi_views`) and the real app on the UI port (`test_ui_spi`: both slots with their
  reason, a driver-owned slot refused with an alert and no traffic, a JEDEC read behind a confirmation whose BACK sends nothing
  and whose second press asks again, the presets, the clock, mode and byte editors, a 32-byte answer in four hex and four text
  rows, a module swapped for a radio or pulled after the dialog opened, a stale request, a busy slot, a failing bus, a request
  that never outlives the app; 16 frames pinned after inspection). `lab_spi.c`, `spi_views.c` and `fake_lab.c` run at 100 % lines.
* **Emulator, production image:** `v07-spi-prod`: esp-emu answers at 0x50, so slot 0 reads as a generic module and slot 1 has no
  chip select; the real module table and the real guard refuse both with an alert, no lease is claimed, no transfer is made.
  No transaction is attempted on this image: its only slot with a chip select reads as a generic module and is refused (nothing
  was probed on esp-emu's GP-SPI for this task, so no claim is made about what it would answer).
* **Emulator, test image:** `storage/v07-spi` (catalogue entry 34 and a JEDEC flash: BACK sends nothing, OK makes one transaction
  with the claim and release visible in the log, a second press asks again, an echo device, then the module swapped for the
  CC1101 module: `owned by Sub-GHz`, an alert, never claimed by the probe, the Sub-GHz detection unchanged; then an empty slot).
  The device is the pad model's, spec-derived.
* **Not proven anywhere before V1:** a transaction on MOSI, MISO and SCK at 100 kHz to 4 MHz in each mode, the panel and the card
  staying intact while the probe uses the shared bus (no display corruption, a logic-analyser capture of the chip selects), a real
  flash's JEDEC ID, the refusal on a real Sub-GHz module, and how a breakout's own pull-ups and levels behave (ADR-0023, 0706
  addendum).

**What runs where (AKN-0707).**
* **Host:** the runner (`test_selftest_core`: ordering, the 10 s deadline and its edge, an unknown return value, registration
  limits, a check that overruns, a run that never returned, evidence limits, the summary arithmetic, clearing a row silently); the
  ten checks against a model of the machine that is broken one call at a time (`test_selftest_checks`: a stuck bit in every one of
  the 13 RAM passes and at the first and last byte, a heap swept across its 128 kB floor, another task taking memory meanwhile, a
  flash size mismatch, an unknown size code, a digest mismatch between the two passes, a read error, an image header that is not
  one in 16 segment counts and every malformed way, NVS unreadable, every wrong setting, a card failing at each step of the
  4 kB file and a file left behind, a module that declares and does not ACK, an empty slot that ACKs, a bus fault, a drop count of
  1, a stack of 255 B against 256 B), the SHA-256 against the FIPS vectors and every block boundary, the report formatter
  (`test_selftest_report`: every section and row, a log tail of exactly 4 kB, the 16 kB cap with its marker at every length, every
  control character in every field and in the tail, a sink that fails at every point) and the export (`test_selftest_export`: the
  next free name, no report after 9 999, no card, a card failing at **every write** of the report and at open, close, listing and
  read-back, none of which leaves a file, the transient buffers always given back); the app's rows and walk (`test_selftest_views`:
  any key order, the 30 s limit and the clock's wrap, the release of the last key not answering the next question, BACK ending
  the walk) and the real app on the UI port over the real runner and service (`test_ui_selftest`: Run all and the walk with the
  real log lines, an attested answer that is never a pass, BACK on each question, a failing check in the summary, OK on a row,
  the export with and without a card, a second Run all clearing the first, an empty or short table, a worker that cannot start,
  leaving mid-walk; 16 frames pinned after inspection). `selftest_core.c`, `selftest_report.c`, `selftest_svc.c`, `selftest_checks.c`,
  `selftest_export.c`, `selftest_sha256.c`, `selftest_views.c` and `log_ring.c` run at 100 % lines.
* **Emulator, production image:** `v07-selftest-prod`: Run all on the real services with no SD card (storage falls back to the
  internal-flash FAT volume, AKN-0002/ADR-0050, ADR-0051), the
  injected keys, three answers `attested`, `7 pass  3 attested  0 fail  0 skip`, heap before and after equal. The flash check's size
  comparison and its hashing run against esp-emu's flash (16 MB, header agreeing), so it shows the check's logic, not the chip's.
* **Emulator, test image:** `storage/v07-selftest` (a card: `7 pass  3 attested  0 fail  0 skip`, `report_0001.txt` and
  `report_0002.txt` written and read back) and `storage/v07-selftest-faults` (`storage fail removed`, `module bus fail probe 0x50
  failed: Timeout`, the walk ended by BACK). The card failing in the middle of the write cannot be timed by a poke, so that is
  host-only.
* **Not proven anywhere before V1:** a person seeing the colour bars and the grey ramp, hearing three tones and seeing the status LED
  blink once a second (the attested checks are the operator's by design), RAM and flash checked on silicon (a real chip size, a real
  image's digest, the cache and flash timing under the two passes), and a report written to and read from a real card (ADR-0023,
  0707 addendum).

**What runs where (AKN-0708, the exit).**
* **Host and emulator:** nothing new is built; the exit adds the soak and the evidence tables. `soak/v07-soak` drives the real
  apps and services over the fake lab transport twice through Self-Test with an export, GPIO (a confirmed drive, a contention
  against an injected short, PWM wired to a pad, a pulse, a measured external source and a slot pin withdrawn by a module appearing),
  the I²C scan with a confirmed write and a refused module-EEPROM write, the SPI probe and its refusal on the Sub-GHz module, and
  the UART loopback with a log. Its gates are those of the earlier soaks (`drops=0`, root heap within 1 kB first against last) and
  its `forbid` lines pin every refusal and failure that must not appear unprompted. docs/measurements.md "V0.7 exit criteria"
  names, for each of the five exit criteria, the host tests and emulator scenarios that are its software half.
* **CI:** the test-image scenarios run as four parallel shards from one image build (`scripts/emu_shards.py`, section 5 and
  TESTING.md section 7), and each soak is its own matrix entry. No scenario was dropped or weakened.
* **Not claimed anywhere before V1:** every physical half is a blank check in `docs/archive/legacy-bringup/v1-labtools.md` (ROADMAP V1 exit 13): the
  offered pins on the board, drive strength, contention, hi-Z, the PWM waveform, the measurement accuracy and the interrupt's latency
  against a generator, real I²C and SPI parts, the UART against an adapter and a long log, and the self-test on silicon with each
  attested check really observed. The plan's "PWM on `LAB_UART_TX` wired into `LAB_UART_RX`" needs two live pins, which the one-pin
  GPIO app cannot hold, so it is restated there as independent references on each side (ADR-0023, 0708 addendum).

### 3.10a V1 kit acceptance — hardware lab (AKN-0019, ADR-0055)

**Status: host-verified; kit HIL NOT run.** The breadboard kit's map (`board_devkitc1_kit.c`:
lab UART 38/39, I2C 1/2, RC522 on 40/41, no module slot/EEPROM, internal-flash FAT storage)
is exercised on the host by kit-map cases in `test_board` (`lab_uart_level_mv` refusal + board
facts), `test_board_pins` (only 38/39 offered), `test_lab_i2c` (empty bus scan clean, no EEPROM
or PN532 refusal, armed write to a foreign 0x50), `test_lab_pins` (output, PWM, 1 kHz/25 %
measurement on 38/39, 40–42 refused, hi-Z release), `test_lab_uart_svc` (monitor/send/loopback/
auto-baud on 38/39; 5 V refused with no driver opened or pin held), `test_ui_gpio`,
`test_ui_uart` (5 V shows `pins not offered, 3.3 V only`) and `test_ui_selftest` (absent vs
USB-exported storage). These prove the rules and view logic over the model, not a signal on a
pad. The following kit checks stay unchecked until run on the real hardware:

- [ ] CP2102 USB-TTL at **3.3 V TTL** wired TX↔RX to 38/39: Monitor shows a peer stream,
      Send transmits, Loopback reports 64/64 ok, Auto-baud names the baud; leaving each view
      releases both pins to hi-Z (GPIO app can then open 38/39).
- [ ] A 5 V TTL adapter (or a map declaring 5 V) is refused with `pins not offered, 3.3 V only`
      and no pad is driven/held.
- [ ] I2C scan on pins 1/2 with no device fitted: `found` list empty, no errors; with a real
      I2C device (e.g. a 24Cxx or sensor) fitted: address reported, register read works.
- [ ] GPIO app on the kit: home lists only 38 39; 40/41 (RC522) and 42 cannot be selected;
      Output asks the confirmation, drives, toggles and releases to hi-Z; PWM starts/stops.
- [ ] Measure row with an external generator on 39: 1 kHz / 25 % within the documented
      tolerance; steady/too-fast/no-signal states shown honestly; pin hi-Z after.
- [ ] Self-Test runs all automated checks and the four operator-attested steps on the kit;
      Export report writes `logs/report_NNNN.txt` to the internal FAT storage (no SD card),
      reads it back, and lists it; with the volume USB-exported it says `Storage exported`
      and writes nothing; with no mounted storage it says `No storage`; re-flash/partition
      hashes are unchanged (flash-readonly rule).
- [ ] `scripts/check_pins.py` and `scripts/check.sh` `gpio-centralized` remain green on the
      final tree (no GPIO number outside `akn_board`).

### 3.11 V2 — Wi-Fi/BLE analysis (ADR-0027 … ADR-0033)

The onboard radios run in neither emulator nor host: esp-emu 0.44.0 models the N16R8's **octal PSRAM**
(8 MB found, memory test passes) but **not the BLE controller** (`btdm_controller_task` spins in
`r_rwip_time_get` until the task watchdog fires) and no 802.11 RF (ADR-0031 §7). So the evidence is
split three ways, and each figure is labelled by where it came from — a fake-transport figure is
never offered as the production radio stack's.

| Stage (AKN-1007) | Production image, real radio libraries linked | Radio test image, fake transports (ADR-0032) | Physical HIL (V1) |
| --- | --- | --- | --- |
| Boot, internal RAM ≥ 200 000 (int and all-time int_min; PSRAM not counted) | ✅ every production scene (`heap_min`, `mem_min` on `diag: mem boot`): 211 592 B, min 209 776 | ✅ (that image) | re-measure on silicon |
| App open / radio start / active scan / scan stop / app close, internal RAM ≥ 200 000 | — the scan cannot run (controller not modelled); not claimed | ✅ `radio/v10-*`, `soak/v10-soak`: `mem_min` on every `diag: mem` point | **UNVERIFIED** — the real esp_wifi / controller allocations at start and during simultaneous scanning |
| Lifecycle, cancellation mid-scan, repeated entry/exit, open/close balance, no per-cycle leak | — | ✅ `v10-radio-lifecycle` (4 cycles, spread 0 B), `soak/v10-soak` (12 cycles) | **UNVERIFIED** with the real stacks |
| A radio that does not come up (open fails), the other still scanning; module state on `AKN_SYS_WIFI`/`AKN_SYS_BLE` events | — | ✅ `v10-radio-errors` | real failure modes |
| Counters and UI refresh from frames/adverts through the services and the event path | — | ✅ `v10-radio-scan` (4 APs on 3 channels, 3 advertisers) | real air |
| PSRAM task stacks (akn_wifi / akn_ble) safe under flash erase/write | source audit only (ADR-0031 §4) | boots and runs; says nothing about cache-disabled windows | **UNVERIFIED** — settings/NVS writes while both radios scan |
| RF performance, coexistence, timing, power | — | — | **UNVERIFIED** |
| Detail view: the dissected header fields of an AP's latest frame and a device's advert (AKN-1008) | — | ✅ `v10-radio-detail` | real frames |
| Exit soak: the whole user path four times (open, lists, both details, a confirmed save read back, leave), no leak, no identifier on the console (AKN-1009) | — | ✅ `soak/v10-exit-soak` (stop-heap spread 0 B, root heap Δ 96 B, lowest int_min 229 180 — that image's) | **UNVERIFIED** — `docs/archive/legacy-bringup/v1-radio.md` checks 4-6, 18-19 |
| Receive-only by construction: no transmit, inject, advertise, connect or station/AP primitive; passive BLE discovery; Wi-Fi in `WIFI_MODE_NULL` (exit 4, AKN-1009) | ✅ `scripts/check_radio_rx.py` over the whole tree, every CI run (`check.sh`) | — | **UNVERIFIED** on the air — `docs/archive/legacy-bringup/v1-radio.md` checks 7 and 15 (a monitor-mode adapter and a BLE sniffer see nothing from the device) |
| Capture to card: `logs/wifi_NNNN.txt` written, read back and matching; refused without a card; internal RAM ≥ 200 000 after the write (`wifi-save`) (AKN-1008, ADR-0033) | — (no card in the emulator's production image) | ✅ `v10-radio-capture`, `v10-radio-nocard` on the emulated flash-FAT card; every line host-tested (`test_wifi_log`, `test_ble_svc`) | **UNVERIFIED** — a real microSD while both radios scan |

The physical rows are the V1 HIL gates for this family: ROADMAP V1 exit 14 and
`docs/archive/legacy-bringup/v1-radio.md` (25 blank checks, AKN-1009). No watchdog is disabled to make a scene pass, and no scan is faked as real.

AKN-0005 (ADR-0056) adds host-verified evidence for the survey analyzer: `test_sec_audit` on
spec-derived RSN/WPA/WPS vectors, `test_wifi_log` round-trip read-back, `test_wifi_survey` AP
table, and `test_ui_wifi` rendering/driving the real app on 240×240 (AP list, detail findings,
history bars, BLE views, save/read-back, no identifiers in logs). The radio test image's fake beacons
now carry RSN/WPS elements for the emulator detail scene; real-AP survey, panel and timing evidence
remains the HIL gate.

AKN-0006 (ADR-0057) adds host-verified evidence for Wi-Fi deauth/disassoc: `test_deauth_ctrl`
(state transitions, deadline/timeout/user stop/TX error, targeted and broadcast byte vectors,
counters), `test_wifi_survey` bounded client tracking, and `test_ui_wifi_attack` driving the
real `WiFi: Deauth` app on 240×240 with fake survey/attack ports and fake clock (targeted and
broadcast confirmation dialogs, PMF warning, live counters, duration end, user stop, radio open
and TX failures, long-BACK exit during a run closing radio/timer, no identifiers in logs).
Radio policy and layer checks cover the pure `deauth_ctrl` core and the port-only TX calls. Real
over-the-air client disconnection, WPA3/802.11w behavior and true TX timing remain the HIL gate;
the radio emulator image still has no deauth-specific scenario or fake attack-port substitution;
AKN-0020 migrated the existing TOMLs to the fixed category layout and added the V1 smoke
scenarios that launch the app on the production image.

AKN-0007 (ADR-0058) adds host-verified evidence for beacon spam / probe flood: `test_dot11_mgmt`
extends the builder suite with fixed-parameter beacon and raw probe byte vectors (LE timestamp/
interval/capability, SSID/rates/DS IEs, hidden SSID, invalid args), `test_flood_ctrl` covers
configuration bounds, state/stop transitions, interval accounting, deadline DONE/TIMEOUT, TX and
channel errors, channel-hop dwell math, fixed-list cycling, probe wildcard/list vectors, the
deterministic random-SSID generator (alphabet/length/zero-seed guard) and counter clamping.
`test_ui_wifi_beacon` drives the real `WiFi: Beacon/Probe` app on 240×240 with the fake radio
port and clock: setup rows and preset cycling, honest label on every screen, confirmation
naming mode/channel/rate/duration, fixed/random/list/wildcard runs with frame vectors and
channel hops, BACK stop, duration end, TX/open failures, long-BACK exit closing radio/timer and
a no-preset-SSID log scan. Radio policy/layer checks cover the pure core and port-only TX calls.
HIL observation of frames on a second device and real TX timing remain the HIL gate; the radio
emulator image has no beacon/probe scenario or fake attack-port substitution, so emulator
TOMLs with explicit launcher-row references were updated for the new row but not re-run.

AKN-0008 (ADR-0059) adds host-verified evidence for the evil twin + captive portal:
`test_portal_core` covers both embedded templates, bounded form parsing (percent/plus
decoding, duplicates, max 8 fields/24-char names/64-char values, rejection of empty, trailing,
malformed-escape, NUL, oversized and bad-name bodies), HTML escaping and capture-line formatting
with `\"`/`\\`/`\xNN` escaping; `test_captive_dns_core` checks byte vectors for an A query
answered with 192.168.4.1 (ID/RD copy, pointer answer, TTL 0), RD=0/root queries, non-A
NOERROR-empty answers, trailing bytes and malformed/uncompressed queries; `test_portal_ctrl`
covers configuration validation (SSID/channel/template/open-or-WPA2 8–63 printable password),
state transitions, guards, counters, stop reasons and elapsed saturation. `test_ui_wifi_evil_twin`
drives the real `WiFi: Evil Twin` app on 240×240 with the fake AP port and clock: setup rows and
SSID/channel/security/template cycling, manual SSID and password editors, confirmation text
line-fit with the storage and single-radio warnings, running screen with clients and captures,
`captures/portal_NNNN.txt` naming and exact line content, malformed POST rejection, storage
busy error display, BACK/user stop, WPA2 router-template run and long-BACK exit closing the
AP/tick, AP open failure staying in setup and a no-secret log scan. Radio policy tests cover
the two added softAP port calls and the layer/policy checks pass. Firmware and kit Docker
builds pass; HIL real phone association and portal submission remain the HIL gate (the radio
emulator image has no AP/HTTP/DNS fake substitution, so emulator scenarios were not run;
explicit launcher-row references in five TOMLs were shifted for the added app row).

AKN-0009 (ADR-0060) adds host-verified evidence for PMKID / EAPOL 4-way capture, trigger and
export: `test_eapol_core` covers spec-derived 802.11 data-frame vectors (M1 with/without a
PMKID KDE, M2/M3/M4, QoS and ToDS/FromDS address mapping, survey SSID lookup, all four
hashcat message pairs, skip paths for WPA3/SAE/management, protected and non-EAPOL frames,
and truncated/malformed/overlong EAPOL rejection); `test_wpa22000` checks exact field order
and hex sizes for the PMKID and EAPOL lines, writer buffer/argument errors, round-trip parse
with trailing newline and malformed line rejection; `test_trigger_ctrl` covers the short
trigger policy bounds (interval 100–1000 ms, duration 0.5–3 s), delegation to the AKN-0006
controller, the targeted/broadcast deauth byte vectors, counters, user stop and TX-error
path; `test_wifi_svc` adds the pinned-channel capture mode. `test_ui_wifi_pmkid` drives the
real `WiFi: PMKID/Handshake` app on 240×240 with fake Wi-Fi/attack/storage ports and clock:
survey target/channel/mode/trigger setup, confirmation text with the single-radio and PMF
lines, passive ring capture and export of `captures/<ssid>_<bssid4>_pmkid_NNNN.{22000,pcap}`
with exact hashcat line and PCAP header/packet headers, trigger burst + monitor RX pairing
M1+M2 into the `WPA*02` line and two-frame PCAP, broadcast trigger and 3 s grace timeout,
open failure, storage-busy error display, user stop, exit while running, no-target refusal
and no-identifier logs. Radio policy and layer checks pass unchanged; firmware/kit Docker
builds pass. Real capture of a PMKID/handshake on an owned WPA2 network, PC hashcat reading
the exported 22000 file and independent pcap parsing remain the HIL gate; emulator scenarios
were not run (no fake attack-port RX substitution in the radio image), and the explicit
launcher-row references in the emulator TOMLs were shifted for the added app row.

AKN-0011 (ADR-0061) adds host-verified evidence for the BLE Scanner + Advertising Spam app:
`test_ble_adv` extends the parser vectors with 128-bit UUID/Service Data/Eddystone and
iBeacon/`parse_ad` detection; `test_ble_svc` covers `ble_svc_on_report_at()` timestamp,
report count and latest-AD copy/clamp; new `test_ble_spam_ctrl` covers preset defaults,
`adv_flood`/`uuid_spam`/`name_spoof`/`iBeacon`/`Eddystone` payload vectors, confirm/scan
arbiter refusal, tick schedule and duration-end, changed vs unchanged payload burst budget,
TX error, policy clamping and restart cool-down/start-rate limits; new `test_ui_ble` drives
the real `BLE: Scanner/Spam` app on 240×240 with fake passive-scan, advertising-port and tick
ports (scanner list/detail fields for flags/UUIDs/manufacturer/service data/iBeacon/
Eddystone, spam setup cycling and preset selection, confirmation text, running counters,
BACK stop and scan resume, duration-end done, TX-error recovery, exit while running and a
no-identifier log scan). Radio policy and layer checks pass unchanged (new pure
`ble_spam_ctrl.c` has no radio calls); firmware and kit Docker builds pass. HIL observation
of emitted advertisements with a phone BLE scanner remains the gate and was not run;
emulator scenarios were not run (registry/launcher references in the TOMLs were updated
best-effort on top of already stale rows).

AKN-0012 (ADR-0062) adds host-verified evidence for the BLE GATT Explorer inside `app_ble`:
`test_ble_gatt` covers 16/32/128-bit UUID formatting (including little-endian conversion),
property decoding for zero/single/combined/all bits, bounded model add/validation/lookup,
service/characteristic/value lines and the connection state machine (connect/discovery
timeouts at the exact deadline, wrap-safe deadlines, user cancel, remote/error disconnect,
invalid transitions); `test_ble_adv_policy` covers the new `BLE_RADIO_CONNECT` arbiter
refusals (scan and advertising refused while connected and vice versa); `test_ui_ble`
extends the 240×240 suite with the full GATT flow against the fake client port: explicit
`connect to <addr>` confirm, scan stop/start, CONNECTING/DISCOVERING screens, service and
characteristic lists with properties, explicit read confirmation and logged result,
write-only characteristic refusal, BACK/user cancel, connect and discovery timeouts,
synchronous connect failure, remote disconnect and no device identifiers in logs.
`scripts/check_radio_policy.py` allows `ble_gap_connect`/`ble_gap_terminate`/`ble_gap_disc*`/
`ble_gattc_*` only in `akn_ble_gatt/port` and has new unit tests; the receive transports are
unchanged. The radio emulator image compiles the fake `akn_ble_gatt` seam (fifth
substitution, `check_emu_image` contract updated) and the new `test/emu/radio/v10-ble-gatt.toml`
scenario is written; firmware, kit and radio emulator images build. HIL connect/service
discovery against an owned BLE peripheral remains the gate and was not run; the new emulator
scenario was not executed (and `check_emu_image.py --image radio` reports a pre-existing
`SPIFFS_OBJ_NAME_LEN` difference between the committed root sdkconfig and fresh defaults).

AKN-0014 (ADR-0063) delivers the NFC/RFID ISO14443A toolkit with **HOST_VERIFIED** evidence (**HIL_OPEN**):
`test_nfc_ident` covers inferred labels/action masks (Classic Mini/1K/4K, NTAG, Ultralight,
generic Type 2, `unknown`, `unsupported (ISO-DEP)`); `test_nfc_type2`/`test_nfc_writer`
cover capacity derivation and the writer's capacity boundary, read-only/malformed CC
refusals, WRITE status-NAK/ACK failure (`AKN_ERR_IO`, no pages reported), locked pages
caught by read-back and tag removal/vanishing; `test_mifare` covers the `akn-mifare 2`
metadata dump (date uptime, found keys, per-sector `ok|fail`, blocks), strict round-trip
parse (one-shot and byte-at-a-time), malformed/truncated/trailing rejection, dictionary
key validation and the existing auth/read/write/trailer-gate flows; `test_ui_nfc` and
`test_ui_narrow_nfc` (240×240) cover the tag view rows (type, UID length, ATQA/SAK,
capacity, NDEF records), type-based actions, `Status` row for too-big writes, per-block
read/write/ARM flows, dump save + read-back verification and the visible honesty notices.
Firmware and kit Docker builds, `scripts/check.sh` and layer/radio/LF checks pass. HIL with
a real RC522 and the verified card types present (card types not yet known) remains the
gate and was not run; no emulator scenario was added for RC522 (the emulator keeps the
PN532 path).

AKN-0015 (ADR-0064) delivers feature 9, IR learn/replay and the `.ir` profile manager, with
**HOST_VERIFIED** evidence (**HIL_OPEN**): `test_ir_profile` covers the pure name rules (1–29 chars
`[A-Za-z0-9._-]`, no leading dot, reason strings, buffer bounds, case-insensitive equality)
and the documented `akn-ir 1` round-trip (write → parse → identical timings/frame/carrier)
for NEC, NECX, RC5, RC6, SIRC-12/15/20, NEC repeat and raw; existing `test_ir_codecs`,
`test_ir_nec`, `test_ir_raw`, `test_ir_tx_guard` and `test_ir_symbols` stay green.
`test_ui_ir` (320-wide host UI port) covers the learn view rows (`Learn`, `Save last`,
`Save as...`, `Browse saved`, `IR HW optional`, `Flying Fish not IR RX`, captures with
`unknown (raw)`), capture detail (Protocol/Address/Command/Carrier/Durations and raw
mark/space rows selectable/scrollable), learn cancel/restart and the 15 s timeout clean-up
with capture deadline reset, absent hardware both halves and transmitter-only (`IR receiver
not detected` / `IR transmitter not detected`, Send disabled/refused), browse list with
invalid files skipped, file actions, confirmation cancel/OK, busy and guard refusals,
`Stop TX` on a held transmission with `TX_STOPPED` and status row, save-as/rename/delete
with the modal name editor, invalid names (`empty`, `bad char`, `starts with .`, `too
long`), conflict/same-name errors and storage EXPORTED/BUSY clear errors.
`test_ui_narrow_ir` (240×240) asserts the view/detail rows and the scrollable raw timing
list. Production and kit Docker builds and `scripts/check.sh` pass. HIL with the real
38 kHz receiver module and an IR LED/BC337-40 driver (learn → save → replay → own device
responds) remains the physical gate and was not run; optical IR/carrier are not claimed.
Detection of absent hardware covers a missing board pin or RMT channel failure; a passive
receiver or LED cannot be electrically sensed when its GPIOs exist, so an unwired module
shows as no captures and is never claimed as present. The emulator v03 scenarios follow
the new profile action screen but were not re-run.

AKN-0016 (ADR-0065) delivers the Network Toolkit core as host-verified evidence:
`test_net_toolkit` covers IPv4 parse/format, subnet CIDR/mask/range/host-count math
(/24, /30, /31, /32), `/24`-bounded sweep plans and live-host list capping, port-range
parsing/plans (1024-port and timeout bounds, max-ports clamp), DNS A/AAAA/PTR query vectors
and response parsing with compression pointers (A, AAAA, PTR, NXDOMAIN, wrong ID,
truncation), service-hint/RTT/ARP/DNS formatting, connection validation and reason mapping
(wrong password/no AP/timeout), the operation state machine (send/reply callbacks, per-target
timeout, overall duration cap, send failure, stop) and the `akn-net 1` report formatter and
`net_NNNN.txt` naming. `test_ui_net_toolkit` covers the SSID/password editors, connect dialog
cancel/confirm, connecting/cancel, connected, remote loss, wrong-password and open failures,
password validation, disconnect and app-exit radio close, `/23` ping refusal, a 254-host
sweep with live hosts, the worker stop path, ARP view, port scan 1–1024 with open ports,
DNS A/AAAA/PTR (reverse name from IPv4) and timeout, subnet calculator with an invalid mask
and restore, the saved report content, storage exported/absent refusals and a
no-identifier log scan. `test_ui_narrow_net_toolkit` (240×240) asserts the connect/editor/
dialog/connecting/tools/ping/ARP/port/DNS/subnet screens whole on the panel. The radio
emulator image adds a sixth substitution, `akn_net_toolkit` (a fake station/socket port
with canned connect/ping/ARP/TCP/DNS results, ADR-0065), and the `check_emu_image` contract
plus unit tests are updated; the radio emulator image builds, and `check_emu_image.py --image radio` reports only the pre-existing `SPIFFS_OBJ_NAME_LEN` difference between the committed root sdkconfig and fresh defaults. No emulator scenario for this app was executed. Production and
kit Docker builds and `scripts/check.sh` pass (163/163 host tests); `scripts/check_radio_policy.py`
and `scripts/check_layers.py` have new unit tests for the station call set and the L3
classification. HIL on an owned lab AP/subnet (connect, ping sweep, ARP, port scan, DNS
against real hosts) remains the physical gate and was not run.

AKN-0017 (ADR-0066) delivers the HTTP client and TLS certificate inspector on the same
component and port. `test_net_http_tls` covers URL/bare-host and host:port parsing, GET/HEAD
request vectors (Host, `User-Agent: AKN-ONE/1`, `Connection: close`, CR/LF injection and
size bounds), response status/header vectors, Content-Length, LF-only and case-insensitive
headers, chunked decode and the honest `chunked (preview only)` bound, binary header/body
marking, 512-byte preview/truncation, incomplete/EOF cases, conflicting Content-Length,
header-list truncation, every prefix of a valid response and a deterministic fuzz loop, plus
TLS metadata formatting (subject/issuer CN/O/OU, time format, valid/expired/not-yet-valid/
clock-unknown validity, SAN list/truncation, RSA/EC/unknown key, summary, verify label and
chain lines/summary). `test_ui_net_toolkit` and `test_ui_narrow_net_toolkit` cover the two
new tools end to end: URL/host editors, GET/HEAD toggle, `authorised endpoints only`
confirmation dialogs, HTTP result lines (status/headers/size/body preview), TLS result lines
(`verify: not verified (inspection)`, subject/issuer/validity/expiry/SAN/key/chain), stop
paths, timeout/TLS error classification, no endpoint/content identifiers in console logs, and
the 240×240 screens with the scrolling tools list. The radio emulator image fake seam adds
canned HTTP/TLS answers and `v10-net-http-tls` was executed and passed (integration only — the
fake models no sockets, DNS or TLS handshake). Production, kit and radio-emulator Docker
builds and `scripts/check.sh` pass (164/164 host tests); `scripts/check_radio_policy.py`
extends its pure-core header lock to mbedTLS/PSA and confines TLS client calls to
`akn_net_toolkit/port`. HIL against an owned local HTTP/HTTPS endpoint (real DNS, TCP, TLS
handshake and certificate parsing) remains the physical gate and was not run; no real
endpoint was contacted.

AKN-0018 (ADR-0067) delivers feature 11 as host-verified evidence. `test_storage_files_core`
covers entry sorting (case-insensitive with deterministic ties), storage name validation,
size/space formatting (B/kB/MB boundaries), directory labels, honest unavailable/exported
wording, export name formatting/parsing (1..9999), and text-preview rules (empty, CR/LF,
tabs, long-line wrap by column width, control-byte binary detection, 4 KB and 96-line
truncation caps). `test_crypto_core` covers SHA-256 (empty/abc/multi-block/1M-a), SHA-512
(empty/abc/multi-block), MD5 (RFC 1321 vectors, labelled legacy), Base64 RFC 4648 vectors
and invalid input, HEX/ASCII encode/decode and bounds, the tool table, wrapped result lines,
and the deterministic RNG path. `test_sysmon_view` covers every System/Tasks row and its
truncation for 36/48-column panels; `test_diag_core` adds `diag_cpu_load_pct` (zero elapsed,
idle>=total, wrap/overflow-safe math). `test_ui_diagnostics` and
`test_ui_narrow_diagnostics` assert the System and Tasks pages pixel-for-pixel on 320x240
and 240x240, page switching on LEFT/RIGHT, partial row redraw on a changed sample, and no
draw on an unchanged sample. `test_ui_storage` and `test_ui_narrow_storage` exercise Browse
files (directories with free-space status, sorted list/sizes, text view with scroll, binary
notice, rename editor and validation, delete cancel/confirm, exported/absent status updates)
and Export log (`logs/export_0001.txt`/`0002`, header and ring tail, unavailable/exported
refusals), keeping the existing write-test golden frame. `test_ui_crypto` and
`test_ui_narrow_crypto` cover every tool, the mask editor and wrapped results, random bytes
through the host RNG port, and the 240x240 layout. `test_ui_settings` and
`test_ui_narrow_settings` cover the existing controls, the read-only Storage/Log-ring rows,
and the double-confirmed Factory reset (cancel at each step, confirmed files wiped in all
five storage directories, settings restored, exported/unavailable messaging). Host tests:
169/169. Production and kit Docker builds and `scripts/check.sh` (30/30) pass; the
`ota-adapter-only` check stays intact because `akn_diag` calls `akn_fwupdate_running_slot`
instead of including an OTA header (`akn_diag -> akn_fwupdate` added to the layer allowlist).
New emulator scenario TOMLs (`test/emu/storage/v02-file-manager.toml`,
`test/emu/v01-system-crypto.toml`) are written for the storage/system/crypto flows but were
not run (no emulator execution in this environment), and no HIL was run on the physical kit;
the FAT root is not enumerated by the V1 storage API (the five fixed directories are).

---

### 3.12 V2 — 125 kHz RFID and 1-Wire (ADR-0034, ADR-0035)

esp-emu has no coil and no 1-Wire line. The decoders and the 1-Wire protocol are pure and
host-tested against spec-derived vectors with independent Python references (AKN-1101…1103);
the module's ownership is host-tested (`test_lf_mod.c`) and runs in the emulator on the LF test
image, whose LF transport is a fake replaying the same vectors and a modelled bus (ADR-0035 §3).

| Stage | Production image | LF test image (fakes) | Physical HIL (V1) |
| --- | --- | --- | --- |
| Boot, internal RAM ≥ 200 000 with the LF code linked | ✅ every production scene (`heap_min`, `mem_min` on `diag: mem boot`) | ✅ (that image) | re-measure |
| The module claimed, LF125/ONEWIRE confirmed and withdrawn with it; a line held low; an open that fails (AKN-1104) | — no module in production scenes | ✅ `lf/v11-lf-module`, `v11-lf-line-low`, `v11-lf-open-fails` | a real module, hot-plugged |
| Read EM4100 and HID, an empty field; 1-Wire scan and temperatures; the save read back; the module pulled mid-read (AKN-1105/1106) | — | ✅ `lf/v11-lf-read`, `v11-lf-onewire`, `v11-lf-save`, `v11-lf-pulled`; every line of the file host-tested (`test_lf_log`), the sessions too (`test_lf_session`) | **UNVERIFIED** — real tags, a real bus, a real card |
| Internal RAM ≥ 200 000 at every point of the app | — | ✅ `int` at every point; `int_min` at boot (the flash-FAT medium's mount transient after it, ADR-0035 addendum) | re-measure with a real card |
| Read-only by construction: no emulate, clone or tag-write function; one transport owner; one bus writer; six 1-Wire commands (exit 4, AKN-1107) | ✅ `scripts/check_lf_ro.py` over the whole tree, every CI run (`check.sh`) | — | **UNVERIFIED** on the air — AKN-1108's checklist (nothing modulates the field, nothing is written to a device) |
| Exit soak: three passes of the whole path with a hot-plug (AKN-1108) | — | ✅ `soak/v11-soak` (root heap Δ 96 B, `lf-stop` spread 0 B) | **UNVERIFIED** — `docs/archive/legacy-bringup/v1-lf.md` checks 20–25 |
| Carrier, envelope and 1-Wire timing on real pins | — | — (the fake has none) | **UNVERIFIED** — `docs/archive/legacy-bringup/v1-lf.md` (25 blank checks; ROADMAP V1 exit 15) |

---

### 3.13 V2 — USB-HID on our own, consenting machines (ADR-0036, ADR-0037)

esp-emu has no USB OTG device. The key map, the parser, the policy, the runner and the session are
pure and host-tested against an independent Python reference (AKN-1201…1205). The app runs in the
emulator on the USB test image, whose transport is a fake host that decodes the reports through its
own US table (ADR-0037).

| Stage | Production image | USB test image (fake host) | Physical HIL (V1) |
| --- | --- | --- | --- |
| Boot, internal RAM ≥ 200 000 with the stack, the service and the app linked | ✅ `v0-boot` (`int_min` 207 540), `v12-hid-prod` (205 832 in the app) | ✅ `usb/v12-usb-boot` (that image) | re-measure; the armed state's memory |
| Nothing installs the stack at boot; arming without an accepted script is refused | ✅ `v12-hid-prod` | ✅ `v12-usb-boot` (no `emu-usb:` line), `v12-hid-refused`, `v12-hid-nocard` | **UNVERIFIED** — no typing at boot or on a plug |
| A run: confirm, type, keys up, disarm; the host decodes the script's stream hash; the record saved and read back (AKN-1206) | — (no card, no USB model) | ✅ `v12-hid-run` | **UNVERIFIED** — enumeration and typing on our own hosts |
| Ends: an abort key, an unplug, a suspend (keys released, stack uninstalled) | — | ✅ `v12-hid-abort`, `v12-hid-unplug`, `v12-hid-suspend`; every millisecond in `test_hid_run` and `test_hid_session` | **UNVERIFIED** — abort latency |
| Every limit refused, at its boundary on the host | — | ✅ `v12-hid-refused`; boundaries in `test_hid_script` | — |
| Exit soak: three passes of runs, records, aborts and an unplug (AKN-1208) | — | ✅ `soak/v12-soak` (root heap Δ 96 B, `hid-stop` spread 0 B) | **UNVERIFIED** — `docs/archive/legacy-bringup/v1-hid.md` (22 blank checks; ROADMAP V1 exit 16) |
| The policy by construction: one stack owner, armed only by the app, one boot keyboard, the ADR's limits, five commands (exit 4, AKN-1207) | ✅ `scripts/check_hid_policy.py` over the whole tree, every CI run (`check.sh`) | — | **UNVERIFIED** on a real bus: a USB analyser or the host's device list shows one keyboard, Espressif's VID |



Not a V0.x prerequisite. When the breadboard exists (ROADMAP "V1 prototype"):

* automatic flashing (`esptool` from a runner attached to the DevKitC-1);
* UART assertions with the same `expect` lists the emulator scenarios use;
* GPIO verification and **button injection** by a second MCU or relay board driving
  the key pads (replacing the GDB injection point with the real pad);
* SPI/display checks: logic-analyser capture of the panel bus, and a camera or
  photodiode for glass-level smoke checks;
* buzzer and LED measured on a logic analyser (frequency, duration, duty);
* every performance gate from ROADMAP V1, measured, into `docs/measurements.md`.
* the V0.2 storage gates deferred by ADR-0018 (ROADMAP V1 exit 8, TESTING.md §5): real
  microSD write/read-back, pull-mid-write, card detection, panel + SD bus sharing.
* the V2 Wi-Fi/BLE gates deferred by ADR-0031 §7 (section 3.11): real scanning, the
  radios' internal heap at start and under simultaneous scanning (≥ 200 000 B), PSRAM
  task stacks under flash writes, RF, coexistence, timing and power.


---

### 3.14 V2 — power management, part 1 (ADR-0038)

The idle policy is pure and host-tested (AKN-1301). On the production image the service dims and
turns the backlight off, and the waking key on a dark screen is consumed (AKN-1302). esp-emu
draws the panel but has no backlight current, so the levels show only as log lines.

| Stage | Production image | Physical HIL (V1) |
| --- | --- | --- |
| ACTIVE → DIM → OFF on time; a key from OFF consumed, from DIM delivered | ✅ `power/v13-power-idle`, `v13-power-dim`; to the millisecond in `test_power_idle` | **UNVERIFIED** — backlight current at 100 %, 20 %, 0 |
| "Screen off" set, committed, applied; Off never dims | ✅ `power/v13-power-setting`, `test_ui_settings` | — |
| Visible work holds the screen on: a 70 s run never dims; a stopped app releases its hold (AKN-1303) | ✅ `usb/v13-power-hold` (USB test image) | **UNVERIFIED** — a HID run, a scan and a save on hardware |
| Exit soak: three passes of a held worker, dim, off and a consumed OK (AKN-1305) | ✅ `soak/v13-soak` (heap Δ 0 B) | **UNVERIFIED** — `docs/archive/legacy-bringup/v1-power.md` (14 blank checks; ROADMAP V1 exit 17) |
| Every earlier scene unchanged under the default (2 min; the longest key gap is 52 s) | ✅ the full production set, the soaks | — |

### 3.15 V2 — USB firmware update (ADR-0040 … ADR-0044)

The core is pure and host-tested (AKN-1502, 1503). esp-emu has no USB OTG device, so the whole
path runs on the fwupdate test image, whose host is a fake that stages the image's own binary
(ADR-0044). Its flash is not real flash, and it cannot lose power mid-write.

| Stage | Host / emulator | Physical HIL (V1) |
| --- | --- | --- |
| Every refusal, before a byte is written; every transition | ✅ `test_fw_image`, `test_fw_apply`, `test_fw_update` | — |
| Arm, check, apply on confirmation, restart, self-confirm | ✅ `fwupdate/v15-fw-apply` | **UNVERIFIED** — `docs/archive/legacy-bringup/v1-fwupdate.md` checks 3–11 |
| SHA-256 mismatch and wrong project refused; the slot untouched | ✅ `fwupdate/v15-fw-refused` | **UNVERIFIED** — check 8 |
| Older version refused | ✅ `test_fw_image`, `test_fw_apply` (host only, ADR-0044 §3) | **UNVERIFIED** — check 14 (burns an eFuse) |
| Three applies in a row, alternating slots; memory stable | ✅ `soak/v15-soak` (lowest `int_min` 200 452 B) | **UNVERIFIED** — check 15 |
| A power loss during the apply; a rollback on real flash | — (not modelled) | **UNVERIFIED** — checks 12, 13 |


### 3.16 V1 acceptance — UI integration and launcher categories (AKN-0020)

**Status: HOST_VERIFIED; emulator scenarios written/updated (run status reported in TASKS AKN-0020); HIL_OPEN (not run).**

* **Launcher categories.** `app_catalog.c` orders categories by the fixed table
  **WiFi → Bluetooth → NFC/RFID → Infrared → Network → System → Tools → Developer**
  (unknown categories follow after, in registry first-appearance order) and sorts app
  titles case-insensitively inside a category. Developer holds the test/example apps
  (App Test, Buzzer Test, Display Test, Hello, Input Test) and sorts last. The registry
  contains 29 apps; all baseline apps still launch. (AKN-0026 later made the launcher
  two-level and replaced title sorting with the priority table; see §3.18.)
* **Launcher render/layout tests.** `test_app_catalog` covers the fixed order, unknown
  categories and per-category title sorting; `test_ui_apps` and `test_ui_narrow` pin the
  launcher's first frame and category header at 320×240 and 240×240 (golden updated in
  the same change); host UI suites cover every app screen at 240×240.
* **Flow audit.** Every V1 run screen shows a visible stop affordance (`BACK stops now`,
  `Stop`, `Stop TX`, or app-specific stop row) and a post-stop result/summary; the IR
  Learn row now reads `Stop learn` while listening. BACK returns to the launcher or
  menu from every screen; modal dialogs close on BACK.
* **Honest no-hardware states.** Host UI tests cover RC522/PN532 absent, IR
  receiver/transmitter absent, storage unavailable/exported, and network connect
  failure with clear messages and no crash.
* **Emulator scenarios.** All launcher-row references in the existing TOMLs were
  migrated to the category layout; new smoke scenarios launch every V1 app:
  `test/emu/v1-smoke-core.toml` (production, 26 enabled apps),
  `test/emu/storage/v1-smoke-nfc-subghz.toml` (storage image, NFC + Sub-GHz with
  fake-module pokes) and `test/emu/lf/v1-smoke-lf.toml` (LF image).
* **HIL checklist.** Physical checks (panel, buttons, buzzer, RC522 tags, IR
  receiver/transmitter, SD card, radio on-air, USB) remain **HIL_OPEN** and were not
  run for this task.

### 3.17 V1 task evidence matrix — AKN-0001 … AKN-0026

**Snapshot:** host tests **180/180**, repository checks **31/31**, **31** apps (launcher
registry), **42** components. Firmware and kit Docker builds were clean at the AKN-0020 handoff;
the AKN-0021 change is documentation/test-fixture text only. **Emulator:** scenarios were
written or remapped (two-level category/app layout + V1 smoke) but **were not executed in this
environment** — `EMU` below means written/remapped, not a fresh pass; earlier recorded runs
remain as described in each TASKS status. **HIL:** no physical check has been run for any task;
all rows are **HIL_OPEN** and map to [HIL_CHECKLIST.md](HIL_CHECKLIST.md).

| Task | Scope | HOST_VERIFIED | EMU (written/remapped, not run here) | HIL_OPEN |
| --- | --- | --- | --- | --- |
| AKN-0001 | Wi-Fi frame builder + radio/TX port | ✅ frame byte vectors, radio policy check | none (infrastructure) | HIL_OPEN (on-air via AKN-0006/HIL-09/10) |
| AKN-0002 | Internal-flash FAT storage backend + SD fallback | ✅ medium selection, storage state | `v02-*` storage scenarios (not run here) | HIL_OPEN (HIL-23/25) |
| AKN-0003 | USB MSC storage export | ✅ export state/refusal, USB policy | usb image contract + scenarios (not run here) | HIL_OPEN (HIL-24) |
| AKN-0004 | Full-frame promiscuous RX + history + PCAP core | ✅ capture/history/pcap vectors | radio `v10-radio-*` scenarios (written/remapped; not run here) | HIL_OPEN (HIL-08/12) |
| AKN-0010 | BLE TX / advertising infrastructure | ✅ adv builders + policy/arbiter | radio fake seam, no new scenario | HIL_OPEN (via AKN-0011/HIL-13) |
| AKN-0013 | RC522 Crypto1/MFAuthent + block R/W + dump | ✅ MIFARE vectors + fake RC522 | storage `v04-dump` / `v1-smoke-nfc-subghz` (not run here) | HIL_OPEN (HIL-16) |
| AKN-0019 | Hardware Lab & Diagnostics completion | ✅ kit pins/I2C/UART/GPIO/self-test UI tests | `v07-*` storage/production + `v1-smoke-core` (not run here) | HIL_OPEN (HIL-30/31/32/27) |
| AKN-0020 | UI integration, launcher categories, V1 acceptance | ✅ catalog/layout 240×240 goldens, flow audit | `v1-smoke-core`, `v1-smoke-nfc-subghz`, `v1-smoke-lf` + remapped TOMLs (not run here) | HIL_OPEN (all rows) |
| AKN-0005 | Feature 1 — Wi-Fi Survey & Security Analyzer | ✅ `test_sec_audit`, `test_wifi_log`, `test_wifi_survey`, `test_ui_wifi` | radio `v10-radio-scan/detail`, smoke (not run here) | HIL_OPEN (HIL-08) |
| AKN-0006 | Feature 2 — Wi-Fi Deauth/Dissoc | ✅ `test_deauth_ctrl`, `test_ui_wifi_attack` | smoke launch only (no dedicated attack scenario) | HIL_OPEN (HIL-09) |
| AKN-0007 | Feature 3 — Beacon/Probe flood (plus AKN-0024 variants) | ✅ `test_dot11_mgmt`, `test_flood_ctrl`, `test_ui_wifi_beacon` (variant IEs/presets/UI added for AKN-0024) | smoke launch only; `v11-beacon-variants` written (not run here) | HIL_OPEN (HIL-10/HIL-37) |
| AKN-0008 | Feature 4 — Evil Twin + Captive Portal | ✅ `test_portal_core/dns/ctrl`, `test_ui_wifi_evil_twin` | smoke launch only | HIL_OPEN (HIL-11) |
| AKN-0009 | Feature 5 — PMKID / EAPOL capture + export | ✅ `test_eapol_core`, `test_wpa22000`, `test_trigger_ctrl`, `test_ui_wifi_pmkid` | smoke launch only | HIL_OPEN (HIL-12) |
| AKN-0011 | Feature 6 — BLE Scanner + Advertising Spam | ✅ `test_ble_adv`, `test_ble_spam_ctrl`, UI suites | smoke launch only | HIL_OPEN (HIL-13) |
| AKN-0012 | Feature 7 — BLE GATT Explorer | ✅ `test_ble_gatt`, UI suites | radio `v10-ble-gatt` (not run here) | HIL_OPEN (HIL-14) |
| AKN-0014 | Feature 8 — NFC/RFID ISO14443A Toolkit | ✅ NFC identify/NDEF/MIFARE/UI host suites | storage `v04-*` + `v1-smoke-nfc-subghz` (not run here) | HIL_OPEN (HIL-15/16/17) |
| AKN-0015 | Feature 9 — IR Learn/Replay + profile manager | ✅ `test_ir_profile`, `test_ui_ir`, narrow UI | storage `v03-*` IR scenarios (not run here) | HIL_OPEN (HIL-18/19) |
| AKN-0016 | Feature 10 core — STA toolkit | ✅ `test_net_toolkit`, UI suites | smoke launch only (no dedicated socket scenario) | HIL_OPEN (HIL-20/21) |
| AKN-0017 | Feature 10 — HTTP client + TLS inspection | ✅ `test_net_http_tls`, UI suites | radio `v10-net-http-tls` (not run here) | HIL_OPEN (HIL-22) |
| AKN-0018 | Feature 11 — System / Files / Crypto | ✅ `test_storage_files_core`, `test_crypto_core`, `test_sysmon_view`, UI suites | storage `v02-file-manager`, `v01-system-crypto` (not run here) | HIL_OPEN (HIL-23/26/27/28/29) |
| AKN-0021 | V1 documentation and HIL checklist review (this task) | ✅ DOC review: relative links checked, counts/labels aligned; host 169/169 and check 30/30 re-verified | n/a (docs) | HIL_OPEN (checklist delivered, not executed) |
| AKN-0026 | Two-level launcher + priority ordering | ✅ `test_app_catalog` (category order, priority table, empty-category hiding), `test_ui_narrow_launcher`, updated launcher goldens/UI tests; 170/170 host | all emulator TOMLs remapped to category → app flow (not run here) | HIL_OPEN (launcher navigation on kit) |
| AKN-0022 | V1.1 raw L2 frame engine + ARP spoofing/poisoning | ✅ `test_net_attack` (802.11 data frame/LLC/SNAP/QoS/HT vectors, ARP codec, poison/restore/forward/counters), `test_ui_arp_spoof`, `test_ui_narrow_arp_spoof`, radio policy/layer tests; 176/176 host | radio fake seam + `v11-arp-spoof` (written, not run here) | HIL_OPEN (HIL-33) |
| AKN-0023 | V1.1 DNS spoofing + bounded DHCP starvation | ✅ `test_net_dns_dhcp` (IPv4/UDP checksum vectors, DNS query/answer/rules/frame/controller, DHCPDISCOVER fields/MAC uniqueness/rate/duration/stop), `test_ui_dnsdhcp`, `test_ui_narrow_dnsdhcp`, radio policy/layer tests; 177/177 host | radio fake seam (canned DNS query + TX classification) + `v11-dns-dhcp` (written, not run here) | HIL_OPEN (HIL-34/35) |
| AKN-0024 | V1.1 BLE connection flood + probe/beacon variants (WPS split to AKN-0027/0028) | ✅ `test_ble_conn_flood` (5 tests), `test_dot11_mgmt`/`test_flood_ctrl` variant vectors, `test_ui_ble` conn-flood flows, `test_ui_wifi_beacon` variant labels/run; 177/177 host at AKN-0024 | radio GATT fake seam + `v11-ble-conn-flood` / `v11-beacon-variants` written (not run here; no `akn_wifi_attack` fake substitution) | HIL_OPEN (HIL-36/37) |
| AKN-0027 | V1.1 WPS PIN core (pure WSC codec, checksum, split-PIN scanner, lockout/backoff; no crypto/on-air/UI) | ✅ `test_wps_core` (6 tests: TLV/IE/M1-M2 build+parse/M1-M8 validation), `test_wps_pin` (7 tests: checksum vectors, all 11,000 candidates, half transition, 30/60/90 s backoff, LOCKED, AP lockout, stop/resume/restart), radio policy/layer checks; 179/179 host | n/a (pure core; no radio seam) | HIL not applicable (no on-air code; on-air engine/port AKN-0028 §3.27, HIL in AKN-0034) |
| AKN-0028 | V1.1 WPS on-air engine + ESP-IDF port (SHA-256/HMAC/AES/KDF/PSK/E-Hash, group-5 DH, 802.11/EAPOL/WSC M1–M8, bounded state machine, unassociated `WIFI_MODE_STA` port; no UI) | ✅ `test_wps_crypto` (5), `test_wps_dh` (3), `test_wps_air_core` (5), `test_wps_air_sm` (8) + corrected `test_wps_core`; 187/187 host; `check_radio_policy` + 37 unit tests; `scripts/check.sh` 31/31; prod + kit builds 0 warnings; emulator production 30/30 | n/a (port is target-only; fake registrar in host test; no emulator fake seam until AKN-0034) | **HIL_OPEN — HIL-38** (AKN-0034 UI + owned AP with WPS PIN enabled) |
| AKN-0034 | V1.1 `WiFi: WPS PIN` app over AKN-0028 engine/port + save-with-confirmation result record + radio fake port/scenario | ✅ `test_ui_wps` (11 cases: warning/target/mode/confirm/run/stop/result/save, NACK/LOCKED/TIMEOUT/ERROR, unavailable, manual target, log ban), `test_ui_narrow_wps` (3 at 240×240), launcher update, port `start_single`/live status; **189/189** host ctest; `scripts/check.sh` 31/31; prod + kit + emu-radio builds 0 warnings | ✅ radio `v2-wps-pin` PASS (66 s, fake port, PIN/PSK/SSID/BSSID log forbid); modified radio scenarios 6/6 PASS; `v2-node-*` PASS; production suite PASS | **HIL_OPEN — HIL-38** (owned AP with WPS PIN enabled; not run) |
| AKN-0029 | V2.0 — V2 plan + ESP-NOW helper-node protocol v1 + separate ESP32-C3 node firmware/build/policy | ✅ `test_node_proto` (8 tests: CRC vector, frame bytes, all 12 message round-trips, scan/beacon/deauth bounds, chunk limits, corruption matrix, max frame), `test_check_node_policy` (14 tests), `check_layers` (akn_node_proto L1 pure); 180/180 host; node esp32c3 build green (`node/build/akn-node.bin`) | n/a (separate C3 firmware; not in S3 emulator images) | HIL_OPEN (HIL-39; main-side Node app is AKN-0030) |

**Interpretation:** `HOST_VERIFIED` is never HIL proof. Every physical gate (display/buttons/
buzzer/LED, radio on-air, portal POST, hashcat/pcap verification, RC522 cards, IR receiver/IR
LED, CP2102 UART, native USB export, factory reset) is blank/unverified in
[HIL_CHECKLIST.md](HIL_CHECKLIST.md) until the owner runs it. The SD card row there is
`BLOCKED` (no card owned, not a V1 blocker) and battery is N/A (no battery in V1).

---

### 3.18 V1 fix — two-level launcher and priority order (AKN-0026)

**Status: HOST_VERIFIED; emulator scenarios remapped (not run here); HIL_OPEN.**

* **Two-level plain list.** The top-level `AKN ONE` menu lists the fixed categories in
  order **WiFi → Bluetooth → NFC/RFID → Infrared → Network → System → Tools → Developer**
  as `"<category> (<available apps>)"` rows (for example `WiFi (5)`). OK pushes a reusable
  category menu titled with the category name; its rows are the category's apps in the
  priority order from `app_catalog`: WiFi (deauth, beacon, eviltwin, pmkid, wifi), Bluetooth
  (ble), NFC/RFID (nfc, lf), Infrared (ir), Network (nettool), System (storage, settings,
  diagnostics, modules, hid, fwupdate, selftest, about), Tools (crypto, subghz, uart, i2c,
  spi, gpio), Developer (alphabetical). Unknown ids follow known ones alphabetically; equal
  keys keep registry order. The list style, row height and icons are unchanged; no tile or
  grid view was added (ADR-0070).
* **Navigation and selection.** OK launches the app. BACK from a category list returns to the
  top list with the same category selected; closing an app returns to its category list with
  the same app selected (`ui_menu_select()`); BACK on the top list is the root no-op. The
  last used category is remembered in RAM; boot selects row 0 (WiFi). No extra keyboard
  shortcut was added.
* **Capabilities.** `app_catalog_categories()` counts only available apps and omits a
  category whose apps are all unavailable; unavailable apps are dimmed inside a category.
  `akn_app_set_caps()` refreshes both menus when no app is open.
* **Naming.** The `wifi` app's title changed from `WiFi/BLE` to `WiFi: Survey` (id unchanged
  so settings, logs and tests keep using `wifi`); no `WiFi/BLE` references remain.
* **Tests.** `test_app_catalog` (14 tests) covers category order, within-category priority,
  unknown-id ordering, naming and empty-category hiding; `test_ui_narrow_launcher` covers all
  eight top rows and labels, the WiFi 5-row order, the Bluetooth list, BACK to categories,
  selection preserved on app exit and every category list at 240×240. `test_ui_launcher`,
  `test_ui_apps`, `test_ui_narrow` and `test_ui_app_caps` were updated with new goldens.
* **Emulator flow.** Scenarios select category then app: for example from boot, `OK` on
  `WiFi (5)` opens the WiFi list, `UP` wraps to `WiFi: Survey` (`menu: sel=4 "WiFi:
  Survey"`), `OK` launches it. The shorthand **WiFi → (category) → WiFi: Deauth** is `OK`
  on `WiFi (5)`, then `sel=0 "WiFi: Deauth"`, then `OK`; System (8) → `Settings` /
  `Diagnostics` / `Modules` / `HID Keyboard`; Tools (5) → `Crypto` / `UART` / `I2C` / `SPI` /
  `GPIO`; Developer (5) → `Input Test` / `Hello`. All `test/emu/**/*.toml` press schedules,
  `menu: sel=` expectations and comments were remapped to this two-level flow and
  `scripts/testdata/emu-v0-boot-and-menu.log` / `test_check_hw_log.py` updated. The emulator
  scenarios were **not executed in this environment**; earlier recorded runs remain as
  described in their task statuses.
* **HIL.** Physical launcher navigation, count labels and selection memory remain
  **HIL_OPEN** (HIL-04, HIL-05, HIL-08).

---

### 3.19 V1.1 — raw L2 frame engine and ARP spoofing/poisoning (AKN-0022)

**Status: HOST_VERIFIED; emulator scenario written (not run here); HIL_OPEN.**

* **Pure cores (`components/akn_net_attack`).** `net_l2.c` builds a 24-octet 802.11 data
  header (FC ToDS/FromDS, addr1/2/3, sequence control) plus LLC/SNAP
  (`AA AA 03 00 00 00` + EtherType) and payload, and parses received data frames with WDS
  address-4, QoS Control and HT Control offsets and bounds-checked SNAP extraction. `net_arp.c`
  builds/parses the 28-octet Ethernet/IPv4 ARP request/reply and extracts ARP only from
  EtherType `0x0806`. `net_arp_ctrl_*` is a deterministic state machine over external
  `now_us` and a TX callback: explicit victim/gateway/attacker pair validation, 0.5–5 s
  interval, ≤60 s duration, poison rounds for both directions, restore frames with the real
  mappings on stop/duration/exit (3 repeats each), optional bounded victim→gateway forward
  rewrite with the attacker MAC (loop guard on the attacker MAC), and counters for poison,
  restore, RX, forwarded and errors. Host tests: `test_net_attack` (9 tests, byte vectors,
  bounds, state/counter/restore/forward paths).
* **Port and radio policy.** `port/net_attack_port.c` is the only esp_wifi caller:
  unassociated `WIFI_MODE_STA` (RAM storage, no connect/config), one channel, raw
  `esp_wifi_80211_tx`, promiscuous RX (mgmt+data+ctrl filter) into a bounded queue and
  symmetric close. `scripts/check_radio_policy.py` adds a raw-L2 call set allowed only in
  `components/akn_net_attack/port` and pins its mode to `WIFI_MODE_STA`; the component's
  pure cores are checked free of ESP-IDF headers and radio calls. The receive transports
  and existing ports are unchanged (`test_check_radio_policy` extended). `check_layers.py`
  classifies `akn_net_attack` as L3.
* **App (`apps/app_net_attack`, id `arpspoof`, title `Net: ARP Spoof`, category
  `Network`).** Warning screen (`authorised lab network only`, no stealth, no autorun) →
  channel picker (survey APs or manual 1–14) → setup (victim IP/MAC, gateway IP/MAC,
  attacker MAC, mode poison-only/forward, interval, duration) with a character editor →
  confirmation dialog naming the targets/parameters → running screen (mode, channel,
  poison sent/errors, RX, forwarded, elapsed/remaining, `BACK stops and restores`, honest
  `POISON ONLY: traffic disrupted` label) → stop → restore → result screen
  (`restore: ok`/`err`, counters). Stop, duration end and long-BACK/app exit all restore
  and close the radio/tick; nothing starts at boot. Console logs carry counts/channel/state
  labels only (tests assert no IP/MAC/SSID in logs). `app_catalog` priority adds `arpspoof`
  after `nettool`; launcher tests expect `Network (2)`.
* **Emulator.** The radio test image adds a seventh substitution, `akn_net_attack`, with a
  fake port seam that counts TX, stages one canned victim→gateway RX frame and logs
  open/close; `check_emu_image.py` and its contract tests allow exactly seven radio-image
  substitutions. New `test/emu/radio/v11-arp-spoof.toml` drives the launch/warning/channel/
  setup/confirm/run/stop/restore/exit flow; all four existing TOMLs that assert the Network
  count were updated to `Network (2)`. Scenarios were **not executed in this environment**.
* **HIL.** Real over-the-air poisoning (AP acceptance of unassociated ToDS frames, victim
  `arp -a` and gateway ARP table change, forwarding, and cache restoration/network recovery
  on stop) is **HIL_OPEN** (HIL-33). No frame was transmitted during host/emulator work.
* **Docs.** `docs/net-attack-format.md` documents the frame/ARP formats, poison/restore
  maps, forwarding, bounds and network limits; `SECURITY_SCOPE.md` §3.2/§4.2, README,
  V1_PLAN §3.6, ARCHITECTURE §10, HIL_CHECKLIST and ADR-0071 are updated.

---

## 5. Running it

```bash
scripts/test_host.sh            # Tier 1
scripts/build.sh --docker       # Tier 2 (also writes build/merged-binary.bin)
scripts/test_emu.sh             # Tier 3 — every test/emu/*.toml, logs in build/emu/
scripts/test_emu.sh test/emu/v0-boot.toml
scripts/test_emu.sh test/emu/soak/v01-soak.toml   # the 60 s soak (~8 min wall)
scripts/build.sh --docker --emu-storage            # the storage test image (ADR-0018)
python3 scripts/check_emu_image.py                 # ... differs only in its five substitutions
scripts/test_emu.sh --image storage                # every test/emu/storage/*.toml
scripts/test_emu.sh --image storage $(python3 scripts/emu_shards.py --image storage --shards 4 --index 0)   # one CI shard
python3 scripts/emu_shards.py --image storage --shards 4 --check   # every scenario in exactly one shard
scripts/build.sh --docker --emu-radio              # the radio test image (ADR-0032/0033)
python3 scripts/check_emu_image.py --image radio   # ... differs only in its six substitutions
scripts/test_emu.sh --image radio                  # every test/emu/radio/*.toml
```

Optional, only with free Wokwi quota: `WOKWI_CLI_TOKEN=… scripts/test_wokwi.sh`, or
the `wokwi` label / manual dispatch of `.github/workflows/wokwi.yml`.

---

### 3.20 V1.1 — DNS spoofing and bounded DHCP starvation (AKN-0023)

**Status: HOST_VERIFIED; emulator scenario written (not run here); HIL_OPEN.**

* **Pure cores (`components/akn_net_attack`).** `net_ip_udp.c` adds the IPv4 header
  builder/parser (ones-complement header checksum, fragment field exposed) and UDP
  datagram builder/parser (checksum computed with the IPv4 pseudo header; 0 accepted on
  receive). `net_dns_spoof.c` parses uncompressed one-question DNS queries (ID, RD, QNAME,
  QTYPE/QCLASS, question end, bounds, no compression pointer in the question), matches up
  to 8 exact case-insensitive domain→IPv4 A rules (no wildcard/suffix), builds responses
  with the same ID, QR=1, AA=1, RD copied, RA=0, RCODE=0, the original question section and
  one A answer at TTL 60, returns no packet for unmatched/non-A queries, and provides
  `net_dns_ctrl_*` wrapping the ARP poison/restore/forward controller so matching
  victim→gateway UDP/53 A queries receive a FromDS spoofed answer from the gateway MAC
  while everything else is forwarded. `net_dhcp_flood.c` builds BOOTP DHCPDISCOVER payloads
  (broadcast flags, magic cookie, options 53/55 and optional 12/60/50, padded to 300) and
  broadcast 802.11/IPv4/UDP 68→67 frames, generates xorshift32 locally-administered MACs
  with a 32-entry no-repeat ring, and runs a bounded controller (5–50 pps, 100–1000 ms
  bursts with exact fractional carry, ≤60 s duration, external `now_us`, TX callback,
  stop/timeout/error and counters). Host tests: `test_net_dns_dhcp` (11 tests).
* **App (`apps/app_net_dnsdhcp`, id `dnsdhcp`, title `Net: DNS/DHCP`, category
  `Network`).** Tool menu with `DNS Spoof (MITM)` and `DHCP Starve`; separate
  `authorised lab network only` warnings; channel picker; DNS setup with victim/gateway
  IP+MAC, attacker MAC, rule text editor (`domain=ipv4;...`), duration, explicit
  confirmation, ARP poison/forward/spoof run and result with ARP restore (`restore: ok`/
  `err`); DHCP setup with rate and duration, confirmation, broadcast DHCPDISCOVER run,
  stop and result with the honest `pool may stay full after stop` / `wait or restart lab
  DHCP` note. Logs carry counts/channel/state only (no IP/MAC/domain). `app_catalog`
  priority adds `dnsdhcp` after `arpspoof`; launcher tests expect `Network (3)` and 31
  apps. `test_ui_dnsdhcp` and `test_ui_narrow_dnsdhcp` cover the flows and the 240×240
  screens.
* **Emulator.** The existing radio-image `akn_net_attack` fake seam now stages a canned
  `example.test` victim→gateway UDP/53 DNS query for RX and classifies transmitted
  ARP/DNS/DHCP frames on close (same seven-substitution contract, no new image entry);
  `test/emu/radio/v11-dns-dhcp.toml` drives both tools and is written but **not executed
  in this environment**. Production/kit builds and `scripts/check.sh` pass.
* **HIL.** Real victim DNS answers resolving to the spoof IP and router DHCP pool drain +
  recovery after stop are **HIL_OPEN** (HIL-34/35). No frame was transmitted during host
  work.
* **Docs.** `docs/net-attack-format.md` documents the IPv4/UDP codec, DNS parse/build/
  controller/limits and DHCPDISCOVER/MAC/rate/limits; `SECURITY_SCOPE.md`
  §3.2/§4.2/§4.5, README, V1_PLAN §3.6, V1_USER_GUIDE, ARCHITECTURE §10, HIL_CHECKLIST,
  TASKS and ADR-0072 are updated.

---

### 3.21 V1.1 — BLE connection flood + probe/beacon variants (AKN-0024)

**Status: HOST_VERIFIED; emulator scenarios written (not run here); HIL_OPEN.**

* **BLE connection-flood core (`components/akn_ble_attack/conn_flood_ctrl.c/h`).** Pure
  controller (no ESP-IDF headers) with one explicit target address/type (0–3), interval
  500–3000 ms, connect timeout 1000–5000 ms, duration 1–60 s, max attempts 60, start-rate
  8/60 s and 1 s restart gap; state `IDLE→CONFIRMED→RUNNING→STOPPED` with stop reasons
  `done/user/timeout/error`, result states `none/connected/failed/timeout`, attempt/cancel
  callbacks, external `now_us`, counters (attempts/connected/errors/elapsed/remaining) and
  radio-arbiter ownership (scan/adv refused while running; scan helpers block scan during
  attempts). `test_ble_conn_flood` has 5 tests: policy/validation/labels; cadence/results/
  counters; attempt timeout cancel + launch error + user stop; max attempts/duration/timeout/
  bad args; scan arbiter/cooldown/start rate/reset.
* **Port (`components/akn_ble_gatt/port/ble_gatt_port.c`).** Adds
  `akn_ble_gatt_port_conn_attempt`, `conn_cancel` and `conn_status_copy` using the existing
  GATT allowlist NimBLE calls (`ble_gap_connect`, `ble_gap_conn_cancel`,
  `ble_gap_terminate`); validates timeout bounds, ensures the host, refuses overlap with a
  GATT connect (BUSY), discards a cancelled in-flight connect, maps `BLE_HS_ETIMEOUT` to
  `TIMEOUT`, terminates successful links immediately. No radio-policy allowlist change.
* **BLE app.** Device detail adds `RIGHT: conn flood`; setup (interval/timeout/duration/max
  attempts, footer `owned device only`, `scan stops during flood`) → confirmation naming the
  target/bounds → running screen (attempts/connected/errors, elapsed/remaining,
  `scan off: conn owns radio`, `BACK stops now`) → stopped; BACK/exit cancels the active
  attempt and resumes the passive scan; console logs contain numeric fields/state only (no
  address). `test_ui_ble` covers setup/run/stop/done/exit and 240×240 narrow assertions.
* **Probe/beacon variants (`components/akn_wifi_attack/dot11_mgmt.c`, `flood_ctrl.c`).**
  `dot11_ie_append`, `dot11_beacon_build_hidden` (empty SSID IE), full 32-byte/UTF-8 SSID
  beacons, `dot11_beacon_build_rsn_look` (WPA2-PSK-CCMP / WPA3-SAE AKM RSN IE only, no
  crypto, capability ESS|PRIVACY) and `dot11_probe_build_mixed` (SSID list + wildcard,
  extended-rates IE); presets `BEACON_RSN_LOOK`, `BEACON_HIDDEN`, `BEACON_UTF8`, `PROBE_MIX`
  under the same rate/duration/channel-hop policy. `test_dot11_mgmt` (IE helper/bounds,
  hidden, full-32/UTF-8, RSN vectors, probe-mix vectors), `test_flood_ctrl` (presets,
  rotation, lengths/AKM alternation, wildcard) and `test_ui_wifi_beacon` (8 modes, honest
  `RSN IE look only`/`open/no encryption` labels, running frames) cover it.
* **Emulator.** Radio-image `akn_ble_gatt` fake implements conn attempt/cancel/status;
  `test/emu/radio/v11-ble-conn-flood.toml` and `test/emu/radio/v11-beacon-variants.toml`
  are written and harness-validated but **not executed** here. The radio image has no
  `akn_wifi_attack` fake substitution (only the streaming Wi-Fi receive transport is faked),
  so the beacon scenario runs the real component and is integration-only; the over-the-air
  gate is HIL.
* **WPS split.** AKN-0027 (ADR-0075) delivers the pure host-verified WPS/WSC core:
  `wps_core.c/h` (vendor IE/TLV codec, M1–M8 classification/validation, M1/M2 builders with
  Encrypted Settings/Public Key as opaque blobs) and `wps_pin.c/h` (checksum, 10,000+1,000
  split candidates, lockout/backoff scanner); no crypto, no EAPOL-Key framing, no radio/on-air
  code and no UI; format and verify-marked constants in `docs/wps-format.md`. AKN-0028
  (ADR-0081) adds the pure on-air engine (crypto/DH/frames/state machine) + unassociated
  `WIFI_MODE_STA` port, host-verified and bench-only with no UI/boot path; the UI and
  HIL-38 are AKN-0034 (§3.27).
* **HIL.** Real owned-device connection attempts/termination (`HIL-36`) and phone-visible
  beacon variants (`HIL-37`) are **HIL_OPEN**. Host tests 179/179, firmware + kit +
  emu-radio builds, `scripts/check.sh` 30/30. Docs: `ble-format.md`, `wifi-format.md`,
  `wps-format.md`, SECURITY_SCOPE §3.1/§3.3/§4.5/§7, V1_PLAN, V1_USER_GUIDE, README,
  ARCHITECTURE §10, HIL_CHECKLIST, TASKS, ADR-0073/0074/0075.

---

### 3.22 V2.0 — V2 plan, ESP-NOW helper-node protocol v1 and ESP32-C3 node firmware (AKN-0029)

**Status: HOST_VERIFIED + node firmware build verified; HIL_OPEN (HIL-39 not run).**

* **V2 plan.** `docs/V2_PLAN.md` (with ROADMAP §V2): V2 starts with existing inventory only —
  two ESP32-C3 Super Mini boards as ESP-NOW helper nodes (second 2.4 GHz Wi-Fi radio),
  HW-131 as USB power only, CP2102 as 3.3 V TTL flash/log; optional RC522/IR on a C3 later.
  Purchase-required items (PN532/PN7160, CC1101, microSD card, battery, SDR) are listed as out
  of the existing-hardware V2 scope. Honest limits documented: ESP-NOW shares the node's
  Wi-Fi radio/channel (control channel saved/restored around operations), ESP-NOW is
  **plain/unencrypted with no session** (lab network/owned devices only), PMF blocks deauth
  and is not bypassed, bounded durations, only two C3 boards, no SD/battery.
* **Pure protocol.** `components/akn_node_proto` (`node_proto.c/h`, no ESP-IDF headers,
  layer L1 pure): frame ≤ 250 B, magic `AKN2`, version 1, 12 message types (PING/PONG,
  STATUS_REQ/STATUS, SCAN_REQ/SCAN_RESULT, DEAUTH_REQ/DEAUTH_DONE, BEACON_START/BEACON_STOP,
  ACK, ERROR), CRC16-CCITT last, strict bounds, unknown type `AKN_ERR_NOT_SUPPORTED`, CRC
  mismatch `AKN_ERR_IO`. Format in `docs/node-protocol.md`.
* **Host tests.** `test/host/test_node_proto.c` — ctest `akn_node_proto_tests`, 8 Unity tests
  (CRC vector `"123456789"=0x29B1`, header/frame bytes, every message round-trip, scan
  chunk 6-short fit / 6×32-byte refused / 5×32-byte fit, deauth and beacon bounds, corruption
  matrix, 250-octet max frame). `scripts/test_check_node_policy.py` — 14 unit tests.
* **Node firmware.** Separate ESP-IDF project `node/` (target `esp32c3` guard in
  `node/CMakeLists.txt`, `sdkconfig.defaults`: NimBLE off, single app partition):
  `node_radio.c` (only `esp_wifi_*`, unassociated `WIFI_MODE_STA` + `esp_wifi_start`, raw TX
  via pure `dot11_mgmt`, active scan, no connect, no TX at boot), `node_espnow.c` (only
  `esp_now_*`, broadcast peer, recv queue), `node_cmd.c` (command state machine, channel
  save/restore, bounded deauth/beacon timers), `node_main.c` (5 ms loop).
  `scripts/build_node.sh --docker` → `node/build/akn-node.bin` + `flash_args`;
  **node esp32c3 build green**. The AKN main firmware is unchanged (no `esp_now` caller; the
  Node Link port + Node app are PLANNED AKN-0030).
* **Policy.** `scripts/check_node_policy.py` (check.sh check 31): `esp_wifi_*` only in
  `node_radio.c`, `esp_now_*` only in `node_espnow.c`, `WIFI_MODE_STA` only, no
  `esp_wifi_connect`, no IP stack, `akn_node_proto` pure, `esp32c3` CMake guard.
  `check_radio_policy.py` continues to scan only `components/`, `apps/`, `main/`.
* **HIL.** `HIL-39` (C3 node flashed; PING/PONG, channel, SCAN, DEAUTH, BEACON observed from a
  phone with commands from the S3 side) is written and **HIL_OPEN** — it needs a main-side
  command path (bench tool now / Node app in AKN-0030). Emulator: n/a (separate C3 target).
* **Verified snapshot:** host **180/180**, node firmware build green, firmware + kit builds,
  `scripts/check.sh` **31/31**. ADR-0076. Docs: `V2_PLAN.md`, `node-protocol.md`, README,
  ROADMAP, ARCHITECTURE, HARDWARE §4.1, HIL-39, TASKS AKN-0029/0030, V1_PLAN link.


---

### 3.23 V2.1 — main-side Node Link port and Node: Link app (AKN-0030)

**Status: HOST_VERIFIED + UI + emulator radio scenario PASS; HIL_OPEN (HIL-39 not run).**

* **Pure core.** `components/akn_node_link` (`node_link.c/h`, no ESP-IDF headers, layer L3):
  node table <=8 (node_id, MAC, last-seen, PONG uptime, last STATUS uptime/channel/tx ok/err/
  last error, optional RSSI), outbound tx queue, seq allocation, reply matching with 1 s
  timeout and 2 retries (scan 4 s attempt/5 s window, deauth no retry), late/duplicate reply
  rejection, discovery broadcast PING window 2-5 s, STATUS, SCAN chunk assembly (<=32 APs;
  duplicate/overlap/chunk-total mismatch/missing-chunk errors), DEAUTH (100-3000 ms, interval
  20-500 ms, DEAUTH_DONE counters, timeout), BEACON_START/STOP (1 SSID, 20-1000 ms, 5-60 s;
  requested-duration stop; node 60 s auto-stop info), ERROR -> `akn_err_t`/string, local stop
  from any state.
* **Port.** `components/akn_node_link/port/node_link_port.c` — the only `esp_now_*` caller in
  the main firmware: lazy open, unassociated `WIFI_MODE_STA` (RAM storage, no connect/config),
  broadcast + unicast peers <=20, RX queue, send <=250 B, send-status counters, symmetric
  close (ESP-NOW deinit + Wi-Fi stop/deinit); nothing at boot. Radio policy
  `scripts/check_radio_policy.py`: 16 `NODE_LINK_CALLS` in that port only, `WIFI_MODE_STA`
  only, pure core free of ESP-IDF headers/radio calls; 35 policy unit tests.
* **App.** `apps/app_node` (`Node: Link`, id `node`, Network 4th, 32 apps total): warning
  (lab only + ESP-NOW unencrypted) -> open -> Discover nodes (3 s) -> node list -> Ping /
  Status / Scan APs / Deauth (broadcast or BSSID+client editor, channel, duration preset,
  confirm summary, `waiting for node...`, DEAUTH_DONE counters) / Beacon spam (channel, SSID,
  interval, duration, confirm `node will auto-stop at 60 s`, elapsed, Stop). Exit closes the
  port; leaving while a node command is active logs `node keeps running; radio released`.
  Logs contain no SSID/MAC. `test_ui_node` (320x240) and `test_ui_narrow_node` (240x240)
  cover every screen, editor, dialog, timeout, open failure and fire-and-forget exit.
* **Host tests.** `test/host/test_node_link.c` (8 Unity tests: discovery/retries/node table,
  8-node cap, ping retry/late-duplicate, status/error mapping, scan chunks/errors/empty,
  deauth bounds/DONE/timeout, beacon start/stop/duration/auto-stop/error, stop-from-any-state)
  plus the UI suites — host **183/183**.
* **Emulator.** Radio test image substitutes `akn_node_link` with
  `test/emu/radio_image/components/akn_node_link` (fake port answering PONG, STATUS, two
  SCAN_RESULT chunks, DEAUTH_DONE, BEACON ACK), allowlist now 8 substitutions checked by
  `check_emu_image.py` (`ADR-0077`); `test/emu/radio/v2-node-link.toml` drives the full app
  flow and passes locally (`PASS: emu-v2-node-link`). Existing radio/smoke scenarios updated
  for `Network (4)`. Integration evidence only: no RF/channel behavior is modelled.
* **Builds/checks.** Production, kit and `--emu-radio` builds green; `scripts/check.sh`
  **31/31**; radio image contract check OK; ADR-0077. **HIL-39 not run** (needs two C3 boards
  + S3 over real ESP-NOW). AKN-0028 (WPS on-air engine + port) is covered in §3.27.

---

### 3.24 V2.2 — C3 BLE second radio + protocol version 2 + Node: Link BLE tools (AKN-0031)

**Status: HOST_VERIFIED + UI + narrow UI; node build verified; emulator scenario written
(HIL not run; emulator execution recorded below).**

* **Protocol v2.** `components/akn_node_proto` keeps magic `AKN2`/frame/CRC and wire version 1
  for the original Wi-Fi types 1..12; BLE types 13..16 (`BLE_SCAN_REQ`, `BLE_SCAN_RESULT`,
  `BLE_ADV_START`, `BLE_ADV_STOP`) use version 2. `type_min_version()`; decoder accepts 1..2,
  rejects versions below the type minimum and versions 0/3; unknown type `NOT_SUPPORTED`
  before CRC/version. Strict bounds: scan duration 1..5 s; scan result chunks total 1..24,
  idx < total, count <= 6, addr_type 0..3, adv_len <= 31, exact payload length; adv channels
  {0,37,38,39}, modes 1..5, interval 100..1000 ms, duration 5..60 s; empty `BLE_ADV_STOP`.
  `test_node_proto.c` now 12 Unity tests (4 new: BLE scan req, BLE scan result chunks/bounds,
  BLE adv start/ACK/ERROR bounds, protocol version compatibility).
* **Node BLE.** `node/sdkconfig.defaults` enables NimBLE observer+broadcaster only (central and
  peripheral off). `node/components/akn_node/node_ble.c/h`: lazy host init (first BLE command),
  passive scan (`ble_gap_disc`, `passive = 1`, 1..5 s, <=24 devices deduped), non-connectable/
  non-discoverable adv via the pure `adv_build`/`adv_policy`/`ble_spam_ctrl` (100..1000 ms,
  <=60 s auto-stop, stop on command). `node_cmd.c` handles all four messages, greedy chunk
  packing (<=6 records, payload <=235), empty scan single chunk, `ble_err_code`, `node_ble_init`
  in init, `node_ble_adv_tick` in tick, and the **single-radio busy rule** in both directions:
  Wi-Fi commands (`SCAN/DEAUTH/BEACON`) and BLE commands (`BLE_SCAN_REQ`, `BLE_ADV_START`,
  `BLE_ADV_STOP`) are mutually exclusive and the conflicting request gets `ERROR(BUSY)`;
  `node_cmd_busy()` includes `node_ble_adv_active()`. `scripts/check_node_policy.py` keeps
  NimBLE calls in `node_ble.c` only, forbids connect/security/GATT and central/peripheral
  modes, requires passive scan + non-connectable adv start/stop and pins the sdkconfig role
  keys; `test_check_node_policy.py` 19 tests (5 new). Node firmware builds for esp32c3
  (`node/build/akn-node.bin`, NimBLE observer+broadcaster).
* **Link core.** `components/akn_node_link`: `node_link_ble_scan()` (6 s hard window, no
  retries, chunk mask assembly, duplicate/mismatch/overflow errors, <=24 devices,
  `NODE_LINK_STATE_BLE_SCAN`), `node_link_ble_adv_start()` (bounds validation, ACK ->
  `BLE_ADV_ACTIVE`, 60 s local deadline, requested-duration `BLE_ADV_STOP` with `DURATION`),
  `node_link_ble_adv_stop()` (user stop `USER`), `NOT_RUNNING` -> `AUTO_STOP`,
  `ERROR(BUSY)` -> `AKN_ERR_BUSY`, late replies counted; state strings. `test_node_link.c`
  now 10 Unity tests (2 new: BLE scan chunks/window/busy/errors, BLE adv start/stop/duration/
  auto-stop/not-running/busy/late-ACK).
* **Node: Link app.** Command menu adds `BLE scan` and `BLE adv spam`. BLE scan running screen
  (`BLE scan`, `waiting for chunks...`, `passive 3 s window 6 s`), list (`BLE devs N chunks M`,
  name/`(no name)`, address + dBm, `OK detail  BACK menu`, 4 visible rows), detail screen
  (address, `type/rssi/len`, flags, name, optional uuid16/uuid128/mfg/svc16, `beacon` class via
  the existing `ble_adv` parser, `OK/BACK: list`). BLE adv setup (Mode/Channel/Interval/
  Duration/Start), confirm dialog with `authorised lab only` and `node will auto-stop at 60 s`
  and `exit: node keeps running`, running screen (`mode ... ch=...`, `int=... ms dur=... s`,
  `elapsed ... s`, `auto-stop at 60 s`, `OK/BACK: stop`, `exit: node keeps running`; stop
  `Stopping adv...`/`waiting for ACK`), results (`BLE adv stopped: user/duration`,
  `BLE adv auto-stop at 60 s`, `BLE adv busy`/error, `BLE adv aborted`). Logs carry numbers and
  state only — no BLE address or device name. `apps/app_node/CMakeLists.txt` adds `akn_ble`;
  host UI fake port (`test/host/port/ui_port_node_link.c/h`) answers BLE_SCAN_REQ with two
  chunks (3 devices: name+mfg, no name, Eddystone URL service data) and BLE_ADV_START/STOP with
  ACK/ERROR BUSY/NOT_RUNNING flags. `test_ui_node` now 9 tests (4 new: BLE scan/list/detail +
  no-identifier logs, BLE adv setup/confirm/user stop, duration stop + 60 s auto-stop, busy +
  NOT_RUNNING) and `test_ui_narrow_node` 2 tests (menu BLE rows, scan list/detail, BLE adv
  setup/dialog/running/stop/result fit 240x240 whole).
* **Emulator.** `test/emu/radio_image/components/akn_node_link/node_link_port_fake.c` answers
  BLE_SCAN_REQ with two BLE_SCAN_RESULT chunks (3 devices) and BLE_ADV_START/STOP with ACK;
  new scenario `test/emu/radio/v2-node-link-ble.toml` drives BLE scan list/detail and BLE adv
  start/stop with forbidden identifier tokens extended (BLE address/names). The radio test image builds green (`build/emu-radio/`); the scenario itself was **not executed** in this environment because the pinned esp-emu binary is not installed (`.cache/esp-emu` absent); emulator run is pending.
* **Builds/checks.** Host ctest **183/183** (test case count increased inside node_proto
  8->12, node_link 8->10, ui_node 5->9, narrow 1->2); `scripts/check.sh` **31/31**; AKN
  production and `--kit` builds green; node build green; ADR-0078. **HIL-39 not run** (needs
  C3 board + phone BLE scanner + S3).

---

### 3.25 V2.3 — C3 passive PMKID/handshake capture + Node: Link PMKID tool (AKN-0032)

**Status: HOST_VERIFIED + UI + narrow UI + node build verified + emulator scenario PASS
(HIL-39 not run).**

* **Protocol v2 (types 17..20).** `components/akn_node_proto` adds `PMKID_START` (channel
  1–14, duration 5–60 s, passive), `PMKID_RESULT` (ordered fragments: `chunk_idx`,
  `chunk_total` 1..16, `total_len` 1..1400, kind 1 PMKID / 2 HS, `ssid_len` ≤32, SSID,
  `bssid` 6, line bytes; payload ≤235, ≤191 line bytes with a 32-byte SSID), `PMKID_STOP`
  (empty) and `PMKID_DONE` (19 octets: rx/eapol frames, pmkid/hs counts ≤16, tx/rx errors,
  stop reason 0 COMPLETED/1 STOPPED/2 ERROR/3 ABORTED). Frame/CRC unchanged; the new types
  use wire version 2 and a v1 frame carrying one is refused; unknown type 21 is
  `NOT_SUPPORTED`. `test_node_proto.c` now 15 Unity tests (3 new: START/STOP bounds, RESULT
  chunks/order/full 250-octet frame/strict decoder bounds, DONE/counts/ACK).
* **Node firmware.** `node_radio.c` adds a bounded promiscuous RX queue (MGMT+DATA+CTRL
  filter, 8×600 B, symmetric start/stop, dropped counter) — still the only `esp_wifi_*`
  caller. `node_pmkid.c/h` implements passive capture with the unchanged pure
  `eapol_core`/`wpa22000` cores (and `survey`/`dot11_frame`/`sec_audit` compiled from the
  repository; `eapol_core`/`wpa22000` added to `node/components/akn_node/CMakeLists.txt`):
  ACK on the control channel then tune next tick, beacon/probe SSID learning, M1 PMKID KDE,
  four handshake peer slots, ≤16 deduplicated findings (≤1400-byte line), chunked
  `PMKID_RESULT`, `PMKID_DONE` on stop/expiry before restoring the control channel; no
  802.11 TX. `node_cmd.c` handles START/STOP, adds PMKID to `node_cmd_busy()` and all
  busy checks. `scripts/check_node_policy.py` pins promiscuous calls/filter masks to
  `node_radio.c`, EAPOL/22000 calls to `node_pmkid.c`, forbids 802.11 TX there and requires
  the pure EAPOL/22000 sources in the node CMake; `test_check_node_policy.py` 25 tests
  (19 -> 25, 6 new). Node firmware builds (esp32c3, `d8a60` bytes, 42% partition free).
* **Link core.** `components/akn_node_link`: `node_link_validate_pmkid`,
  `node_link_pmkid_start/stop`, states `PMKID_START/PMKID_RUNNING/PMKID_STOP`, ordered
  fragment assembly (index 0 first, same header, no gaps/overlaps, exact total length),
  ≤16 findings with NUL-terminated 22000 lines, `PMKID_DONE` counters/reason mapping,
  `NOT_RUNNING` → auto-stop, `ERROR(BUSY)` → `AKN_ERR_BUSY`, duration+3 s margin timeout,
  local abort, labels. `test_node_link.c` now 12 Unity tests (2 new: start/ACK/results/DONE/
  busy/validation; stop/not-running/out-of-order/missing/overlap/header-mismatch/incomplete-
  DONE/17-finding overflow/duration timeout/abort labels).
* **Node: Link app.** Command menu adds `PMKID capture` (8th row). Setup: Channel (1–14,
  default strongest AP channel from the last Scan APs or 6), Duration (5/10/30/60 s), `Start
  capture`, `passive capture`/`no deauth from node`; confirm dialog (`authorised lab only`,
  `passive capture - no deauth from node`, `exit: node keeps running`); running screen
  (`ch=... dur=... s`, elapsed, live `found pmkid N hs M`, `rx - eapol - (done)`, `BACK stops`,
  `exit: node keeps running`); channel handoff (`akn_node_link_set_channel` to capture
  channel after START ACK, restore channel 1 after DONE); result screen (pmkid/hs, rx/eapol,
  `stop:<reason> tx... rx...`, findings `PMKID`/`HS` + SSID + BSSID, scroll, `OK save  BACK
  menu  U/D scroll`); `node_pmkid_save.c/h` saves all lines to
  `captures/node_pmkid_NNNN.22000` via the storage API (atomic write + byte-exact read-back
  validation, next free index scanned) and the saved screen shows the path, finding count and
  `cracking is a PC task` / `hashcat -m 22000`. Logs carry numbers/state only. `app_node`
  adds `akn_storage`; host UI port answers PMKID_START with ACK + 3 result chunks (2 findings)
  and PMKID_STOP with DONE/ACK NOT_RUNNING plus BUSY/auto-complete flags; `test_ui_node.c`
  now 11 tests (2 new: setup/confirm/stop/result/save + file content/no-identifier logs,
  completed-on-start + index continuation + BUSY) and `test_ui_narrow_node.c` now 3 tests
  (PMKID menu/setup/dialog/running/result fit 240×240 whole).
* **Emulator.** `test/emu/radio_image/components/akn_node_link/node_link_port_fake.c`
  answers PMKID_START with ACK + 3 PMKID_RESULT chunks (1 PMKID + 1 HS finding) and
  PMKID_STOP with PMKID_DONE(stopped); new scenario `test/emu/radio/v2-node-pmkid.toml`
  drives setup/channel 7/duration 30 s/confirm/stop/result/save/exit with SSID/BSSID/WPA line
  tokens forbidden in logs. Radio image builds green; **emu-v2-node-pmkid PASS** in 47 s
  (esp-emu 1.5.0 aarch64 Linux verified).
* **Builds/checks.** Host ctest **183/183** (cases increased inside node_proto 12→15,
  node_link 10→12, ui_node 9→11, narrow 2→3; policy unit tests 19→25); `scripts/check.sh`
  **31/31**; AKN production and `--kit` builds green; emu-radio build green; node build
  green. **HIL-39 not run** (needs C3 + S3 + owned WPA2 AP/client + PC hashcat).
* **Emulator suite repair (AKN-0033, ADR-0080).** After the V1/V2 growth the Tier 3 production suite
  was re-run for real (`bash scripts/test_emu.sh`, esp-emu 1.5.0, ELF passed via `--elf`): it was
  **0/30** — not stale fixtures only. Findings: boot internal heap had fallen to 115 180 B (< 200 000 B
  floor) because V1/V2 apps put large zero-init statics in internal `.bss` (fixed by
  `EXT_RAM_BSS_ATTR` placement in PSRAM, `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y`; floor
  unchanged); the harness never passed `--elf`, so the emulated BLE controller spun into the task
  watchdog on Wi-Fi app start; esp-emu host diagnostics were parsed as firmware output (filtered by
  `^\[(INFO|WARN|ERROR|DEBUG|TRACE)\s+\S+\]`, `Firmware abort` still forbidden); the IR scenario
  forbade the driver's normal RMT `flush timeout` log; two real defects surfaced (`akn_storage`
  notify before task handle; 2.3 KB receive frames on the UI task stack in raw-L2/DNS/DHCP apps, now
  PSRAM statics). Scenario baselines updated to the two-level launcher and `n=32` registry.
  **Result: production emulator 30/30 PASS** (`Emulator scenarios: 30 passed, 0 failed`); host
  **183/183**; `scripts/check.sh` **31/31**; production and kit builds green. Other image packages
  (radio/storage/lf/usb/fwupdate) were not re-run in this pass — see TASKS AKN-0033 for the exact
  list of what remains.

---

### 3.27 V1.1 — WPS on-air engine (pure crypto/DH/framing/state machine) + ESP-IDF port (AKN-0028)

AKN-0028 was re-scoped by ADR-0081 to engine + port only; the `WiFi: WPS PIN` UI, emulator
scenario and HIL-38 execution moved to AKN-0034. No UI, app registry entry or boot path calls
the port.

* **Pure crypto/DH (`wps_crypto.c/h`, `wps_dh.c/h`; no ESP-IDF headers, no heap).** Clean
  SHA-256/HMAC-SHA256/AES-128-CBC, WSC KDF/derive-keys (SHA-256(DH) → KDK → AuthKey/
  KeyWrapKey/EMSK), PSK/E-Hash/R-Hash, Authenticator/Key Wrap Auth, Encrypted Settings
  (zero IV, WPS 0x80 padding, PKCS#5 accepted on decrypt, KWA verified at the air layer);
  RFC 3526 group-5 DH with fixed-width 48×32-bit Montgomery modexp, 192-octet zero-padded
  keys, scalar validation and ≥1024-bit random exponent retry.
* **Framing + state machine (`wps_air_core.c`, `wps_air_sm.c`).** 802.11 open auth, assoc
  request/response, ToDS=1 data frames with LLC/SNAP, EAPOL/EAP-Expanded (vendor 00 37 2A,
  Simple Config type 1), WSC M1/M3/M5/M7 builders and M2/M4/M6/M8/ACK/NACK/Done parsers,
  Encrypted Settings decrypt + Credential parse. Bounded attempt FSM with external
  `now_us`/`tx`/`rng` callbacks: 3 TX retries/step at 600 ms, hard 5 s per-PIN-attempt
  deadline, stop from any active state with secret wipe, success-only PIN/SSID/PSK report,
  split-PIN `HALF_FOUND` on verified R-Hash1, NACK/AP-locked/EAP-Failure → `PIN_FAILED`/
  `AP_LOCKED`, and `wps_air_scan_feedback` mapping into `wps_pin`'s 3 failures / 30 s ×
  lockout / max 3 lockouts policy. Truncated/oversized/duplicate/malformed TLVs rejected.
  Corrected nonce IDs (`0x101A` Enrollee, `0x1039` Registrar, `0x1016/0x1017` E-SNonce1/2)
  and protocol-correct M3–M8 required-attribute sets in `wps_core.c/h` (`docs/wps-format.md`).
* **Port (`port/wps_air_port.c`; target-only L3).** Unassociated `WIFI_MODE_STA`, RAM
  storage, promiscuous RX filtered to MGMT+DATA, raw TX via `esp_wifi_80211_tx` with ≥100 ms
  spacing, `esp_fill_random`/`esp_timer`, `wps_pin` scanner integration, 3 failures/3
  lockouts/30 s backoff and AP-lockout latch, terminal states and `stop()` close the radio,
  nothing starts at boot, no PIN/key/SSID logs. Never calls `esp_wifi_connect`.
* **Host tests.** `test_wps_crypto` (5: SHA/HMAC KATs, AES FIPS-197 + CBC NIST, KDF/PSK/
  E-Hash/Auth/KWA independent-Python vectors, Encrypted Settings round-trip/wrong key/
  truncation/PKCS#5), `test_wps_dh` (3: RFC 3526 vectors, zero padding, mutual shared,
  invalid scalars/peer keys, RNG retry/failure), `test_wps_air_core` (5: auth/assoc/data/
  EAP builders+parsers, M1/M3/M5/M7 round-trips with KWA/Authenticator, M2–M8 parser rejects,
  Credential codec), `test_wps_air_sm` (8: full M1–M8 exchange with fake registrar, split-PIN
  half/wrong halves, NACK/AP-locked/EAP-Failure, timeouts/retries/TX failure, stop/wipe/bad
  inputs, malformed frames, feedback + `wps_pin` backoff/second phase + strings). Host
  **187/187** (100% passed).
* **Policy.** `scripts/check_radio_policy.py` allowlists `port/wps_air_port.c` (pinned to
  `WIFI_MODE_STA`), rejects any `esp_*` call in pure attack cores, and `scripts/check.sh`
  **31/31**; radio-policy unit tests **37/37**.
* **Builds/emulator.** Production and `--kit` builds green with zero warnings; emulator
  production suite **30/30 PASS** (`Emulator scenarios: 30 passed, 0 failed`), UI unchanged.
* **HIL.** **HIL-38 not run** — blocked on the AKN-0034 UI; HIL row updated (owned AP with
  WPS PIN enabled only; observe AP lockout/3-error warning; log check). Engine/port remain
  bench-only code until then. `scripts/fmt.sh --check` could not be verified in this
  environment (host has no clang-format; the container's formatter version differs from the
  repo baseline and reports pre-existing files); files follow the 4-space/100-column style.
* **Docs.** `docs/wps-format.md` on-air section + open-verification markers; `SECURITY_SCOPE`
  §3.1/§4.5/§7; `ARCHITECTURE` §10 L3; `HIL_CHECKLIST` HIL-38; `V1_PLAN`, `V1_USER_GUIDE`,
  `README`, `TASKS` (AKN-0028 HOST_VERIFIED; PLANNED AKN-0034 WPS UI/emulator/HIL-38,
  AKN-0035 other emulator image packages repair, AKN-0036 C3 node backup RC522/IR V2.4),
  `DECISIONS` ADR-0081.
* **Follow-up.** The UI app, emulator fake seam/scenario and save policy are delivered by
  AKN-0034 (§3.28, ADR-0082); HIL-38 remains open.

---

### 3.28 V1.1 — `WiFi: WPS PIN` UI app, port API additions, radio fake seam and emulator scenario (AKN-0034)

**Status: HOST_VERIFIED + UI/narrow UI + radio emulator scenario PASS; HIL-38 NOT run (HIL_OPEN).**

* **Port API (`akn_wps_air_port.h`, `port/wps_air_port.c`).** Additive changes only: new
  `akn_wps_air_port_start_single(cfg, pin)` runs one checksum-validated 8-digit PIN through
  the existing bounded M1–M8 engine and scanner backoff/lockout policy (PIN wiped on stop/
  close/terminal); `akn_wps_air_port_status_t` adds live `stage` (auth/assoc/EAP/M1–M8),
  `last_outcome`/`last_reason`, `candidate_index`, `first_half`, `consecutive_failures`,
  `lockout_count` and `retry_after_ms`. Pure AKN-0027/0028 engine semantics are unchanged.
  Link-time collisions with ESP-IDF `wpa_supplicant` globals were removed by renaming our
  symbols (`wps_pin_checksum` → `akn_wps_pin_checksum`; `wps_kdf`, `wps_derive_keys`,
  `wps_derive_psk` → `akn_wps_*`), verified inside the production and radio-image links.
* **App (`apps/app_wps`).** `id="wps"`, title `WPS: PIN`, WiFi category last row (6th; 33
  apps total); `wps_store.c` writes `captures/wps_result_NNNN.txt` (`akn-wps-result 1`) after
  a separate confirmation with plain-text warning, atomic write + read-back, index scan
  0001–9999 and sanitization; `wps_tick.c` publishes 20 ms UI ticks while running. Flow:
  warning (`authorised lab only`, `3 wrong PINs can lock WPS`, `PIN/PSK are not logged`,
  `owned AP only; 5 s/attempt`, split/single) → survey WPS target list (WPS vendor IE,
  channel 1–14) or `Manual BSSID/channel` (`No WPS APs - run Survey first` when empty;
  17-char BSSID editor + channel 1–14) → mode (`Split PIN scan` 10,000+1,000 with masked
  `first half found`; `Single PIN` checksum-validated editor) → `Start WPS PIN?` confirmation
  naming SSID/channel/BSSID/mode bounds and `owned/authorised AP only` → running screen
  (live stage, attempts, split `first n/10000`/`second m/1000`, `fails f/3`,
  `lockouts l/3`, masked PIN, `retry after X s`, `BACK stops now`, `PIN/PSK not logged`) →
  BACK/port stop closes radio immediately → result DONE (PIN/SSID/PSK only here) / LOCKED
  (router WPS locked vs max lockouts) / NACK / TIMEOUT / EXHAUSTED / STOPPED / ERROR with
  retry countdown where applicable → `Save WPS result?` dialog (`PIN/SSID/PSK in plain text`,
  `authorised test only`, `keep this file private`) → saved path. `WPS port unavailable`
  alert when open fails. Console logs carry state/count/mode/channel only; no PIN/PSK/SSID/
  BSSID are logged (asserted by UI tests and scenario forbid list).
* **Host tests.** `test/host/test_ui_wps.c` (11 Unity cases: warning/target/exit, split
  success + save + log hygiene, single checksum/success/save, NACK/LOCKED/TIMEOUT/ERROR,
  split backoff + stop, manual target, invalid manual BSSID, port unavailable, storage save
  error, exit while running closes radio, store name parser) and
  `test/host/test_ui_narrow_wps.c` (3 cases, 240×240 pixel assertions: setup→single→DONE→
  save→saved, split half/progress/backoff, manual BSSID editor→LOCKED) with host fake
  `test/host/port/ui_port_wps_air.c` using the real `wps_pin.c`. `test_ui_narrow_launcher.c`
  updated for `WPS: PIN` and `WiFi (6)`. `ctest`: **189/189 passed** (213 s, exit 0).
* **Emulator seam.** Radio image ninth substitution `akn_wifi_attack`
  (`test/emu/radio_image/components/akn_wifi_attack`: production pure WPS cores and the
  existing `wifi_attack_port.c`/`wifi_ap_port.c`; only `wps_air_port.c` replaced by
  `wps_air_port_fake.c` driven by pokable `emu_wps_scene` via `RADIO_POKE_VARS`). Fake
  evidence lines `emu-wps: open/start/half_found/found/locked/nack/timeout/stop/close/
  unavailable` carry counters/channel only. `check_emu_image.py` allowlist/cap is 9 with
  ADR-0082; `test_check_emu_image.py` 54/54 OK and script unit tests 421 OK (`check.sh`
  31/31). Running `check_emu_image.py --image radio` against the existing build reports only
  the documented pre-existing `SPIFFS_OBJ_NAME_LEN` difference (root `sdkconfig` 64 vs fresh
  image defaults 32; §3.16) — no new component/partition difference.
* **Emulator scenarios.** `test/emu/radio/v2-wps-pin.toml`: warning → empty survey → manual
  target channel 7 → split run (real `wps_pin` attempt 2 HALF_FOUND `0001`, attempt 3 FOUND
  with fake PIN/SSID/PSK) → DONE → save dialog → `saved index=1` → second split run stopped
  by BACK → STOPPED → back to target → exit; expects `emu-wifi`/`emu-wps` open/close parity
  and forbids `00010009`, `LabPsk123456`, `LabAP`, `00:11:22`, `task_wdt`, `app: fault`,
  `Guru`. **Result: `PASS: emu-v2-wps-pin (66 s)`**; modified existing radio scenarios
  `v10-radio-scan`, `v10-radio-detail`, `v10-radio-errors`, `v10-radio-lifecycle`,
  `v10-radio-capture`, `v10-radio-nocard` **6/6 PASS** (navigation updated for the sixth
  WiFi row); `v2-node-link` PASS (106 s), `v2-node-link-ble` PASS (90 s), `v2-node-pmkid`
  PASS (59 s); radio soak `v10-exit-soak` PASS (178 s; passes 2–4 used `OK` instead of
  `BACK` to close the AP detail screen, fixed to `BACK` after adding the extra WiFi-row
  `UP`).
* **Production emulator suite.** Registry baseline updated to `n=33` / `wps`; first WiFi
  menu navigation and V1 smoke TOMLs updated for `WiFi (6)`/WPS row. **Result: production
  30/30 scenarios PASS** — all 30 individually logged `PASS:`; because of the 10-minute
  background command limit they were run in chunks (no single aggregate `30 passed` line
  was printed in this environment).
* **Builds/checks.** Production, kit and emu-radio builds complete with **0 warnings**;
  `scripts/check.sh` **31/31**. Host toolchain note: this environment has no `cmake` on the
  host PATH (`scripts/test_host.sh` fails with `cmake: command not found`), so the suite was
  configured/built/run inside the pinned IDF container with gcc; gcc emitted pre-existing
  sign-conversion/format-truncation/stringop-truncation warnings in existing files
  (`gfx_draw.c`, `fake_lab.c`, `test_crypto_core.c`), so those three were set to non-error
  for the gcc host run only (no repository `-Wno-*` added). `scripts/fmt.sh --check` could
  not be verified (no clang-format on host; container formatter version differs from the
  repo baseline and reports pre-existing files); files follow the 4-space/100-column style.
* **HIL.** **HIL-38 not run** — no physical AP/hardware in this environment. Updated HIL-38
  requires an owned AP with WPS PIN enabled, 3-error/lockout observation and timing, NACK +
  retry countdown, split/`first half found`, immediate BACK stop/radio release, DONE
  PIN/SSID/PSK matching the AP PSK, save confirmation + exported file check, console log
  capture free of secrets, and deletion of the result file after the test.
* **Docs.** `docs/wps-format.md` (UI flow + `akn-wps-result 1` record + port additions),
  `SECURITY_SCOPE` §3.1/§4.5/§7 (result file plain-text warning), `HIL_CHECKLIST` HIL-08/
  HIL-38, `V1_USER_GUIDE` §1/§2/§15/§16/§17, `V1_PLAN`, `README`, `ARCHITECTURE` §6.9b/§10,
  `TASKS` AKN-0034, `DECISIONS` ADR-0082.

---

### 3.29 Emulator image packages repair — all packages, soaks and power scenes (AKN-0035)

**Status: EMU_VERIFIED + HOST_VERIFIED — all image packages, production, soaks and power
scenes PASS; one real firmware regression fixed; no HIL in scope.**

**Per-image results (all on rebuilt images).**

| Image / package | Scenarios | Result | Evidence |
| --- | --- | --- | --- |
| production (`scripts/test_emu.sh`) | 30 | **30/30 PASS** | two chunks, each `Emulator scenarios: 15 passed, 0 failed.`; production boot heap 212 952 B, `int_min` 212 800 B |
| storage (`--image storage`) | 41 | **41/41 PASS** | three shards `13 passed, 0 failed` + `14 passed, 0 failed` + `14 passed, 0 failed` |
| radio (`--image radio`) | 16 | **16/16 PASS** | all 16 scenarios individually `PASS:` (includes `v2-wps-pin`, `v2-node-*`, `v10-*`, `v11-*`); the radio image substitutes `wps_air_port.c` with its fake, so the PSRAM port change does not alter that binary |
| lf (`--image lf`) | 8 | **8/8 PASS** | two shards `4 passed, 0 failed.` each (v1-smoke-lf 35 s, line-low 28 s, module 52 s, onewire 65 s; open-fails 55 s, pulled 52 s, read 81 s, save 67 s) |
| usb (`--image usb`) | 8 | **8/8 PASS** | hid-run 50 s, hid-refused 116 s, hid-suspend 47 s, hid-unplug 50 s, usb-boot 20 s, hid-abort 49 s, hid-nocard 31 s, power-hold 350 s |
| fwupdate (`--image fwupdate`) | 2 | **2/2 PASS** | v15-fw-refused 87 s, v15-fw-apply 97 s; lowest `int_min` 200 580 / 200 524 B (≥ 200 000 B) |
| soak (`test/emu/soak/`) | 13 | **13/13 PASS** | v01 492 s, v02 438 s, v03 450 s, v04 407 s, v05 366 s, v06 393 s, v07 1159 s, v10 301 s, v10-exit 272 s, v11-lf 173 s, v12-hid 369 s, v13-power 1716 s, v15-fw 379 s |
| power (`test/emu/power/`) | 3 | **3/3 PASS** | v13-power-dim 267 s, v13-power-idle 457 s, v13-power-setting 671 s |

**Root causes and fixes (ADR-0083).**

1. **Real firmware regression — WPS port internal `.bss` below the 200 000 B floor.**
   AKN-0034 added zero-init WPS port statics `s_rx_stage` (1 026 B) and `s_air` (2 712 B)
   in `components/akn_wifi_attack/port/wps_air_port.c`. The fwupdate image's check point
   logged `diag: mem fw-check int=201776 int_min=197160` (below the ADR-0031 floor) and
   `v15-fw-*` failed; production boot also lost headroom. Fix: include `esp_attr.h` and mark
   both statics `EXT_RAM_BSS_ATTR` (PSRAM `.bss`; task-context only, zero-init, never
   DMA/IRAM), consistent with ADR-0080. Verified: `v15-fw-apply` `int_min=200524`,
   `v15-fw-refused` `int_min=200580`, `soak/v15-soak` passes with `fw-open int=210268` in
   all boots; production `diag: heap=212952`, `diag: mem boot int=212916 int_min=212800`.
   No host test can observe ESP-IDF section placement; the emulator `int_min` gates are
   the regression guard.
2. **fwupdate test seed capacity (test-only).** AKN-0034 grew the fwupdate image binary to
   2 067 504 B. `stage.py` seeding `good.bin` + `badhash.bin` + `other.bin` overflowed the
   unchanged 4 MB `fwstage` FAT (`NoFreeClusterException`; two full copies of the grown
   image plus the 64 KB wrong-project file exceeded the partition before FAT overhead). Fix: `stage.py` seeds only `good.bin` and removes
   stale `badhash.bin`/`other.bin` from the seed directory; `usb_msc_fake.c` keeps the
   `emu_fw_file` seam (0 good / 1 badhash / 2 other / 3 nothing) and derives the two
   refused variants in place from `good.bin` (one-sector last-byte flip for SHA mismatch;
   32-byte NUL-padded `another-project` at app-descriptor project offset 80 for wrong
   project). Production partition table and `check_emu_image.py --image fwupdate` contract
   are untouched. Both fwupdate scenarios and the fwupdate soak pass.
3. **USB-HID stale baseline (no firmware defect).** The seed `hello.txt` is 4 lines /
   23 keys (22 characters + Enter), 460 ms estimated, 46 reports, run done at 450 ms, both
   sides hash `0xb8a088d0`. Three TOMLs still expected old 25-key / 500 ms / 50 reports /
   490 ms / `0xeb8e85c5` values; corrected in `test/emu/usb/v12-hid-run.toml`,
   `v12-hid-refused.toml`, `test/emu/soak/v12-soak.toml` and `docs/measurements.md`. The
   `usb/v12-hid-run` both-sides hash check and `soak/v12-soak` pass.
4. **Stale soak navigation/timing after UI growth (no firmware defect).**
   * `v03-soak` used the pre-AKN-0015 IR menu; rewritten for the current profile manager
     (Learn / Save last / Save as / Browse saved, eight protocol replays, save ir_0001 /
     ir_0002, then App Test IR self-test, Storage write test, Settings), and its bare
     `timeout` forbid was narrowed because ESP-IDF RMT legitimately logs `flush timeout`.
   * `v10-soak` gained the sixth WiFi row (`WPS: PIN`) from AKN-0034; added one more UP so
     the first cycle selects `WiFi: Survey`.
   * `v04-soak`: current NFC writes `nfc: write ok 6 pages` (not 7), the Classic 1K tag has
     no enabled action row, the flow saves two dumps in widened tag windows, and post-NFC
     navigation now returns through the root to Infrared and Storage; expectations follow
     the real log order.
   * `v05-soak`: `OK at 1250 hold 60` overlapped `DOWN at 1300`, so the quick OK moved the
     selection to HID Keyboard; moved DOWN to 1400 ms.
   * `v07-soak`: after the app grew to ~2.06 MB the self-test automated checks finish at
     ~7.5 s (the passing `storage/v07-selftest` already starts its walk at 9.7 s), so the
     old 6.8 s walk keys landed before `walk start`, the Buttons check consumed later keys,
     export was missed and the run derailed. Shifted all presses after `Run all` (and all
     non-boot pokes and `end_ms`) by +2900 ms so the walk starts at 9.7 s while preserving
     the contention/short/wire/PWM alignment. The module poll is 1 s and needs two identical
     reads; the shifted phase made the slot-0 withdrawal land after the old close-alert key,
     so the slot-0 poke moved to 34 100 ms (just after pin 40 is armed at ~34 000 ms) and
     the close-alert/leave-GPIO/I2C keys moved +500 ms (SPI timing and next poke unchanged);
     pass 2 keeps its +61 690 ms key / +61 450 ms poke offsets plus an extra +2 900 ms on
     its walk/body keys (indices 161-306), pokes 19-34 and `end_ms` (138 660 ms) so its
     run-all at 67 190 ms to walk at 74 290 ms keeps the same ~7.1 s check gap. The UART
     text-scene pokes moved after monitor open (62 020 / 126 610 ms): the monitor opens the
     driver then clears its ring, so a scene already active at open could lose its first
     byte (1 299 B, CRC `0x8dbfe7b7` vs the expected 1 300 B, `0x26ff6cd1`). The full
     two-pass soak, including both `selftest: export report_000N.txt` lines, `Pin withdrawn`
     ordering and root heap delta ≤ 1 kB, passes.
5. **Harness.** `scripts/test_emu.py`, `scripts/test_emu.sh` and `scripts/emu_shards.py`
   required no change; the existing parser, gates and shard helper were used as-is.

**Other verification.**

* Host tests (Docker `akn-host-tools:latest`, `scripts/test_host.sh`): `100% tests passed,
  0 tests failed out of 189` in 56.31 s.
* `scripts/check.sh`: `31 passed, 0 failed` (421 script unit tests, exit 0).
* Builds (`scripts/build.sh --docker`, `--kit`, `--emu-storage`, `--emu-radio`, `--emu-lf`,
  `--emu-usb`, `--emu-fwupdate`): complete with **0 warnings** (`-Werror`).
* `scripts/fmt.sh --check`: **not verifiable** on this host (no `clang-format` on PATH; the
  container formatter version differs from repo baseline and reports pre-existing files);
  changed files follow 4-space/100-column style and `git diff --check` is clean.
* `python3 scripts/check_emu_image.py --image <name>` still reports only the documented
  pre-existing `SPIFFS_OBJ_NAME_LEN` sdkconfig difference (root `sdkconfig` 64 vs fresh
  image defaults 32; §3.16, §3.28), with no new component or partition drift.
* `docs/TESTING.md` does not exist in this repository; the emulator commands and baselines
  were updated in `docs/DEVELOPMENT.md` (§7, §10) and `docs/measurements.md`; ADR-0083
  records the decisions. No HIL was in scope and no hardware was used.


---

### 3.30 V2.4 — C3 optional RC522 NFC read + IR capture/transmit over protocol v3 (AKN-0036)

**Status: HOST_VERIFIED + NODE BUILD + EMU_VERIFIED (radio scenario); HIL-39 NFC/IR steps
written, not run. No new hardware purchased; spare owned RC522/IR parts only.**

**What changed.**

* Protocol v3 (`components/akn_node_proto`): `NODE_PROTO_VERSION = 0x03`; types 1..12 stay
  wire v1, 13..20 stay v2, new types 21..25 (`NFC_REQ`, `NFC_RESULT`, `IR_CAPTURE_REQ`,
  `IR_CAPTURE_RESULT`, `IR_SEND_REQ`) carry v3. Strict bounds: NFC timeout 1..5 s, UID ≤10,
  record 6..16 bytes, chunks 1..4, type 0..9; IR capture 2..10 s, flags bits 0..1,
  addr/cmd bits ≤16 and fit, raw_count ≤256, line ≤64 printable ASCII; IR send protocol 1..7,
  toggle flag, protocol bit widths, repeats 1..3. No-tag record validation; version 0/4 and
  unknown type 26 refused.
* C3 node firmware: `node_nfc.c` (only SPI/GPIO caller; pure `rc522.c` + `nfc_ident.c`,
  SPI2 4 MHz, lazy open, field off after each read, read-only UID/ATQA/SAK/type), `node_ir.c`
  (only RMT caller; pure `akn_ir` codecs/symbols/tx guard, lazy RX/TX channels, 2..10 s
  capture, NEC/NECX/RC5/RC6/SIRC decode or RAW count, 1..3-frame transmit),
  `node/include/node_pins.h` (single pin source), `node_cmd.c` integration with bounded
  `ERROR(INVALID_ARG)`/`ERROR(RADIO)`/`ERROR(BUSY)` and boot-time state reset only (no
  SPI/RMT/GPIO init at boot), node CMake shared pure sources/requires, `sdkconfig.defaults`
  SPI/RMT notes. Concurrency decision: NFC/IR serialised with radio commands (`ERROR(BUSY)`)
  because the single command loop would starve radio ticks — documented in node-protocol §3/§5
  and V2_PLAN §9.
* Policy: `check_node_policy.py` pins SPI bus/device + GPIO calls (and `driver/spi_master.h`/
  `driver/gpio.h`) to `node_nfc.c` and RMT calls (`driver/rmt_*.h`) to `node_ir.c`, requires
  the pure RC522/IR calls and sources in the CMake, requires `node_pins.h`, and keeps the
  radio/NimBLE rules (no `esp_wifi`/`esp_now`/`ble_gap` in the new files). Unit tests grow to
  33 (all green).
* Main side: `components/akn_node_link` adds `NFC` (strict ordered chunks, ≤1 record, no-tag
  `DONE_OK`), `IR_CAPTURE` and `IR_SEND` states + validation + error mapping; `apps/app_node`
  command menu (11 rows) adds **NFC read**, **IR capture**, **IR send** (repeats 1..3,
  confirmation with `authorised lab only`/`own devices only`, BUSY result). UID and IR
  address/command are screen-only, never logged.
* Emulator: radio fake seam answers NFC/IR (NFC NTAG215 record, NEC 0x10/0x12 raw 68, first IR
  send ACK, second BUSY); new `test/emu/radio/v2-node-nfc-ir.toml`; `v2-node-pmkid.toml`
  navigation updated for the 3 new menu rows.
* Docs: `node-protocol.md` v3 layouts/limits/busy decision, `HARDWARE.md` §4.1 wiring +
  pin table + unusable pins + 3.3 V/BC337/100–330 Ω/common GND notes, `V2_PLAN.md` §9 + V2.4
  row + honest limits (RC522 read-only, IR range/calibration, tight C3 pin budget),
  `SECURITY_SCOPE.md` (UID/code never logged; NFC/IR serialised), `HIL_CHECKLIST.md` HIL-39
  NFC/IR steps (not run), `ARCHITECTURE.md`, `README.md`, ADR-0084, `TASKS.md` AKN-0036.

**Verification (this environment).**

* Host (Docker `akn-host-tools:latest`, `scripts/test_host.sh`): `100% tests passed, 0 tests
  failed out of 189` (54.19 s). New/changed host tests: `test_node_proto.c` (NFC/IR round-
  trips, chunk/truncation/bounds, v3 compatibility), `test_node_link.c` (NFC chunk assembly/
  no-tag/errors/timeout/BUSY, IR capture/send/ACK/BUSY/ERROR/timeout, stop), `test_ui_node.c`
  and `test_ui_narrow_node.c` (NFC read, IR capture, IR send setup/confirm/result/BUSY/no
  code, no UID/address/command in logs, 240×240 pixel assertions).
* `scripts/check.sh`: `31 passed, 0 failed` (429 script unit tests; node policy OK).
* Builds: `scripts/build_node.sh --docker` (ESP32-C3) complete, 0 warnings, `node/build/akn-node.bin`
  built; `scripts/build.sh --docker`, `--kit`, `--emu-radio` complete, 0 warnings (`-Werror`).
* Emulator radio image: `v2-node-nfc-ir` **PASS** (82 s); regressions `v2-node-link` **PASS**
  (79 s), `v2-node-pmkid` **PASS** (51 s), `v2-node-link-ble` **PASS** (71 s).
* Emulator production image: **30/30 PASS** in 6 sequential batches (4+5+6+5+5+5 scenarios;
  `v1-smoke-core` 326 s, `v02-no-card` 90 s, `v07-selftest-prod` 84 s, rest 10–77 s). No
  production scenario touches Node: Link; all pass unchanged on the rebuilt image.
* `scripts/fmt.sh --check`: **not verifiable** on this host (no clang-format; container
  version differs from repo baseline — pre-existing). Changed files follow 4-space /
  100-column style.
* **HIL:** **HIL-39 NFC/IR steps not run** — no physical C3/RC522/IR hardware in this
  environment. Wiring (HARDWARE §4.1), owned tag UID/ATQA/SAK/type comparison, owned remote
  capture/replay 1–3 repeats, RC522 read-only, BUSY both directions and serial-log absence of
  UID/code remain to be checked on the bench. RC522 read-only/no emulation and IR range/
  calibration are documented honest limits, not claimed verified.

---

### 3.31 Web UI core — pure HTTP/1.1 core, bounded server loop, lwIP TCP port, softAP, login/CSRF/lockout and minimal dashboard (AKN-0037, ADR-0085)

**Status: HOST_VERIFIED + UI/narrow UI + BUILD + production emulator 30/30 PASS; HIL-40
written, not run (HIL_OPEN).**

**What changed.**

* **Pure HTTP core (`components/akn_webui/web_http_core.c/h`).** Bounded `HTTP/1.1`
  request parser (request line + `GET`/`POST`/other, target ≤512, percent path decode,
  query string, ≤16 headers, header block ≤8 KB, total ≤8 KB, body ≤1 KB, duplicate/
  conflicting `Content-Length` and `Transfer-Encoding` rejected; malformed → 400, header
  overflow/too many headers → 431, body/total overflow → 413, incomplete → wait until the
  deadline). Fixed route table `GET /`, `GET /login`, `POST /login` with 404/405 (`Allow`).
  Query and form decoding (`+` → space, `%XX`), cookie lookup, HTML and JSON escaping.
  Auth: anonymous `akncsrf` cookie + hidden `_csrf` required on `POST /login` (403 without
  counting), constant-time password/token compare, 128-bit hex `aknweb` session cookie
  (`HttpOnly; SameSite=Strict`), 5 consecutive wrong passwords → 60 s lockout (`429` +
  `Retry-After`, seconds remaining; lock expiry resets the counter). Response builder always
  emits `Cache-Control: no-store`, `X-Content-Type-Options: nosniff`, `X-Frame-Options:
  DENY`, `Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'`, plus
  `Content-Type`/`Content-Length`/`Connection: close` and optional `Set-Cookie`/`Location`/
  `Retry-After`/`Allow`. English login page, dashboard cards (Firmware, Commit, Uptime, Free
  heap, Board, Node `—`), 404/405/error pages with `authorised lab only — local network`;
  dynamic values HTML-escaped; password/cookie/token never echoed or logged.
* **Pure server loop (`web_server_core.c/h`).** Net-ops table (accept/recv/send/close/
  wait/now) with 4 client slots, 8 s per-connection deadline, 8 KB request buffer per slot,
  shared response buffer, status provider; no socket/ESP-IDF call. Host-tested over an
  in-memory bidirectional fake network (test writes request bytes, reads response bytes):
  complete request, fragmented request across steps, 8 s timeout closing a partial request,
  4-client cap with 5th pending until a slot frees, peer close/`close_all`, and an
  end-to-end GET `/login` → CSRF cookie/form → bad-CSRF 403 → POST login → session cookie →
  GET `/` dashboard with status cards and no password in the response.
* **Port (`components/akn_webui/port/webui_port.c`).** The only Web UI file that starts
  the softAP, configures the AP netif or calls lwIP BSD sockets. `akn_webui_open()`:
  allocates 4 × 8 KB request buffers + 4 KB response buffer (PSRAM first, internal
  fallback), loads or generates the 8-char unambiguous passphrase (`ABCDEFGHJKLMNPQRSTUVWXYZ23456789`)
  in NVS namespace `akn_webui` key `ap_pass` (RAM fallback), starts `WIFI_MODE_AP`
  WPA2-PSK softAP `AKN-ONE` ch 6 max 4 stations on the default AP netif (192.168.4.1/24
  with ESP-IDF's default DHCP server; no DNS redirect), listens on TCP/80, runs one server
  task (8192 B stack, core 0, 50 ms poll) with non-blocking accepts/recv and an 8 s send
  deadline. Logs only `open ssid=… ap=…`, request count/status and `closed` — never the
  password, cookies or tokens. `akn_webui_close()` stops the task, closes sockets, stops/
  deinits Wi-Fi, destroys the AP netif and frees buffers; nothing starts at boot.
* **App (`apps/app_webui`).** `id="webui"`, title `Web: UI`, Network 5th (priority
  `nettool, arpspoof, dnsdhcp, webui, node`; 34 apps total), `caps_required = 0`. Warning
  (`authorised lab only`, `Web UI owns the Wi-Fi radio while open`, `other Wi-Fi off`,
  `local network only`); OK calls `akn_wifi_stop()` then opens the port; running screen
  shows `AP up: AKN-ONE`, the password in large mono16 unmasked text, `http://192.168.4.1`,
  `clients N`, `last <code> <age>s`/`last none`, `BACK stops`, footer `single radio: AP only`
  / `local network only`; 500 ms tick refresh; BACK/OK stops server/tick and returns to the
  warning screen; app exit closes everything; open failure shows safe `Web UI unavailable`
  (`Wi-Fi radio not available`, `emulator/no radio: safe`, `BACK exits`). No password in
  logs (asserted in UI tests).
* **Radio policy / layers.** `scripts/check_radio_policy.py`: `WEBUI_CALLS` allowlist
  (Wi-Fi AP + AP netif calls) pinned to `components/akn_webui/port/webui_port.c` with
  `WIFI_MODE_AP`; pure-core check rejects ESP/lwIP/NVS headers, radio calls and socket API
  calls; socket primitives (`socket/bind/listen/setsockopt/getsockopt/recvfrom/sendto`) are
  allowed only in the net-toolkit port, the evil-twin AP port and the Web UI port; fixed
  the comment/string stripper regex for C character literals (`'\0'`). `check_layers.py`
  classifies `akn_webui` L3. Unit tests: radio policy 41 tests and layer tests updated
  (434 script tests total, OK).
* **Emulator research.** esp-emu 1.5 has `user-net` (`host::net_user`, hint
  `net=192.168.4.0/24`), but the repo harness does not pass `--net` or bridge host TCP to
  the emulated softAP/lwIP; host tests with the fake net stand in for AKN-0037 and an
  emulator scenario is deferred to AKN-0038 if the harness gains a host-net bridge (recorded
  in `docs/webui.md`). Offline production TOMLs updated for `Network (5)`, registry `n=34`
  and Node row index 4 (radio node TOMLs updated too).

**Verification (this environment).**

* Host (Docker `akn-host-tools:latest`, `scripts/test_host.sh`): `100% tests passed, 0 tests
  failed out of 193` (`ctest` 193; new suites: `akn_web_http_core_tests` 13,
  `akn_web_server_core_tests` 6, `akn_ui_webui_tests` 5, `akn_ui_narrow_webui_tests` 3,
  updated `test_app_catalog`/`test_ui_narrow_launcher` for `Web: UI`/`Network (5)`/34 apps).
* `scripts/check.sh`: `31 passed, 0 failed`; script unit tests `Ran 434 tests ... OK`.
* Builds: `idf.py build merge-bin` (production), kit defaults (`build/kit`), and
  `test/emu/radio_image` (`build/emu-radio`) all complete with **0 warnings** (`-Werror`).
* Production emulator: **30/30 PASS** in 6 batches (5+6+6+6+6+1 scenarios; chunk logs show
  `Emulator scenarios: N passed, 0 failed`; `emu-v1-smoke-core` 337 s, `v07-selftest-prod`
  92 s, `v02-no-card` 76 s, rest 9–88 s). No production scenario opens Web: UI; the menu-row
  / registry baseline updates keep all 30 green.
* Radio image regression after the Network row update: `test_emu.py --image radio`
  `v2-node-pmkid` **PASS** (50 s) with the new `Network (5)` / Node row 4 navigation.
* `scripts/fmt.sh --check`: **not verifiable** on this host (no clang-format; container
  version differs from repo baseline — pre-existing). New files follow 4-space / 100-column
  style.
* **HIL:** **HIL-40 not run** — no physical phone/device radio in this environment. Phone
  join `AKN-ONE` WPA2-PSK, `http://192.168.4.1` → login → dashboard, wrong-password
  ×5/60 s lockout, headers, unmasked password on screen, serial-log secret absence, BACK/app
  exit close and stored-password reuse remain to be checked on the bench.

---

### 3.32 Web UI pages — read-only dashboard with saved survey, records list and whitelisted download, live refresh, logout (AKN-0038, ADR-0086)

**Status: HOST_VERIFIED + BUILD (prod/kit) 0 warnings; UI/narrow UI unchanged and green;
production emulator TOMLs untouched (smoke `v0-boot-and-menu` PASS; full 30/30 not re-run); HIL-40 extended, not run (HIL_OPEN).**

**What changed.**

* **Pure HTTP core (`components/akn_webui/web_http_core.c/h`).** New fixed routes
  `GET /files`, `GET /file?name=…`, `GET /api/status`, `GET /app.js`, `POST /logout` with
  per-path `Allow` on 405 and the same security headers. Response CSP is now
  `default-src 'none'; style-src 'unsafe-inline'; script-src 'self'; connect-src 'self'`;
  responses include `Content-Disposition` when requested. Pages render into the caller's
  response buffer behind a 768-byte header reserve (no large stack buffers). Query/form
  percent-decoding rejects decoded NUL bytes. `web_file_name_valid()` whitelist:
  `captures/` (`portal_*.txt`, `wps_result_*.txt`, `*.22000`) and `logs/` (`wifi_*.txt`,
  `uart_*.log`), 1–32 chars `[A-Za-z0-9._-]`, no leading dot, no `..`, no `.tmp`, no
  slash/backslash/space/unicode/control; anything else is 404 on `/file` and filtered out
  of `/files`. Download is `application/octet-stream` with `Content-Disposition:
  attachment; filename="…"`, capped at 256 KB without streaming (413 over; 404 missing /
  invalid / non-whitelisted; 503 no storage); file bytes never become HTML and are never
  logged. `POST /logout` requires the session cookie + the session CSRF token rendered in
  the nav form, clears the session and expires `aknweb` (`Max-Age=0`). `/api/status`
  returns JSON `{uptime_s, heap_free, clients, requests, rejects, last_request}` (401 JSON
  without a session). `web_http_services_t` (`status_extra`, `survey`, `list`, `read`)
  lets the core stay ESP/storage/wifi-header-free; `web_survey_t` and
  `web_file_entry_t[64]` live in the context.
* **Target services (`components/akn_webui/port/webui_services.c/h`).** Read-only hooks
  implemented over `akn_diag_snapshot()`, `akn_storage_state()/space()/list()/open/read/
  close()` and the newest `logs/wifi_NNNN.txt` parsed with `wifi_log_parse_line()` into
  SSID/BSSID/channel/RSSI/security label/WPS/PMF rows (source `logs/wifi_0041.txt`,
  non-printable SSID bytes shown as `?`, hidden as `(hidden)`, no beacon audit as
  `unknown`/`n/a`). Kept in its own translation unit so `webui_port.c` keeps its
  `esp_wifi.h` include without clashing on `wifi_band_t` with `survey.h`. Bounded read
  detects over-limit files (`WEB_STORE_TOO_LARGE`); `akn_storage` API accepts only names in
  fixed directories, so no path/symlink can leave them.
* **Port (`components/akn_webui/port/webui_port.c`).** Response buffer raised to
  `WEB_HTTP_MAX_RESPONSE` (256 KB + header reserve; PSRAM first, internal fallback);
  `fill_status()` reports associated clients and merges the diagnostics/storage summary;
  `web_http_set_services()` installs `webui_services_get()`. Task stack stays 8 KB; no
  new radio or socket call (radio policy unchanged: 11 webui softAP/netif calls pinned to
  `webui_port.c`). `apps/app_webui` screens are unchanged.
* **Dashboard / files / JS.** Dashboard: Firmware, Commit, Uptime, Free heap, Board,
  Clients, Node `—` (+ honest helper-node note), Last request, Storage (state + free/total
  KB when mounted); System cards (CPU load, Heap min, Tasks, FPS) only when
  `akn_diag_snapshot()` succeeds; Last survey table or `No survey data — run WiFi: Survey
  on the device` with the read-only/single-radio note; nav (Status, Files, Sign out
  form); `/app.js` `defer` + `<noscript>` 5 s meta refresh. `/app.js` polls `/api/status`
  every 4 s and updates Uptime/Free heap/Clients/Last request with `textContent` only;
  no external origin. `/files` lists dir/name link/size, marks entries over 256 KB, and
  shows honest `Storage unavailable` / `No saved capture or log files` messages.
* **Layers/policy.** `scripts/check_layers.py` allowlists `akn_webui` → `akn_storage`,
  `akn_wifi`, `akn_diag` (documented sideways L3 edges for the read-only hooks).
  `scripts/check_radio_policy.py` passes unchanged; pure webui cores stay free of
  ESP/lwIP/NVS headers, radio calls and socket calls. New ADR-0086; docs updated
  (`docs/webui.md`, SECURITY_SCOPE, HIL-40, README, ROADMAP, ARCHITECTURE).
* **Emulator.** The app's screens and menu are unchanged and the Web UI TOMLs were not
  touched; `scripts/test_emu.py` still lacks a host-net bridge for esp-emu `user-net`, so
  no Web UI emulator scenario exists (documented in `docs/webui.md`). Production emulator
  baseline remains 30/30 (see verification below).

**Verification (this environment).**

* Host (Docker `akn-host-tools:latest`, `scripts/test_host.sh`): `100% tests passed, 0
  tests failed out of 193`; `akn_web_http_core_tests` now 17 tests (added whitelist,
  `/files` + `/file` download/404/413/503, survey/CSP/JS cards, `/api/status` JSON + logout)
  and `akn_web_server_core_tests` 6 (end-to-end extended login → dashboard → `/files` →
  `/file` → traversal 404 → logout); UI/narrow UI unchanged green.
* `scripts/check.sh`: `31 passed, 0 failed`; script unit tests `Ran 434 tests ... OK`
  (layer allowlist included).
* Builds: `scripts/build.sh --docker` (production) and `--docker --kit` complete with
  **0 warnings** (`-Werror`), including `webui_port.c` + `webui_services.c`.
* Production emulator: no TOML/menu/registry change; the full 30/30 suite was **not re-run** in this session. Smoke scenario `test/emu/v0-boot-and-menu.toml` **PASS** (26 s, `diag: heap=201208 (>= 200000)`), confirming the rebuilt production image boots and the menu/registry baseline is intact.
* **HIL:** HIL-40 extended with the AKN-0038 phone steps (login → dashboard survey card →
  Files → download → wrong-path 404 → sign-out/401, live refresh, read-only check) and
  **not run** — no physical phone/device radio in this environment.

---

### 3.33 Serial CLI — read-only USB-Serial/JTAG line CLI + shared record helpers (AKN-0039, ADR-0087)

**Status: HOST_VERIFIED + BUILD (prod/kit) 0 warnings; production emulator smoke 5 scenarios
PASS (TOMLs/menu untouched; full 30/30 not re-run); HIL-41 written, not run (HIL_OPEN).**

**What changed.**

* **New pure CLI core (`components/akn_cli/cli_core.c/h`).** ESP-IDF-free, host-tested:
  line buffer ≤256 B (255-char input, CR/LF submit, backspace `0x08`/`0x7F`, Ctrl-U `0x15`
  clear, >255-char line refused with `line too long` without running); tokenizer (spaces/
  tabs, single/double quotes, empty quoted token, ≤16 tokens, unterminated quote error);
  fixed 11-command table (`help`, `info`, `status`, `ls [dir]`, `cat <file>`, `survey`,
  `selftest`, `version`, `uptime`, `echo <text>`, `reboot confirm`) with argument rules and
  exact `unknown command '<x>' — type help`; bounded line-framed writer (frames ≤256 bytes,
  binary-safe, never splits a valid UTF-8 sequence); `cli_io_step()` poll step over a
  read/write ops table; `cli_services_t` hooks. All commands are read-only; `reboot` acts
  only on the exact two-token `reboot confirm` (otherwise prints the confirmation hint).
  `ls`/`cat` use the shared whitelist; `cat` streams at most 4096 bytes (`file too large
  (N bytes > 4096)` with no content emitted over the limit; raw content never logged).
  `survey` prints SSID/BSSID/CH/RSSI/SEC/WPS/PMF rows or `no survey data`; `selftest`
  reports registered rows read-only (never runs a check).
* **Shared pure record helpers (`components/akn_records`).** Extracted from the Web UI
  (ADR-0087): `record_names.c` is the single whitelist (`captures/`: `portal_*.txt`,
  `wps_result_*.txt`, `*.22000`; `logs/`: `wifi_*.txt`, `uart_*.log`; 1–32 chars
  `[A-Za-z0-9._-]`, no leading dot, no `..`, no `.tmp`); `record_survey.c` is the bounded
  saved-survey parser (64 KB, ≤32 APs, caller-owned scratch) over `akn_wifi`'s pure
  `wifi_log_parse_line`/survey/security parsers. `web_http_core.c`'s
  `web_file_name_valid()` now delegates to `akn_record_name_valid()` and
  `webui_services.c` calls `akn_record_survey_read()`; Web UI behavior/tests unchanged
  (whitelist/survey tests still green). `webui_services.c`'s survey scratch moved to PSRAM
  BSS.
* **Target port (`components/akn_cli/port/cli_port.c`, `cli_services.c`).** The only
  `usb_serial_jtag_*` caller: IDF 6.1 `esp_driver_usb_serial_jtag` (128 B RX / 512 B TX),
  boot-automatic task `akn_cli` (4096 B stack, prio 2, core 0, 128-byte reads with 50 ms
  timeout, delay guard on idle `0` reads), response written back to the same port. Console
  logs stay on UART0 (`CONFIG_ESP_CONSOLE_UART_DEFAULT`, secondary none). Services hooks:
  `esp_app_get_description()` version/commit/build, `akn_board_name()`, diag snapshot
  uptime/heap/heap_min (fallbacks), `esp_reset_reason()` name, `akn_storage_state/space`,
  newest `logs/wifi_NNNN.txt` via shared parser, `akn_selftest_results`, `akn_storage_list`,
  two-pass streamed `read` (size counted before any emit), `esp_restart()`. Large CLI state
  and survey scratch use `EXT_RAM_BSS_ATTR` (PSRAM) to keep the 200 kB internal-RAM floor.
  `main` calls `akn_cli_start()` last in `app_main` (non-boot-critical).
* **Policy/layers.** `scripts/check_layers.py`: `akn_cli` and `akn_records` classified L3,
  sideways edges `akn_records → akn_wifi`, `akn_webui → akn_records`, `akn_cli →
  akn_records/storage/wifi/diag`. `scripts/check_radio_policy.py`: all
  `usb_serial_jtag_*` calls pinned to `cli_port.c`, pure CLI core checked for ESP-IDF
  headers/radio calls, CLI port file required; unit tests extended (52 policy/layer tests).

**Verification (this environment).**

* Host (Docker `akn-host-tools:latest`, `scripts/test_host.sh`): `100% tests passed, 0
  tests failed out of 195`; new `akn_cli_core_tests` 16 tests (line editing/chunked feed,
  tokenizer/echo quotes/errors, argument rules, `ls` root/dirs + unavailable, `cat`
  whitelist/traversal/missing, 4096-byte boundary, binary/NUL + UTF-8-safe framing, survey
  table/no data, selftest, reboot confirm, too-long line, fake-I/O `cli_io_step` with
  split input and partial writes) and `akn_record_core_tests` 7 tests (whitelist +
  chunked survey parse/malformed/limit/read error); Web UI core/server/UI tests unchanged
  green.
* `scripts/check.sh`: `31 passed, 0 failed`; script unit tests `Ran 437 tests ... OK`.
* Builds: `scripts/build.sh --docker` (production) and `--docker --kit` complete with
  **0 warnings** (`-Werror`), including `cli_port.c`, `cli_services.c` and `akn_records`.
* Production emulator (rebuilt image, TOMLs/menu/registry untouched): `test/emu/v0-boot.toml`
  **PASS** (9 s; boot heap `212584`, `mem boot` `212432` ≥ 200000), `v0-boot-and-menu`
  **PASS** (16 s), `v01-diag` **PASS** (25 s), `v12-hid-prod` **PASS** (35 s; lowest
  `int_min` `203756` ≥ 200000), `v02-storage-boot` **PASS** (94 s). The boot log shows
  `cli: serial cli ready (usb-serial/jtag, read-only, line<=255)`, so the USB-Serial/JTAG
  driver installs and the CLI task starts under esp-emu; **the emulator harness has no
  host pipe to the emulated USB-Serial/JTAG serial endpoint**, so an emulator scenario
  cannot type commands or read CLI output (documented in `docs/cli.md`). The full 30/30
  suite was **not re-run** in this session; no TOML or app/menu baseline changed.
* `scripts/fmt.sh --check`: **not verifiable** on this host (no clang-format; container
  version differs from repo baseline — pre-existing). New files follow 4-space /
  100-column style.
* **HIL:** **HIL-41 not run** — no physical USB-Serial/JTAG port/PC terminal in this
  environment. USB-port `help/info/status/survey/ls/cat` verification, wrong-file/traversal
  errors, >4096-byte `cat`, line editing, `reboot confirm` and UART log cleanliness remain
  to be checked on the bench.


### 3.34 ESP-NOW link fix on real hardware — unicast replies and radio power save (AKN-0040, ADR-0088)

Real two-board bring-up (S3 + C3 Super Mini) 2026-12-19. Symptom: S3 `Node: Link → Discover`
showed `No nodes yet`; S3 serial log showed `node link open ch=1` and `discover done
count=0 result=ok`; C3 serial (temporary debug console) showed `rx frame len=15` for the
broadcast PING and `esp_now_send` accepted the PONG, but the S3's ESP-NOW receive callback
never fired. Unicast test frames from the C3 *were* delivered to the S3 (`rx debug len=19`
every 2 s) once both sides called `esp_wifi_set_ps(WIFI_PS_NONE)`; before that the S3 radio
was asleep between wakes (frames arrived only every ~16 s). Setting
`CONFIG_ESP_WIFI_STA_DISCONNECTED_PM_ENABLE=n` made the unassociated S3 deaf — reverted to `y`.

Fix: node replies are sent unicast to the request sender's MAC (`info->src_addr` →
`node_cmd_set_reply_peer` → `node_espnow_send_to`); `WIFI_PS_NONE` kept on both sides.
Observed after fix: `Node: Link → Discover` lists the node, `Ping` succeeds. HIL-39 is
partially passed (Discover + Ping); Status/Scan/Deauth/Beacon/BLE/PMKID/NFC/IR remain.
Protocol unchanged. Host tests, `scripts/check.sh`, and prod/kit/node builds re-run green.
