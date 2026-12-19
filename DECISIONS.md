# DECISIONS — Architecture Decision Records

## STATUS NOTE

This file is a historical decision log, not a current requirements document. ADRs that
conflict with the AKN ONE V1 attack-oriented direction and are marked
`SUPERSEDED for AKN ONE V1` are not binding. Current boundaries are in
[docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md) §3–5 and the V1 feature scope is in
[docs/V1_PLAN.md](docs/V1_PLAN.md).

Format: Context → Decision → Alternatives rejected (with reasons) → Consequences →
Revisit trigger. Status is one of `accepted`, `provisional`, `superseded`.

Facts about tool versions were verified in **September 2026**; each ADR that depends on
a version states how to re-verify it.

---

## ADR-0001 — MCU: ESP32-S3

**Status:** accepted

**Context.** We need a handheld device with a colour SPI display, six keys, several
radios on shared buses, a file system, USB, and enough headroom that the UI never feels
slow. It must be simulatable, cheap, available, and supported for years.

**Decision.** ESP32-S3, as `ESP32-S3-DevKitC-1` for prototyping and
`ESP32-S3-WROOM-1-N16R8` on the custom PCB.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| STM32 (F4/G4/H7) | Better determinism and analogue, but no integrated radio, weaker single-vendor ecosystem for our mix, and Wokwi's STM32 support is far behind its ESP32 support — losing simulation-first development is too expensive |
| nRF52840 | Excellent BLE and power, but no Wi-Fi, less RAM, less display bandwidth, and BLE is not in our roadmap |
| ESP32 (original) | Fewer GPIO after flash/PSRAM, no native USB, older silicon, no benefit |
| ESP32-C6 (RISC-V) | Single core, less RAM; the UI + radio worker split wants two cores |
| RP2040 / RP2350 | Great PIO and cost, but no radio, weaker vendor RTOS story, and we would still need a second chip for Wi-Fi/USB stack maturity |
| Raspberry Pi Zero-class Linux | Boots in seconds, draws too much, overkill for a pocket tool, and destroys the real-time story |

**Consequences.** Octal PSRAM on the N16R8 consumes GPIO 26–37 — the pin map is planned
around that from day one ([HARDWARE.md §1](HARDWARE.md)). We inherit ESP-IDF as the
framework question (ADR-0002).

**Revisit trigger:** if the module bus grows beyond what one SPI + one I²C can serve, or
if power targets fail badly at V2.

---

## ADR-0002 — Framework: ESP-IDF (not Arduino, not PlatformIO, not Zephyr, not Rust)

**Status:** accepted

**Context.** The project is long-lived, modular, and destined for a custom PCB. We need
component-level modularity, Kconfig, a real build system, first-class driver access
(`esp_lcd`, RMT v2, SPI master with DMA), and a supported upgrade path.

**Decision.** ESP-IDF, using its native CMake component model.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Arduino-ESP32 | Fast to start, but the abstraction hides exactly the peripherals we need to control (RMT carrier config, SPI bus sharing, DMA band transfers), its component model is ad-hoc, and it lags ESP-IDF releases. It is a prototyping layer, not a product platform |
| PlatformIO (`platform-espressif32`) | Pleasant DX, but its ESP-IDF support is community-maintained and version-lagging — as of Sep 2026 the mainline platform tracks ESP-IDF 5.4-era releases while ESP-IDF itself is at v6.1. Being a full minor version behind blocks `idf.py wokwi` (needs ≥ 6.0) and delays security fixes. Forks (pioarduino) exist but add another maintenance dependency |
| Zephyr | Excellent architecture and portability, but a far heavier learning curve, weaker ESP32-S3 peripheral coverage than the vendor SDK, and no Wokwi integration story |
| ESP-HAL / Embassy (Rust) | Genuinely attractive for safety and ergonomics; rejected for V0 because ESP32-S3 driver coverage (esp_lcd-equivalent, RMT, SD) is thinner, the team is one developer plus agents whose C output is more reliable than their `no_std` Rust, and mixing Rust with vendor components would complicate the build. Revisit for a V2 app-layer experiment |
| NuttX / FreeRTOS bare | Loses the vendor's driver ecosystem for no gain |

**Consequences.** ESP-IDF idioms everywhere; `esp_err_t` is translated at component
boundaries (ARCHITECTURE §5) so the core stays portable. CMake + Kconfig are the build
and configuration languages.

**Revisit trigger:** if Espressif's Rust support reaches parity for display + RMT + SD,
reconsider for greenfield apps only, never mid-milestone.

---

## ADR-0003 — ESP-IDF version: pin to v6.1, lock dependencies

**Status:** accepted (version facts verified Sep 2026)

**Context.** Verified state of the world: ESP-IDF v6.0 was released in March 2026;
v6.1 is the current release line (latest minor), with v6.0.3 as the newest v6.0 patch;
v5.5 entered its maintenance period in July 2026; each release is supported 30 months
(12 months "service", 18 months "maintenance"), and Espressif recommends starting new
projects on an in-service release. Separately, `idf.py wokwi` — the officially supported
Wokwi integration — **requires ESP-IDF ≥ 6.0**.

**Decision.** Pin to **ESP-IDF v6.1** (exact tag). Record it in `.idf-version`, in
`scripts/setup.sh`, and in CI as the Docker image `espressif/idf:v6.1`. Commit
`dependencies.lock` so registry component versions are reproducible. Declare component
dependencies with caret ranges in `idf_component.yml` but let the lock file decide.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| ESP-IDF v5.5.x | Already in maintenance (bug/security fixes only) — a poor starting point for a multi-year project, and it cannot run `idf.py wokwi` |
| ESP-IDF v6.0.3 | Perfectly reasonable and better battle-tested; rejected only because v6.1 is the same architecture with a longer support runway. **This is the designated fallback** if a required component proves incompatible with v6.1 |
| Track `master` | No reproducibility, no support guarantee |
| No lock file | Registry components moving under us is the single easiest way to break a green build for reasons unrelated to our change |

**Consequences.** We inherit v6.0's breaking changes deliberately: legacy ADC/DAC/I2S/
timer/PCNT/MCPWM/RMT/temp-sensor drivers are gone (we use the new APIs from the start —
which is what IR on RMT v2 wants anyway), compiler warnings are errors by default
(aligns with our quality gate), MbedTLS moves to 4.x/PSA (irrelevant to V0), minimum
CMake is 3.22.1, and Kconfig syntax is esp-idf-kconfig v3.

**Revisit trigger:** AKN-0001 re-verifies the newest patch tag at bootstrap time; a
version bump is a deliberate task with a full CI run, never a drive-by change.

---

## ADR-0004 — Display stack: ILI9341 via `esp_lcd` + band rendering

**Status:** accepted

**Context.** 320×240 RGB565 is 153.6 kB — 30 % of the S3's internal SRAM for a single
full framebuffer, and we have decided against depending on PSRAM (ADR-0014).

**Decision.** Use `esp_lcd_panel_io_spi` with the registry component
`espressif/esp_lcd_ili9341`, **pinned to the exact version `2.1.0`** (`"==2.1.0"` in
`idf_component.yml`, not a caret range), with `dependencies.lock` committed. Render in
**bands** (default 320×40) into two DMA-capable buffers, ping-ponged, driven by a
region-based render API (ARCHITECTURE §6.5).

**Version pinning.** v2.1.0 was the newest published version as of September 2026 and
is the pinned target. **v2.0.2 is the documented fallback**: if 2.1.0 proves
incompatible with ESP-IDF v6.1 or misbehaves during bring-up, drop to `"==2.0.2"`,
record the reason in `docs/DEVELOPMENT.md`, and re-commit the lock file. Either way the
version is exact and the lock file is authoritative — a floating range on the one
component that owns our only display is not a risk worth taking. Version bumps are a
deliberate task with a full bring-up re-check, never a drive-by change.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Full framebuffer in internal RAM | Costs 153.6 kB permanently, starving future radio buffers, for a UI that redraws small regions |
| Full framebuffer in PSRAM | Adds a hard PSRAM dependency, octal-PSRAM/Wokwi configuration risk, and slower DMA from external RAM |
| TFT_eSPI / Adafruit_GFX | Arduino-oriented; would drag in the Arduino layer or a fork of it, and they do not use the IDF DMA path well |
| Writing our own ILI9341 driver | Pointless duplication; the vendor component is maintained and small |
| Direct `spi_master` calls without `esp_lcd` | Loses queued DMA transactions and the panel abstraction that makes a future panel swap cheap |

**Consequences.** Screens draw in logical coordinates and never see bands; the surface
carries an origin offset. Full-screen redraws cost ~25 ms of SPI time at 40 MHz, so the
UI must invalidate regions, not screens — which is the discipline we want anyway.

**Revisit trigger:** if a future app genuinely needs random-access persistent pixels
(image viewer, spectrum waterfall), add an opt-in PSRAM framebuffer path behind the
same `akn_display_render()` interface.

---

## ADR-0005 — UI framework: in-house `akn_gfx` + `akn_ui`; LVGL deferred

**Status:** provisional (revisit at V0.7 / V2)

**Context.** LVGL 9.5 (Feb 2026) with `esp_lvgl_port` 2.9.x is the default answer for
ESP32 GUIs, and it is genuinely good: widgets, layouts, animations, theming, input
device abstraction, and a maintained ESP integration.

**Decision.** For V0–V0.6, build a small in-house UI: `akn_gfx` (primitives + 1bpp
fonts over an RGB565 surface) and `akn_ui` (screen stack + status bar + list menu).
Re-evaluate LVGL at V0.7, when the widget needs of the lab apps are concrete.

**Why, concretely**

* The V0 UI is a list menu and a status bar. LVGL's value starts where layout
  complexity starts; we do not have that complexity for several milestones.
* LVGL wants a framebuffer or its own partial-render buffers plus a port layer, and it
  brings its own threading/lock model. Combined with band rendering (ADR-0004) that is
  two buffering strategies to reconcile at the exact moment we are also bringing up a
  panel for the first time.
* Host-testing pure C drawing and menu-model code takes an afternoon; host-testing LVGL
  screens takes a harness.
* Binary size and RAM: LVGL's baseline is affordable but not free, and V0's whole point
  is to establish a clean, measurable baseline.
* The cost of deferring is bounded: apps only ever see `akn_screen_t`, so an LVGL
  backend can later implement that same contract, app by app.

**Alternatives rejected (for now)**

| Option | Why rejected now |
| --- | --- |
| LVGL 9.5 + `esp_lvgl_port` from V0 | Adds a large dependency and a second buffering model during the riskiest bring-up; over-serves a list menu |
| LVGL 8.x | Older; no reason to start on the previous major |
| μGUI / GUIslice / embedded-gfx | Small like ours but unfamiliar, less maintained, and we would still write the menu layer |
| Immediate-mode GUI (imgui-style) | Redraws everything every frame — exactly what band rendering cannot afford |

**Consequences.** We own our text rendering, fonts and widgets. That is real work
(~1500 lines by V0.1) and real control. Anything LVGL-shaped that we start wanting
badly — animations, complex layouts, charts — is the signal to revisit.

**Revisit trigger (explicit):** when two or more of these are true — we want animated
transitions, a chart/waterfall widget, scrollable rich text, or on-screen keyboard —
raise an ADR to adopt LVGL behind `akn_screen_t`.

**Addendum (2026-11-24, AKN-0708): the V0.7 re-evaluation, scored.** ADR-0023 §11 set the
trigger for V0.7 and AKN-0708 scores it against the apps actually built (eighteen:
About, Diagnostics, Self-Test, App Test, Buzzer Test, Display Test, Input Test, Hello, GPIO,
I2C, IR, NFC, SPI, Sub-GHz, UART, Modules, Settings, Storage). The four triggers above, each against the code and the scenarios:

| Trigger | Built? | Evidence | Scored |
| --- | --- | --- | --- |
| Animated transitions | no | No app, dialog or screen change animates anything; `akn_ui` pushes and pops screens and repaints bands. Nothing in V0.1 to V0.7 asked for motion; the live views (RSSI meter, the Measure row, the UART monitor) redraw values, they do not move objects | **false** |
| A chart or waterfall widget | no | The Sub-GHz meter is a number and a 12-cell text bar and the scan a peak line; the Measure row is a text result; no V0.7 app plots a series. A spectrum or waterfall would be new work that no V0.x task owns | **false** |
| Scrollable rich text | partly | The UART monitor is scrollable text: a 4 kB ring shown as hex or ASCII rows with UP, DOWN and page keys (`uartview_window` and `uartview_scroll`, pure code with a host test). It is plain fixed-width rows of one font, not styled, wrapped or mixed text, and the in-house menu already scrolls a long list with a bar. Counted as met, as ADR-0023 §11 counted it, because the monitor is the one place the in-house widgets needed a window onto a buffer | **true (conservatively)** |
| An on-screen keyboard | no | Every input in V0.7 is a fixed list or a nibble picker: the I²C register and bytes, the SPI bytes, the UART send, the pin modes and rates. No app takes free text; file names are generated (`uart_0001.log`, `report_0001.txt`, `rf_0001.rf`) | **false** |

**Outcome: one trigger of four, so fewer than two: keep the in-house UI.** ADR-0005 stays
provisional (revisit at V2) and no ADR to adopt LVGL is raised. The cost side was measured:
V0.7 added 88.8 kB of image for five apps and the lab and self-test services without a UI framework
(docs/measurements.md "V0.7 exit criteria"); the host-testable pure views (`gpio_views`,
`i2c_views`, `spi_views`, `uart_views`, `selftest_views`) and the pinned frames kept the apps
cheap to test, which is the property ADR-0005 bought. What would change the answer: **a second
trigger** — a Sub-GHz spectrum or waterfall view (the scan's data already exists), animated
transitions asked for by the V1 hardware's larger or touch panel, or an app that needs free text
(an SSID or file name, in a V2 radio milestone). Any one of those together with the monitor's
scrolling makes two, and then the next milestone raises the ADR behind `akn_screen_t`
instead of deciding in a task.

---

## ADR-0006 — Concurrency: one UI task, cooperative apps, one event bus

**Status:** accepted

**Decision.** Apps run cooperatively inside a single UI task via screen callbacks. All
cross-context communication goes through one event bus. Apps that need background work
spawn their own FreeRTOS task and talk back through the bus.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| One task per app | Stack memory per app, lifecycle complexity, and races around the shared display for no user-visible benefit |
| Direct callbacks between components | Produces the dependency graph we are explicitly avoiding |
| Multiple queues per subsystem | Harder to reason about ordering; one bus with a type mask is simpler and observable |
| A full app sandbox / dynamic loading | Enormous complexity for a single-user tool; would also invite untrusted third-party apps we do not want to support |

**Consequences.** A slow app callback stutters the UI — so the contract is "no callback
blocks > 16 ms", enforced by frame-overrun counters in `akn_diag`.

---

## ADR-0007 — Storage: FATFS on microSD for data, NVS for settings

**Status:** accepted (implemented at V0.2)

**Decision.** microSD over the shared SPI2 bus with FATFS for user-visible data
(captures, logs, exports); NVS in internal flash for settings and small state.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| SDMMC (4-bit) instead of SPI | Faster, but consumes dedicated pins we do not have after the octal-PSRAM reservation, and is unavailable in the Wokwi SD part |
| LittleFS on internal flash for user data | Robust, but not removable — users must be able to pull the card and read captures on a PC. Reconsider as a *fallback* store when no card is present |
| SPIFFS | Deprecated in practice; no directories, poor wear behaviour |
| Everything in NVS | Wrong tool for kilobyte-to-megabyte captures |
| FAT on internal flash partition | Possible as a no-card fallback; deferred |

**Consequences.** FAT means no power-loss atomicity — writes use temp-file-plus-rename
and a documented "safe eject". Card removal during write must degrade, not panic.

---

## ADR-0008 — Buses: one shared SPI2, one shared I²C, arbitration through owners

**Status:** accepted

**Decision.** `SPI2_HOST` is shared by display, microSD and Sub-GHz with per-device CS
and per-device clock speeds; `I2C_NUM_0` is shared by NFC, module ID EEPROMs and lab
I²C use. `akn_board` initialises the buses; drivers attach as devices; access is
serialised through the owning component (ARCHITECTURE §8).

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A dedicated SPI host per peripheral | The S3 has only two general-purpose hosts; spending both here blocks future expansion |
| Bit-banged buses for the slow peripherals | Wastes CPU and complicates timing for no benefit |
| A global bus mutex | Simpler but hides ownership; the display's DMA transfers need to be the scheduling point, not a lock anyone can take |

**Consequences.** Concurrent SD and display access is the known hot spot; V0.2's exit
criteria test it explicitly (large file write while rendering). Under ADR-0018 V0.2
verifies the software half (the UI keeps rendering while a worker writes through the
same storage code path, emulator); the physical half — real bus contention, band-flush
stalls during SD commands, signal integrity — stays **open** until the V1 prototype.

---

## ADR-0009 — Module architecture: explicit static app registry (V0), hardware module discovery deferred

**Status:** accepted

**Context.** Two separable questions get conflated under "modularity": how *software*
apps are discovered, and how *hardware* modules are discovered. They belong to
different milestones and deserve different answers.

**Decision — software apps (V0).** Apps are listed in a single explicit, static
registry: `components/akn_app/app_registry.c` holds a `const akn_app_t *const
akn_apps[]` array with `extern` declarations from an `app_list.h`. Adding an app is
one new directory plus one line in that array. No linker magic, no sections, no
iteration over `__start_/__stop_` symbols.

**Decision — hardware modules.** Deferred **in full** to V0.5. No capability bits, no
`caps_required` field, no EEPROM descriptor, no capability-gated menu items exist in
V0. The module bus milestone introduces them together, informed by two real drivers
(IR and NFC) that will already exist by then.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| **Link-time section registration (previously chosen for V0)** | Rejected for V0: it is unusual to debug, depends on linker-fragment behaviour that varies with build configuration, and can silently drop apps when sections are garbage-collected. It buys only the avoidance of one line in one array — a cost that does not exist yet at four apps. **Kept as a documented future option** (see revisit trigger) |
| Dynamically loaded app binaries | Needs a loader, an ABI, versioning and a security model. Not earned |
| Capability gating shipped early "so the menu need not change later" | This was the previous rationale and it was wrong: it is a speculative system with no V0 consumer. V0.5 changes the menu once, deliberately |
| Hard-coded module presence per board variant | Defeats the point of a module bus — but that is a V0.5 argument, not a V0 one |
| GPIO strapping for module ID | Only a handful of IDs, no revision or metadata — revisit at V0.5 against the EEPROM option |

**Consequences.** The array is a shared file, so two apps added in parallel touch the
same line region — a trivial merge conflict, accepted knowingly. Boot logs the registry
contents so the app list is always observable. `akn_app_t` in V0 carries no
`caps_required` field; V0.5 adds it along with the machinery that reads it.

**Location amended by ADR-0016:** from AKN-0104 the array lives in
`main/app_registry.c` (the composition root), so adding an app edits nothing under
`components/`.

**Revisited at AKN-0506 (V0.5, 2026-11-05): keep the static array.** The trigger is
about 15 apps, or apps from outside the repository. V0.5 has 12 apps, all in this
repository. Adding Modules (AKN-0505) took one new directory and one line each in
`app_registry.c` and `app_registry.h`, and no merge conflict arose. `caps_required`
fits the array: gating needs a field, not a registration mechanism. Link-time sections
would still bring the debugging and garbage-collection costs listed above and would
save two lines. Look again at the same trigger; V0.6 and V0.7 together are expected to
reach it.

**Revisit trigger:** when the app count passes ~15, or when apps start living outside
this repository, re-evaluate link-time registration — the mechanism is understood and
the migration is mechanical (replace the array with a section walk; the
`akn_app_find/list/launch` API does not change).

---

## ADR-0010 — Simulation strategy: identical artifact, zero simulator conditionals

**Status:** accepted

**Decision.** Wokwi loads `build/flasher_args.json` produced by the same `idf.py build`
we flash. No `#ifdef WOKWI`, no simulator-only sources, no simulator-only Kconfig
defaults. Where the simulator does not model a signal, firmware drives it anyway.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A `SIM` build flavour with stub drivers | Creates two firmwares; the tested one stops being the shipped one — the classic simulator trap |
| Mocking the display in simulation | Defeats the purpose of simulating the display |
| Not simulating at all | We would lose the fastest feedback loop we have, especially while there is no hardware on the desk |

**Consequences.** Some behaviours simply cannot be verified in simulation (IR, NFC,
Sub-GHz — WOKWI.md §5). Those milestones split their acceptance criteria into
simulated and hardware-verified halves rather than faking coverage.

---

## ADR-0011 — Testing strategy: host tests for cores, Wokwi scenarios for integration

**Status:** accepted

**Decision.** Three layers: (1) host unit tests on pure cores with a standalone CMake +
Unity project, (2) Wokwi CI scenarios asserting on serial output and pin state,
(3) a written hardware bring-up checklist. Details in [TESTING.md](TESTING.md).

**Simulation asserts function, hardware asserts performance.** Wokwi acceptance
criteria are **functional and deterministic only**: does the sequence happen, in the
right order, with the right values, without drops or leaks. Wall-clock quantities —
boot time in milliseconds, frames per second, refresh duration, SPI throughput — are
**not** gates in simulation, because the simulator's time base is not the device's:
it does not model SPI wire time, flash latency, cache behaviour or CPU pipeline
effects, and its speed varies with the host running it. Such numbers may be *logged
and recorded* from simulation as informational trend data; they become pass/fail gates
only at the **V1 prototype** milestone, measured on hardware and written into
`docs/measurements.md`. Memory quantities (free heap, leak deltas, event-drop counters)
remain valid simulation gates — they are deterministic and architecture-driven, not
timing-driven.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| ESP-IDF on-target Unity tests only | Slow, needs hardware or a simulator per run, and cannot easily inject time |
| `idf.py --preview set-target linux` for host tests | Attractive (real IDF APIs on host) but Linux-only — the maintainer is on macOS, so it would force Docker for the fastest, most frequently run loop. Keep as an option for components that must exercise IDF APIs |
| No host tests, simulator only | Simulator minutes are quota-limited and the loop is ~10× slower; logic bugs deserve millisecond feedback |
| Hardware-in-the-loop CI | No hardware yet; revisit after V1 |

---

## ADR-0012 — Language: C11

**Status:** accepted

**Decision.** C11 for all firmware. C++ only if a dependency requires it, confined to
that component.

**Alternatives rejected.** C++17 (better type safety and RAII, but heavier binaries,
exception/RTTI configuration, mixed idioms with a C vendor SDK, and less predictable
output from coding agents); MicroPython (interpreter overhead, poor fit for driver
work); Rust (see ADR-0002).

---

## ADR-0013 — Use policy is an architectural constraint

**Status: SUPERSEDED for AKN ONE V1 (attack-oriented direction; see SECURITY_SCOPE.md).**

**Status:** accepted

**Decision.** [docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md) is binding on feature
design. Capabilities that exist to defeat access control, recover keys from credentials
we do not own, clone identities, or jam are out of scope and are not implemented, not
stubbed, and not left as TODOs. Legitimate engineering capabilities — protocol
analysis, receive-first RF, IR/NFC work on our own hardware, bus debugging — are
designed properly and thoroughly.

**Consequences.** Transmit paths default to off, require explicit confirmation, are
rate/duty-limited, and log what they emit. Feature requests that cross the line are
closed with a pointer to the policy, not silently deprioritised.

---

## ADR-0014 — No PSRAM dependency before V1

**Status:** accepted

**Context.** The N16R8 module has 8 MB octal PSRAM, but enabling it changes the boot
path, the DMA rules and the simulator configuration, and it tempts the design toward a
full framebuffer (ADR-0004).

**Decision.** V0–V0.7 build with PSRAM disabled. Band buffers and all state live in
internal SRAM. `CONFIG_SPIRAM` stays off in `sdkconfig.defaults`.

**The simulator nevertheless models the real SKU.** `diagram.json` declares
`flashSize: 16`, `psramSize: 8` and octal PSRAM so the simulated part matches the
ESP32-S3-WROOM-1-**N16R8** we will actually build on. Firmware simply does not use the
PSRAM. This is deliberate: it continuously proves that V0 runs on the production SKU
*without* depending on PSRAM, rather than proving it runs on a convenient
smaller-memory fiction. A future `CONFIG_SPIRAM=y` experiment then changes one config
symbol, not the simulated hardware.

**Alternatives rejected.** Enabling PSRAM "just in case" (unused complexity, and it
quietly hides memory regressions); requiring PSRAM in the architecture (locks us to
R8 modules and complicates the Wokwi configuration).

**Revisit trigger:** a feature with a genuine multi-hundred-kilobyte buffer need —
waterfall display, long RF capture, image viewer — at which point PSRAM is enabled with
a measured before/after.

---

## ADR-0015 — Console on UART0 for V0

**Status:** accepted

**Decision.** Keep the ESP-IDF console on UART0 (GPIO 43/44) in `sdkconfig.defaults`
rather than USB Serial/JTAG, for V0.

**Rationale.** It is the path both the Wokwi serial monitor and the DevKitC-1's on-board
bridge show without configuration, and CI scenarios assert on serial output. USB CDC is
simulated on the S3 and remains available later, but switching the console is a change
with no V0 benefit and a CI-breaking failure mode.

**Revisit trigger:** when USB device support becomes a feature (V2), move the console
deliberately and update every scenario in the same change.

---

## ADR-0016 — The app registry array lives at the composition root

**Status:** accepted, implemented (AKN-0104). Amends the
file location in ADR-0009; everything else ADR-0009 decided stands.

**Context.** ROADMAP V0.1 exit criterion 1 requires that a new app be added "in a single
new component directory … with no edits to `components/`". ADR-0009 put the explicit
static array in `components/akn_app/app_registry.c`, so every new app edits
`components/` by construction. The two cannot both hold. What ADR-0009 actually decided
— an explicit, static, observable list with no linker sections — does not depend on
which directory the array lives in.

**Decision.** The `akn_apps[]` array and its `extern` declarations move to
`main/app_registry.{c,h}`. `akn_app_init()` receives the array and its length from
`app_main()` (dependency injection from the composition root, which already owns every
other wiring decision). Adding an app becomes: a new `apps/app_<name>/` directory plus
one declaration and one array line in `main/app_registry.{c,h}`.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Link-time section registration now | Exactly what ADR-0009 rejected at this app count; its revisit trigger (~15 apps, or apps outside the repository) has not fired — AKN-0506 re-evaluates it |
| Read exit criterion 1 loosely ("one registry line in `components/` is fine") | Leaves the stated criterion unmet and the core component edited by every app author |
| A registry component under `apps/` | Works, but adds a component whose only job is a list; `main` is already the place that knows which pieces make up this firmware |

**Consequences.** `components/` no longer names any app; `check_layers.py` keeps
forbidding every component but `main` from requiring an `app_*`. The registry is still
one shared file (the accepted merge-conflict cost of ADR-0009), still logged at boot.
The `akn_app_find/list/launch` API is unchanged; only `akn_app_init()` gains
parameters.

**Revisit trigger:** the same as ADR-0009's.

---

## ADR-0017 — Free validation only: Espressif emulator mandatory, Wokwi optional

**Status:** accepted (owner decision, 2026-09-27). Amends ADR-0010 and ADR-0011 where
they name Wokwi as the integration tier; their substance — one artifact, no simulator
conditionals, performance gated only on hardware — is unchanged.

**Context.** Wokwi's Free plan has a monthly CI-minute quota. V0 used it up, and with
Wokwi as a required check every firmware change stopped until the quota reset. The
owner's decision is final: **the project never depends on a paid Wokwi plan**, and a
quota must not be able to stop normal development.

**Decision.**
* Mandatory validation is free and runs locally and in CI: Tier 1 host tests, Tier 2
  the pinned ESP-IDF build, Tier 3 Espressif's **esp-emulator** running the production
  merged image (`scripts/test_emu.sh`, pinned version and SHA-256 in
  `scripts/esp_emu.lock`).
* External-peripheral behaviour the emulator cannot model is covered by host fakes and
  test ports (Tier 4A/B) and, from V1, by physical HIL (Tier 4C) — never by a paid cloud
  simulator.
* Wokwi is **optional** (Tier 5): manual dispatch or the `wokwi` PR label, only while
  free quota exists, never a required check. Its failures are shown, not hidden.
* `docs/VALIDATION.md` holds the tier model, the verified emulator capabilities and
  limits, and the per-assertion coverage matrix that justified removing Wokwi from the
  mandatory contract.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Paid Wokwi plan | Excluded by the owner: a recurring cost the project must not depend on |
| Wait for the monthly reset | Makes delivery hostage to a quota |
| Keep Wokwi required but skip it when the quota is gone | A skip that looks like a pass is a false green |
| QEMU (Espressif fork) | Viable, but esp-emu is the maintained Espressif emulator with native macOS/Linux builds, dual-core S3, GP-SPI/GDMA/LEDC and a GDB stub; one emulator is enough |

**Consequences.** The emulator cannot drive external GPIO pads and models no SPI
device, so key presses are injected at the input core's sampling boundary via GDB and
the pad → key-bit step is host-tested; pixels are validated on the host at the display
boundary; panel glass, switch wiring, buzzer and LED output are explicitly deferred to
HIL. `scripts/wokwi_gate.py` stays useful for optional Wokwi runs.

**Revisit trigger:** an esp-emu release that adds external-pad stimulus or SPI device
models (widen Tier 3), or the V1 prototype (add HIL as a mandatory tier for hardware
milestones).

**Addendum (2026-12-12, AKN-1501): the pin moves from 0.44.0 to 1.5.0.** AKN-1501's
pull-request build failed `emu-v07-selftest-prod` three times out of three, and the same
commit's push build passed it. The pull-request image was taken from the CI artifact and run
locally, and it reproduced the failure every time. GDB showed a `LoadStoreError` (EXCCAUSE 3,
EXCVADDR `0xFFFFFFDF`) at the `retw` of `spi_bus_lock_acquire_end`, reached from the storage
task's `sdspi_host_start_command`. The window-underflow handler had loaded a saved stack pointer
of `0xFFFFFFFF` from the task's stack and read 32 bytes below it, and then the emulator itself
faulted in `_DoubleExceptionVector`. This is esp-emulator GH #96, fixed in 1.5.0: `CALLX4/8/12`
skipped the Xtensa WindowCheck on the implicit link register, so a deep indirect call overwrote
a live ancestor window. Whether a firmware build hits it depends on its call depth and layout,
which is why only some images failed. The failing image passes on 1.5.0. Nothing in the
firmware changed. The new pin's SHA-256s are checked against the release's `SHA256SUMS` and
GitHub's asset digests, and the full emulator suite (every image, the soak) runs on it in the
same change. Earlier ADRs and task records that name 0.44.0 describe what was observed on that
version, and are left as written.

---

## ADR-0018 — V0.2 storage: software-verified in simulation, physical microSD at V1; the storage-medium seam

**Status:** accepted (owner decision "Option A", 2026-10-23). Applies ADR-0017 to V0.2;
narrows ADR-0010's "one artifact" rule for exactly one component (below); refines
ADR-0008's arbitration wording. Does not close ADR-0008's shared-bus risk.

**Context.** ROADMAP V0.2 exit criteria 2 and 3 (a 100 kB write/read-back while the UI
renders; card removal mid-write) and ADR-0008's display/SD bus sharing need a microSD
card. esp-emu 0.44.0 models no SD card and no external SPI device (docs/VALIDATION.md
§2); paid Wokwi is excluded (ADR-0017). Requiring a physical card would move hardware
ahead of the V1 prototype.

**Decision.**
1. **Two levels of completion.** *V0.2 complete* means the storage and settings
   **software logic is verified** with free, local tiers: host tests with deterministic
   fakes and fault injection, the production image in esp-emu (NVS persistence across a
   reset, the no-card path), and an emulator storage test image (item 3). *Physical
   microSD behaviour is not claimed.* Each affected exit criterion is split into a
   V0.2 software half and a V1 physical-HIL half (ROADMAP V0.2, TASKS.md V0.2). These
   remain open until the V1 prototype: real microSD electrical behaviour, real
   insertion/removal, real card-detect behaviour, display/SD contention and timing on
   the shared SPI2 bus, simultaneous panel + SD traffic, signal integrity and clock
   limits.
2. **The storage-medium seam.** Production code targets the real ESP-IDF APIs:
   `esp_vfs_fat_sdspi_mount()` over `SPI2_HOST`, `sdmmc_get_status()` for presence, the
   POSIX/VFS file API over FATFS. The medium — "make a FAT volume appear at `/sd`, take
   it away, and say whether the card still answers" — sits behind one small interface,
   `akn_storage_medium.h`, provided by the L1 component `akn_storage_medium`
   (production source: `medium_sdspi.c`). Everything above it — mount state machine,
   presence polling, eject, paths, file helpers, the log writer — is identical in every
   build. This is the same link-time port pattern as `akn_hal_host.c` (ARCHITECTURE
   §6.2): the seam exists because the medium is genuinely hardware, not for the
   emulator's convenience, and production code contains no test medium, no fake path
   and no conditional.
3. **Substitutes live only in test trees.** Host tests link
   `test/host/support/fake_medium.c` (and a fault-injecting wrapper around the real
   POSIX I/O ops). The emulator storage test image `test/emu/storage_image/` is an
   ESP-IDF project that builds the repository's `main`, `apps/*` and every
   `components/*` **except** `akn_storage_medium`, which it replaces with
   `test/emu/storage_image/components/akn_storage_medium/` — a wear-levelled FAT
   volume on an internal-flash partition, mounted at `/sd` with
   `esp_vfs_fat_spiflash_mount_rw_wl()`, whose presence is a test-image variable that
   the emulator harness flips over GDB to simulate removal and reinsertion. Its own
   partition table adds that FAT partition. `scripts/check_emu_image.py` (CI `lint`)
   proves the two builds' component lists differ in exactly that component. The
   production merged image stays the artifact every other scenario runs (ADR-0010
   unchanged for it).
4. **Bus arbitration** (refines ADR-0008). The display and the SD card are two devices
   on `SPI2_HOST`; the arbiter is ESP-IDF's `spi_master` bus lock — every transaction is
   atomic per device, and `sdspi_host` holds the bus across a multi-transaction SD
   command. AKN adds no global bus mutex (ADR-0008 rejects one). The ownership rules
   are: only `akn_display` (UI task) issues panel transactions; only
   `akn_storage_medium`, called from inside `akn_storage` under its own mutex (the
   storage task or an app worker), issues SD transactions; no other code calls
   `spi_device_*` on SPI2. Whether that is fast enough — how long an SD command can
   stall a band flush — is measured on hardware at V1 and is the open half of ADR-0008.
5. **No card-detect pin in V0.2.** The pin map is unchanged (`SD_CS` = GPIO 8 only).
   Presence is polled: while mounted, `sdmmc_get_status()` (CMD13) once per
   `CONFIG_AKN_STORAGE_PROBE_MS`; while absent, a mount attempt every
   `CONFIG_AKN_STORAGE_RETRY_MS`; an I/O error triggers an immediate probe. A
   card-detect switch is a PCB decision (V1 hardware) and would only shorten detection.
6. **No automatic formatting.** A card that mounts but is not FAT is reported as
   unusable; firmware never formats or repairs user media in V0.2.
7. **Board capability.** `akn_board_pins()->sd_cs != -1` is the SD capability; no
   separate capability structure is added (nothing else would read it; ADR-0009 keeps
   capability bits for V0.5).
8. **Wokwi.** `sim/diagram.storage.json` is not created in V0.2: an artifact that no
   mandatory check runs would rot. The emulator storage test image replaces it.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| B: physical microSD as a V0.2 prerequisite | Owner chose A; moves hardware ahead of V1 |
| Paid Wokwi with its microSD part | Excluded (ADR-0017) |
| `#ifdef`/Kconfig switch selecting a flash "SD" in the production image | A simulator conditional in shipped firmware (ADR-0010) and a fake storage path in production |
| Making the production image fall back to internal-flash FAT when no card is present | Changes product behaviour to suit tests; ADR-0007 defers a no-card fallback store |
| Abstracting all file I/O behind a AKN VFS so tests need no FAT | Reshapes production around the emulator; the POSIX API over FATFS is the real contract |
| A AKN bus mutex around every SPI2 user | Rejected in ADR-0008; duplicates the driver's bus lock and hides ownership |

**Consequences.** V0.2's report lists software-, emulator- and host-verified behaviour
separately from deferred physical evidence. The V1 prototype inherits concrete SD gates
(ROADMAP V1, TESTING §5). One extra firmware build runs in CI (`esp-emulator-storage`).
The ADR-0008 risk stays **open**: the emulator proves the UI task keeps rendering while
a worker writes through the same code path, not that the real bus shares well.

**Revisit trigger:** an esp-emu release with an SD-over-SPI model (move exit 2/3
evidence onto the production image and retire the storage test image), or the V1
prototype (run the deferred physical gates).

---

## ADR-0019 — V0.3 infrared: protocol-verified in simulation, optical IR at V1; RMT loopback as evidence

**Status:** accepted (owner decision, 2026-10-24). Applies ADR-0017 to V0.3 the way
ADR-0018 applied it to V0.2.

**Context.** ROADMAP V0.3 needs a receiver, an IR LED and our own remotes for its
physical claims, and SECURITY_SCOPE §4.7 asks for test vectors from our own hardware.
None exists before the V1 prototype. Paid Wokwi is excluded, and Wokwi's RMT is
transmit-only (WOKWI.md §5). esp-emu 0.44.0 offers `--rmt-loopback TX:RX`, which feeds a
TX channel's symbols into an RX channel.

**Decision.**
1. **Two levels of completion.** *V0.3 complete* means **software / protocol
   verified**: codecs, the raw format, the RMT RX/TX integration, transmit gating, the
   capture → save → browse → replay data flow, the app, storage and diagnostics. It
   never means physical IR verified. Each exit criterion is split into a V0.3 software
   half and a V1 physical half (ROADMAP V0.3). Open until V1: IR LED drive and its
   transistor driver, carrier frequency and duty on a logic analyser, the receiver
   module's demodulation and electrical behaviour, reception from real remotes, a real
   device responding, range, angle, ambient-light and noise sensitivity, LED output
   power, timing accuracy on silicon, GPIO/RMT signal integrity.
2. **What the RMT loopback proves — and only that.** Verified with ESP-IDF's
   `ir_nec_transceiver` example on the esp32s3 model: `--rmt-loopback 0:2` (the first TX
   channel into the first RX channel; the TRM's absolute index `0:4` delivers nothing)
   makes the RX channel receive the transmitted symbols, decoded back to the sent
   address and command. The looped waveform is the **pre-carrier baseband** with exact
   durations: no carrier, no jitter, no optics, no receiver. A loopback pass therefore
   proves the production firmware's RMT TX path, encoder, RX path, symbol conversion,
   decoder, events, app and storage work together — never that light left an LED or
   that a receiver could demodulate it. Timing tolerance is proven on the host with
   jittered vectors, not by the loopback.
3. **Test vectors.** SECURITY_SCOPE §4.7's intent is that vectors never come from other
   people's devices. Before hardware, every vector is **spec-derived**: generated
   deterministically from the published protocol timings (with seeded jitter and
   tolerance-edge cases) by `scripts/gen_ir_vectors.py`, committed, and labelled
   "spec-derived, not recorded". Vectors **recorded from our own remotes** join at V1;
   until then ROADMAP V0.3 exit 1's "recorded" half is open.
4. **Transmit guardrails apply to IR.** SECURITY_SCOPE §4 is written for radio; IR
   follows it: receive-first (transmit is a separate, confirmed action naming protocol,
   carrier, duration and payload), no unattended loops (at most 3 repeats per
   confirmation, at least 1 s between transmissions, at most 1 s of signal per
   transmission — a pure, host-tested gate in `akn_ir`), every transmission logged.
   No brute lists, no code databases, no "universal remote" sweeps.
5. **Loopback and seeding live in the harness and the test tree.** The scenario key
   `rmt_loopback` makes the runner pass the flag; captures used for replay scenarios are
   seeded into the storage test image's FAT partition at build time
   (`test/emu/storage_image/seed/`). Production code has no loopback mode, no
   simulator branch and no test signal.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A physical breadboard as a V0.3 prerequisite | Owner decision; hardware is V1 |
| A firmware loopback/self-receive mode for tests | A test path in production firmware (ADR-0010) |
| Vectors taken from public capture collections | Other people's devices (SECURITY_SCOPE §4.7) and licensing; spec-derived vectors are exact and reproducible |
| Claiming loopback as transmit evidence | It carries no carrier and no light (item 2) |

**Consequences.** V0.3's report separates software, emulator/loopback, host and
deferred physical evidence. ROADMAP V1 exit 9 and the V1 hardware table collect the IR
gates. `docs/archive/legacy-bringup/v1-ir.md` (AKN-0307) is written now and filled in at V1.

**Revisit trigger:** an esp-emu release modelling carrier modulation or an IR
receiver; the V1 prototype.

---

## ADR-0020 — V0.4 NFC: protocol-verified against a test-only fake PN532, physical NFC/RF at V1

**Status: SUPERSEDED for AKN ONE V1 (attack-oriented direction; see SECURITY_SCOPE.md).**

**Status:** accepted (owner decision, 2026-10-25). Applies ADR-0017 to V0.4 the way
ADR-0019 applied it to V0.3.

**Context.** ROADMAP V0.4 reads, identifies and writes NDEF to our own 13.56 MHz tags
through a PN532-class module on the shared I²C bus. No module, antenna or tag exists
before the V1 prototype. Wokwi has no NFC part, and paid Wokwi is excluded. esp-emu
0.44.0 has no external I²C device model (its only device side channels are UART1 and the
RMT loopback). Verified with ESP-IDF's `i2c_basic` example on the esp32s3 model: the I²C
master bus initialises, and a transaction to an absent address returns
`ESP_ERR_INVALID_RESPONSE` at once, ESP-IDF's result for an address NACK. The emulator
can therefore run the production firmware against an **empty** bus, never against a
PN532.

**Decision.**
1. **Two levels of completion.** *V0.4 complete* means **NFC software / protocol
   verified**: NDEF encode/decode, PN532 framing and protocol handling, tag detection
   and identification, the Type 2 read/write data flow, the app, the dump format and
   storage, error, timeout and recovery behaviour. It never means a real tag was read.
   Each ROADMAP V0.4 exit criterion is split into a software half and a V1 physical
   half. Open until V1: real PN532 I²C electrical communication and initialisation on
   the board, the antenna and RF field, detection range and orientation, real ISO 14443
   timing, real UID/tag reads, real NDEF reads and writes, removal timing, noisy or weak
   tags, several tags in the field, power and current, and bus interaction with the rest
   of the device.
2. **The production transport is the real one.** `akn_nfc_transport` (L1) talks to
   the PN532 at its I²C address 0x24 through ESP-IDF's `i2c_master` driver on the
   board's `I2C_SDA`/`I2C_SCL`. The PN532 protocol driver above it is a pure L2 core
   that receives its transport by injection (as the storage engine receives its I/O
   table, ARCHITECTURE §6.9b). Production code has no fake mode, no simulator branch
   and no `#ifdef` of any kind for testing.
3. **The fake PN532 is test-only and models the protocol.** `test/fake/fake_pn532.c`
   is a pure C model of the chip as seen over I²C: the status byte and ready bit, ACK
   and NACK frames, information frames with length and data checksums, the commands the
   driver uses, an application-error frame, and the memory of a simulated tag (Type 2
   pages, GET_VERSION, writes, ATQA/SAK/UID for identification-only types). Fault
   switches inject NACK, checksum errors, truncation, timeouts, bus errors, unexpected
   response codes, and a tag that appears, disappears or vanishes mid-transaction. It
   answers frames, never finished tag objects, so every test runs production API →
   production driver → transport seam → fake device. It is linked by the host tests and
   by the emulator test image's substitute `akn_nfc_transport`
   (`test/emu/storage_image/components/`), exactly as ADR-0018 §3 substitutes
   `akn_storage_medium`; `check_emu_image.py` allows both substitutions and nothing
   else. RF and analogue behaviour are not modelled.
4. **Vectors are spec-derived.** PN532 frames follow the NXP PN532 User Manual
   (UM0701-02), Type 2 tag memory follows the NFC Forum Type 2 Tag specification and
   NXP's NTAG213/215/216 data sheet, and NDEF follows the NFC Forum NDEF and RTD
   (URI, Text) specifications. They are generated deterministically by
   `scripts/gen_nfc_vectors.py`, committed, and labelled "spec-derived, not read from a
   tag". This is the reading of SECURITY_SCOPE §4.7 that ADR-0019 §3 made for IR:
   nothing comes from other people's tags, and vectors read from our own tags join at V1.
5. **Security boundary (SECURITY_SCOPE §2, §3).** Reading and identifying our own
   tags, parsing standard NDEF, writing NDEF to our own writable NFC Forum Type 2 tags,
   and storing or displaying those captures. MIFARE Classic and ISO-DEP tags are
   identified from ATQA/SAK/UID only: no sector authentication, no keys, no key
   dictionaries. Writes touch only the NDEF area inside the capability container's
   declared size, never pages 0–3 (UID, lock bytes, capability container), dynamic lock
   bytes, OTP or configuration and password pages, so nothing can lock a tag
   permanently. Writing requires a confirmation naming the tag UID and the content.
   There is no dump restore, UID writing, card emulation (`TgInitAsTarget`), password
   authentication or brute forcing; none of these is stubbed. The RF field is on only
   while the NFC app polls.
6. **The emulator is integration evidence only.** On the production image it shows the
   no-module path on an empty bus. On the test image, over the fake, it shows the app,
   the UI, storage and the NFC task working together. It is never NFC or RF evidence.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A physical breadboard as a V0.4 prerequisite | Owner decision; hardware is V1 |
| Mocking the driver's API (returning finished tag records) | Owner requirement: tests must exercise the production driver's framing, ACK, checksum, timeout and retry paths |
| A test or emulator mode inside `akn_nfc` | A test path in production firmware (ADR-0010) |
| Waiting for an esp-emu I²C device model | None exists in 0.44.0; the fake gives deterministic fault injection a device model would not |
| SPI fallback in V0.4 | ROADMAP names I²C first; SPI is a revisit item if the V1 board needs it |

**Consequences.** V0.4's report separates software, fake-device, host, emulator and
deferred physical evidence. ROADMAP V1 exit 10 and the V1 hardware table collect the NFC
gates, and `docs/archive/legacy-bringup/v1-nfc.md` (AKN-0405) is written now and filled in at V1.

**Revisit trigger:** an esp-emu release with an I²C device model, the V1 prototype, or a
module other than the PN532 (ST25R-class) being chosen.

---

## ADR-0021 — V0.5 module bus: protocol-verified against a test-only fake 24C02, physical module bus at V1

**Status:** accepted (owner decision, 2026-11-05). Applies ADR-0017 to V0.5 the way
ADR-0019 and ADR-0020 applied it to V0.3 and V0.4. Closes the V0.5 half of ADR-0009.

**Context.** ROADMAP V0.5 makes hardware modules discoverable: an ID EEPROM per slot,
capability bits, `caps_required`, gated apps, IR and NFC retrofitted, an inspector. No
connector, EEPROM or second module exists before the V1 prototype. esp-emu 0.44.0 has no
configurable I²C device model; found at AKN-0502, it acknowledges 0x50 and reads zeros
there, so the production image shows an unknown EEPROM in slot 0 and nothing in slot 1.
Reading the authoritative hardware documents gives this topology:

* **IR is onboard.** `IR_TX`/`IR_RX` are fixed GPIOs (HARDWARE §2.2), not connector pins,
  and the IR front-end is on the V1 PCB (HARDWARE §9).
* **NFC is a detachable off-the-shelf reader on the shared I²C bus** (HARDWARE §3, §7;
  not on the §8 PCB list). A PN532 breakout has no ID EEPROM; only the chip's own answer
  at 0x24 identifies it.
* **The connector has no presence pin** (HARDWARE §6). An empty slot and a module without
  an EEPROM look the same on the bus.
* **The 25 usable GPIOs are all spent** (HARDWARE §1, §2). Slot 0 can use the pins
  reserved for Sub-GHz (`SUBGHZ_CS` 40, `GDO0` 41, `GDO2` 42) as `MOD_CS`, `MOD_IRQ0/1`.
  `MOD_EN` and a second slot's chip select and IRQ lines have no GPIO.

**Decision.**
1. **Two levels of completion.** *V0.5 complete* means **software / module-protocol
   verified**: descriptor format, discovery, hotplug state machine, capabilities, app
   gating, arbitration logic, the IR/NFC retrofit, the inspector, and error and recovery
   behaviour. It never means a real module was plugged in. ROADMAP V0.5 exit 3, two
   modules sharing SPI without corrupting the display, is physical: it **becomes a V1 HIL
   gate** (ROADMAP V1 exit 11) and is not removed. Its software half is the arbitration
   logic.
2. **A capability counts only when a driver in this firmware confirms it.** A descriptor
   *declares* capabilities; `akn_module_confirm()` *confirms* them; only confirmed,
   unconflicted capabilities are effective and reach `caps_required`. A descriptor is
   device metadata. It is not a credential, grants nothing, and is never executed:
   nothing is loaded from it, its strings are sanitised, and the firmware has no way to
   write an EEPROM.
3. **Retrofit by provider, not by a new topology.** Entries in the module table come from
   three providers: *onboard* (IR, confirmed by `akn_ir` when the board has its pins),
   *bus device* (the PN532, confirmed by `akn_nfc` from the chip's answer, with or
   without an EEPROM) and *slot* (an ID EEPROM). A slot declaring NFC does not turn NFC on;
   it is shown as declared until the PN532 answers. IR and NFC protocol code is unchanged.
4. **Exit 2 under this topology.** "Unknown" EEPROM content gives a generic entry with no
   capabilities. An absent EEPROM gives a slot entry reading "no ID" with no capabilities,
   because a module without an EEPROM cannot be told from an empty slot. Neither ever
   fails the boot.
5. **Pins.** Slot 0 = EEPROM 0x50, `MOD_CS` 40, `MOD_IRQ0` 41, `MOD_IRQ1` 42. Slot 1 =
   EEPROM 0x51, identification only: no chip select or IRQ lines on this board, so an SPI
   claim is refused. `MOD_EN` is unassigned (the prototype ties it high). The arbitration
   core takes its pin table by injection and is tested with two fully wired slots. Which
   pins a second wired slot and `MOD_EN` get is a V1 hardware decision, recorded as a risk
   (ARCHITECTURE §13), not guessed here.
6. **The fake 24C02 is test-only.** `test/fake/fake_24c02.c` models the chip as seen over
   I²C: address ACK/NACK per device, the word-address pointer with auto-increment and
   wrap, and fault switches. Every test runs production API → discovery → descriptor
   parser → transport seam → fake. It is linked by the host tests and by the test image's
   substitute `akn_module_transport`; `check_emu_image.py` allows exactly that third
   substitution. Production code has no fake mode and no simulator branch (ADR-0010).
7. **The emulator is integration evidence only.** The production image shows the empty
   bus. The test image shows hotplug, the launcher, the inspector and the IR/NFC apps
   working together. Neither is evidence about connectors, pull-ups, power or SPI signals.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A physical breadboard as a V0.5 prerequisite | Owner decision; hardware is V1 |
| Capabilities effective from the descriptor alone | A corrupt or wrong EEPROM would enable an app with no hardware behind it (owner: descriptor is not authorization) |
| Requiring an EEPROM for NFC | HARDWARE names an off-the-shelf PN532 module, which has none |
| Moving IR to the connector | Contradicts HARDWARE §2.2 and §9 |
| Assigning `MOD_EN` and slot 1 lines from the V0.7 lab UART or strapping pins now | A hardware trade-off with no consumer before V0.6; decided with the V1 board |
| Reading descriptors only at boot | ROADMAP requires hotplug |
| GPIO strapping for the module ID (ADR-0009 alternative) | Only a few IDs, no revision or name, and no free pins |

**Consequences.** The launcher dims NFC on an empty bus instead of opening a "no module"
screen; the screen remains for a module lost while the app is open. The V0.5 report
separates software, fake-device, host, emulator and deferred physical evidence.
`docs/archive/legacy-bringup/v1-modules.md` (AKN-0505) is written now and filled in at V1.

**Revisit trigger:** an esp-emu release with an I²C device model, the V1 board's pin
allocation, or a module that must expose more than one slot.

## ADR-0022 — V0.6 Sub-GHz: RF-protocol-verified against a test-only fake CC1101, physical RF at V1

**Status:** accepted (2026-11-23). The owner delegated the V0.6 product decisions to the
implementer and asked for autonomous progress; every decision below is recorded here
rather than taken silently. Applies ADR-0017 to V0.6 as ADR-0019, ADR-0020 and ADR-0021
applied it to V0.3–V0.5.

**Context.** ROADMAP V0.6 adds a CC1101-class 433 MHz module: RSSI and band scan, raw
OOK/2-FSK capture to SD, generic non-security decoders, and gated replay of our own
captures. Its four exit criteria name our own transmitter, our own device's timing and
our own receiver; three of them are physical. No CC1101, antenna or test transmitter
exists before the V1 prototype, no paid tools are allowed (ADR-0017), and esp-emu 0.44.0
has no CC1101 or radio model. Its RMT loopback joins only the first TX channel to the
first RX channel, and IR already owns that pair (docs/VALIDATION.md §2). The module
interface from V0.5 is in place: slot 0 wires `MOD_CS` 40, `MOD_IRQ0` 41 (`SUBGHZ_GDO0`)
and `MOD_IRQ1` 42 (`SUBGHZ_GDO2`), claimed through `akn_module_claim()`.

**Decision.**
1. **Two levels of completion.** *V0.6 complete* means **software / RF-protocol
   verified**: register profiles, chip detection and capability confirmation, RSSI and
   scan logic, the capture pipeline and raw format, the decoders, the transmit policy and
   its refusals, the app, storage, logging, and error and recovery behaviour. It never
   means a radio transmitted or received. Exits 1–3 split into a software half (V0.6) and
   a physical half that **becomes ROADMAP V1 exit 12**. Exit 4 (no transmission without a
   confirmation, duty cycle respected) is enforced by firmware logic and is verified in
   full in software; its RF measurement (power and on-air time on a spectrum analyser) is
   in V1 exit 12.
2. **Capability bit 5, `AKN_CAP_SUBGHZ`.** A slot module declares `SUBGHZ | MOD_SPI |
   MOD_IRQ`. Only `akn_subghz` confirms it, after claiming the slot and reading the
   chip's `PARTNUM` = 0x00 and `VERSION` = 0x14 or 0x04 over SPI. A descriptor declaring
   it grants nothing (ADR-0021 §2). `SUBGHZ` without both wiring bits is an unsupported
   combination, and `SUBGHZ` is exclusive like `NFC`. Format v1's layout does not change:
   bit 5 was "unknown, listed and ignored" in V0.5, so older descriptors stay valid.
3. **The transport seam is `akn_subghz_transport` (L1).** It carries SPI bytes to the
   chip and the GDO data line as timed symbols: `xfer`, `rx_start`/`rx_take`/`rx_stop`
   for GDO2, `tx` for GDO0. Production uses `akn_module_spi` on the claimed slot and RMT
   on the claimed IRQ lines (asynchronous serial mode). The test image substitutes it with
   a test-only fake CC1101, the fourth allowed substitution in `check_emu_image.py`.
   Production code has no fake mode and no simulator branch (ADR-0010).
4. **The fake CC1101 is test-only.** `test/fake/fake_cc1101.c` models the chip as seen over
   SPI: the status byte, configuration registers, burst access, `PATABLE`, strobes and the
   IDLE/RX/TX states with `MARCSTATE`, status registers, and an RSSI derived from an
   injected "air" (signal level per frequency). Its data line replays injected symbol
   scenes into GDO2 and records what GDO0 sends. An "own receiver" switch feeds the
   recorded transmission back into GDO2, so a replay can be captured and compared.
   Scenes come from `scripts/gen_subghz_vectors.py`, an independent implementation, and
   are documented as spec-derived, never as recordings of a real device.
5. **Band lock.** V0.6 tunes only 433.05–434.79 MHz, for receive, scan and transmit. The
   register profile refuses any other frequency. Other bands need antenna and matching
   work and wait for V1 hardware (HARDWARE §7).
6. **Transmit policy** (SECURITY_SCOPE §4, a pure host-tested core; none of it is
   user-adjustable or a Kconfig option):
   * **Power:** `PATABLE` is the constant 0x60, about 0 dBm conducted at 433 MHz, under
     the 10 mW ERP limit with margin for antenna gain. No code path writes another value.
   * **Duty cycle:** at most 360 s of transmission in any rolling 3600 s (10 %), and after
     each transmission an off-time of at least nine times its length.
   * **Length:** one transmission is at most 2048 symbols and at most 2 s.
   * **Source:** only a raw capture file in the device's own format. There is no
     transmission synthesised from decoded bits, no editor, and no import of
     third-party code sets.
   * **One per confirmation:** a modal dialog names the frequency, the duration and the
     file, and says "Own devices only". OK sends it once. There is no repeat, loop,
     sweep or schedule.
   * **Logged:** `subghz: tx <file> <freq> Hz <n> sym <ms> ms`, as well as every refusal
     with its reason, to the console and to the log file.
   The duty budget lives in RAM and starts empty at boot. That is acceptable because no
   transmission happens without a key press.
7. **Decoders are generic.** PWM (pulse-width), PPM (pulse-distance) and Manchester
   demodulators turn symbols into bits with their measured timing. There are no protocol
   names, no device database and no decoding of rolling or encrypted codes. Their output
   is display-only and cannot be transmitted.
8. **The emulator is integration evidence only.** The production image has slot 0
   "generic (bad magic)" (ADR-0021), so Sub-GHz stays dimmed. The test image shows
   detection, RSSI, scan, capture, save, decode, the transmit dialog and policy, and a
   replay captured by the fake's own receiver. None of it shows that a signal left an
   antenna. The production RMT and GDO path is exercised only on hardware; IR's RMT
   evidence (ADR-0019) covers the driver calls in general, not these pins.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Buying a CC1101 module and a test transmitter now | Hardware is V1 (ADR-0017, owner policy) |
| A fake CC1101 inside production code with a test flag | ADR-0010: one code path |
| Using the esp-emu RMT loopback for the GDO lines | Only TX 0 → RX 0 loops, and IR owns that pair; a second pair delivers nothing |
| Full CC1101 band coverage (315/868/915 MHz) now | Needs antenna and matching; SRD 433 is the documented target (HARDWARE §7) |
| The legal maximum (+10 dBm) as the power cap | Conducted power plus antenna gain could exceed 10 mW ERP; a lab tool does not need range |
| Transmitting decoded or edited codes | Turns analysis into code synthesis (SECURITY_SCOPE §3, brute force) |
| A persistent duty budget in NVS | Flash wear for no gain: transmission is never unattended |

**Consequences.** A Sub-GHz app joins the Lab category with `caps_required =
AKN_CAP_SUBGHZ`. `akn_subghz` publishes `AKN_SYS_SUBGHZ` (id 7). Captures are
`captures/rf_NNNN.rf`. The V0.6 report separates software, fake-device, host, emulator
and deferred physical evidence. `docs/archive/legacy-bringup/v1-subghz.md` (AKN-0606) is written now
and filled in at V1.

**Addendum (AKN-0603).** Four readings of §4 and the capture spec, recorded so they are not
taken silently: (1) the "2 s" of a capture is the **span of the kept signal** (the sum of the
symbol durations), not wall-clock time, so waiting for a remote costs nothing and a transmission
file can never exceed the limit of §6; (2) the `rf` parser **also refuses a frequency outside
433.05–434.79 MHz** — a file is our own capture, and the transmit policy of AKN-0605 still
checks the band itself; (3) the file is **streamed**, written through a cursor-driven formatter and
read by a byte-fed parser with a 160-byte line buffer, so neither side holds a 19 kB text;
(4) the 8 kB symbol buffer belongs to the app, which allocates it from the heap when a capture
starts or a file is opened and frees it when the app stops (the service borrows it while a
capture runs), instead of 8 kB of static RAM for the life of the firmware.

**Addendum (AKN-0604).** The decoder spec left these open; each is the conservative reading,
recorded so it is not taken silently (rules in docs/subghz-decode.md). (1) The **shortest
cluster** that sets the burst-splitting gap is the first histogram group with at least two
members, so one glitch shorter than everything else does not turn every low into a gap; "longer
than 4×" is strict. (2) A burst **drops the low after its last high** (the gap, or a low cut by
the end of the capture): pulse-distance needs a closing pulse and loses a last bit without one,
pulse-width does not check its last low. (3) **Unknown beats a guess**: two accepting kinds,
fewer than 8 or more than 128 bits (never truncated), a single cluster (all bits equal, a plain
clock) and clusters closer than 1.5× all decode to "unknown". (4) Manchester reads a burst that
starts on the second half of its first cell (a 0 whose low half merged into the silence) and one
that ends on a high whose low half is the gap; with a 2T symbol only one alignment can read. (5)
The conventions are the generic ones and the app shows the timing's reading, not a device's
meaning: long high = 1 (PWM), long low = 1 (PPM), high-low = 1 (Manchester); an inverted
convention reads as the complement. (6) The result is a fixed 232-byte struct of eight distinct
decodes with repeat counts and counters; the view lists four, the log all. (7) The vectors are
host-only (`test/fake/fake_subghz_decode_vectors.h`, separate from the scene catalogue the test
image carries), so the image's flash and heap do not change for them. The decoders add no
transmit path of any kind: nothing in the analysis can reach `tx()`.

**Addendum (AKN-0605).** The replay spec left these open; each is the conservative reading,
recorded so it is not taken silently. (1) **The duty window is RAM and does not persist, and a boot
may not reopen more than a fresh window.** §6 says it "starts empty at boot". It also starts with
the longest possible off-time already running (9 × 2 s = 18 s from the start of the service), as
if a maximal transmission had just ended. A reboot therefore cannot dodge the off-time rule, and
because the off-time alone caps the duty at 10 % (a 2 s send is followed by 18 s of silence, boot
included), power-cycling between transmissions cannot exceed the cap either; the 360 s budget and
the off-time agree at 10 %, so the window being RAM costs nothing. NVS stays rejected (flash wear,
and nothing transmits unattended). The ledger lives in the service, not the module: unplugging
and replugging the radio does not start a fresh window. (2) **Accounting.** A transmission is
charged its signal rounded up to a millisecond (at least 1); an attempt that reached the radio is
charged in full whether it succeeded, failed or timed out, because how long a carrier was up is
unknown after a failure; its end is the later of the planned end and the real end, and the off-time
runs from there. A refusal, at the request or on the transmit path, is not charged. A transmission
belongs to the window until 3600 s after it ended (the edge is exact: at 3 599 999 ms it counts, at
3 600 000 it does not), and the budget is exhausted exactly at 360 000 ms charged. (3) **The ledger
is 192 entries** (8 B each, 1.5 kB of static RAM; 180 × 2 s fill the budget) and is exact up to
192 transmissions an hour; with more (only short ones can) the two oldest merge, charged their sum
for as long as the later lives, so the window can only ever look fuller than it is. (4) **Only OOK
files are sent.** The one transmit profile is `OOK_TX`; a 2-FSK capture is refused as `file`. The
file's own rate is used, its frequency is rechecked (the parser already refuses out-of-band files),
and no field of a file can change the power, the length or the count. (5) **Four checks.** The
dialog's check, the request's, the service task's own on the transmit path, and a read-back from
the chip (the frequency registers and `PATABLE`) before `STX`; `cc1101_strobe()` still refuses
`STX`, so `cc1101_tx_start()` is the only way into TX. The transport also enforces 1–2048 symbols,
2 s and its own timeout, so a caller that skipped the policy still cannot exceed the limits. The
request carries the fingerprint of the symbols that were shown, and a request whose symbols hash
differently is refused as `file`. (6) **A confirmation buys one attempt.** The request is consumed
before the radio is touched; nothing retries a failure; `stop()`, any other request and a lost
module drop a request that has not started. (7) **The service mutex is held for the whole
transmission** (at most 2.1 s) rather than released around the transport call: the capture buffer
belongs to the app and is freed on exit, so letting `stop()` run while symbols are read from it
would be a use after free. The cost is that a key handled during a transmission would block the UI
task for up to 2.1 s, so the app swallows every key while one runs and the UI only waits when the
app is closed. (8) **The fail-safe is the line.** OOK sends no carrier while GDO0 is low; the RMT
channel ends low and is deleted after every transmission; if the chip cannot be shown to be IDLE
afterwards the module is dropped and reset when it answers again. The RMT path itself is exercised
only at V1, like the receive path. (9) **What the confirmation says**: the file, the frequency,
the duration, the symbol count, the duty budget left and "Own devices only". A refusal is an alert
with its reason (and, for the off-time, how long to wait) and is logged by the service.

**Addendum (AKN-0606).** The exit task left these open; each is the conservative reading,
recorded so it is not taken silently. (1) **The soak is two passes, not one long pass**, because
the first transmission cannot come before the 18 s boot lock has run out, so one pass of the whole
sequence already spans half a minute. Each pass runs detect, meter, a pulled and replugged module,
scan, capture, save, decode, one confirmed replay and one replay refused for the off-time. The
second pass's replay is 26 s after the first one's end, and the gates are those of the earlier soaks
(`drops=0`, first versus last `akn_diag` heap within 1 kB). (2) **The test image's fake gives
back its 8.4 kB recording after a transmission when nothing is listening** (`emu_sg_own_rx` 0:
`fake_cc1101_gdo0_release()`, called by the test transport only). Without it the allocation at the
first `STX` would have shown as an 8.4 kB "leak" in a gate that compares the first line, taken
before any module exists, with the last; with an own receiver the recording stays, because the
next capture plays it. Nothing in production changes. (3) **The stack peak is a fill-pattern read,
not an instrumented counter.** FreeRTOS fills a static task stack with 0xa5; after the soak a GDB
script counts the bytes still holding it from the low end, which is the untouched part (the method
is written in docs/measurements.md). The read covers the paths the soak exercises; a worst case
the soak does not reach is a V1 measurement (bring-up check 28). (4) **The V1 pass threshold for
conducted power is +3 dBm at `PATABLE` 0x60** (bring-up check 21), not the 0 dBm the ADR names as
"about": a real board's matching, a PA ripple of a few dB and the analyser's accuracy make "about
0 dBm" an interval, and the ERP limit (10 mW, +10 dBm) leaves 7 dB for the antenna. A board that
reads higher fails the check and the cap is lowered in a new task; it is never raised.

**Revisit trigger:** a radio model in esp-emu, the V1 board's antenna and matching, a
regulatory change for 433 MHz SRD, or a need for another band.

---

## ADR-0023 — V0.7 lab tools: software-verified behind one lab transport seam, physical electrical behaviour at V1; pin and bus safety

**Status:** accepted (2026-11-23). The owner delegated the V0.7 product decisions to the
planner and asked for autonomous progress; every decision below is recorded here rather
than taken silently. Applies ADR-0017 to V0.7 as ADR-0019 to ADR-0022 applied it to V0.3
to V0.6. AKN-0701 to AKN-0708 built it (all landed; the addenda at the end record the readings and
choices of each, the last restating the V0.7 budgets).

**Context.** ROADMAP V0.7 adds the everyday bench tools: a GPIO app with a safe-pin
allowlist, frequency and duty measurement without PCNT or MCPWM, an I²C scanner with
register access, an SPI probe, UART tools and a self-test with log export. Its three exit
criteria say "in a Wokwi scenario" or "in simulation". Since ADR-0017 nothing depends on
Wokwi, and its Free plan is not available to the project. What exists, verified:

* **The board has no spare pins.** HARDWARE §1 to §2 spend all 25 usable GPIOs. The only
  pins no peripheral owns are `LAB_UART_TX`/`RX` (38, 39) and, while no module is fitted,
  slot 0's `MOD_CS` 40 and `MOD_IRQ0/1` 41, 42 (HARDWARE §2.2, §6). Slot 1 has no GPIO.
* **esp-emu 0.44.0 models, per its README at the `v0.44.0` tag:** UART, USB Serial JTAG,
  GPIO, GDMA, GP-SPI, RMT, LEDC, PCNT, MCPWM and I²C "with a built-in EEPROM slave". Its
  options include `--uart1-tcp HOST:PORT` (UART1 as a TCP server for a host-side peer;
  upstream verified it with `uart_echo` on C3 and P4, not on S3) and `--rmt-loopback`. It
  has **no** `--i2c-dev` and no co-simulation option (both appear only in the v1.x
  documentation). No option drives an external GPIO pad. Verified earlier by this project
  (docs/VALIDATION.md §2, AKN-0502): the I²C bus ACKs 0x50 and reads zeros, and NACKs
  0x10, 0x24, 0x51, 0x52; GPIO inputs with pull-ups read released; the RMT loopback joins
  only TX 0 to RX 0, which IR owns; LEDC, buzzer and LED levels are not observable from
  outside. **Not verified, and not assumed:** an output pad read back as an input,
  pull-down reads, GPIO interrupts from a self-driven pad, LEDC reaching a pad, and the
  UART1 bridge on the S3 model. The planner could not run esp-emu in this session (the
  pinned binary is not installed and was not downloaded); AKN-0701 and AKN-0705 probe
  those behaviours first and record the result in docs/VALIDATION.md §2. No acceptance
  criterion below depends on an unprobed behaviour except where it says so.
* The V0.5 and V0.6 pattern works: a production driver over an L1/L3 transport seam, a
  test-only fake behind the seam in the emulator test image, pure cores with 100 % line
  coverage, and the physical half written down as a V1 exit and a blank bring-up document.

**Decision.**

1. **Two levels of completion.** *V0.7 complete* means **software / lab-protocol
   verified**: the pin allowlist and its guards, the GPIO, PWM and measurement logic, the I²C
   scan and register logic, the SPI probe rules, the UART logic including auto-baud and
   logging, the self-test and its report, the apps, storage, logging and error behaviour. It
   never means a pad was driven, a wire was measured or a real peripheral answered. Each
   exit criterion splits into a software half (V0.7) and a physical half that **becomes
   ROADMAP V1 exit 13** and `docs/archive/legacy-bringup/v1-labtools.md` (written by AKN-0708, blank
   until V1). The three exit criteria that name "a Wokwi scenario" or "simulation" are
   reworded to the host and emulator evidence in ROADMAP V0.7; their intent is unchanged.
   Two exit criteria are added (frequency and duty measurement; self-test and export)
   because two scope items had none. Wokwi stays optional (ADR-0017) and no
   `sim/diagram.i2c.json` is created.
2. **One new seam, `akn_lab_transport`, the fifth and last allowed substitution of V0.7.**
   It carries four groups of calls and nothing else: pads (configure, level, hi-Z, edge
   capture, PWM), the shared I²C bus (probe, write, write-read), SPI transactions on a leased
   module slot, and the lab UART (open, read, write, change baud, close). Production is a
   thin wrapper over `akn_hal` (pads, PWM, UART), `akn_board_i2c_bus()` and
   `akn_module_spi`. The emulator test image substitutes it with one built on
   `test/fake/fake_lab.c`: a model of pads with an external source, an I²C bus with several
   devices at known addresses, SPI devices and a UART peer, all driven by pokes. One seam
   rather than four keeps `check_emu_image.py` at five substitutions, the fake in one file,
   and the layer table to one new transport component. **Reuse was considered and
   rejected:** `akn_module_transport` is read-only by construction (ADR-0021 §2) and one
   write call would remove that guarantee; `akn_subghz_transport` is the CC1101's.
   Production code has no fake mode and no simulator branch (ADR-0010). The production
   firmware needs **no new FreeRTOS task**: lab operations run on the app worker, and the
   UART driver is installed without an event queue. The raw GPIO and LEDC drivers stay in
   `akn_board` and `akn_hal` (`scripts/check.sh` `gpio-centralized` is unchanged);
   `akn_hal` gains the pad calls the transport wraps.
3. **Pin safety, owned by `akn_board`** (GPIO numbers stay there; SECURITY_SCOPE §4.6):
   * `akn_board` classifies every GPIO number, derived from the pin map and never
     hand-listed: `LAB` (38, 39: the lab UART pins, always offered), `SLOT` (a module slot's
     `MOD_CS` and `MOD_IRQ0/1`) and `RESERVED` (everything else, including every number
     outside 0 to 48). A `SLOT` pin is offered **only while its slot reads `ABSENT`** (no ID
     EEPROM answered). A `GENERIC`, `KNOWN` or `CONFLICT` slot, or any lease on it, withdraws
     its pins. Reserved pins are never offered, in no mode, not even to read: display, SD,
     buttons, buzzer, status LED, backlight, I²C, IR, USB, console, strapping and
     flash/PSRAM pins (HARDWARE §1, §2).
   * Enforcement is in the service, not only the UI: every pin call checks the offer, so a
     reserved pin returns `AKN_ERR_NOT_SUPPORTED` from the core, and again from the
     transport (defence in depth). A host test sweeps GPIO -1 to 64 against every call.
   * **Hot-plug:** the offer is recomputed on `AKN_SYS_MODULE`; a withdrawn pin goes to
     hi-Z at once and the owner is told (`lab: pin 40 withdrawn (slot 0)`).
   * **Drive needs an explicit arm.** An output, a PWM or a pulse is refused with
     `AKN_ERR_STATE` until the app has shown a confirm dialog naming the pin and
     "connected hardware may be damaged" and the user has pressed OK; the arm is per pin,
     lives in RAM, and is cleared by release, withdrawal and leaving the app. Before the
     dialog the app shows what the pin reads (floating, driven high, driven low), found with
     each pull for 2 ms; the dialog says so.
   * **Weakest drive strength** (`GPIO_DRIVE_CAP_0`, which ESP-IDF's driver documents as
     about 5 mA) for every lab output; the internal pulls are weak (about 45 kΩ, as noted in
     `board_devkitc1.c`).
   * **Contention is detected:** after an output is set, the pad is read back; a mismatch
     after 1 ms puts the pin in hi-Z, logs `lab: contention pin <n>` and tells the user.
   * **Default is input/hi-Z:** every pin is released to hi-Z (no pull) when the app stops,
     when a pin is withdrawn, and on a failed operation; PWM is stopped and the pad
     reconfigured as an input.
   * **V1 notes** (HARDWARE §2.4): 3.3 V logic only, not 5 V tolerant; the lab UART pins are
     series-protected and level-limited by design; the current into or out of any lab pin is
     bounded by the weakest drive and the V1 checks measure it. The board offers at most
     five pins; a lab header with spare pins is a V1 hardware requirement (ROADMAP V1
     hardware), not something V0.7 can invent.
4. **Frequency and duty without PCNT or MCPWM: timestamped edges.** A GPIO any-edge
   interrupt (in IRAM) stores `esp_cpu_get_cycle_count()` into a bounded ring of 1024
   entries owned by the app (4 kB of heap while the view is open); a pure core computes the
   frequency from the span of the rising edges and the duty from complete high intervals. A
   20 ms pre-gate counts edges to size the capture window so it fits the ring (10 ms to
   4 s). Range: **1 Hz to 50 kHz** measured; a faster signal reports "> 50 kHz, not
   measured" and a slower one "< 1 Hz"; a ring that overflows says so instead of returning a
   wrong number. Targets: frequency ±0.5 % up to 10 kHz and ±2 % to 50 kHz; duty ±2
   percentage points to 10 kHz and ±5 to 50 kHz. The host proves the arithmetic and the
   bounds on synthetic, jittered edge sets; **ISR latency and the real accuracy are V1
   measurements** (the V1 check wires `LAB_UART_TX` PWM into `LAB_UART_RX`).
   PWM out is LEDC through `akn_hal_pwm_*` on channel 2 (its own timer, since the HAL
   gives each channel one), 100 Hz to 40 kHz at the HAL's 10-bit resolution, duty 0 to 100 %
   in 1 % steps.
5. **I²C rules** (constants, never Kconfig): scan is address-only on 0x08 to 0x77, 112
   probes with a 5 ms timeout each, one sweep per request; speeds 100 or 400 kHz, default
   100; register reads of 1 to 16 bytes, a dump of at most 256 bytes after a confirm,
   because a read can change a device's state; **every write is confirmed** (address,
   register, bytes) and logged, 1 to 8 bytes; **writes are refused at the service** to the
   module ID EEPROM addresses (`akn_board` `module[i].eeprom_addr`, ADR-0021 §2: a
   descriptor is never written) and to the PN532's address while NFC is confirmed (its
   driver owns the protocol); no write loops, no repeat, no sweep-write. The hints table is
   at most 48 generic public addresses with "may be" wording, data only, no probing of
   identity registers, no secrets, no vendor database.
6. **SPI probe rules:** only on a **leased module slot**, through `akn_module_claim()` and
   `akn_module_spi`; only slots whose descriptor declares `MOD_SPI` and **no function
   bit** (a "SPI breakout" module, catalogue entry 34, `0x08`). A slot declaring `SUBGHZ` or
   any other function is refused (`owned by <driver>`): raw SPI to a CC1101 could write
   `PATABLE` or strobe `STX` and walk around the transmit policy (ADR-0022 §6), so the
   probe never touches a driver-owned module. One transaction of 1 to 32 bytes per
   confirmation (the dialog shows the bytes, slot, clock and mode), clock 100 kHz to 4 MHz
   (default 1 MHz), mode 0 to 3, no repeat or stream, every transaction logged with MOSI
   and MISO. No new capability bit: the probe is a tool on wiring, not a function a driver
   confirms (ADR-0021 §2); the app reads the module table itself, as Modules does.
7. **UART rules.** UART1 on the lab pins (`LAB_UART_TX/RX`, 38, 39), 3.3 V TTL only.
   Baud 1 200 to 921 600 from a fixed list; formats 8N1, 8E1, 8O1, 8N2, 7E1. Monitor: a
   4 kB RAM ring of received bytes, hex and ASCII views, framing and parity errors counted,
   overrun counted and shown (never silently dropped). Send: 1 to 32 bytes from a nibble
   editor, a short canned list, or a file `uart/send.txt` of at most 1 kB; one send per key
   press, no repeat. **"Bridge" is defined as the loopback bridge**: the device sends a
   known 64-byte pattern out of TX and verifies the identical bytes back on RX (with TX
   wired to RX, or through a peer that echoes), at the chosen baud, reporting bytes, errors
   and the first mismatch; ROADMAP exit 2's intent ("data round-trips at 115200") is met.
   **A USB-CDC bridge to a host is not built:** GPIO 19/20 are reserved and USB classes are
   out of scope until V2 (PROJECT.md out-of-scope list). **Auto-baud** is a pure core over
   the same edge capture: the shortest pulse width on RX, snapped to the nearest standard
   baud within 3 %, else "unknown". **SD logging** writes the received stream to
   `logs/uart_NNNN.log` through a 2 kB buffer on the app worker, at most 1 MiB per file, then
   stops and says so.
8. **Self-test** is a pure core in `akn_diag` over an injected check table, registered at
   the composition root (`main/selftest_checks.c`) so `akn_diag` needs no new edge.
   Automated: internal RAM (bounded pattern tests on one block of at most 32 kB that never
   takes free heap below 128 kB; PSRAM stays unused, ADR-0014), flash (two read-only SHA-256
   passes over the running image must agree, and the chip size must match the image header;
   nothing is erased or written), settings (NVS reads back), storage (if a card is mounted: a
   4 kB write, read-back and delete), module bus (the table agrees with address probes of
   the slot EEPROMs), event and stack sanity. **Operator-attested** (the device cannot see
   or hear itself): display colour bars, buttons (each key pressed in turn), buzzer, status
   LED; each is recorded as `attested`, never as `pass`. **Log export** writes
   `logs/report_NNNN.txt` (at most 16 kB: firmware version, board, uptime, `akn_diag`
   snapshot and tasks, module table, storage state, every self-test result with its
   evidence, and the tail of the log ring); without a card it is shown and logged only.
   The report stays on the device (SECURITY_SCOPE §2: "Self-test, diagnostics, measurement,
   logging, export"); nothing is sent anywhere.
9. **Emulator evidence is integration evidence.** *Production image:* the I²C app finds
   exactly 0x50 and reads zeros there through the real driver (the facts of V0.5), a write
   there is refused, the GPIO app offers exactly 38 and 39 (slot 0 reads generic), a
   pull-up read of an unconnected pin is high, and, if the AKN-0705 probe shows the UART1
   bridge works on the S3 model, a host-side peer round-trips bytes through the production
   UART driver. *Test image:* the fake carries the multi-device bus, an external source on
   a pad, a wire between two pads, a UART peer, SPI devices and faults. The emulator never
   shows a pad moving, a wire carrying a signal or a peripheral answering; the fake is
   spec-derived and never a recording. Harness additions (not firmware): `test_emu.py`
   gains the poke names and an optional `uart1_peer` for the bridge scenario.
10. **Budgets and gates.** Production boot heap **≥ 200 kB** (current 240 732 B) with a V0.7
    ceiling of **16 kB** of boot-heap cost in total (closing figure ≥ 224 kB); per-task
    limits are in each task. Binary 483 216 B now; ceiling **+52 kB** (≤ 535 kB of the 4 MB
    partition). Test image boot heap 237 812 B now. Transient buffers (4 kB edge ring, 4 kB
    UART ring and driver, the RAM-test block) are heap, held only while a view runs, and
    freed on exit like AKN-0603's capture buffer. Heap after leaving every app is within
    1 kB; drops 0.
11. **LVGL re-evaluation (ADR-0005's V0.7 trigger).** Scored at the end, from the apps
    actually built: a hex/ASCII monitor is scrollable text (one trigger); there is no chart
    widget, animation or on-screen keyboard (the nibble editor and fixed lists are enough).
    Provisional outcome, to be confirmed by AKN-0708: **keep the in-house UI**, since fewer
    than two triggers are met; the scoring is a AKN-0708 deliverable recorded as an ADR-0005
    addendum.
12. **Task order** (dependency order, each the size of a V0.6 task): 0701 pin safety, the lab
    seam and the fifth substitution; 0702 GPIO app; 0703 frequency and duty; 0704 I²C
    scanner; 0705 UART tools; 0706 SPI probe; 0707 self-test and export; 0708 exit.
    Launcher rows, events and pokes are in TASKS.md.
13. **Scope bound.** These are bench tools for our own hardware (SECURITY_SCOPE §1 to §2). No
    tool drives a pin, bus or module it does not own, no tool bypasses another owner's
    policy (the transmit limits, the module EEPROMs), no tool loops unattended, and nothing
    is a database of third-party devices, codes or credentials.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Four seams (pads, I²C, SPI, UART) | Four substitutions and four fakes for one milestone; one transport with four call groups is one substitution and one fake |
| Extending `akn_module_transport` with writes | Removes the "read-only by construction" guarantee of ADR-0021 §2 |
| Relying on esp-emu alone (no fake) | It cannot drive a pad, has one I²C device, and has no SPI device; the multi-device and wire evidence would be missing |
| Waiting for `--i2c-dev` (esp-emu v1.x) | Not in the pinned 0.44.0; a version bump is its own change (`esp_emu.lock`), and one register-file device would still not be several known devices wired to our own scenarios |
| PCNT or MCPWM capture for frequency | The roadmap excludes them; PCNT cannot see duty, and the emulator cannot stimulate either |
| Offering the status LED, buzzer, IR or other owned pins | Their drivers own them; the guard is that no lab call can reach a pin another owner has |
| Offering slot pins on `GENERIC` slots | A slot with an unreadable ID may still hold a chip whose outputs would fight ours |
| Raw SPI to any slot, including a radio | Bypasses the transmit policy (ADR-0022 §6) |
| A USB-CDC to UART bridge | USB pins are reserved and USB classes are out of scope until V2 |
| A new capability bit for the lab apps | Nothing a driver confirms; the pins are onboard, the slot rules are checked in the probe |
| Treating operator-attested checks as `pass` | A device cannot see its own panel; claiming it would be a false green |
| A persistent pin "profile" in NVS | Flash wear and a risk of driving a pin at boot; the state is RAM and starts hi-Z |

**Consequences.** Five apps join the launcher: System gains Self-Test; Lab gains GPIO, I2C,
SPI and UART (titles sort `GPIO`, `I2C`, `IR`, `NFC`, `SPI`, `Sub-GHz`, `UART`).
`akn_board` gains `lab_uart_tx/rx`, pin classes and validation; `akn_hal` gains pad
configuration, hi-Z, edge capture and PWM stop (with its host fake); a new component
`akn_lab` (L2 cores, L3 service) and `akn_lab_transport` (L3 port, uses `akn_module`'s
lease). System event ids: 8 `AKN_SYS_LAB`, 9 `AKN_SYS_SELFTEST`. `check_emu_image.py`
allows exactly five substitutions. The module catalogue gains entry 34, the SPI breakout.
The V0.7 report separates software, fake-device, host, emulator and deferred physical
evidence. `docs/archive/legacy-bringup/v1-labtools.md` is written by AKN-0708 and filled in at V1.

**Revisit trigger:** an esp-emu with external pad stimulus or a multi-device I²C model
(`--i2c-dev`, co-simulation) which could replace parts of the fake, the V1 board's lab
header, the first real measurement of ISR latency, or a need for a USB bridge.

**Addendum (2026-11-24, AKN-0701).** The emulator behaviours the Context left unprobed were
run on the pinned esp-emu 0.44.0 (a throwaway probe task on the production image; every row is
in docs/VALIDATION.md §2). *Works:* an output pad reads back as an input; a pad the firmware
toggles itself raises its GPIO interrupt (20 of 20 edges); the I²C sweep over 0x08 to 0x77
finds exactly 0x50. *Does not:* **pull-down reads** (an input reads high with a pull-down, a
pull-up or no pull on every unconnected pad tried, and a pad released after being driven low
reads high too) and **LEDC reaching a pad** (a pad routed to LEDC reads low at every duty).
*A correction:* the built-in EEPROM at 0x50 **accepts writes** and returns them, so AKN-0704's
refusal of writes to it (§5) is firmware's alone; its production-image scenario checks that a
refused write left the register at zero. Consequences for the later tasks: the pad-state probe
(§3) reports every unconnected pad on the production image as driven high, and PWM output and
its measurement (§4) are proven on the host and the test image only; no acceptance criterion
may depend on either in the production image. The decisions AKN-0701 took where the plan
was silent, each the smallest sound choice and none changing a rule above:

1. **Board API.** `akn_board_lab_pins()` copies into a caller buffer instead of handing out a
   static table (no lazy initialisation to race), and every pin function has a map-taking form
   (`akn_board_pin_class_of()`, `akn_board_lab_pins_of()`) so the host tests can move a pin.
   Names are board-neutral (`MOD0_CS`, `MOD0_IRQ0`, `MOD0_IRQ1`): slot 0's lines are
   `SUBGHZ_*` in HARDWARE §2.2, but the lab does not know what a slot carries.
2. **The transport guards slot lines too.** `akn_lab_pad_ok()` reads the module table, so
   "again from the transport" holds for a slot pin and not only for the static class; the
   layer edge `akn_lab_transport -> akn_module` therefore exists now rather than at
   AKN-0706. One call is exempt: `pad_hiz` accepts any classified pin, because withdrawal must
   be able to release a pin that has just stopped being offered.
3. **Hot-plug.** Every call checks the *live* offer, and the refresh runs from
   `main/module_bridge.c` on `AKN_SYS_MODULE` (the apps may call it too), so the hi-Z and the
   log happen with no app open. The service logs `lab: pin <n> withdrawn (slot <s>)` for every
   pin that leaves the offer, held or not (the hi-Z is for held pins), and `lab: pins <list>`
   whenever the offer changes; `AKN_LAB_EVT_PINS` is published on each. An `ABSENT` slot
   cannot hold a valid lease (a claim needs `KNOWN`, removal invalidates it), so "unleased" needs
   no separate query.
4. **A failed drive also clears the arm** (contention, a transport error), not only release,
   withdrawal and leaving the app: after a contention the user confirms again.
5. **Pad state.** Pull-up high and pull-down low is floating; high with both is driven high; low
   with both is driven low; low with the pull-up and high with the pull-down is `AKN_ERR_IO`
   (the pad moved while it was looked at) and ends in hi-Z.
6. **Small facts.** Owner names are cut to 15 characters. `akn_lab` has no Kconfig options
   (every limit is a constant), so it has no `Kconfig.akn`. No `emu_lab_*` poke is added: nothing
   drives a pad before the GPIO app (AKN-0702), which brings them with it.
7. **HAL pad hygiene (ESP-IDF).** `gpio_config()` reserves an output pad and warns `gpio:
   conflict found` on every later output configuration, and LEDC refuses a reserved pad;
   `gpio_reset_pin()` revokes. `akn_hal_gpio_*` therefore tracks the pads it made outputs,
   sets only the level when a driven pad is driven again, and resets the pin on any other
   configuration. AKN-0702 relies on this before it routes a pad to LEDC.

**Addendum (2026-11-24, AKN-0702).** The GPIO app and the PWM and pulse outputs. The plan was
silent or ambiguous on the points below; each is the smallest sound choice and none changes a rule
above. The emulator probes of the 0701 addendum still hold: no acceptance criterion depends on
LEDC reaching a pad or on a pull-down read in the production image, so PWM is proven as arithmetic
on the host and as a request on the test image, and its waveform is a V1 logic-analyser check.

1. **Keys.** The plan's "one decade steps up/down on UP/DOWN" cannot be: UP and DOWN move the
   selection in every `ui_menu`, and the Mode, Pull, Level, Freq, Duty and Width rows are
   adjusted with LEFT and RIGHT like every other value row (press and repeat). The frequency row
   moves by the leading digit of its decade (100, 200, … 900, 1000, … 9000, 10000, … 40000: 22 rungs
   in 21 steps), so a decade is one press away from a rung and every decade is crossed; duty
   moves by 1 %; width through the six fixed widths. `lab_pwm_step_hz()` is pure and swept.
2. **The home list is always `Hi-Z`.** BACK from a pin releases it, so the app holds no pin at
   home: the state column reads the service (`akn_lab_info()`), which says "not held". The
   live state is the pad row inside a pin's view (`IN H`, `IN L`, `OUT H`, `OUT L`, `PWM`, `Hi-Z`),
   refreshed after every action and on a mode change; an input's level is read when the view
   refreshes and on the Read row, because no timer runs. The pad row carries the pin number and name
   (the status-bar title only repaints when a screen is pushed, so it stays "GPIO").
3. **Pin view.** Mode (Hi-Z, Input, Output, PWM, Pulse) is the first row. Changing it releases the
   pad first (which stops a PWM); an input applies its pull at once (a read is not a drive).
   Hi-Z has a Probe row (floating, high or low: `akn_lab_state()` then released again), Input a Pull
   and a Read row, Output a Level, Drive and Toggle, PWM a Freq, Duty and Start (Stop while it
   runs), Pulse a Level (the pulse's polarity, which the plan left out), a Width and Pulse. A setting
   never drives: only an action row does. Toggle flips the Level row and drives it.
4. **The confirmation** runs `akn_lab_state()` for "reads: floating | high | low", releases the
   pad again, and asks. OK arms the pin for the session and goes on with the action; BACK leaves
   the pad in hi-Z and logs `gpioapp: cancelled pin <n>`. A failing probe is a log line and no
   dialog. Stopping a PWM needs no confirmation.
5. **Service additions** beyond the plan, each small: `akn_lab_hiz(pin)` (release the pad, keep
   the pin and its arm: the Mode row needs it), `akn_lab_info(pin)` (mode, pull, output level,
   PWM values, arm: tracked by the pure core so the app never guesses) and
   `akn_lab_pulse_cancel()` (no lock). `akn_lab_pwm_start()` on the pin that already has the
   PWM restarts it with the new values, which makes Freq and Duty live while it runs; a second pin is
   `AKN_ERR_BUSY`. The PWM's stop keeps the arm. Every call that puts the pad in another mode
   (input, hi-Z, drive, probe, pulse) stops the PWM first, and so does every exit path.
6. **Pulse.** The pulse is the service's: the idle level (the opposite of the pulse's) is driven
   and read back after 1 ms, so a pad that does not follow it is a contention before anything is
   sent; the transport then drives the level for the width and the opposite level again; the service
   restores the mode the pad had (hi-Z, an input with its pull, or an output at its level, read
   back). A short to the *idle* level cannot be seen by the read-back and is left to the V1
   measurement; it is not claimed. The wait is the transport's: under 1 ms a busy wait (`esp_rom_delay_us`,
   via the new `akn_hal_delay_us()`), otherwise `akn_hal_delay_ms()` in slices of at most 10 ms.
   The pulse runs on the app worker and holds the service's mutex for its width (up to 1 s), and the
   worker join timeout is also 1 s, so the wait must end early: `akn_lab_pulse_cancel()` (a
   volatile flag, no lock) is called by BACK, by the screen's `on_exit` (which the manager calls
   before it joins the worker) and by `akn_lab_refresh()` (so a hot-plug never waits behind a pulse).
   A cancelled pulse still ends at the opposite level and the mode is restored. While a pulse runs
   every key but BACK is swallowed: one pulse per key press.
7. **PWM details.** The PWM is not read back (a square wave has no one level), so a pad driven by
   something else is not detected; the confirmation, which shows what the pad reads, is the guard.
   LEDC channel 2 with its own timer, 10-bit resolution, `akn_hal_pwm_set_duty_pct()` unchanged
   (the buzzer's and the backlight's channels are never named by the lab, and a host test pins
   that): duty 100 % is 1023 of 1024 ticks, a low glitch of 0.1 % per period, inside the ±2 point
   accuracy ADR-0023 §5 allows. `lab_pwm_plan()` models the divider (80 MHz APB, Q8, valid 1.0 to
   1023.996) and is the production validity check: every integer frequency from 100 to 40 000 Hz is
   in range with a worst error of 997 ppm (39 960 Hz), bounded at 0.2 % by construction (half a
   divider step at a divider of 1.0); ESP-IDF's own clock choice may do better. The weakest drive
   strength of a pad that LEDC drives is set after the routing (`akn_hal_gpio_drive_weak()`), and a
   pad routed to LEDC is tracked with the outputs, so the next `config_in`/`hiz` resets it.
8. **Contention and a transport fault are both `AKN_ERR_IO`** (the 0701 contract), so the app's alert
   ("Contention": the pin did not follow what it drove, released) covers both; the service's own
   `lab: contention pin <n>` line says which. Every failure ends in hi-Z with the arm cleared.
9. **Logs (contract).** App: `gpioapp: home <pins>`, `open pin <n> <name>`, `pin <n> <state>` on
   a change, `pin <n> pull <none|up|down>`, `pin <n> read <H|L>`, `pin <n> probe <…>`,
   `confirm pin <n> reads <…>`, `cancelled pin <n>`, `pin <n> drive failed: released`, `pin <n>
   withdrawn`, `close pin <n>`. Service: `lab: armed pin <n>`, `pwm pin <n> <hz> Hz <duty> %`,
   `pwm stopped`, `pulse pin <n> <high|low> <us> us`, `released pin <n>`, `released all`.
10. **Test image.** The pokes are `emu_lab_ext_pin` (default 38), `emu_lab_ext_mode` (0 none, 1 high,
    2 low, 3 square), `emu_lab_ext_hz`, `emu_lab_ext_duty`, `emu_lab_wire` (`from * 64 + to`) and
    `emu_lab_fault` (a `fake_lab_fault_t`, any pad, until it changes). With a wire in place a PWM start
    is followed by the model's own check (the destination pad sampled 1000 times over four periods):
    `lab: wire 38 -> 39 edges=4 high=25%`. The scenario is split in two (`storage/v07-gpio`,
    `storage/v07-gpio-pwm`) to stay inside the 20 s budget. `check_emu_image.py` still allows five
    substitutions; the fake adds no sixth.

**Addendum (2026-11-24, AKN-0703).** Frequency and duty from timestamped edges. The plan was silent
or ambiguous on the points below; each is the smallest sound choice and none changes a rule above.
The probes of the 0701 addendum still hold (a self-driven pad raises its interrupt, an unconnected
pad does not, LEDC does not reach a pad): no acceptance criterion depends on a pad that moves in
the production image, so the arithmetic is proven on the host against an independent Python
reference, the edges on the test image over the pad model, and the real interrupt only as far as
"installed, counted nothing, removed" on the production image. ISR latency and the accuracy of a
real signal stay V1 measurements.

1. **IRAM placement (the open question of the 0701 finding).** The edge handler is `IRAM_ATTR` and the
   interrupt service is installed with `ESP_INTR_FLAG_IRAM`. Reason: a flash operation in the middle of
   a window (a settings write, a log file) would otherwise delay a stamp by milliseconds, a gap that is
   indistinguishable from a slow signal, and the result would be a wrong number, which §4 forbids. The
   cost is the handler's own 84 B: the default IRAM was already full (16 384 of 16 384 B, 0 B free), so
   the linker places it in the instruction region of DIRAM and the heap shrinks by about that much (the
   measured effect on the boot heap is in docs/measurements.md, "V0.7 lab tools", inside the 0.5 kB
   the task allows). A non-IRAM handler was rejected because its failure is silent.
2. **The handler switches itself off.** Once `limit` edges have come (the ring's capacity plus one, so an
   overflow is known, or 4 096 for the pre-gate that has no ring) the handler masks its own interrupt
   with the register-level `gpio_ll_intr_disable()`. A signal far above 50 kHz (a 10 MHz clock on a lab
   pin) would otherwise keep the CPU in the handler until the interrupt watchdog fired. The driver's own
   `gpio_intr_disable()` is not IRAM-safe without `CONFIG_GPIO_CTRL_FUNC_IN_IRAM`. ESP-IDF's
   `gpio_ll.h` does not compile under our `-Wconversion -Wsign-conversion -Werror` (its inline
   functions narrow into register bit fields), so `akn_hal_esp.c` includes it inside one documented
   `#pragma GCC diagnostic push/pop`: third-party code, the only pragma in the tree, explained at the
   include.
3. **HAL signature.** `akn_hal_gpio_edges(pin, window_us, ts, cap, *n, *seen, *first_level)`: `*seen`
   (edges counted, up to `cap + 1`, or 4 096 when `cap` is 0) replaces the plan's `overflowed` flag,
   because the pre-gate has to count and the ring has to say that it overflowed with one call shape;
   `seen > cap` is the overflow. `*first_level` is read just before the interrupt is enabled. The
   wait sleeps in 10 ms slices while the window is long and busy-waits the last 20 ms, so a 10 ms
   window is 10 ms and not 11; it ends early when the ring is known to have overflowed, and on a
   cancel (`AKN_ERR_STATE`). The GPIO interrupt service stays installed after the first
   measurement (one allocation of 49 handler slots, in the heap); every window adds and removes the
   pad's handler. `akn_hal_tick_hz()` is the CPU clock from `esp_rom_get_cpu_ticks_per_us()`.
4. **The ring is the app's, per measurement.** The plan said the app allocates it when the Measure view
   opens. The app allocates the 4 kB on the worker for one measurement and frees it before it
   announces the result, so nothing is held between measurements and no exit path can leak it. The
   service allocates nothing and takes `ring, cap`; a ring longer than 1 024 is cut to 1 024, one
   shorter than 2 is refused.
5. **The rules the plan left to the arithmetic** (all in `lab_meas.h`, restated by the Python
   reference): a step between stamps is the unsigned 32-bit difference and 2^31 or more is a stamp
   that went backwards (`INVALID`: one more status than the plan listed, shared with a zero clock and
   a ring longer than 1 024); a pulse under 1 µs, a zero step included, is a `GLITCH`; fewer than two
   rising edges is `TOO_SLOW` (a window shorter than two periods); no edge at all is `NO_SIGNAL` and
   carries the level the line sat at; an `overflowed` ring is `OVERFLOW` whatever the stamps say. The
   range limits carry a guard so a signal at the limit, read with its own jitter, is not refused:
   `TOO_FAST` above 50 kHz + 0.1 %, `TOO_SLOW` below 0.99 Hz (one count of the 0.01 Hz unit). A signal
   outside the range is never a number: frequency, duty and period are zero unless the status is `OK`.
6. **Window sizing.** The gate counts edges for 20 ms; `lab_meas_plan()` sizes the window for about 768 of
   the 1 024 stamps (`768 * 20 ms / edges`), clamped to 10 ms to 4 s, and 4 s when the gate saw
   nothing. At the top of the range that is the 10 ms floor: 1 000 to 1 002 edges for 50 kHz to
   50.05 kHz, inside the ring with 22 stamps to spare, which is why the gate refuses more than
   50.05 kHz at once (3 200 edges at 80 kHz) and no capture follows. The host sweeps every gate count
   from 1 to 4 096 against the ring.
7. **After a measurement the pad is what it was**: an input with its pull, mode `IN` in
   `akn_lab_info()`. "The pin is released" in AC 3 is read as the edge interrupt (the only thing a
   measurement adds) being gone; release to hi-Z stays what BACK, leaving and withdrawal do. A
   transport failure ends in hi-Z with the arm cleared (the 0701 contract); a cancel
   (`AKN_ERR_STATE`: BACK, `on_exit`, the hot-plug refresh) leaves the pin as it is. The transport
   re-checks the pin's class only: the plan said "an input-configured pin", but the service already
   requires the pin held in mode `IN`, and the transport has no memory of modes.
8. **The cancel is a per-capture flag**, like the pulse's: cleared when a capture starts, set by
   `akn_lab_measure_cancel()` (no lock). A cancel that arrives between the gate and the window is
   therefore lost and the measurement ends within 4 s instead of 10 ms; BACK has released the pin by
   then, so the cost is a delayed return of the worker, not a wrong state. The app swallows every key
   but BACK while it waits.
9. **The Measure row** is the fourth row of the Input view (Mode, Pull, Read, Measure, Pad); its value is
   "50 kHz max" until there is a result, then the result line (`1.000 kHz duty 25.0 %`,
   `250.00 Hz duty 50.0 %` below a kilohertz, `> 50 kHz, not measured`, `< 1 Hz`,
   `no signal (high)`, `overflow: too many edges`, `glitches (< 1 us)`, `invalid timestamps`),
   cleared by a change of pull or mode. The log form is `lab: measure 1000.0 Hz duty 25.0 %`,
   `too fast`, `too slow`, `no signal (high)`, `overflow`, `glitch`, `invalid`.
   `AKN_LAB_EVT_MEASURE_DONE` (2) is published with every result; the app is told by its own
   worker note, which arrives after the result is stored.
10. **AC 4 and the one-pin app.** The GPIO app holds one pin and BACK from a pin releases it (0702), so a
    PWM on pin 38 cannot keep running while pin 39 is measured: the emulator cannot show a PWM wired
    to a measured pad through the app. The host proves exactly that path (`test_lab_pins`: PWM on 38,
    wire 38 to 39, pin 39 measured at six frequency and duty pairs, a gate and a window each) and the
    test image measures an external source on pad 39 through the app (`storage/v07-measure`), over the
    same pad model and the same service. The V1 check "`LAB_UART_TX` PWM into `LAB_UART_RX`" needs two
    live pins, which the app cannot give; it is AKN-0708's to restate (a signal generator, or the
    UART tool's own loopback pattern), not decided here.
11. **The pad model's edges.** `fake_lab_pad_edges()` gives the stamps of an external source, a wire or the
    pad's own PWM at 240 ticks per microsecond from the model's clock, with the period `240 MHz / hz`
    in whole ticks (error at most `hz / 240 MHz`), optional jitter (a deterministic function of a seed
    and the edge's number, kept in order), glitch pairs and a counter epoch (a window across the
    32-bit wrap). The test image's transport stamps from the emulated clock and waits the window out
    in slices, like the hardware. No new poke is needed (`emu_lab_ext_*` and `emu_lab_wire` carry the
    sources), so `check_emu_image.py` still allows five substitutions.
12. **The vectors.** `scripts/gen_lab_vectors.py` has its own reference implementation of the rules in
    `lab_meas.h` (exact rational arithmetic, the counter unwrapped into integers, edges as (time,
    level) pairs) and 79 edge sets: every frequency of the catalogue (1, 2, 10, 100 Hz, 1, 10, 25,
    50 kHz) at six duties with seeded jitter of up to ±2 µs (never more than a quarter of the shortest
    pulse, so it cannot reorder edges), the pairs whose shortest pulse is about a microsecond, which
    the reference itself reports as `GLITCH`, the limits, a steady line, one and two edges, an
    overflow, a counter wrap, a glitch train and hostile input. Generation fails if the reference's
    result for a measured vector (49 of them) is outside the accuracy of §4 (±0.5 % to 10 kHz, ±2 % above;
    ±2 and ±5 points of duty). The jitter is zero-mean and seeded: a systematic bias of the real
    interrupt (a latency that differs between the rising and the falling edge) is a V1 measurement.

**Addendum (2026-11-24, AKN-0704).** The I²C scanner. The plan was silent or ambiguous on the points
below; each is the smallest sound choice and none changes a rule above. The probes of the 0701 addendum
still hold (the sweep finds exactly 0x50; the emulator's EEPROM accepts a write, so the refusal is the
firmware's alone) and no acceptance criterion depends on more than they show.

1. **The refusal rule is one table, stated three times and tested against a fourth.** *A module ID EEPROM
   takes a one-byte pointer and a read, nothing else; the PN532 takes nothing while NFC is confirmed.* The
   pure core (`lab_i2c_refusal()`, with the reason `module eeprom` or `nfc reader`), the transport's guard
   (`akn_lab_i2c_allowed()`, an inline function in `akn_lab_transport.h` that the production file, the
   test image's transport and the host shim all call) and the independent Python table in
   `scripts/gen_lab_vectors.py` (112 vectors: seven addresses, eight transaction shapes, NFC on and off) give
   the same answer; the core's answer is the service's, the guard's is "again from the transport" and refuses
   before the bus is touched. Two readings go beyond the plan's wording: **a 16-bit register read of a module
   EEPROM is refused**, because the two bytes before the repeated start are a pointer and a data byte, which
   is a write to the chip (the model's 0x68 does exactly that); and **a read of the PN532 is refused as well
   as a write** while NFC is confirmed, because a status read there consumes the driver's frame (the fake
   PN532 models it). Without NFC confirmed the PN532 is an ordinary address. The scan itself is address-only
   and is never refused: it must be able to list them.
2. **The I²C group is a target-only file and a host shim.** The production transport gains
   `lab_transport_i2c.c` (ESP-IDF's I²C master driver, `PRIV_REQUIRES esp_driver_i2c`): a probe is
   `i2c_master_probe()` on `akn_board_i2c_bus()`; a transaction attaches a device handle for itself at the
   requested clock and removes it again, so no handle outlives a call (the driver keeps no duplicate check,
   verified in the IDF source, and applies each handle's own clock to its own transactions). `scripts/check.sh`
   `gpio-centralized` is unaffected (`driver/i2c_master.h` is not `driver/i2c.h`, and `akn_hal` still wraps
   no I²C). Because the file needs the driver it cannot be host-built like `lab_transport_hal.c`; the host
   builds `test/host/support/lab_transport_i2c_host.c`, the same guard in front of the pad model's bus. The
   fifth substitution stays the last: the test image's transport carries the I²C group too, and
   `check_emu_image.py` still allows five.
3. **One bus in the test image.** `fake_lab.c` models five devices (0x23, 0x3C, 0x48, 0x68, 0x76, specified in
   `fake_lab.h`) and delegates every other address to hooks (`fake_lab_i2c_ext()`); the test image binds them
   to the fake module transport (0x50 to 0x57, the 24C02 behind the slots) and the fake NFC transport
   (0x24), so one scan shows one consistent bus. **Consequence for AC 1:** the fake PN532 is on the bus from
   boot, so a scan on the test image lists `0x23 0x24 0x3c 0x48 0x68 0x76`; "exactly the five" holds when the
   NFC fake is switched off (`emu_nfc_fault = 1`, which is how `storage/v07-i2c` shows it) and, on the host,
   with no hook bound. The poke `emu_lab_i2c_devs` (a bitmask, `0x1F` at boot) selects the five;
   `emu_lab_i2c_fault` maps 1 to NACK_ALL, 2 to a timeout at 0x48 only (the sweep goes on without it), 3 to
   STUCK (every call times out) and 4 to DROP_DEVICE at 0x68 (it answers once and vanishes). The model's
   pointer semantics follow real parts: the first byte written is the pointer, the following bytes are stored
   from it, reads continue from it, both wrap at 256.
4. **The sweep and its errors.** An ACK or a NACK is an answer; anything else (a timeout, a bus error, a
   missing bus) is an error, three in a row end the sweep with `AKN_ERR_IO` and the list so far, and
   `akn_lab_scan_t` carries `errors` (the count of failed probes, which the log shows as `(2 errors)` when
   the sweep still finished). A NACK storm is 112 probes and an empty list, never an error. The call is
   synchronous on the caller's task (at most 112 probes of 5 ms), so `AKN_LAB_EVT_SCAN_DONE` is **not
   added**: the return is the completion, and the id stays reserved in the event list. The I²C group has its
   own mutex, so a dump never holds up a pin; no task is added.
5. **The arm is a fingerprint, and any call spends it.** `lab_i2c_arm()` stores a 32-bit FNV-1a of what the
   dialog showed (`'W'`, address, width, register, count, bytes; `'D'` and the address for a dump; the speed is
   not shown and so not part of it). The next `write` or `dump` takes it whatever it returns: success, a bus
   error, an invalid argument, a refusal or a different payload all spend it, so a failed confirmation never
   leaves a live arm behind. An arm is stale after 30 s (the clock is injected, the wrap is handled), a later
   arm replaces an earlier one, and `akn_lab_i2c_disarm()` clears it (BACK out of an editor, the app
   stopping). The order inside the service is arguments, then the refusal, then the arm, so a refusal needs
   none and a refused call is `NOT_SUPPORTED`, not "not armed". A dump is armed like a write (§5: "after a
   confirm"). `akn_lab_i2c_refusal(addr, reg16, write)` lets the app say so before it asks; the app then
   **still makes the call, unarmed**, so the service refuses it and logs `lab: i2c write refused: module
   eeprom` on every build: the rule is demonstrably the service's and not only the app's.
6. **The editor is rows, not a nibble cursor.** UP and DOWN move the selection in every `ui_menu` (the 0702
   addendum, point 1), so the register, the byte count and each byte are rows adjusted with LEFT and RIGHT,
   and a *Nibble* row says which nibble that is (high or low); a nibble wraps inside itself, so every byte is
   at most 16 presses from any other (`test_i2c_views`: all 256 values). The register and nibble carry over
   from the Read editor to the Write editor and back within one device (write a register, read it back, no
   setting up again) and reset when another device is opened; a result is forgotten when the register moves.
   The selection follows the row, not the index, when rows come and go (a result, a 16-bit register's high
   byte, the byte rows). A 16-bit register's high byte is its own row (*Reg high*).
7. **The hints table** is 31 entries of address and the whole phrase, sorted, in "may be ..." wording, at most
   30 characters so a phrase fits a row beside its address; it holds the examples the plan gave in shorter
   words. `akn_lab_i2c_hint()` is a lookup and probes nothing. 0x50 and 0x51 say "may be EEPROM or a module
   ID", 0x24 "may be NFC reader (PN532)".
8. **Logs (contract).** Service: `lab: i2c scan found 0x23 0x3c ...` (`none`; the first 16 and `+n`; `(n
   errors)`), `lab: i2c scan bus error found <...>`, `lab: i2c read 0x68 reg 0x75 68` (the bytes), `lab: i2c read
   refused: <reason>`, `lab: i2c dump 0x68 ok` / `<error>` / `dump refused: <reason>`, `lab: i2c write 0x68 reg
   0x6b 01 ok` / `<error>`, `lab: i2c write refused: <reason>`. App: `i2capp: home`, `scan <n> found`, `scan bus
   error after <n> found`, `open 0x68`, `read 0x68 reg 0x75 len 1: 68`, `read ... failed: <err>`, `confirm
   write 0x68` / `confirm dump 0x68`, `cancelled write 0x68`, `write 0x68 reg 0x6b: 01 ok`, `dump 0x68 ok`,
   `Write refused: module eeprom` (the same for Read and Dump), `speed 400 kHz`.
9. **Evidence.** *Production image* (`v07-i2c-prod`): the scan lists exactly `0x50` (so 0x10, 0x24, 0x51 and
   0x52 NACK), a read of 0x50 register 0 returns eight zeros, a write to it is refused with no confirmation and
   no write logged, and a read after it is still zero; docs/VALIDATION.md §2 records the whole list. *Test
   image:* `storage/v07-i2c` (five devices, WHO_AM_I, a cancelled and then a confirmed write that reads back,
   a second press that asks again) and `storage/v07-i2c-bus` (a module and the PN532 on the same bus, the
   refusals of both, a dump behind a confirmation, a stuck bus ending the sweep with `Bus error`, recovery).
   *Host:* `test_lab_i2c` (the sweep over 15 vectors, the bus and its faults, every refusal, the arm, lengths at
   each edge, fingerprints, hex and the hints), `test_i2c_views`, `test_ui_i2c` (33 frames pinned after
   inspection), `test_fake_lab`, and the independent Python reference for the sweep, the fingerprint (FNV-1a),
   the refusal table and the hex text; `lab_i2c.c`, `lab_i2c_hints.c`, `i2c_views.c` and `fake_lab.c` run at
   100 % lines. Nothing here shows a device answering on a wire (ROADMAP V1 exit 13).

**Addendum (2026-11-24, AKN-0705).** The UART tool. The plan was silent or ambiguous on the points
below; each is the smallest sound choice and none changes a rule above. The probes of the 0701 addendum
still hold, and the probe this task owns ran first.

1. **The `--uart1-tcp` probe passed on the S3 model, so the production scenario exists.** A throwaway task on
   the production image (not committed) installed UART1 (`uart_driver_install`, 115 200 8N1, pins 38 and 39)
   and echoed, with a host peer on esp-emu 0.44.0's `--uart1-tcp` bridge (the emulator listens, the peer
   connects). The device's 64 bytes `00..3f` reached the peer intact; the peer's 1 000, 3 000 and 20 000 bytes
   came back identical, none lost; the first 256 bytes of a reply arrived 174 µs of emulated time after the
   device sent. The emulated UART has **no baud timing**: 20 000 bytes returned in 0.08 s of wall time, where
   115 200 baud needs 1.7 s each way, so bytes arrive at once whatever baud is configured, and the pins are not
   part of the bridge. `v07-uart-prod` therefore shows the real ESP-IDF driver, the real transport and the
   service working end to end; it never shows a baud rate or a level (every row is in docs/VALIDATION.md §2).
   The harness gains `uart1_peer = "echo"` (a thread in `scripts/test_emu.py`: it connects to the port the run
   opened, sends back every byte and nothing of its own, and fails the scenario if it cannot connect; the test
   image refuses the key, its UART is the model's) and three pokes.
2. **Three pure files and one session, no sixth substitution.** `lab_uart.c` (the baud and format lists, the
   byte ring, the loopback pattern and its judgement, the send file's grammar, log names, CRC-32, hex and ASCII
   rows), `lab_autobaud.c` and `lab_uart_svc.c` (the session over an injected I/O table: which pins it holds, the
   ring and counters, send, loopback, auto-baud) are pure and run at 100 % lines; `akn_lab.c` binds the session to
   the pin hold, the transport, two locks (one operation at a time; a short one around the ring and counters, so the
   UI can read them while the worker waits on the line), the log and the event bus. The UART group goes through
   the same `akn_lab_transport` as everything else: still five substitutions. The text helpers the app needs
   are the `akn_lab_uart_*()` functions of `akn_lab.h`, so the app includes one header.
3. **The monitor drives nothing; TX is armed like any lab output.** The plan's `uart_open(baud, fmt, rx_buf)` gains
   a `tx` flag: a session opens receive-only (the TX pad is never touched), and `akn_lab_uart_tx_enable()`,
   which the app calls only after the confirmation naming `LAB_UART_TX`, arms the pin (the arm of §3, per pin,
   cleared by release) and installs the driver again with TX routed at the weakest drive strength
   (`akn_hal_gpio_drive_weak()`). Send and the loopback test are `AKN_ERR_STATE` without it. The pad is not
   read back (a line a peripheral drives has no one level, like the PWM's, 0702 addendum 7): the confirmation
   is the guard. The confirmation is asked once per view (Send, Loopback test): the session, and with it the arm,
   lives from entering the view to leaving it, and the pins are held only while a view or a job needs them.
4. **The driver has an event queue, not none.** The plan installed it with no queue "so no driver task"; the
   driver has no task either way (it is interrupt driven), and without a queue ESP-IDF reports a framing error, a
   parity error or an overrun nowhere, which the spec requires counted and shown. The transport therefore
   installs a 32-event queue and every read drains it into the caller's counters; a storm faster than the
   reads (11 520 framing errors a second at 115 200 baud against a read every 10 ms) counts a lower bound,
   never zero. `set_baud` is in the API as specified; a change of baud alone uses it, a change of format installs
   the driver again (so TX, if routed, is released and routed again once; on the production image ESP-IDF
   logs `GPIO 38 is not usable, maybe used by others` there, its own reservation of the previous install; a
   glitch on a TX line that is wired is a V1 check).
5. **Buffers.** Driver 2 kB, ring 4 kB, edge buffer of one auto-baud 2 kB (512 stamps), log buffer 2 kB, a poll
   takes at most 64 bytes, a send 32, a write to the driver 64, the file 1 kB, the log 1 MiB: all heap, held from
   open to close (the log's from start to stop). Events `AKN_LAB_EVT_UART_DATA` (4) and `_UART_ERROR` (5) are
   published at most ten times a second each; 3 stays the reserved `_SCAN_DONE`, 6 is `_SPI_DONE`.
6. **The loopback test.** It empties the receive buffer (at most eight reads of 64), sends the pattern as two
   writes of 32 (each waits for its last character to leave: at 1 200 baud 0.27 s), and listens in slices of at most
   10 ms for twice the wire time of 64 characters plus 20 ms, never longer even if the clock stops. The judgement has
   one more outcome than the plan's: `ok` (every byte back, no error counted), `mismatch first <n>` (a byte differs or
   is missing, the offset of the first), `errors <n>` (the bytes match but the receiver counted framing, parity or
   overrun errors) and `no data`. The log line is `lab: uart loop <received>/<sent> <outcome>`: a slow peer that
   answers after the window gives `36/64 mismatch first 0`, not a success. BACK cancels it (a flag the loop reads, no
   lock); a transport failure ends the session.
7. **Auto-baud refines the shortest pulse, which alone cannot meet the plan's own vectors.** With edge jitter of
   ±1 µs the shortest of many 1-bit pulses is shorter than the bit by up to 2 µs, 23 % of a bit at 115 200: snapping
   that to the list says `unknown`. The rule is the plan's (pulses under 1 µs are glitches; the shortest of the rest
   is the one-bit pulse; the nearest standard bit time within 35 % is accepted; the result snaps to the list within
   3 %, else `unknown`) with one step added: the bit time is refined, twice, as the total time of all pulses up to
   twelve bits long over the total number of bits they hold (each rounded to the nearest whole number of the current
   estimate), which averages jitter out. A line with fewer than 16 edges, no pulse over 1 µs or a bit time near no
   listed baud is a status, never a number. The capture is 512 stamps from the RX pad for up to 2 s (it ends as soon
   as the buffer is full), through `pad_edges()` with the pin held, the pad an input, the pin released before
   anything opens the driver on it. The vectors' jitter is ±1 µs or a tenth of a bit, whichever is less; the
   real capture's jitter and the highest baud the interrupt can follow (the bit at 921 600 is 1.09 µs) are V1
   measurements.
8. **The send file is `uart_send.txt` in the card's `apps` directory.** The card has four directories and no
   subdirectories (ADR-0018), so the plan's `uart/send.txt` cannot exist. Its grammar, strict and whole: a file
   starting with `hex:` is pairs of hex digits separated by white space; any other file is printable ASCII
   (0x20 to 0x7e) with one trailing LF or CRLF allowed, so `AT\r\n` is written `hex:41 54 0d 0a`; at most 1 kB in and
   32 bytes out; anything else is rejected whole and nothing is sent. It is read and sent on the app worker.
9. **The card log** is `logs/uart_NNNN.log` (`AKN_DIR_LOGS`, the next free four-digit number, so 9 999 files at
   most), written on the worker through a 2 kB buffer: flushed when it fills and after a byte has waited a
   second, synced every 4 kB (a close and an append reopen, since the storage service syncs on close and has no
   other sync) and closed at 1 MiB, when it says `log full` and the monitor goes on. The card is never held open
   past the log's end, so it can be ejected. A card that goes away ends the log (`Log stopped`, the buffer is
   lost, the monitor goes on). The CRC-32 the log reports at its close, `uartapp: log closed uart_0001.log 1300 bytes
   crc 0x...`, is over the bytes it handed to the storage service; the storage service's own tests are what show
   they reached the card, and nothing reads the file back. The console log carries names and counts only.
10. **The app.** Home: Monitor, Send, Loopback test, Auto-baud, Log (on or off, used by the next monitor), Baud,
    Format (LEFT and RIGHT, stopping at the ends of the lists). The monitor is a screen of its own pushed over the
    menu (so BACK pops it and its `on_exit` closes the session, and a long BACK from anywhere closes it too): a
    header, the counters (`rx 1234  err 0  lost 0`, red when anything was lost or counted), the log's state and 17
    rows of the ring in the 6 x 10 font, 16 bytes of hex or 48 characters of ASCII, rows aligned to the newest
    byte; OK toggles, UP and DOWN scroll a row, LEFT and RIGHT a page. The Send view is the canned sends
    (`\r\n`, `AT\r\n`, `?\r\n`, Ctrl-C, Ctrl-D), the file, and a byte editor of rows as the I2C app's. The loopback
    test is a view of its own (Run test, Baud, Format, the line errors) so the settings are next to the button.
    Auto-baud is a home action that sets the Baud row.
11. **The test image's peer** (`fake_lab.c`, pokes `emu_lab_uart`, `emu_lab_uart_baud`, `emu_lab_uart_fmt`): 0 silent,
    1 TX wired to RX, 2 an echo peer at its own baud and format (a baud more than 3 % off or another format garbles
    each byte through a fixed bijection that never returns to the original and counts a framing error, or a parity
    error where the receiver checks parity), 3 a peer that talks (the text scene of 50 lines, 1 300 bytes, once from
    the moment the driver opens) and 4 the binary scene (1 024 bytes; the plan's three modes plus one). The same
    peer is what auto-baud sees on the RX pad: the scene again and again from the start of a capture, edge by edge at the
    peer's baud, with the jitter the edge capture is given. Characters that have not crossed the wire by "now" have not
    arrived, so the loopback window is exercised for real; the host shim and the test image wait in model time.
    `storage/v07-uart` (loop, mismatch at 9 600 against 115 200, auto-baud at 38 400, monitor, send),
    `v07-uart-bauds` (every baud), `v07-uart-formats` (every format) and `v07-uart-log` (the scene logged, its
    CRC-32, the pins free for the GPIO app) each stay inside 20 s of emulated time.
12. **Evidence.** *Host:* `test_lab_uart`, `test_lab_autobaud` (72 edge sets: every baud, format, pattern, jitter, gap,
    spike, the 3 % boundary from both sides, hostile input), `test_lab_uart_svc` (the session over the real pin hold
    and the shim: every baud and format in the loopback and in auto-baud, every failure), `test_uart_views`,
    `test_uart_log` (1 MiB exactly, a card that goes away, every card error), `test_ui_uart` (37 frames pinned after
    inspection) and an independent Python reference (`scripts/gen_lab_vectors.py`, `fake_lab_uart_vectors.h`) for
    the wire times, the ring, the loopback judgement, the rows, the file grammar, the names, zlib's CRC-32 and the
    estimator. `lab_uart.c`, `lab_autobaud.c`, `lab_uart_svc.c`, `uart_views.c`, `uart_log.c` and `fake_lab.c` run at
    100 % lines. *Production image:* `v07-uart-prod` (the monitor opens receive-only; the loopback pattern comes
    back through the real driver and a host peer at 115 200, 230 400 and 230 400 8E1; both pins released). *Test image:*
    the four scenarios above. Nothing here shows a baud on a wire, a level on a pin or a real adapter answering
    (ROADMAP V1 exit 13).
13. **Cost.** The binary grows by 38.2 kB, 14.1 kB of it ESP-IDF's UART driver (`libesp_driver_uart.a`, which no
    earlier task linked), against a per-task flash budget of 12 kB that did not count it. The 52 kB ceiling of §10
    for the whole of V0.7 is passed (the binary is 549 kB; the partition is 4 MB, 87 % free): this task flags it and
    does not move it, and AKN-0708 restates the ceiling from what V0.7 actually costs. The boot-heap cost is in
    docs/measurements.md; the V0.7 total stays inside the 16 kB.

**Addendum (2026-11-24, AKN-0706).** The SPI probe. The plan was silent or ambiguous on the points below; each is the
smallest sound choice and none changes a rule above. The one decision that matters stays §6's: **the probe runs only on a
slot whose module declares `MOD_SPI` and no function bit**, so no path leads from a raw transfer to a driver's chip.

1. **The eligibility rule is one inline function, judged four times and tested against a fifth statement.** *A slot reads
   `KNOWN`, its descriptor declares `MOD_SPI`, and nothing else is declared except `MOD_IRQ`.* It is
   `akn_lab_spi_entry_ok()` in `akn_lab_transport.h`. The service judges it at the request, at the send before it claims,
   and again at the send after the claim (a module cannot change under a lease, since a replacement revokes it, so the second
   look closes the gap between the first look and the claim); the transport judges it a fourth time, on the live table,
   before it attaches anything, whatever the caller says. `lab_spi_judge()` adds the *reason* around the same predicate, and
   the independent Python table in `scripts/gen_lab_vectors.py` (220 vectors: every state, 22 declared-bit mixes, the chip
   select wired or not) gives the same answer for every one. An unknown bit is a function (`owned by unknown`): a future module
   that declares something this firmware has no driver for is not a breakout. Reasons are decided in this order: `no chip
   select` (a fact about the board, so slot 1 always says it), `no module`, `generic module` or `unsupported module`,
   `conflict`, `owned by Sub-GHz` / `NFC` / `IR` / `unknown`, `no SPI declared`.
2. **The request is the arm.** The plan's API has `request` and `send` and no `arm`, so `akn_lab_spi_request()` is what 0704
   called `arm`: it validates, judges, records a fingerprint (32-bit FNV-1a over `'S'`, slot, clock, mode, count, the bytes and
   the slot's module identity: id, revision, declared bits) and replaces any earlier request, and `akn_lab_spi_send()` spends
   it. The fingerprint is **recomputed from the request the caller hands back and from the table as it is then**, so a changed
   byte, clock, mode or count, a different module in the slot, or a request that is not the armed one is `AKN_ERR_STATE`
   (`lab: spi send refused: changed`). The request struct carries no fingerprint of its own for that reason: nothing a caller
   writes there could be believed. As in 0704, any send spends the arm, success or failure (it is cleared before the arguments
   are even looked at, so "consumed before the bus is touched" holds for a transaction that then fails), a bad request leaves no
   arm behind, and an arm is stale after 30 s with the clock injected and its wrap handled. *The module's identity is a
   descriptor, not a serial number:* a module replaced by one with the same id, revision and bits in the 30 s between the
   dialog and the OK is the same transaction as far as this check can tell, and that is no weaker than the dialog, which names
   the slot, not a part. The lease generation the plan mentions is not observable (`akn_module_release()` bumps it, so a
   claim-and-release at the request would learn nothing), so the identity stands in for it; the live lease still goes stale the
   moment the module goes (`akn_module_spi_xfer()` returns `AKN_ERR_STATE`, tested).
3. **The claim is made at the send and never held.** `request` claims nothing (so a dialog can sit open while a driver works),
   and `send` claims `MOD_SPI` only, as `spiprobe`, after the first look and releases after the transfer in every outcome. A
   busy slot is `lab: spi slot 0 busy` and `AKN_ERR_BUSY`, with the driver's lease untouched; any other claim error is
   passed on with its text. `AKN_LAB_EVT_SPI_DONE` is published when a transfer was attempted, successful or not, never for
   a refusal. The probe has a mutex of its own (a transaction never holds up a pin, a sweep or a UART read) and runs on the
   caller's task, the UI task: 32 bytes at 100 kHz are 2.6 ms.
4. **The transport call is as specified and attaches for itself.** `akn_lab_transport_spi_xfer(lease, hz, mode, tx, rx, n)`
   checks its arguments (1 to 32 bytes, one of the six clocks, mode 0 to 3), the entry rule on `akn_module_list()`, and then
   `akn_module_spi_attach()`, `_xfer()` and `_detach()` on the lease: no device handle outlives a call, and `akn_module_spi.c`
   remains the only file that calls the SPI driver (`check_layers.py` and `scripts/check.sh` are unchanged). There is **no call
   that names a pin or a device**: the chip select is the lease's, so the panel's and the card's devices on the shared bus cannot
   be addressed from the probe, which is the answer to "the display and SD share SPI2". The host shim and the test image's
   transport apply the same header-level guard in front of the device model (the fifth substitution carries the SPI group; there
   is no sixth).
5. **Catalogue entry 34 is the SPI breakout; entries 2 and 3 were already eligible.** The new entry (`scripts/gen_module_vectors.py`)
   is id `0x0B01`, revision 1, caps `0x00000008`, name `SPI breakout`, and nothing before it moved. Entry 3 (`spi_only`, `0x08`) and
   entry 2 (`spi_irq`, `0x18`) were in the catalogue from V0.5 and are probe-eligible too: the host tests use all three. Descriptor
   and rule are in `docs/module-format.md`.
6. **The fake devices are spec-derived and stateless.** `fake_lab.c` gains `fake_lab_spi_device()`: `NONE` (MISO idles low, 0x00),
   `FLASH` (`9f` returns `ef 40 18` after a zero byte, `05` returns status 0, `03` plus three address bytes streams the counting
   pattern, every other command is accepted and ignored: no write, no erase, no state) and `ECHO` (MISO is MOSI one byte late),
   and two faults, appended to `fake_lab_fault_t`: `SPI_ERROR` (the transfer fails) and `SPI_NO_ANSWER` (MISO reads 0xFF). The
   test image's pokes are `emu_lab_spi` (0 none, 1 flash, 2 echo) and the existing `emu_lab_fault` (4 and 5); an external
   chip can be bound to the model (`fake_lab_spi_ext()`), which is how the host test puts the fake CC1101 behind slot 0 and shows
   that nothing reaches it. Answers are checked against an independent Python model of the same devices (`fake_lab_spi_vectors.h`).
7. **The app follows the module table and acts on what is true now.** Home lists both slots (the module's name when it can be
   probed, else the reason) and redraws on `AKN_SYS_MODULE`, which adds the one launcher-style edge `apps/app_spi -> akn_module`
   that `app_modules` already has; OK on a slot re-reads the table first, so a list that went stale between redraws still never
   acts on a slot that has since become a radio's. A refused slot is an alert (`No probe`) and a log line, never a silent no-op.
   Setup is Clock, Mode, the three presets, Bytes, Nibble, the bytes, Send, a dimmed note, then the answer. A preset loads its
   bytes (the clock and mode stay) and moves the selection to Send; after a successful send the selection moves to the first
   MISO row, because the answer is what the user came for and the viewport follows the selection (the result rows are
   selectable and inert so they can be scrolled to: 32 bytes are four hex and four text rows). Editing a value, BACK and leaving
   the app cancel the request. The default is the JEDEC ID at 1 MHz in mode 0.
8. **Logs (contract).** Service: `lab: spi slot 0 1 MHz mode 0 tx 9f 00 00 00 rx 00 ef 40 18`, `lab: spi slot 0 1 MHz mode 0 tx
   9f 00 00 00 failed: <error>`, `lab: spi slot 0 busy` (or `<error>`), `lab: spi request refused: <reason>`, `lab: spi send
   refused: not confirmed | changed | <reason>`. App: `spiapp: home`, `open slot 0`, `slot 0 refused: <reason>`, `preset JEDEC
   ID`, `confirm slot 0 1 MHz mode 0`, `cancelled slot 0`, `sent slot 0: rx 00 ef 40 18`, `send slot 0 failed: <error>`, `request slot
   0 refused: <error>`. The module service adds `module: slot 0 claimed by spiprobe` for each transaction.
9. **Evidence.** *Host:* `test_lab_spi` (the 220 judgement vectors against the reference and the shared predicate; the 14
   fingerprint vectors; every clock, mode and length at its edges; a request consumed by success, by failure, by a bad argument and
   by a cancel; stale at 30 s and 30 s + 1 ms, across the clock's wrap; a changed field, a replaced request, a different module,
   a module swapped for a radio or pulled before the send and between the claim and the transfer; a stale lease; a busy slot; the
   claim released after every outcome; and **the radio sees no transfer**: with the CC1101 module in slot 0 and the fake chip bound
   behind the SPI model, a PATABLE burst, an `STX` strobe, 32 bytes of `ff` and a JEDEC read are refused at the request, at a
   hand-made send and at the transport with a lease the radio's own driver could hold, and the chip's transfer count, `PATABLE`
   writes, strobes and `MARCSTATE` do not move, while the same harness on an eligible slot does reach the chip, so the test cannot
   pass by reaching nothing), `test_fake_lab` (the devices, the faults, the binding), `test_spi_views` and `test_ui_spi` (13
   scenarios, 16 frames pinned after inspection), `test_module_desc` (entry 34). `lab_spi.c`, `spi_views.c` and `fake_lab.c` run at
   100 % lines. *Production image:* `v07-spi-prod` (slot 0 reads generic because esp-emu answers at 0x50, slot 1 has no chip select:
   both refused, no claim, no transfer). *Test image:* `storage/v07-spi` (entry 34 and a flash: cancel sends nothing, OK one
   transaction, a second press asks again, an echo, then the CC1101 module: `owned by Sub-GHz`, the driver's detection unchanged,
   never claimed by the probe, then an empty slot). Nothing here shows a signal on MOSI, a chip select moving, the panel and the
   card staying intact, or a real flash answering (ROADMAP V1 exit 13).
10. **Cost.** In docs/measurements.md "V0.7 lab tools": boot heap, binary, static RAM and flash against the 0706 budgets.

**Addendum (2026-11-24, AKN-0707).** The self-test and the report export. The plan was silent or ambiguous on the points
below; each is the smallest sound choice and none changes a rule above. The rule that matters stays §8's: **a check the device
cannot judge for itself is `attested` when the operator says yes, `fail` when the operator says no, and never `pass`**, and
the report never leaves the device.

1. **Where the code lives, and one split the plan did not make.** The runner (`selftest_core.c`) and the report formatter
   (`selftest_report.c`) are pure files of `akn_diag` over injected pieces (a clock, a lock, a notifier, a sink), at 100 %
   lines. The `akn_selftest_*()` calls are `selftest_svc.c`, one instance of the runner with the log lines and the events;
   it needs only the log and the event bus, both of which the host has, so the host UI port runs the very same file and
   `akn_diag.c` only hands it the clock (`esp_timer`) and a mutex. The ten checks and the export are the composition root's
   (`main/selftest_checks.c`, `selftest_export.c`), **pure over one table of calls** (`main/selftest_env.h`: heap, flash read,
   settings, card, module list and probe, diagnostics, the log tail), so the host tests give them a model of the machine they
   can break one call at a time, and `main/selftest_target.c` (not in the plan's file list) fills the same table from the real
   services and registers the checks. `akn_diag` gains no edge; the root requires `akn_hal`, `akn_module_transport`,
   `app_update` and `spi_flash`, which the root may. `main/selftest_sha256.c` is a plain FIPS 180-4 SHA-256 over reads (item 5).
2. **API additions to the plan's list.** `akn_selftest_set_export()` and `akn_selftest_export(name, cap, &bytes)` (the
   app cannot call the root, so the root installs the exporter; the size is for the log), `akn_settings_source()` (item 6),
   `akn_log_ring_tail()` (item 12), and the check indices the app relies on (`STAPP_BUTTONS`.. in `selftestapp.h`, which
   `test_selftest_checks` compares with the root's enum). Not added: a public summary call. The summary line the log carries is
   the core's (`selftest: summary 7 pass  3 attested  0 fail  0 skip`); the screen builds its own from the rows, in a compact
   form (`6 pass  0 att  1 fail  1 skip  2 left`) while some are not run, because the full text does not fit a screen row.
3. **The runner's contract.** A check with `run == NULL` is interactive: the app observes it and records the result with
   `akn_selftest_report()`; running it is `AKN_ERR_NOT_SUPPORTED`. Every check has a deadline of 10 s judged **when it
   returns** (a check cannot be preempted, so every check keeps its own loops bounded, and a check that took longer is
   `fail`, `timeout`, whatever it returned). A value outside pass, fail and skip is `fail`, `bad result`. Evidence is cut at 48
   characters and loses its control characters. A run that never returned (the contained app faulted inside a check) leaves
   its row `not run`, so the table keeps what finished, and the next run records it `fail`, `app_fault`. **Clearing a row
   (`ST_NOT_RUN`) is silent**: no log line, no event, so a second Run all cannot flood the bus (queue 32) or print a summary.
   The log line is `selftest: <name lower-cased> <result> <evidence>` (`selftest: ram pass 32768 B`, `selftest: status led
   attested operator: blinks once a second`); `AKN_SYS_SELFTEST` carries `_STEP` after each result and `_DONE` when no row is
   left `not run`.
4. **RAM.** One block of the smaller of 32 kB and a quarter of the largest free block, **and never so much that free heap
   would fall below 128 kB** (so on a heap near the floor the block shrinks, under 1 kB it is `fail`, `heap too low`, and nothing
   is allocated), a whole number of words, from the internal 8-bit heap only. After the allocation the free heap is read again
   and a fall below the floor (another task took memory) is a failure before any pattern is written. Twelve byte patterns (walking
   ones, 0x00, 0xFF, 0xAA, 0x55) and the address-in-address word pattern, each written, given a dwell and verified through
   `volatile` pointers; the first mismatch is named (`bad byte +100 read 11 want 01`). **The dwell is a hook in the environment
   table (`ram_dwell`) that the firmware leaves NULL**: it is the one place the host test flips a bit, and the only test-only seam
   in the production check. The block is freed in every outcome.
5. **Flash, read-only, and what "the image header's size" means.** The chip size from `esp_flash_get_size()` must equal the
   size nibble of the bootloader image header at flash offset 0 (byte 3, upper half: the flash size the image was built for;
   sizes 1 to 32 MB are known). Then two SHA-256 passes over **the running image**, not the whole partition: the length is found by
   walking the app image header, its segment headers, the padding to the checksum byte and the appended digest if the header
   says so (`selftest_image_length()`, tested over 16 segment counts and every malformed header), because hashing the 3 MB
   partition twice would take seconds for nothing. Reads are 256 bytes at a time through `esp_flash_read()`; nothing is erased or
   written, which the host model enforces by having no call to do it and `scripts/check.sh` (`selftest-flash-readonly`) enforces
   on the target by refusing any flash, partition, OTA or NVS write or erase call in a self-test file. The appended digest is not
   compared (the plan asks for two passes that agree); a check against it is a V1 candidate. **The hash is plain C**, not mbedTLS
   (nothing else links it) and not the SHA accelerator (the emulator does not model it): 1 210 B of code, FIPS vectors and every
   block boundary tested.
6. **Settings: read, never write.** All four settings are read twice and must agree and lie inside their descriptor's range and
   step, and `akn_settings_source()` (new; NVS, defaults, or RAM only) must not be RAM only: a store that could not be opened is
   `fail`, `store unavailable, RAM only`. The plan's "a read-back of one value" would not have noticed an unreadable NVS.
7. **Storage: skip, fail or pass by the state.** No card, no slot or an ejected card are not faults: `skip`, with the state
   as evidence (`selftest: storage skip no card`). A card that was mounted and went away (`REMOVED`) or answers and holds no
   volume (`UNUSABLE`) is what the status bar shows as an error, so it is `fail` with the state. A mounted card gets one atomic
   file `logs/selftest.chk` of 4 096 bytes (16 chunks of a counting pattern), closed, reopened, compared and removed; each step
   has its own evidence (`write failed: I/O error`, `short read at 3996`, `read-back differs in block 1`), a failed write is
   discarded and a file that closed is removed even when the comparison failed.
8. **Module bus: the table against the wire, both ways, with one retry.** For each slot with an ID EEPROM address the table's
   state is compared with an address probe through `akn_module_transport_probe()` (5 ms): a module that is present but does not
   ACK, and one that is absent but ACKs, both fail (`slot 0 present, 0x50 no ACK`). The table is a second old, so a disagreement
   is looked at once more; **a bus fault (any probe error but a NACK) is the finding and is not retried**; no bus is `skip`.
9. **Events and stacks.** Event drops 0 and every task (at most 16) with at least 256 B of stack free in the `akn_diag`
   snapshot. The emulator's production image reports 12 tasks with at least 568 B, so the margin is real.
10. **The walk, and what BACK means.** Run all runs the six automated checks on the app worker and, when they are done, pushes the
    walk screen: **Buttons** asks for the six keys; **Display** shows the colour bars and the grey ramp; **Buzzer** plays three
    rising tones (UP plays them again); **Status LED** asks about the heartbeat. The plan's "BACK abandons the walk" and "BACK on
    one records `fail`" are one rule here: BACK on an attested question records `fail` **and ends the walk**; the rest stay
    `not run`. In the Buttons step BACK is the sixth key, observed and consumed, and does not leave the app. Buttons: a key counts
    once on its **press** in any order (the prompt names the next one, the plan's "in turn"), the limit is **30 s for the whole
    step** (the plan says "within 30 s" without a unit), read from the once-a-second diagnostics sample, and when it runs out the
    step is `fail` naming the missing keys (`missing DOWN,LEFT`) and the walk goes on to the questions. **An answer needs its
    press to have arrived in its step**: the release and short press of the key that finished the previous step (BACK, say) arrive
    in the next one and must not answer it (tested). Leaving the app, by a long BACK or the manager, stops the tones; what
    finished is kept. BACK during Run all asks the worker to stop, and it stops after the check in progress (a check cannot be
    preempted): the join waits up to 1 s (`CONFIG_AKN_APP_WORKER_JOIN_MS`), and the longest check, the flash one, is about
    0.3 s by arithmetic on silicon (4 500 reads of 256 B and 2.3 MB hashed): a V1 reading, not a measurement made here.
11. **The report: bounded, one line per fact, whole or not at all.** `logs/report_NNNN.txt`, the number one past the highest
    present (so `report_0001.txt` first, never replacing one, `AKN_ERR_NO_SPACE` after 9 999), written through a cursor formatter
    one line at a time into an atomic card file: firmware, build, board, uptime, the snapshot line, the tasks, the module-table
    lines, the storage state, every self-test row with its result, `(operator)` for an attested one, and its evidence, the summary
    and the log tail. **Every character is printable or a newline**: in every field, a control character (a newline too) becomes
    `.` so a hostile module name or log line cannot start a new line or an escape sequence; in the tail only the newlines are kept.
    The cap is 16 384 bytes with 16 bytes reserved for `-- truncated --`, and the tail is at most 4 096 bytes of whole lines. The
    transient 5.5 kB (snapshot, tasks, module lines, rows, the tail window) is heap, held for the export and freed in every
    outcome. **Beyond the plan, the file is read back and its length and CRC-32 must equal what was written** before the app says
    it is saved; otherwise it is removed and the export is `AKN_ERR_IO`. No error leaves a file behind (tested at every write).
12. **The log tail is non-destructive.** `akn_log_ring_tail()` (new, `log_ring_tail()` in the pure ring, 100 % lines) copies the
    newest whole lines without consuming them, because the storage service drains the same ring into `logs/akn.log`: the report
    sees the lines since that service's last drain (about a second), not the whole file. That is what the plan's "the tail of the
    log ring" can mean. Nothing else is collected: no setting value, no file content, no credential.
13. **No card.** The app says so (`No card`, an alert) and logs `selftest: export skipped (no card)`. The plan's "the report is
    shown" is read as: the results are on the screen already; the report text is not rendered. Any other error is `selftest: export
    failed: <error>`; success is `selftest: export report_0001.txt 1447 B` and an alert naming the file.
14. **Launcher and scenarios.** Self-Test is System row 3 (after Diagnostics), the registry line is `n=18` with `selftest` after
    `diagnostics`, and every later row moves down by one. Edits to pre-existing scenarios are the registry line, launcher row
    numbers (+1 from App Test down) and one more DOWN press where a walk from About crosses the new row; they are listed in
    TASKS.md AKN-0707. Two scenarios on the test image, not one: `v07-selftest` (a card: Storage passes, the export) and
    `v07-selftest-faults` (the card pulled and the module bus timing out), so each stays far inside 20 s.
15. **What the emulator cannot show, and the tests that do.** A card failing part-way through the 4 kB write cannot be timed by
    a poke (the check lasts a few milliseconds and the storage service notices a pulled card within 150 ms, so the emulator
    reports `removed`, not a failed write), so every step of that failure is host-only, as are the corrupted RAM word, the flash
    size and digest mismatches, NVS unreadable, a drop, a thin stack and a module that declares and does not ACK. The emulator's
    flash check passing shows the check's logic against the emulated flash (16 MB there, the image header agreeing), never the
    chip's.
16. **Evidence.** *Host:* `test_selftest_core`, `test_selftest_report`, `test_selftest_checks`, `test_selftest_export`,
    `test_selftest_views`, `test_ui_selftest` (16 frames pinned after inspection) and three more tests in `test_log_ring`;
    `selftest_core.c`, `selftest_report.c`, `selftest_svc.c`, `selftest_checks.c`, `selftest_export.c`, `selftest_sha256.c`,
    `selftest_views.c` and `log_ring.c` at 100 % lines. *Production image:* `v07-selftest-prod`: the six automated checks (storage
    skipped: no card is modelled), the injected keys, three attestations, `6 pass  3 attested  0 fail  1 skip`, heap before and
    after equal. *Test image:* `storage/v07-selftest` (`7 pass  3 attested  0 fail  0 skip`, `report_0001.txt` and `report_0002.txt`
    written and read back) and `storage/v07-selftest-faults` (`storage fail removed`, `module bus fail probe 0x50 failed:
    Timeout`, the walk ended by BACK). Nothing here shows a screen, a tone or an LED being observed by a person, a real flash, or
    RAM on silicon (ROADMAP V1 exit 13).
17. **Cost.** In docs/measurements.md "V0.7 lab tools": boot heap, binary, static RAM and flash against the 0707 budgets. The flash
    budget of 8 kB was exceeded; the binary ceiling of §10 was already passed at AKN-0705 and AKN-0708 restates it.

**Addendum (2026-11-24, AKN-0708): V0.7 exit, the restated budget.** The exit task builds no firmware: it adds the soak, the
evidence tables, the V1 checklist, the ADR-0005 scoring and a faster CI, and it **restates the V0.7 budgets with what was
measured**. The owner delegated this decision and it is recorded here, not taken silently. Nothing below moves a safety rule,
and no gate was loosened: the boot-heap gate stays 200 kB and the V0.7 boot-heap budget stays 16 kB.

1. **What was planned and what was built.** The plan (§10, the TASKS.md V0.7 header) was a V0.7 binary ceiling of +52 kB over the
   V0.6 close (483 216 B, so at most 535 kB) and per-task budgets whose flash column adds up to 50 kB. Seven tasks reported against
   their own budgets as they landed; this table puts them side by side (1 kB is 1 024 B in the per-task columns, as the tasks
   measured it; the image column is `build/akn-one.bin`, and the seven deltas sum to exactly 88 800 B):

   | Task | Boot heap budget / cost | Static RAM budget / actual | Flash budget / actual (as the task recorded it) | Image growth | Verdict |
   | --- | --- | --- | --- | --- | --- |
   | 0701 pin safety, the seam | ≤ 1.5 kB / 432 B | ≤ 1.5 kB / 414 B | ≤ 3 kB / 1 477 B | +3 312 B | inside |
   | 0702 GPIO app | ≤ 1 kB / 1 004 B | `app_gpio` ≤ 2 kB / 786 B | `app_gpio` ≤ 7 kB / 4 378 B | +9 328 B | inside as the budget was worded; the image grew 2.1 kB more than 7 kB because `akn_lab`, the transport, the HAL and the IDF GPIO and LEDC drivers are not in the `app_gpio` row |
   | 0703 measurement | ≤ 0.5 kB / 352 B | ≤ 0.5 kB / +97 B | ≤ 4 kB / 3 074 B | +4 496 B | inside |
   | 0704 I²C scanner | ≤ 2 kB / 1 548 B | `app_i2c` ≤ 2 kB / 1 364 B; lab I²C ≤ 1 kB / +128 B | ≤ 10 kB / 8 482 B | +10 752 B | inside |
   | 0705 UART tool | ≤ 3 kB / 4 572 B | `app_uart` ≤ 2 kB / 1 388 B; lab UART ≤ 1.5 kB / +461 B | ≤ 12 kB / 15 523 B of our code, and 13 759 B of the ESP-IDF UART driver | +38 240 B | **over**: boot heap by 1.5 kB, flash by 3.2 kB of our code, and the driver, which no earlier task linked |
   | 0706 SPI probe | ≤ 1 kB / 364 B | `app_spi` ≤ 1 kB / 170 B | ≤ 6 kB / 6 470 B | +7 440 B | **over** by 326 B of flash (the reason texts, log lines and the 49-row answer view) |
   | 0707 self-test | ≤ 2.5 kB / 1 340 B | ≤ 2.5 kB / about 1.3 kB | ≤ 8 kB / 15.2 kB | +15 232 B | **over** by 7.2 kB of flash (the checks' evidence texts, the image walk, the SHA-256 and the report formatter; the budget did not count the walk screen or the export's read-back) |
   | **V0.7** | **≤ 16 kB / 8 780 B** (231 952 B; gate ≥ 200 kB) | — / +6 368 B (`.bss` and `.data`, 80 495 to 86 863 B) | ≤ 50 kB across the tasks / 54.6 kB of our own code | **≤ +52 kB / +88 800 B** (572 016 B) | **ceiling passed at 0705**; boot heap inside |

2. **Where the 88 800 B went**, measured by component against the V0.6 close (`idf.py size-components` on a build of the V0.6
   commit taken from a `git archive`, and on this tree; docs/measurements.md "V0.7 exit criteria"). Our new code is about 55.7 kB of
   flash (`akn_lab` 17 061, `app_uart` 8 224, `main` +5 522 for the self-test checks and the export, `app_i2c` 5 012, `app_gpio`
   4 963, `app_selftest` 3 937, `app_spi` 3 870, `akn_diag` +2 747, `akn_lab_transport` 2 571, `akn_hal` +1 133,
   `akn_board` +463, `akn_log` +210). The ESP-IDF code the lab tools link is about 19 kB of archive total (`esp_driver_uart`
   +10 970, `esp_ringbuf` +5 099 and `esp_hal_uart` +1 068 for the UART driver, `esp_driver_gpio` +1 465 and `esp_driver_ledc` +386 for
   the pad and PWM calls). The `libesp_stdio.a` row of the same table grows by 12 771 B between the two builds although its object
   list is unchanged (`stdio_vfs.c.obj` only), so that row is the tool's attribution of linked libc sections and is **not**
   claimed as the cost of any V0.7 task. Everything else moved by less than 100 B each.
3. **The restated ceiling: +90 kB over the V0.6 close, at most 573 216 B** (the plan's +52 kB, 535 216 B, no longer holds). It is the
   measured +88.8 kB rounded up to the next kilobyte, not a target to grow into: the closing task adds no firmware, and every later
   milestone carries its own ceiling in its own plan. Why it is acceptable: the image is 13.6 % of the 4 MB factory partition
   (86 % free); the growth is the lab tools themselves plus the ESP-IDF UART driver that the plan assumed would be a thin wrapper
   (§2 said "the UART driver is installed without an event queue" and sized nothing); and no flash went to anything that is not a
   V0.7 feature. The two ways to take some back (a UART driver written on the LL layer for about 14 kB, and sharing the lab apps'
   reason texts) are real work with real risk to safety behaviour that the host and emulator tests now pin, so they are options for
   a later size task and are not done at an exit. **Rejected:** moving the ceiling silently; shrinking the self-test or the UART
   tool to fit (the exit criteria are met by them); dropping the UART driver's ring buffer (it is the driver's, not ours).
4. **Unchanged, and reported against: the boot-heap gate and the 16 kB budget.** Production boot heap is 231 952 B against the
   240 732 B of the V0.6 close: **8 780 B of the 16 kB spent (55 %), and 31 952 B above the 200 kB gate**. The V0.7 closing figure is
   therefore ≥ 224 kB as §10 required. No task cost more than 4 572 B (0705, which exceeded its 3 kB budget), and the per-task heap
   budgets add up to 11.5 kB, inside the 16 kB. The test image's boot heap is 225 032 B (V0.6: 237 812 B). Static RAM grew by 6 368 B,
   which is where the boot heap went. Transient buffers (the 4 kB edge ring, the UART driver with its 4 kB ring and 2 kB log buffer,
   the RAM check's 32 kB block, the report) are heap held only while a view runs, and the root heap after leaving every app is within
   1 kB of before, as the soak measures.
5. **The one rule that changes.** No per-task budget is re-opened: a task's budget is a plan, and 0705 to 0707 reported their
   overruns when they landed. From V0.8, **a flash budget in a task spec is read against the image growth as well as the
   component's own code, and names the ESP-IDF drivers the task will newly link**, so that a ceiling cannot be passed by a
   dependency nobody counted.
6. **The soak is longer than the plan's 60 s.** The plan said "60 s, two passes of about 30 s". The full sequence (Self-Test with a
   walk and an export; GPIO through a confirmed drive, a contention, PWM, a pulse, a measurement and a hot-plug withdrawal; the I²C
   scan with a confirmed and a refused write; the SPI probe and its refusal; the UART loopback and a log) takes about 60 s a pass at
   the key spacing the existing scenarios proved (500 ms around a dialog, 150 to 200 ms between navigation keys). Shortening it
   would have dropped one of the tools from the soak or run it at spacings that do not render reliably, so each pass is about 60 s
   and the soak ends at 122.5 s of emulated time. The gates are unchanged (`drops=0` on every `akn_diag` line; the first and the
   last root heap within 1 kB, the last line taken at the launcher 121 s in) and the wall-clock cap is 3 600 s (V0.6's soak: 1 500 s
   for 62 s). Plan against actual is recorded here; no other soak changed.
7. **CI: the test-image scenarios run in four shards, the soaks as a matrix.** The `esp-emulator-storage` job ran the 39 scenarios of
   the test image one after another and took about an hour. It is now `emu-storage-image` (builds the image once, runs
   `check_emu_image.py` and the shard check, uploads the merged binary and the ELF), `esp-emulator-storage-shard` (a matrix of four,
   each downloading that image and running its share) and a final job still named `esp-emulator-storage` that succeeds only when
   the image job and every shard did, so the check name does not change. The partition is `scripts/emu_shards.py`: scenarios
   ordered by weight (emulated duration plus 20 s of boot) then name, each given to the currently lightest shard, ties to the lowest
   index. It is deterministic and independent of directory order, and every scenario of `test/emu/storage/*.toml` lands in exactly
   one shard (`--check`, run by the image job, and by `scripts/test_emu_shards.py` in the lint job for every shard count from 1 to
   8, with negative tests for a dropped, a doubled and a foreign scenario; one more test ties the matrix in `ci.yml` to the shard
   count that is tested). Four shards because the longest scenario is 54 s of emulated time (`v06-detect`) and the weights balance
   to within 14 s (9 to 10 scenarios each, 337 to 351 s of weight). Nothing was dropped or weakened: no scenario changed,
   `check_emu_image.py` still runs (once, on the image every shard then downloads) and the harness still refuses a scenario on the
   wrong image. The soaks are `esp-emulator-soak-run`, a matrix with one entry per soak (V0.1 on the production image, V0.2 to V0.7 on
   the test image), behind a final `esp-emulator-soak` check. On the step name: the step that read "only the three allowed
   substitutions" was already "five" in this tree (AKN-0701 changed it); the only remaining "three" is the history text of
   TASKS.md AKN-0502 ("allows exactly three substitutions"), which says what that task allowed at the time and is left as written.
8. **The plan's V1 check "PWM on `LAB_UART_TX` wired into `LAB_UART_RX`" is restated** (the 0703 addendum left it to this task). It
   needs two live pins at once, which the one-pin GPIO app cannot give, and there is no second tool. In
   `docs/archive/legacy-bringup/v1-labtools.md` check 17 closes the same loop with two independent references: the device's own PWM at 1 kHz,
   10 kHz and 40 kHz on a logic analyser (check 12), and a signal generator at the same frequencies and duties read by the device
   (checks 15 and 16); the two columns must agree within the sum of the tolerances. The UART loopback is not a substitute (it shows
   bytes, not an edge measurement). A lab header, when the V1 PCB has one, could wire a pin to a pin; the check does not depend on it.
9. **ADR-0005 is scored** in its own addendum: one trigger of four (the UART monitor's scrollable text, counted conservatively), so
   the in-house UI stays, and what would change the answer is written down.
10. **Readings the tasks recorded, in one place** (the earlier addenda and docs/VALIDATION.md §2 hold the detail): on esp-emu 0.44.0
    an output pad reads back and a self-driven pad raises its interrupt, the I²C sweep finds exactly 0x50, its EEPROM accepts writes (so
    the write refusal is the firmware's alone), pull-down reads and LEDC on a pad do not work, and the UART1 bridge round-trips through
    the production driver with no baud timing. Hence the production-image scenarios show the driver and the service, the test image
    shows the rules over a spec-derived model, the host shows the arithmetic against independent Python references, and **nothing
    before V1 shows a level on a pad, a waveform, a real baud, a real device or a person watching the panel**
    (`docs/archive/legacy-bringup/v1-labtools.md`, 36 blank checks, ROADMAP V1 exit 13).
11. **Choices made where the plan was silent, each the smallest sound one:** the soak switches the PN532 off (`emu_nfc_fault = 1`),
    so the I²C scan lists the known devices and the module's EEPROM and NFC is dimmed and skipped in the launcher walks (every walk's
    row count was read from the `menu: sel=` lines of a real run, and the soak's `expect` list pins them); the module sequence is
    slot empty (pins 40 to 42 offered) → the breakout appears while pin 40 is driven (withdrawal) → the I²C refusal and the SPI probe
    on it → swapped for the CC1101 module (the SPI refusal, `owned by Sub-GHz`) → pulled during the UART section; the SPI `no module`
    refusal, the I²C dump, the UART bauds and formats, auto-baud and the format-change glitch stay in their own scenarios (the soak
    is about leaks and drops, not coverage); the second pass uses the same keys as the first; the report number advances
    (`report_0001.txt`, `report_0002.txt`; `uart_0001.log`, `uart_0002.log`); and the LVGL trigger counts the monitor's scrolling as
    met, the conservative reading, which still leaves the score below two.

**Revisit trigger (V0.7 exit):** the V1 lab header or a second UART (the GPIO app could then hold two pins and the plan's PWM loop
could be wired), a size task if the image approaches the partition (the UART driver of point 3), or the first V1 reading of drive
strength, ISR latency or auto-baud.

---

## ADR-0024 — V1 prototype parts: one list, prototype circuit values, 3.3 V only

**Status:** accepted (2026-11-26). The owner delegated product decisions and asked for
autonomous progress; recorded here rather than taken silently. AKN-0802 writes
`docs/archive/legacy-bringup/v1-parts.md`.

**Context.** V0 to V0.7 are complete in software and every physical gate is V1 (ROADMAP V1
exits 1–13). The parts and instruments those gates need are spread over HARDWARE §3 and five
bring-up procedures, and three procedure rows depend on circuit values no document chose:
v1-ir check 3 measures "the design value of the driver resistor", v1-labtools records "pull-up
values" without a target, and V1 exit 8 and v1-modules check 14 test MISO release by a card
breakout that no document specified. Nothing has been bought.

**Decision.**
1. **One list.** `docs/archive/legacy-bringup/v1-parts.md` is the buying and borrowing list for the
   breadboard prototype. Each row names the procedure that needs it; part numbers are examples
   of a class. It adds no requirement to a procedure, and a procedure's setup table still
   records the part actually used.
2. **IR driver:** GPIO 47 → 1 kΩ → NPN base, 10 kΩ base pull-down, LED and 33 Ω from 5 V (USB)
   into the collector: about 105 mA peak, 35 mA average in a mark at 33 % carrier duty. The
   receiver gets the datasheet's 100 Ω / 4.7 µF supply filter. 5 V touches the LED and the
   collector only.
3. **microSD breakout:** 3.3 V direct-connect, one that releases MISO when deselected; the
   regulator-and-buffer 5 V modules are excluded because SPI2 is shared (HARDWARE §2.3).
4. **I²C pull-ups:** the internal pull-ups stay enabled (`board_devkitc1.c`); one 4.7 kΩ pair
   is fitted unless a breakout provides pull-ups, every pull-up present is recorded, and the
   parallel value is kept at 2 kΩ or more.
5. **ID EEPROMs** are programmed off the device at 3.3 V (A0 strap for slot 1, WP to GND); a
   programmer that drives the chip at 5 V is excluded until measured at 3.3 V.
6. **Logic analyser rule:** ≥ 100 MS/s for the lab-tool checks; a 24 MS/s analyser is enough
   for the IR, NFC, module and Sub-GHz procedures.
7. **3.3 V only** on every GPIO and bus, as the procedures already require.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Driving the IR LED straight from GPIO 47 | 20–40 mA at most from a pad; range and the v1-ir current check need a driver |
| IR LED from 3V3 | Up to 100 mA pulses on the DevKit's 3V3 regulator, which also feeds the panel backlight (HARDWARE §3.1) |
| No external I²C pull-ups | About 45 kΩ cannot meet 400 kHz rise times (v1-labtools check 21) |
| Leaving parts to the person doing the bring-up | Three checks would measure against values nobody chose |

**Consequences.** HARDWARE §3 points to the list. The procedures are unchanged; the values in
§3 of the list are what their checks measure against. A value that fails its check is
changed in a new task and recorded here, never tuned silently.

**Revisit trigger:** the first bring-up reading of the IR current, an I²C rise time, or MISO
release; or the V1 PCB schematic (HARDWARE §9), which replaces these breadboard values.

## ADR-0025 — One firmware, many targets: a capability matrix, the HAL seam first, ESP32-S3 the first port; feature scope within the use policy; clean-room-first licensing

**Status:** accepted (2026-11-27). The owner delegated product decisions, asked to absorb the
feature space of comparable tools (Flipper Zero, Cardputer/Bruce, Wi-Fi Pineapple) into **one
firmware whose features follow the board and architecture**, and chose each fork below in chat.
Recorded here rather than taken silently. ADR-0001 (MCU) and ADR-0009 (capability bits) are the
decided approaches this extends; neither is reversed.

**Context.** The request is "a single piece of software, not a version per platform, where the
features a board supports are the features it has." AKN ONE is already built this way: one
ESP-IDF build, `akn_board` capability flags (ARCHITECTURE §6.1), module capability bits and
`caps_required` gating (ADR-0009), and a pure-core / thin-port split (ARCHITECTURE §2). What the
request adds is twofold — (a) **other architectures** (STM32, RP2350, a Linux SoC), which today's
port layer deliberately does not abstract ("it exists so L2 cores and host tests can be built
without ESP-IDF, not to abstract all of ESP-IDF", ARCHITECTURE §6.2); and (b) **features we do
not yet have** (Wi-Fi/BLE, 125 kHz RFID, 1-Wire, USB-HID). A single *binary* cannot run on both a
bare-metal MCU and a Linux SoC; the achievable shape is **one code base, capability-gated, with
several build targets**, the pure cores unchanged and a thin port + board package per target.

**Decision.**
1. **The capability matrix is the contract.** A feature is present on a build iff its board/module
   declares the capability it needs (`akn_board` flags and ADR-0009 bits). No `#ifdef` per
   feature in app or core code, as ADR-0010 already forbids for the simulator. A feature a target
   lacks is dimmed and unlaunchable, never compiled out of the shared logic.
2. **The HAL seam before any new architecture.** The first and prioritised step is to draw a
   board-neutral hardware interface (the existing `akn_hal`/`akn_board`/`akn_storage_medium`
   seam, generalised to cover radio, network and USB transports) and keep **ESP32-S3 as the one
   and only port behind it**. Behaviour does not change; the boundary is made explicit and
   host-tested. Only after the seam is clean and proven does a second port (STM32/RP2350/Linux)
   become a milestone of its own. We do **not** start multi-architecture porting now.
3. **New features are in scope only within `docs/SECURITY_SCOPE.md`.** The accepted families are
   **Wi-Fi/BLE analysis (receive-first)**, **125 kHz RFID and 1-Wire of our own tags/devices**,
   and **USB-HID / "BadUSB" on our own, consenting machines**. The use policy's §3 exclusions are
   unchanged and explicitly rule out the offensive half of the reference tools: **deauthentication,
   jamming, flooding, beacon spam, evil-portal credential capture, identifier cloning/spoofing**
   are non-features and a PR implementing one is rejected regardless of quality. SECURITY_SCOPE §2
   gains the three families with the same receive-first, explicit-confirm, own-devices guardrails
   the radios already carry.
4. **Licensing: clean-room first, GPL fallback (non-commercial, educational).** The reference
   firmwares are copyleft — Flipper Zero and Proxmark3 **GPL-3.0**, Bruce **AGPL-3.0** (and it
   bundles GPL-3 Flipper code and ST-SLA NFC drivers). We **reimplement protocols from published
   specifications and our own analysis**, as we did for NEC/RC5/NDEF/CC1101, and do not copy their
   source. Where a protocol is impractical to reimplement and a GPL implementation is the only
   sensible route, we **may** vendor it and carry its licence: the project is personal/educational,
   not a commercial product, so GPL/AGPL obligations are acceptable; each such import is its own ADR
   naming the source and licence. Permissively-licensed **data** is used directly — the Flipper IR
   database is CC0-1.0 (`UberGuidoZ/Flipper-IRDB`) / MIT (`flipperdevices/irdb`) and may be imported
   with attribution.
5. **Reference, not dependency.** The repos above are read for behaviour and file-format shape
   (`.sub`/`.ir`/`.nfc` are formats, not code); Proxmark3 is the RFID/NFC reference, ESP32-Marauder
   the Wi-Fi/BLE **analysis** reference (its own docs note ESP-IDF cannot emit deauth frames, which
   matches our receive-first rule). None is a build dependency.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| One binary for every architecture | Impossible: an MCU image and a Linux-SoC program are different artifacts. "One code base, many targets" is the real form |
| Start multi-architecture porting now | The seam is not yet drawn; porting before the boundary is clean means porting a moving target. Seam first, one port, then expand (owner's choice) |
| Per-platform forks (a Flipper build, a Cardputer build) | Exactly the "a version per platform" the owner ruled out; the capability matrix gives one code base instead |
| `#ifdef AKN_HAS_WIFI` through app code | Breaks ADR-0010's no-build-flag rule and the single-logic goal; capability gating at run time is the established pattern |
| Vendor Flipper/Bruce wholesale to move fast | AGPL/GPL entanglement, ST-SLA drivers, and a large unread codebase; clean-room keeps the tree ours and the option open |
| Add the offensive Wi-Fi suite (deauth, evil portal, beacon spam) | SECURITY_SCOPE §3: non-features, rejected regardless of quality |

**Consequences.** ROADMAP gains a "Platform — HAL seam & capability matrix" track (ESP32-S3 first
port) and V2's candidate scope names the three feature families with their scope notes. TASKS opens
the hardware-free seam tasks first (AKN-0901+); each feature family becomes its own milestone when
reached, built behind a transport seam and emulator-verified like the V0.3–0.7 radios, with physical
validation deferred to V1/HIL. ARCHITECTURE §6.2's "small port layer" note gains a forward pointer
here. No code behaviour changes in this ADR's own change set — it is the plan.

**Revisit trigger:** the first non-ESP32 port attempt (does the seam hold?); any reference import
that cannot be reimplemented from a spec (opens its own licence ADR); or a feature request that
tests the SECURITY_SCOPE boundary (evaluated against §3 before it becomes a task).
## ADR-0026 — clang-tidy over the pure sources, in the lint job, with a named-check suppression rule

**Status:** accepted (2026-11-27). Resolves the `clang-tidy` item in the TASKS.md infrastructure
debt register (promised in TESTING §3/§7, "not yet active"). AKN-0808. The owner delegated tooling
decisions and asked for autonomous progress.

**Context.** TESTING §3 names `clang-tidy` (bugprone/cert/readability subset) as a build-quality gate
but marked it "not yet active": it needed a compile database clang can digest for our flags, or a
host-side run over pure sources only. The host test build already emits `compile_commands.json` for
exactly the pure cores (ARCHITECTURE §2, `test/host`), with no ESP-IDF in the include path — the
missing piece was a runner and a policy, not new infrastructure. Run broadly, clang-tidy's
readability family floods the output (1 274 identifier-length, 792 literal-suffix, 674 magic-number
findings) against choices ARCHITECTURE §4 and the ILP32-target `%u`/`uint32_t` idiom make
deliberately; the real signal (cert-err33, redundant declarations, a shared-bit style slip) is a few
dozen findings under it.

**Decision.**
1. **Scope: the pure cores.** `scripts/tidy.sh` configures the host build, derives the exact file
   list and flags from its `compile_commands.json` (one entry per source), and runs `clang-tidy` over
   the files under `components/`, `apps/`, `main/`. The ESP-IDF ports are not host-compilable and are
   not checked; `--list` prints both sets. This is the same core/port boundary `check_layers.py` and
   the host build already enforce (docs/PLATFORM.md).
2. **Checks: `bugprone-*`, `cert-*`, `readability-*`**, minus the families that encode house style or
   the LP64-host/ILP32-target mismatch, each disabled with its reason in `.clang-tidy`
   (`identifier-length`, `magic-numbers`, `uppercase-literal-suffix`, `function-cognitive-complexity`,
   `avoid-nested-conditional-operator`, `isolate-declaration`, `redundant-casting`,
   `non-const-parameter`, `implicit-widening-of-multiplication-result`, `easily-swappable-parameters`).
   `WarningsAsErrors: '*'`.
3. **Suppression rule.** A finding is fixed, or suppressed in-line as
   `/* NOLINTNEXTLINE(<check>): <reason> */` — the check named, a reason given. A bare `NOLINT` is not
   allowed (it is the clang-tidy analogue of TESTING §3's "no `-Wno-*`, no reasonless pragma").
4. **In the lint job.** `scripts/tidy.sh` runs in CI's `lint` job (ubuntu-24.04, clang-tidy 18.x, the
   same major as the committed `.clang-tidy`). A finding fails the build.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| The full `readability-*` family | ~2 700 findings against ARCHITECTURE §4 style and the target's integer idiom; it would train everyone to ignore the tool |
| A second compile database built just for tidy | The host build already emits the right one for exactly the cores; a second would drift |
| Checking the ESP-IDF ports too | They are not host-compilable; tidy would need the full IDF toolchain and would mostly report vendor-header noise (the `-Wundef` precedent, TESTING §3) |
| `clang-tidy` in the firmware build | Needs the Xtensa compile DB and IDF headers; the pure-core host run is where our logic lives and is cheap |

**Consequences.** TESTING §3 marks the gate active and the debt register entry is resolved. The
tree's existing findings were fixed in this change (mostly `(void)` on intentionally-ignored
`snprintf`, a few `NOLINTNEXTLINE` with reasons, two redundant declarations removed, a parameter-name
and a shared-`sizeof` tidy). New code is held to the same bar by the lint job. The size-regression
flag, the other debt-register item, is untouched.

**Revisit trigger:** a clang-tidy major-version bump that changes the finding set (re-verify on
ubuntu's pinned image), or a check whose value no longer justifies its suppressions.

## ADR-0027 — Wi-Fi/BLE analysis: an onboard-radio transport seam, receive-first by construction, two SoC capability bits

**Status: SUPERSEDED for AKN ONE V1 (attack-oriented direction; see SECURITY_SCOPE.md).**

**Status:** accepted (2026-11-27). The owner prioritised Wi-Fi/BLE analysis as the first V2 feature
family (ADR-0025 decision 3) and chose receive-first, clean-room-from-spec. This ADR designs the
seam for it before any code; it extends ADR-0009 (capability bits) and ADR-0025, reverses neither.

**Context.** Unlike the Sub-GHz radio (an external CC1101 on a claimed module slot, ADR-0022), the
Wi-Fi and BLE radios are **integrated in the ESP32-S3 itself**. There is no slot to claim, no SPI,
no module descriptor to read — the radio is onboard, exactly as the IR LED/demodulator are onboard
(`akn_module_provide(AKN_MODULE_ONBOARD, …)`, `main/module_bridge.c`). Three questions follow:
how the capability is declared and gated when it is a property of the SoC rather than a plugged
part; where the pure/host-testable logic ends and the ESP-IDF radio code begins; and how
receive-first (SECURITY_SCOPE §2, guardrail 1) is made structural rather than a runtime check that a
future change could weaken. The analysis reference is ESP32-Marauder, whose own documentation notes
ESP-IDF cannot emit deauthentication frames — which matches, rather than limits, our receive-first
rule.

**Decision.**
1. **Two onboard capability bits, declared like IR, confirmed by the driver.** `AKN_CAP_WIFI`
   (bit 6) and `AKN_CAP_BLE` (bit 7) join `akn_caps.h`. They are **declared onboard** —
   `akn_module_provide(AKN_MODULE_ONBOARD, "WiFi"/"BLE", …)` — and **confirmed** only when the
   respective driver brings the radio up (`esp_wifi` / the BLE controller init succeeds). This reuses
   the existing model unchanged (a descriptor declares, a driver confirms, only a confirmed bit
   satisfies `caps_required`, ADR-0021); no new capability mechanism is introduced for "SoC
   features". The bits land with their confirming driver (the Wi-Fi/BLE radio tasks), not in a
   planning or pure-core change, so `check_caps.py`'s invariant — every bit an app names in
   `caps_required` is a defined bit, and `AKN_CAPS_KNOWN` equals the defined bits — holds at
   every commit.
2. **The transport seam is the only code that calls the radio stack.** `components/akn_wifi_transport`
   (and, separately, `components/akn_ble_transport`) hold every `esp_wifi` / BLE-controller call —
   promiscuous-mode receive, channel set, the RX callback that hands raw frames to the pure core.
   Nothing else in the tree includes an ESP-IDF radio header. This is the CC1101-transport pattern
   (ARCHITECTURE §2, the subghz seam) applied to an onboard radio: the layering check keeps the pure
   cores clean, and the emulator substitutes the seam with a fake that injects captured frames.
3. **Receive-first by construction, not by flag.** The transport seam exposes **no transmit, inject,
   or raw-send function at all** — the API is open/set-channel/start-RX/take-frames/stop-RX. There is
   no transmit path to gate, rate-limit, or confirm, because none exists in the type. This is
   stronger than the Sub-GHz transmit policy (which must police a TX path that does exist): here the
   offensive half (deauth, beacon/SSID flood, evil-portal, any frame injection, SECURITY_SCOPE §3) is
   unreachable because it is unimplemented and unexposed. A PR adding a Wi-Fi/BLE transmit primitive
   is a SECURITY_SCOPE §3 change and is rejected on that basis, not merely reviewed.
4. **The pure cores are the dissectors and the survey, host-tested from published specs.**
   `components/akn_wifi` parses IEEE 802.11 MAC frames (frame-control type/subtype, addresses,
   beacon/probe tagged parameters: SSID, DS channel, supported rates) and aggregates a per-channel
   survey; `components/akn_ble` parses BLE advertising PDUs (PDU type, AdvA, AD structures). Both
   take a byte buffer and produce a parsed struct — no ESP-IDF, no I/O — and are verified host-side
   with spec-derived vectors, as `subghz_decode`/`ndef` are. Captures and the survey log go to the
   user's own card (`logs/…`), never the console, and the dissectors **drop, never store, another
   network's credential material** (EAPOL key data, passphrase-bearing fields): they are classified
   and counted, their payload discarded (SECURITY_SCOPE §2 Wi-Fi/BLE note).
5. **Milestone shape.** The family opens as AKN-1001+ behind this seam and is **emulator-verified
   without physical hardware** (a fake transport injecting spec-derived frame captures), exactly as
   the V0.3–0.7 radios were; on-air validation is deferred to a V1-style HIL bring-up. The pure
   dissector tasks (1001–1003) need no hardware and no radio stack at all.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A new "SoC capability" mechanism distinct from module bits | Unnecessary: IR is already an onboard-declared, driver-confirmed capability. Reusing it keeps one model and one checker |
| A transmit primitive behind a confirm + policy (as Sub-GHz) | Invites the §3 offensive features into the type. Receive-first is enforced best by **not having** a send path, not by guarding one |
| Put `esp_wifi` calls in the pure core and `#ifdef` the host build | Breaks ARCHITECTURE §2 layering and ADR-0010's no-build-flag rule; the dissectors would stop being host-testable |
| One combined `akn_wireless` component for Wi-Fi + BLE | Different radios, stacks, frame formats and lifecycles; two seams + two cores keep each host-testable and independently gated, one cap bit each |
| Store full captures including EAPOL/credential frames for "completeness" | SECURITY_SCOPE §2/§3: credential material of networks we do not own is dropped, not written. Analysis counts and classifies; it does not harvest |

**Consequences.** `akn_caps.h` will gain two bits (with their confirming drivers, not here).
ROADMAP's V2 gains a "Wi-Fi / BLE analysis (receive-first)" milestone with exit criteria; TASKS opens
the `# Wi-Fi/BLE analysis` section (AKN-1001+), the pure dissectors first. SECURITY_SCOPE already
carries the family (§2) and its exclusions (§3) from ADR-0025; no scope text changes here. No code
behaviour changes in this ADR's own change set — it is the plan and the seam contract.

**Revisit trigger:** the first on-air bring-up (does the promiscuous seam hold the pure/port line?);
any analysis feature that cannot be done receive-only (evaluated against SECURITY_SCOPE §3 before it
becomes a task); or a BLE stack choice (NimBLE vs Bluedroid) that forces a sub-decision (its own ADR).

## ADR-0028 — The onboard Wi-Fi/BLE radios come up lazily, driven by the analysis app; the RF path never runs at boot

**Status:** accepted (2026-11-27). Refines ADR-0027 decisions 1 and 5 as the Wi-Fi transport is
built (AKN-1005). A product/architecture decision delegated to the implementer; recorded rather
than taken silently. Reverses nothing in ADR-0027 — receive-first by construction and the
transport-seam split stand.

**Context.** ADR-0027 said `AKN_CAP_WIFI` is "confirmed only when esp_wifi comes up" and left open
*when* the radio comes up. Building it surfaces three facts the plan did not weigh:
1. **esp-emu 0.44.0 models no RF** (DECISIONS.md ADR-0017/0019/0022: "RF and analogue behaviour are
   not modelled"). The Sub-GHz service already keeps its RF path out of the emulator by never opening
   the transport there (no module declares a radio). The onboard Wi-Fi radio has no such natural gate
   — a service that brings `esp_wifi` up at boot would run the unmodelled RF path in **every**
   production emulator scene, where its behaviour (hang, fault, or error) is undefined.
2. **ADR-0010 forbids an emulator conditional** (`#ifdef WOKWI`/emu in app or core). So "skip the
   radio in the emulator" is not available; the same binary must boot cleanly in the emulator and on
   silicon.
3. **Confirming `AKN_CAP_WIFI` at boot would ripple into ~28 scene assertions.** Eleven emulator
   scenes assert the exact `module: caps 0x…` mask; a boot-time Wi-Fi confirm changes every one.

**Decision.**
1. **The radio comes up lazily, not at boot.** `akn_wifi_init()` starts the service task but leaves
   the radio down. The RF path (`akn_wifi_transport_open` → `esp_wifi`) runs only when the Wi-Fi
   analysis app calls `akn_wifi_start()` on entry, and `akn_wifi_stop()` closes it on exit. No
   code path brings the radio up at boot, so no production emulator scene ever exercises the
   unmodelled RF — the same property the Sub-GHz service has, reached the same way (open only on
   demand), with no emulator conditional.
2. **`AKN_CAP_WIFI` and the app's capability gate land with the app (AKN-1007), not here.** Since
   the radio is not up at boot, the capability is neither declared nor confirmed in AKN-1005, so the
   caps mask — and every scene that asserts it — is unchanged by the transport/service work. The bit,
   the onboard declaration and the confirm (on `akn_wifi_start` succeeding) arrive with the app that
   needs them.
3. **The emulator exercises the pump through the app, not at boot.** The full receive pump
   (fake transport → dissector → survey) is verified in the emulator by the app's scan scene
   (AKN-1007), which triggers `akn_wifi_start`; the storage image substitutes the transport with
   a fake. AKN-1005 is verified by: the firmware compiling the `esp_wifi` seam, the production
   emulator scenes still booting unchanged (the radio stays down), and the pure pump already
   host-tested (`wifi_svc`, AKN-1004).

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Bring the radio up at boot, confirm `AKN_CAP_WIFI` there | Runs the unmodelled RF path in every production emu scene (undefined), and rewrites ~28 scene caps assertions |
| `#ifdef`-skip the radio in the emulator | ADR-0010: no emulator conditionals in app or core code |
| Keep the radio down but confirm `AKN_CAP_WIFI` at boot as a board fact | Decouples "capable" from "radio up" cleanly, but still ripples the caps mask into every scene; deferred until a second board makes the board-flag gate worth its churn |
| Bundle transport + service + capability + app + emu scan into one task | The emu pump needs the app as its trigger (lazy bring-up); splitting the app out keeps each PR verifiable and the RF path out of boot |

**Consequences.** AKN-1005 ships the `esp_wifi` transport seam + the lazy service, firmware-built
and verified not to disturb the production emulator; it adds no capability bit and no scene changes.
AKN-1007 (the app) adds `AKN_CAP_WIFI`, the onboard declaration/confirm on `akn_wifi_start`, the
capability gate and the emulator scan scene. On-air receive is HIL-deferred (ADR-0027 dec 5 stands).

**Revisit trigger:** a second board without onboard Wi-Fi (makes a board-flag launch gate worth its
scene churn); an esp-emu release that models Wi-Fi (the RF path could then run in the emulator); or
the BLE radio (AKN-1006) raising the same bring-up question — it follows this ADR unless NimBLE vs
Bluedroid forces a sub-decision of its own.

## ADR-0029 — NimBLE (not Bluedroid) for the BLE observer; the controller comes up lazily like Wi-Fi

**Status: SUPERSEDED for AKN ONE V1 (attack-oriented direction; see SECURITY_SCOPE.md).**

**Status:** accepted (2026-12-03). The BLE radio of the analysis family (AKN-1006) needs a
Bluetooth stack; ADR-0027 deferred the NimBLE-vs-Bluedroid choice to here. A product/architecture
decision delegated to the implementer. Extends ADR-0028 (lazy bring-up) to BLE; reverses nothing.

**Context.** The feature is **receive-only observer scanning** — listen for advertising packets and
dissect them (`ble_adv`, AKN-1002). It never connects, never advertises, never pairs. Two stacks
ship with ESP-IDF: **Bluedroid** (full dual-mode Classic+BLE, large RAM/flash) and **NimBLE**
(BLE-only, far smaller). The ESP32-S3 here runs with **PSRAM disabled** (ADR-0001/V0 decision), so
every byte of controller/host RAM comes from internal SRAM, and the emulator holds a 200 000-byte
free-heap floor.

**Decision.**
1. **NimBLE, observer role only.** `sdkconfig.defaults` enables `CONFIG_BT_ENABLED`,
   `CONFIG_BT_NIMBLE_ENABLED`, `CONFIG_BT_NIMBLE_ROLE_OBSERVER`, with central / peripheral /
   broadcaster roles off. Bluedroid is rejected: its Classic+BLE footprint is unjustified for a
   passive listener, and NimBLE is the lighter, modern default for BLE-only work.
2. **The controller comes up lazily, exactly as Wi-Fi (ADR-0028).** `nimble_port_init` and the scan
   start run only on `akn_ble_start()` (the analysis app), never at boot. So the controller's RAM
   is not reserved at boot: measured free heap is **223 108 B with NimBLE enabled but not started**
   (vs 224 076 B before), ~1 KB for the host's static data — the 200 000 floor holds and every
   production emulator scene boots unchanged. The controller's larger reservation is an app-active,
   HIL-validated cost, released on `akn_ble_stop()`.
3. **PSRAM stays disabled.** The lazy model keeps BLE within the internal-RAM budget, so enabling
   PSRAM (a larger, separate decision, ADR-0001) is not forced by this family.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Bluedroid | Dual-mode Classic+BLE footprint in internal SRAM for a receive-only listener; NimBLE does the job far smaller |
| Bring the controller up at boot | Reserves the controller RAM at boot (risks the 200 000 floor) and runs the unmodelled BT path in every production emu scene (ADR-0028) |
| Enable PSRAM to fund the BT stack | Unnecessary — the lazy model fits internal RAM; PSRAM is its own decision (ADR-0001) and would hide the real on-device budget |
| A full GATT/central build "for later" | Out of SECURITY_SCOPE for the analysis family (observe only); roles are enabled when a real need and ADR arrive |

**Consequences.** `sdkconfig.defaults` gains the NimBLE observer options; `components/akn_ble_transport`
(the only NimBLE caller, receive-only) and the lazy `akn_ble` service land in AKN-1006, mirroring
the Wi-Fi radio. `AKN_CAP_BLE`, the gate and the emulator scan scene arrive with the app (AKN-1007,
ADR-0028 §2). On-air BLE receive is HIL-deferred.

**Revisit trigger:** a feature that needs connections or GATT (its own ADR and role flags); an esp-emu
release modelling the BT controller; or an internal-RAM budget squeeze that reopens the PSRAM question.

**Addendum (2026-12-04, AKN-1007).** Two points of this ADR met reality when the app made the
controller reachable. (1) *"Enable PSRAM … unnecessary — the lazy model fits internal RAM"* was
measured on a build where no code called `akn_ble_start`, so the linker had stripped NimBLE and the
controller; the 223 108-byte figure did not include them. With the stacks linked, the PSRAM question
reopened exactly as the revisit trigger foresaw, and ADR-0031 answers it. Lazy bring-up still
stands: it decides *when* the controller runs, not what it costs to link. (2) **The controller
inits once and is never torn down** (`ble_hs_deinit` references the security manager an
observer-only build does not compile); open/close start and cancel the scan. Audited for AKN-1007:
the scan state is written only in the NimBLE host task (`on_sync`, `on_reset`, the GAP callback,
and a reconcile event that `open`/`close` post), so a sync, a controller reset or a
`DISC_COMPLETE` cannot race an open or close; a failed `ble_gap_disc` is not recorded as scanning;
the report queue and the event live for the session, so a late callback after close never touches
freed memory; `open` drops reports left from a previous session. On-air behaviour stays a HIL gate.

## ADR-0030 — The Wi-Fi/BLE analysis app is always available on the ESP32-S3; no capability gate yet

**Status:** accepted (2026-12-03). Taken as the analysis app is built (AKN-1007). Refines ADR-0027
decision 1 and ADR-0028 §2 for the present single-board reality; a product/architecture decision
delegated to the implementer. Reverses nothing in the receive-first or lazy-bring-up decisions.

**Context.** ADR-0027/0028 planned `AKN_CAP_WIFI`/`AKN_CAP_BLE` bits and an app `caps_required`
gate. Building the app exposes three facts the plan did not weigh. (1) **Chicken-and-egg:** ADR-0028
confirms a radio capability only when its controller comes up, which happens when the app opens it on
entry — but a `caps_required` gate is checked *before* launch, so the gate could never pass. (2) **It
would assert a falsehood:** a launch gate means "this may be absent," yet on the ESP32-S3 the Wi-Fi
and BLE radios are onboard and unconditional — never absent. (3) **Cost without benefit:** the only
way to make the gate pass is to confirm the bits at boot through `akn_module`, which rewrites the
`module: caps` mask that eleven emulator scenes assert, for a gate that never dims anything on the one
board that exists.

**Decision.**
1. **No capability gate for the app on the ESP32-S3.** `apps/app_wifi` has `caps_required = 0`; it is
   always in the launcher. The radios are brought up lazily on entry (ADR-0028); the app shows their
   live state from `akn_wifi_ready()` / `akn_ble_ready()`, and a radio that fails to come up is an
   in-app status, not a dimmed launcher row.
2. **No `AKN_CAP_WIFI` / `AKN_CAP_BLE` bit is introduced now.** They would gate nothing on this
   board and only perturb the caps mask and its scenes. `akn_caps.h` is unchanged.
3. **Gating is deferred to the first board that lacks these radios** — a multi-architecture milestone
   (ADR-0025). That milestone introduces the bits, confirms them from `akn_board` as a board fact,
   and gives the app its `caps_required`, updating the affected scenes then, when the gate earns its
   cost. The capability matrix (docs/PLATFORM.md) records Wi-Fi/BLE as present-on-this-board until then.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| `caps_required = AKN_CAP_WIFI`, confirm at boot | Rewrites the `module: caps` mask in eleven scenes (fragile ordered assertions) for a gate that never dims on the only board — cost without benefit |
| `caps_required = AKN_CAP_WIFI`, confirm on start | Chicken-and-egg: the gate is checked before entry, the cap is confirmed on entry, so the app never launches |
| Introduce the bits now but leave the app ungated | A capability bit that gates nothing is dead until a second board; adds a `module_core` frontier-bit churn for no present effect |

**Consequences.** AKN-1007 ships `apps/app_wifi` ungated, driving the lazy Wi-Fi/BLE services and
rendering the survey and device list; no `akn_caps.h`, `module_bridge` or existing-scene caps change.
A launcher row is added (menu-order-sensitive scenes are updated in that change). When multi-architecture
work begins, the capability bits and the gate arrive with the board that needs them.

**Revisit trigger:** the first board without onboard Wi-Fi or BLE (introduces the bits, the board-fact
confirm and the app's `caps_required`); or a feature that must be dimmed at the launcher rather than
handled as in-app state.

---

## ADR-0031 — Octal PSRAM enabled, narrowly, to keep the 200 kB internal-RAM floor with both radios linked; real-radio memory is a physical HIL gate

**Status:** accepted (2026-12-04), owner-directed (option A: PSRAM, subject to measured validation; the
200 000-byte internal floor is not lowered). **Revises ADR-0014** ("No PSRAM dependency before V1"),
whose history stands: V0–V0.7 shipped without PSRAM exactly as ADR-0014 decided, and its simulator
choice — `diagram.json` and the emulator model the real N16R8 with 8 MB octal PSRAM — is what makes
this a one-symbol change rather than a hardware change. ADR-0004 (band buffers in internal DMA RAM,
no PSRAM framebuffer) is unchanged.

**Context.** AKN-1007's app is the first code that calls `akn_wifi_start` / `akn_ble_start`, so
it is the first build in which the linker keeps esp_wifi and the BLE controller; AKN-1005/1006
measured a healthy boot heap only because both stacks were dead-stripped. Measured on the pinned
ESP-IDF v6.1 and esp-emu 0.44.0, boot internal free heap (`heap_caps_get_free_size(MALLOC_CAP_INTERNAL
| MALLOC_CAP_8BIT)`; PSRAM never counted):

| Build | Boot internal free | Floor 200 000 |
| --- | --- | --- |
| main before AKN-1007 (radios stripped) | 217 572 | pass |
| Wi-Fi only linked, no PSRAM | 169 240 | −30 760 |
| BLE only linked, no PSRAM | 182 280 | −17 720 |
| both linked, no PSRAM | 145 816 | −54 184 |
| both + octal PSRAM, library .bss / NimBLE / Wi-Fi allocations to PSRAM | 152 712 | −47 288 |
| … + radio code from IRAM to flash | 190 568 | −9 432 |
| … + radio service stacks/state in PSRAM (`extram_bss`) | 202 600 (min 200 656) | +656 at the low |
| **… + SPI/I2C master ISRs from flash (this ADR's configuration)** | **211 592 (min 209 776)** | **+9 776 at the low** |
| same configuration, Wi-Fi only / BLE only | 206 280 / 209 880 | pass / pass |

The linker maps say why PSRAM alone recovers so little: of the ≈ 71.5 kB both radios add to internal
RAM, ≈ 58 kB is IRAM-resident **code** (`libbtdm_app` 20.1 kB, `libpp` 15.4 kB, `libphy` 5.1 kB,
`libnet80211` 3.9 kB …), and only 11 092 B is library `.bss` that ESP-IDF can move to PSRAM.

**Decision.**
1. **PSRAM on, narrowly** (`sdkconfig.defaults`): `CONFIG_SPIRAM`, octal, `SPIRAM_USE_CAPS_ALLOC` —
   PSRAM joins the capability allocator only; plain `malloc()` stays internal, so every existing
   allocation and every DMA buffer is where it was. `SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY` (net80211,
   pp, bt library `.bss` → PSRAM), `SPIRAM_TRY_ALLOCATE_WIFI_LWIP` and
   `BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL` (host pools) move the radios' data out.
2. **Radio code out of IRAM**, each a speed-for-RAM trade a receive-only survey affords and none a
   product function: `BT_CTRL_RUN_IN_FLASH_ONLY` (the BLE controller from flash; a scan pauses while
   flash is written), Wi-Fi/PHY IRAM optimisations off, and the controller features an observer never
   uses off (DTM, connection, security, advertising; `BLE_MAX_ACT=2`), consistent with ADR-0029's
   observer-only build.
3. **SPI and I2C master ISRs from flash** (`SPI_MASTER_ISR_IN_IRAM`, `I2C_MASTER_ISR_HANDLER_IN_IRAM`,
   `ESP_EVENT_POST_FROM_IRAM_ISR` off): a transfer on the display, card, module or lab bus simply
   waits out a flash write. RMT (IR timing) and GDMA keep their IRAM handlers; the GPIO ISR service
   stays `ESP_INTR_FLAG_IRAM`.
4. **The radio family's own large state in PSRAM** through linker fragments
   (`components/akn_{wifi,ble}/linker.lf`, `apps/app_wifi/linker.lf`, `extram_bss`, conditional on
   `SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY` like ESP-IDF's own): the two service task stacks and
   survey/device state, and the app's copies. **Safety audit** against the v6.1 rules (external-RAM
   guide, "Restrictions"; `FREERTOS_TASK_CREATE_ALLOW_EXT_MEM`, the IDF default, set explicitly):
   PSRAM is unreachable only while the cache is disabled, i.e. during a flash erase/write, and the only
   code that runs then is the task that started the operation (other tasks are suspended, the other
   core parks in an internal-RAM IPC task, and only IRAM ISRs run, on the interrupt stack). The
   `akn_wifi` / `akn_ble` task loops call only their transport's `rx` (a FreeRTOS queue receive),
   the pure analysis step, a mutex and `vTaskDelay` — **no flash, NVS, partition or ROM-flash call, no
   DMA buffer on the stack, no ISR touching the state**; `esp_wifi_init` / `nimble_port_init` (which
   may read NVS) run in the caller of `akn_*_start` (the app, on an internal stack). TCBs, mutex
   buffers and queues stay internal (FreeRTOS requires internal TCBs). The invariant — *these tasks
   never start a flash operation* — is written next to each fragment; a change that breaks it must
   move the stack back. Not moved: any stack of a task that writes flash or the card (storage, app
   worker, settings), RMT/IR buffers, the log ring.
5. **Run-time Wi-Fi buffers sized for a listener**: 4 static (DMA, internal) RX buffers, 16 dynamic,
   4 static TX buffers tried in PSRAM first (ESP-IDF forces static TX with PSRAM), AMPDU off, 8
   management buffers. Boot is unaffected; this lowers what `esp_wifi_init` takes from internal RAM.
6. **Measured at every stage the emulator can run** with a new diagnostic,
   `akn_diag_log_memory(when)` → `diag: mem <when> int= int_min= int_big= dma= dma_big= psram=`
   (internal, all-time internal minimum, largest internal block, DMA-capable, PSRAM — separately):
   at boot and, in the app, on open, after the radios start, during the scan (just before stop) and
   after stop. The scenario gate `mem_min` fails if **int or int_min** at any point is below 200 000.
   PSRAM bytes never count toward it.
7. **What the emulator cannot show is not claimed.** esp-emu 0.44.0 models the octal PSRAM (8 MB found,
   memory test passes) but **not the BLE controller** — `btdm_controller_task` spins in
   `r_rwip_time_get` and the task watchdog fires — and no 802.11 RF. So the production image is
   gated at boot only, and the in-app stages run on the radio test image with fake transports
   (ADR-0032), whose memory figures are **evidence for that image only**. For the real radios these
   stages are **UNVERIFIED** and become physical HIL gates for V1 (with the board): real Wi-Fi/BLE
   scanning; the controller's and esp_wifi's actual internal allocations at radio start; internal
   free and minimum heap ≥ 200 000 during simultaneous scanning; PSRAM task-stack safety under flash
   erase/write while scanning (settings saves, NVS); antenna/RF performance; coexistence and timing;
   radio power. Watchdogs are not disabled anywhere to make a scene pass.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Lower the floor | Owner decision: the 200 000-byte floor is mandatory and unchanged |
| PSRAM only (no IRAM→flash moves) | Measured 152 712 at boot: 47 288 B short — the cost is code, not data |
| `SPIRAM_USE_MALLOC` (malloc may return PSRAM) | Would silently move existing allocations, DMA buffers among them, out of internal RAM; caps-only keeps every current allocation where it is |
| Task stacks of storage / app worker / settings in PSRAM | Those tasks write flash or the card; a PSRAM stack there faults when the cache is disabled — unsafe, rejected |
| Drop one radio | Changes the product's dual-radio requirement — another owner decision; both single-radio builds are measured above for that conversation |
| Bluedroid | Already rejected by ADR-0029; larger still |

**Consequences.** Production firmware with both radios linked boots at 211 592 B internal free
(min 209 776), ≈ 9.8 kB above the floor; PSRAM ≈ 8.36 MB free. The radios cost flash (image
≈ 1.30 MB, of the 4 MB app partition) and some peak radio throughput. `diag: mem` lines are a
standing diagnostic. The on-air memory, flash-write interaction and RF stages are explicitly
UNVERIFIED until the V1 HIL bring-up (TASKS.md AKN-1007, docs/VALIDATION.md).

**Revisit trigger:** the HIL measurement of internal heap during simultaneous scanning falls below the
floor (then: fewer static RX buffers, Wi-Fi/BLE time-sharing, or an owner decision on one radio at a
time); an ESP-IDF bump changes any default named here; a later feature needs internal RAM the radios
now hold.

---

## ADR-0032 — A separate radio test image with its own two-substitution contract; the storage image's five stay closed

**Status:** accepted (2026-12-04), owner-directed. **Amends ADR-0023's test-image rule by addition,
not by widening:** ADR-0023 capped the *storage* test image at five substitutions ("no sixth,
whatever a later task would like"); that cap, its list and its check are unchanged. This ADR adds a
second, independent image with its own closed list. ADR-0018 (why test images exist) applies to both.

**Context.** AKN-1007 must exercise the Wi-Fi/BLE services and the app in the emulator, but
esp-emu 0.44.0 runs neither radio (ADR-0031 §7). Putting fake radio transports into the storage
image would make it a sixth and seventh substitution — exactly what ADR-0023 forbids — and would mix
two unrelated fakes' failure modes in one image.

**Decision.**
1. **`test/emu/radio_image/`** builds the repository's own main, every app and every component with
   exactly **two** substitutions: `akn_wifi_transport` and `akn_ble_transport`, from
   `test/emu/radio_image/components/`. Nothing else differs: same `sdkconfig.defaults` (PSRAM and all),
   and a `partitions.csv` that must equal production's row for row. No other already-approved
   substitute is needed by its scenarios (the I2C transports work in the emulator as they do for
   production scenes), so none is included.
2. **One allowlist per image** in `scripts/check_emu_image.py --image storage|radio`: the storage
   contract (five names, extra partitions allowed, ADR-0023) and the radio contract (two names,
   partitions equal, ADR-0032). A substitute outside an image's list, a listed component not
   substituted, a substitute from the other image's directory, a third radio name, any sdkconfig
   difference or an extra partition row fails; the CI job running it fails the build. Unit-tested in
   `scripts/test_check_emu_image.py`.
3. **The fakes** inject spec-derived frames/adverts and are steered by GDB pokes allowed **only** on
   the radio image (`emu_wifi_scene`, `emu_ble_scene`: silence, one per open, a steady stream, open
   fails); each close logs its open/close counts. Scenarios live in `test/emu/radio/`.
4. **Evidence is labelled by image.** Radio-image scenes validate lifecycle, scan start/stop,
   counters and UI refresh, module availability on the service events, open failures, cancellation
   mid-stream, repeated entry/exit, leak and close balance, and the internal-RAM floor *of that
   image*. They never stand in for the production radio stack's runtime memory or behaviour
   (ADR-0031 §7). The production image is separately gated at boot with both real radio libraries
   linked.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Raise the storage image's cap to seven | Breaks ADR-0023's explicit "no sixth", and couples two unrelated fakes in one image |
| No emulator coverage for the app (HIL only) | Leaves lifecycle, error and leak behaviour unverified until hardware, though all of it is software |
| Run the production image and stub the controller with an emulator conditional | ADR-0010: no simulator conditionals in firmware |
| Disable the task watchdog so the real controller "runs" | Hides a real fault; the scan it would show is not real |

**Consequences.** CI builds a third image (`emu-radio-image` job: build, contract check, artifact) and
runs `test/emu/radio/` (`esp-emulator-radio`). Each future fake joins exactly one image's list, by an
ADR that names it.

**Revisit trigger:** a later family needs fakes of its own (it gets its own image and contract, or an
ADR that amends one list explicitly); esp-emu gains a BLE controller or 802.11 model (then the
production image can carry the scan scenes and this image shrinks or goes).

---

## ADR-0033 — The radio test image gains the storage medium substitute, by name; the Wi-Fi capture's card path runs end to end

**Status:** accepted (2026-12-04). **Amends ADR-0032 decision 1 explicitly** (its own revisit
trigger: "an ADR that amends one list explicitly"); ADR-0032's text is kept as written for the
AKN-1007 image. ADR-0023's storage contract (five names) is untouched.

**Context.** AKN-1008 saves the Wi-Fi/BLE survey to `logs/wifi_NNNN.txt` and must show the file
written, read back and matching, and a clear refusal without a card (TASKS.md AKN-1008 AC 2). The
emulator has no microSD card: every card scene so far runs the storage image, whose
`akn_storage_medium` substitute mounts a FAT volume from the `emufat` flash partition and answers
the `emu_medium_present` / `emu_medium_formatted` pokes. The radio fakes live only in the radio
image, the medium substitute only in the storage image, so no image can run a capture end to end.
TASKS.md left two options: amend the radio image's list by name, or host-test the capture and run
only its trigger on the radio image.

**Decision.**
1. **The radio image's closed list becomes three names:** `akn_wifi_transport`,
   `akn_ble_transport` and **`akn_storage_medium`**, the last built from the *same* source as the
   storage image's (`test/emu/storage_image/components/akn_storage_medium`, referenced, not
   copied, so the two images cannot drift). It is an already-approved substitute (ADR-0018 §3,
   ADR-0023), strictly necessary for AC 2, and the owner's radio-image direction allows exactly that
   ("plus strictly necessary already-approved dependencies").
2. **One extra partition, the same as the storage image's:** the radio image's `partitions.csv` is
   production's table plus the `emufat` row and nothing else. `check_emu_image.py --image radio` now
   allows extra rows (as for storage) but production's rows must still match one for one, and the
   radio contract names exactly the three components; a fourth name, a missing one, or a substitute
   taken from anywhere but the two approved directories fails CI.
3. **Pokes:** the radio image's allowlist gains `emu_medium_present` and `emu_medium_formatted`
   (the medium's own, unchanged); nothing else.
4. **The formatting is host-tested too** (`wifi_log`, `ble_svc_line`): the file's every line comes
   from pure, host-tested code; the image proves the card path (numbering, atomic write, read-back,
   no-card refusal).

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Host-test the capture only, trigger on the radio image | Leaves the worker, the numbering against a real directory listing, the atomic write and the read-back unverified until hardware, though all of it is software |
| Put the radio fakes into the storage image | That is ADR-0023's sixth and seventh substitution; ADR-0032 rejected it |
| A copy of the medium fake under `radio_image/components/` | Two copies of one fake drift; the check would have to compare them |

**Consequences.** Radio-image scenes may use the card; its memory figures stay that image's only
(ADR-0032 §4). Every radio scene boots with a mounted emulated card, as storage-image scenes do.

**Revisit trigger:** as ADR-0032.

## ADR-0034 — 125 kHz RFID and 1-Wire: one LF lab module on a slot, read-only by construction, two new capability bits; the second V2 family

**Status: SUPERSEDED for AKN ONE V1 (attack-oriented direction; see SECURITY_SCOPE.md).**

**Status:** accepted (2026-12-04). ADR-0025 decision 3 accepted three V2 feature families; the owner
delegated product decisions and asked that every stage be done in turn without stopping. Wi-Fi/BLE
analysis closed with AKN-1009. This ADR picks the next family and designs its seam before any code,
the way ADR-0027 did for Wi-Fi/BLE. It extends ADR-0009, ADR-0021 and ADR-0025 and reverses none of
them.

**Context.** Two families remain: 125 kHz RFID with 1-Wire, and USB-HID. Which comes first, and in
what shape?

* **USB-HID** is an *output* feature: keystrokes typed into a host. It needs the S3's native USB OTG
  on GPIO 19/20 and a TinyUSB stack, which today's design leaves to the console and flashing
  (HARDWARE.md). esp-emu 0.44.0 models no USB OTG device. It also has the higher misuse risk
  (SECURITY_SCOPE §2: own, consenting machines only), which needs a policy as strict as Sub-GHz
  transmit.
* **125 kHz RFID and 1-Wire** are *read* features. The AKN ONE pattern fits them directly: a
  module on the slot, a pure decoder fed from edge timings, a test-only fake at one transport seam,
  and an emulator scene. Their cores (Manchester and FSK demodulation, EM4100 framing and parity,
  1-Wire CRC-8 and the ROM search) can be fully host-tested from published specifications.

The S3 has no 125 kHz front-end and no 1-Wire pad. A reader needs a coil driven at 125 kHz and an
envelope detector with a comparator. An iButton needs a contact with a pull-up. Neither belongs on
the main board before V1, and the module bus (ADR-0021) exists for this kind of part.

**Decision.**
1. **125 kHz RFID with 1-Wire is the second V2 family; USB-HID is the third.** USB-HID waits for
   its own ADR. That ADR covers the USB OTG pins against the console, a TinyUSB choice under the
   ADR-0025 licence rule, and a transmit-style policy (an explicit confirm, a visible running state,
   an abort key, no hidden or boot-time typing).
2. **One "LF lab module" on slot 0, declared by its ID EEPROM** like the CC1101 (ADR-0021,
   ADR-0022). It has module id `0x0C01`. Its caps are `AKN_CAP_LF125 | AKN_CAP_ONEWIRE |
   AKN_CAP_MOD_IRQ`. The pins:
   * `MOD_IRQ0` (GPIO 41) drives the 125 kHz carrier into the coil driver, generated by LEDC.
   * `MOD_IRQ1` (GPIO 42) receives the demodulated envelope from the module's comparator; RMT
     receive gives edge durations at 1 µs.
   * `MOD_CS` (GPIO 40) is the 1-Wire data line: open-drain, with the 4.7 kΩ pull-up on the module.
     The module declares no `MOD_SPI`, so SPI2 never selects it.
   The module driver leases all three pins through `akn_module` while the module is present, and
   the lab tools lose them exactly as they lose any claimed slot (HARDWARE.md §2.4). The physical
   circuit (coil, driver, detector and comparator values) is a V1 parts task. Here it is a written
   assumption checked at bring-up.
3. **Two new capability bits: `AKN_CAP_LF125` (bit 8) and `AKN_CAP_ONEWIRE` (bit 9).** Bits 6
   and 7 stay reserved for Wi-Fi/BLE (ADR-0027 decision 1, deferred by ADR-0030). Each bit is
   declared by the module and confirmed by its driver: LF125 when the carrier starts and the
   receive channel opens, ONEWIRE when the line idles high. The bits land with the driver that
   confirms them, not in this ADR, so `check_caps.py` holds at every commit.
4. **Read-only by construction.** The transport seam `akn_lf_transport` exposes the following:
   * carrier on and off
   * take the received edge durations
   * the 1-Wire primitives reset/presence, read slot, and the write-slot timing the bus protocol
     needs to issue a *command* (Read ROM 0x33, Search ROM 0xF0, Match ROM 0x55, Skip ROM 0xCC,
     Convert T 0x44, Read Scratchpad 0xBE)

   It has **no tag emulation**: nothing drives the coil with a modulated identifier. It has **no
   T5577 or EM4305 write** and no 1-Wire memory or scratchpad write function (Write Scratchpad 0x4E,
   Copy Scratchpad 0x48 and the iButton writes 0x0F/0x55-style commands are refused in the pure
   core's command table). Cloning and spoofing (SECURITY_SCOPE §3) are therefore unimplemented, not
   merely disabled. A guard script like `check_radio_rx.py` keeps it so. Exception: 1-Wire command
   bytes are written on the wire by protocol necessity, but only from a fixed table of read and
   convert commands.
5. **Pure, host-tested cores, clean-room from published specifications.**
   * `components/akn_lf`: Manchester (biphase) and FSK demodulation from edge durations; EM4100
     (EM4102) 64-bit framing, with a 9-bit header, row and column parity and a 40-bit ID; HID 26-bit
     H10301 over FSK2a; clock detection between RF/32 and RF/64.
   * `components/akn_onewire`: the Maxim CRC-8, a ROM code parse (family, serial, CRC), the
     Search ROM algorithm (Maxim application note 187) against a modelled bus, and the DS18B20
     scratchpad (temperature, resolution, CRC).
   Vectors are derived from the datasheets and checked against an independent Python reference, as
   `ndef` and `subghz_decode` were. Proxmark3 (GPL-3.0) is a behavioural reference only. No source
   is copied (ADR-0025 decision 4).
6. **Emulator-verified, physical at HIL.** A test-only fake LF transport replays edge-duration
   captures generated from the spec vectors and a modelled 1-Wire bus (a DS18B20 and an iButton
   DS1990A of our own). It runs on a **test image of its own**, following the pattern of ADR-0032:
   * an explicit allowlist enforced by `check_emu_image.py`;
   * three substitutions — `akn_module_transport` (the module's 24C02 descriptor),
     `akn_lf_transport` and `akn_storage_medium`;
   * the storage image's five and the radio image's three stay closed.
   The transport task writes the image's ADR. Real coil coupling, read range, the comparator
   threshold, 1-Wire timing on a real line and an iButton contact are V1 exit 15 and
   `docs/archive/legacy-bringup/v1-lf.md`.
7. **Logging to the card only.** A read can be saved, on a confirmed press, as `logs/lf_NNNN.txt`.
   The record is the tag's type and ID (or the ROM codes and temperatures), written and read back as
   the Wi-Fi survey is (AKN-1008). The console carries the type, bit count and a hash, never an ID
   or a ROM code. An ID read from a tag we do not own is not an identifier we may reproduce, so it
   is never printed where a log can collect it.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| USB-HID first | An output feature with no emulator model of USB OTG, a console-pin question to settle first, and the higher misuse risk; read-only LF/1-Wire fits every existing pattern and builds the module path further |
| A UART reader module (RDM6300-class) | EM4100 only, an opaque decoder in the module, and nothing to host-test; the coil plus comparator into RMT keeps the decoding ours and covers FSK cards too |
| 1-Wire on a lab pin (38/39) through the GPIO app | Lab pins are the user's; a protocol service would fight the lab tools for them. On the module it is claimed and released like any slot pin |
| Tag emulation or T5577 writing "for our own tags" | SECURITY_SCOPE §2/§3: cloning and spoofing are non-features; an emulator for our own tags is still a spoofing primitive in the type. Not built |
| ESP-IDF's registry `onewire_bus` component | A dependency for about a hundred lines of timing. The bus timing lives in our transport; the protocol stays in a pure, host-tested core |
| Add the LF fake to the storage or radio test image | Both contracts are closed by name (ADR-0023, ADR-0032, ADR-0033). A family image keeps each allowlist minimal and auditable |

**Consequences.**
* `akn_caps.h` will gain bits 8 and 9, with their driver.
* `test/fake/fake_module_catalog.h` gains the LF module's descriptor with its transport task.
* ROADMAP gains a "V2 — 125 kHz RFID and 1-Wire (read-only)" milestone, and V1 gains exit 15 when
  the checklist is written.
* TASKS opens AKN-1101 … AKN-1108, starting with the pure cores.
* SECURITY_SCOPE §2 already carries the family from ADR-0025, and §3 already excludes cloning and
  emulation, so no scope text changes.
* No code behaviour changes in this ADR's own change set.

**Revisit trigger:**
* The V1 parts task finds that the coil and comparator need different pins, or an analogue input
  rather than RMT.
* A tag family that cannot be read without a key, such as HID iCLASS (13.56 MHz, out of scope) or a
  password-protected T5577. Reading it would need key material, and that is evaluated against §3
  before it becomes a task.
* A request to write our own tags, which needs its own ADR against §3.

**Amended by ADR-0035 (AKN-1104):** the module declares `0x318` (with `MOD_SPI`, so its lease
carries `MOD_CS`), and one service, `akn_lf`, owns the module for both halves.

## ADR-0035 — The LF lab module: its wiring bits, one owner for both halves, and an LF test image with three substitutions

**Status:** accepted (2026-12-05), during AKN-1104. It settles three points ADR-0034 left to the
transport task, and amends one ADR-0034 detail on purpose.

**Context.** Three findings came out of building the seam:
* **The descriptor caps.** `akn_module_claim()` gives a driver `MOD_CS` only when the descriptor
  declares `AKN_CAP_MOD_SPI`, and `MOD_IRQ0/1` only with `AKN_CAP_MOD_IRQ` (ADR-0021 §6).
  ADR-0034 §2 planned the LF module with `MOD_IRQ` alone and its 1-Wire line on `MOD_CS`. As
  planned, that module could not lease the line it needs.
* **Ownership.** A slot has one owner at a time (`AKN_ERR_BUSY` for a second claim). ADR-0034
  planned two services, `akn_lf` and `akn_onewire`, on one module. Both cannot hold its lease.
* **The emulator.** The scenes need the module present, so the module bus's fake 24C02 is
  required. They need the fake LF transport, and a save needs the card. Those are three
  substitutions, and every existing image's contract is closed by name (ADR-0023, ADR-0032,
  ADR-0033).

**Decision.**
1. **The LF module declares `LF125 | ONEWIRE | MOD_SPI | MOD_IRQ` (`0x318`).** `MOD_SPI` is a
   wiring bit, so it says the module uses its `MOD_CS` line. For this module that line is the 1-Wire
   data line, an open-drain GPIO. The transport never attaches it to SPI2, so the shared bus never
   selects it.
   * The SPI probe already refuses any slot whose descriptor has a function bit (AKN-0706), so
     the lab cannot talk SPI to it either.
   * `module_desc_caps_supported()` gains the rule a radio has: `LF125` or `ONEWIRE` needs both
     wiring bits.
   * `LF125` and `ONEWIRE` join the exclusive set, like `SUBGHZ`: slot 0 is the only slot that
     wires all three lines.
   * This amends ADR-0034 §2's caps value (`0x310` becomes `0x318`) and nothing else.
2. **One owner: `akn_lf` holds the lease and serves both halves.**
   * The slot is claimed, the transport opened (GPIO only: the 1-Wire line released high) and the
     bits confirmed from the UI task, on every `AKN_SYS_MODULE` change (`akn_lf_refresh()`,
     called by `main/module_bridge.c` beside `akn_lab_refresh()`).
   * Confirmation is synchronous: `LF125` when the claim and the open succeed, `ONEWIRE` when the
     line also reads high at idle. It allocates nothing and starts no task. The carrier, the RMT
     channel and any read session start only when an app asks (AKN-1105).
   * `akn_onewire` stays a pure core that `akn_lf` drives through `ow_bus_t`.
   * The transport's bit-level 1-Wire write exists only for that adapter. AKN-1107's guard
     enforces that nothing else calls it.
   * This replaces ADR-0034's two services with one; the pure cores are unchanged.
3. **An LF test image with exactly three substitutions**, built like the radio image (ADR-0032):
   * `akn_lf_transport` from `test/emu/lf_image/components`: a fake that replays the generated
     edge lists and drives the modelled 1-Wire bus (`test/fake/fake_onewire.c`), chosen by a poke.
   * `akn_module_transport` and `akn_storage_medium`, built **by name** from the storage
     image's own directories, as ADR-0033 did for the medium. One source per fake, so nothing
     drifts.

   The partition table adds only the medium's `emufat` row. `scripts/check_emu_image.py` gets an
   `lf` contract with those three names and that one row, and fails on anything else. The storage
   image's five, and the radio image's three, stay as they are.
4. **The memory gate is the same.** Internal RAM ≥ 200 000 bytes at every `diag: mem` point in the
   LF scenes; that image's figures only. The production image gains code but no task, no boot
   allocation and no boot-time I/O, and its boot heap is re-measured.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A new wiring bit for "MOD_CS as GPIO" | A fourth claim kind in `akn_module` and the catalogue for one module; `MOD_SPI` already means "uses the slot's chip-select line" to the claim, and nothing attaches SPI without a driver asking |
| 1-Wire on `MOD_IRQ1` and the envelope on `MOD_CS` | RMT receive needs an input-capable pin either way, but `MOD_CS` is the line the lab hands out first; keeping the analogue path on the IRQ pins matches the CC1101's wiring and the planned module |
| Two services sharing the lease | `akn_module` has one owner per slot by design (ADR-0021 §6); a shared lease would need a new arbitration rule for one module |
| A task of its own for the LF watcher | Internal RAM: the boot heap is 11 kB above the floor (211 364 B). A claim and a GPIO read on the UI task cost no stack of their own |
| Put the LF fake in the storage or radio image | Their contracts are closed by name; a family image keeps each allowlist small and auditable (ADR-0034 §6) |

**Consequences.**
* `akn_caps.h` gains bits 8 and 9. `module_desc.c` gains the wiring rule, and `module_core.c`
  the exclusivity.
* The catalogue (`scripts/gen_module_vectors.py`) appends entry 35, `lf_module`.
* `akn_lf` becomes L3 (its pure cores stay pure).
* There is a new image, `test/emu/lf_image`, with a build option (`scripts/build.sh --emu-lf`), a
  CI job and `test/emu/lf/*.toml` scenes.

**Revisit trigger:** a second module that wants `MOD_CS` as a GPIO (then a wiring bit of its own
may pay), or the V1 parts task moving the 1-Wire line.

**Addendum (AKN-1106): the medium's mount transient on the LF image.**
* **What happens.** On the LF test image the emulated card (the storage image's flash-FAT medium,
  with wear levelling) takes about 9 KB of internal RAM while it mounts at boot, and gives it back.
  The all-time minimum (`int_min`) after that mount is about 198 800 bytes, while the free internal
  heap (`int`) stays at about 207 200.
* **Why it is not the app.** The transient happens before any LF code runs (the first akn_diag
  line after `storage: mounted` already shows it). The radio image has the same transient but a
  larger heap, because its radio libraries are fakes, so it never showed.
* **The production image is not affected.** In the emulator it has no card. A real microSD's
  mount transient is a V1 measurement, alongside the radios' (ADR-0031 §7).
* **The new harness key.** The 200 000-byte floor is not lowered. `scripts/test_emu.py` gains a
  scoped key, `mem_medium_transient = "<why>"`, refused on the production image. With it:
  * `int` stays gated at every `diag: mem` point.
  * `int_min` is gated at the `boot` point, which comes before the mount.
  * After boot, `int_min` must not move at all: a lower value at any later point fails as a new
    low, not the medium's transient. Six unit tests pin each of these rules.
* **Limitation.** A new low by the app between the transient and the floor would not show in
  `int_min`. The app's sessions allocate nothing: their buffers are static, the read scratch is in
  PSRAM, and the worker's stack is the app manager's.


## ADR-0036 — USB-HID: a keyboard on the native USB port, armed only from its app, typing our own scripts under a fixed output policy; the third V2 family

**Status:** accepted (2026-12-05), AKN-1200. ADR-0025 decision 3 accepted USB-HID as a V2 family,
and ADR-0034 decision 1 deferred it to an ADR of its own. That ADR has to settle the USB pins against
the console, the USB stack under the ADR-0025 licence rule, and an output policy as strict as Sub-GHz
transmit. The owner delegated product decisions. This ADR extends ADR-0025, ADR-0028 and ADR-0030
and reverses none of them.

**Context.**
* **The output.** USB-HID types keystrokes into a computer. Unlike every family before it, the
  output acts on another machine. SECURITY_SCOPE §2 admits it only "on a host we own and consent
  to", and only as "a deliberate, confirmed action; not covert, not an access-control bypass". §3
  excludes covert operation, and §4 guardrails 2, 4 and 5 (confirm, no loops, logged) were written
  for transmit.
* **The pins.** The ESP32-S3's USB OTG peripheral uses GPIO 19/20, which HARDWARE.md reserves as USB
  D−/D+. The console is UART0 on GPIO 43/44, through the DevKitC's "UART" connector
  (`CONFIG_ESP_CONSOLE_UART_DEFAULT`, no secondary console). The "USB" connector reaches 19/20 and
  today carries only the USB-Serial-JTAG controller, which the firmware does not use. HID therefore
  costs no pin and takes nothing from the console or from flashing.
* **The emulator.** esp-emu 0.44.0 models no USB OTG device, so the enumeration and the reports on a
  real bus can only be checked at HIL.

**Decision.**
1. **USB-HID is the third V2 family and opens now.** It is a boot-protocol keyboard on the native USB
   port (GPIO 19/20, the DevKitC's "USB" connector). The console stays on UART0. Flashing and the
   monitor are unchanged. While HID is armed, the USB-Serial-JTAG controller is off the PHY (no JTAG
   over that port), and it is not restored before the next reset. That is acceptable, because the
   firmware never uses it.
2. **The stack: `espressif/esp_tinyusb` over TinyUSB, from the component registry.** Both are
   permissive (Apache-2.0 and MIT), so ADR-0025 decision 4 is satisfied without a GPL fallback. The
   version is pinned in `dependencies.lock` by the task that adds it (AKN-1204), and the licences
   are recorded in PLATFORM.md.
   * **One interface: a HID keyboard.** It uses the boot-protocol 8-byte report (modifiers, a
     reserved byte, six keys). There is no mouse, consumer-control, mass-storage, CDC or vendor
     interface: nothing that could carry data back from the host or present a drive.
   * **Honest descriptors.** The descriptors carry Espressif's VID (0x303A) with the PID the stack
     assigns to a TinyUSB HID device, and "AKN ONE" as the manufacturer and product strings.
     Another vendor's VID/PID or product name (posing as a known keyboard) is never used: that would
     be the covert operation §3 excludes.
3. **Armed only from its app; nothing at boot or on a plug.** The USB stack is installed only when
   the user arms HID in the HID app, and uninstalled when the app leaves the armed state. This is
   the lazy bring-up of ADR-0028. Nothing in a boot path, a settings path or a plug event can install
   it, and enumeration by a host never starts typing.
   * **Order of a run:** arm, the host enumerates, the user confirms the run, the script types, the
     device disarms.
   * **No capability bit**, for the reasons ADR-0030 gave for the onboard radios. The app is always
     listed, and a stack that fails to come up shows as an in-app status.
4. **The output policy: fixed constants in a pure `hid_policy`, not settings** (like
   `subghz_txpolicy.c`). The values are:

   | Limit | Value |
   | --- | --- |
   | Script size | 4 096 bytes, 256 lines at most |
   | Keystrokes per run | 2 048 at most |
   | One `DELAY` | 10 000 ms at most |
   | Whole run, delays included | 120 s at most |
   | Typing rate | one report every 10 ms at most (≤ 50 keys/s) |

   Further rules:
   * **One run per confirmation**, with no repeat, loop or scheduled start (guardrail 4).
   * **The confirmation screen** names the script, its line and keystroke counts, the estimated
     duration and the keyboard layout. It also states "Only on a computer you own" (guardrail 2).
   * **While running,** the screen shows the line in progress and the status LED is on: the run is
     visible, never covert.
   * **Aborting.** Any key aborts within one report period, and so does a host unplug or suspend. An
     abort sends an all-keys-up report first, so no key is left held on the host.
   * **Refusals.** A script over any limit is refused before arming, with the reason. Each refusal is
     logged (`hid: run refused: <reason>`).
5. **Our own script format, `akn-hid v1`.**
   * **The format.** Plain text starting `# akn-hid v1`, with the commands `TEXT <rest of line>`,
     `ENTER`, `TAB`, `KEY <combo>` (for example `KEY CTRL+ALT+T`), `DELAY <ms>` and `#` comments.
     `TEXT` takes printable ASCII typed through a US layout table, and anything else is a parse error
     with a line number. Other layouts wait for a revisit.
   * **No compatibility with an existing payload language.** That is deliberate: no third-party
     payload collection runs here unread.
   * **The user's own scripts only.** Scripts are read from the user's card, `/akn/scripts/*.txt`
     (amended by AKN-1206: the storage model has no subdirectories, so `scripts` is a fifth
     storage directory beside `captures`, `logs`, `apps` and `config`).
     The firmware bundles none and fetches none over a network (§3: no bundled third-party
     payloads).
   * **The parser, the key map and the runner are pure** (`components/akn_hid`) and host-tested.
     The key map is derived from the USB HID Usage Tables (keyboard page 0x07).
6. **Logging: what ran, never what was typed.**
   * **Console.** The console carries counts, durations, a script hash and the outcome
     (`hid: run done keys=N ms=M`, `hid: run aborted line=N (key)`), never the typed text, because
     a script may hold the user's own secrets.
   * **Card.** A run can be recorded on the card as `logs/hid_NNNN.txt`: the script's file name,
     size, FNV-1a hash, counts and outcome, without its content. It is written and read back like
     the LF and Wi-Fi records (guardrail 5).
7. **Emulator-verified, physical at HIL.**
   * **The transport seam.** `akn_usb_transport` is the only code that calls the USB stack. A
     test-only fake models a host that enumerates, receives the reports, decodes them through its own
     US table, and can unplug or suspend. It logs `emu-usb:` lines with a count and a hash of what it
     received, never the text.
   * **A test image of its own.** It follows ADR-0032, with its contract written by AKN-1204:
     `akn_usb_transport` and `akn_storage_medium` substituted by name, and the other images'
     contracts kept closed.
   * **The production image.** It links the real stack and must still boot with at least
     200 000 bytes of internal RAM free. The armed state's real memory is UNVERIFIED in the emulator
     and is measured on silicon.
   * **HIL work.** Enumeration on our own Linux, macOS and Windows machines, typing accuracy, abort
     latency and the absence of typing at boot or on a plug are the V1 checklist
     (`docs/archive/legacy-bringup/v1-hid.md`).
8. **A CI guard, `check_hid_policy.py`.** It checks that:
   * the USB stack is called only in `akn_usb_transport`, and that transport only from
     `akn_hid`'s owner;
   * no interface other than the keyboard appears, and no third-party VID is used;
   * nothing on a boot or event path reaches the install;
   * the policy constants match this ADR.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Ducky Script compatibility | It would make third-party payload collections run unread; our format is small, host-testable and ours (decision 5) |
| A composite device (HID + mass storage or CDC) | A drive or a data channel to the host goes beyond "type a script" and is how covert exfiltration tools are built (§3) |
| A mouse or consumer-control interface | Nothing needs it yet; each interface is more surface. A revisit, not a default |
| Bluetooth HID (BLE keyboard) | It types over the air into whatever host pairs. That is harder to see and to consent to than a cable, and it turns the receive-only BLE family (ADR-0027) into a transmitter |
| Typing on plug-in or at boot ("autorun") | Covert by design; decision 3 forbids it |
| Bundled example payloads | §3 (no bundled third-party payloads); test scripts live only in the test image's seed |
| Moving the console to the native USB port | It would make HID and the console fight over one connector; UART0 stays the console |
| Our own USB device stack | Thousands of lines of protocol for no gain over a permissive, maintained stack |

**Consequences.**
* ROADMAP gains "V2 — USB-HID (own, consenting machines)", and V1 gains exit 16 when the checklist
  is written (AKN-1208).
* TASKS opens AKN-1201 … AKN-1208. The pure cores come first.
* SECURITY_SCOPE §4 gains guardrail 8 (USB-HID output), which states decisions 3, 4 and 6. The §2
  row already admits the family.
* `dependencies.lock` gains `esp_tinyusb` and `tinyusb` with AKN-1204, not here.
* No code behaviour changes in this ADR's own change set.

**Revisit trigger:**
* A request for a layout other than US.
* esp-emu gaining a USB OTG model, which would let the real stack run in the emulator.
* A request for a mouse or another interface.
* A finding at HIL that 10 ms per report is too fast for a host.

**Addendum (AKN-1206): where the app sits, and what the emulator cannot reach.**
* **Its own launcher category.** The app is "HID Keyboard" in a category of its own, "USB". It is
  registered right after Hello, so the category sorts between Examples and Lab. It has no
  capability gate, so unlike the LF row it is never dimmed, and every key path through its row
  shifts. This place shifts the fewest existing ones:
  * walks that go up from the launcher's bottom never cross it;
  * five scenes that go down from the top past Hello take one more press;
  * the later rows' logged numbers move up by two (a header and a row).

  In the Lab category, the same row would have changed about twenty scenes' key schedules.
* **The production image in esp-emu.** The emulator has no card, so no script can be loaded and
  arming is refused before the stack is installed (`v12-hid-prod`). The real install, enumeration
  and typing are V1 HIL checks. What production does show in the emulator is the boot and the
  app with the stack and the service linked: `int_min` 207 540 at boot and 205 832 in the app,
  against the 200 000 floor.
* **No heap allocation in the app.** Its refresh tick is a static FreeRTOS timer, created once,
  and its buffers are static, with the 4 KB file copy, the script list and its rows in PSRAM. Opening it therefore allocates
  nothing, and the USB image's `int_min` stays the medium's transient (the limitation in
  ADR-0035's addendum). An `esp_timer` (36 B of heap) first made `int_min` fall 36 B below the
  transient on the next card read.

## ADR-0037 — The USB test image: a fake host and the card, two substitutions; the real stack is in every image

**Status:** accepted (2026-12-05), during AKN-1204. ADR-0036 §7 left the USB test image's
contract to the transport task.

**Context.**
* **No USB model.** esp-emu 0.44.0 has no USB OTG model, so the HID service and app cannot run
  against the real stack in the emulator.
* **The image pattern.** Every family so far has run on a test image of its own, with a
  substitution contract enforced by name (ADR-0023, ADR-0032, ADR-0033, ADR-0035).
* **What is new.** The real transport brings a registry component of its own, `esp_tinyusb`.
  `check_emu_image.py` requires the component set and the resolved sdkconfig to be identical to
  production's, so a fake that drops the stack would fail the comparison.

**Decision.**
1. **Two substitutions, by name:**
   * `akn_usb_transport`, from `test/emu/usb_image/components/`. This is a fake host. It
     configures the device 300 ms after install, or never, unplugs or suspends after a set number
     of reports, or fails the install. It is steered by the pokes `emu_usb_scene` and
     `emu_usb_after`.
   * `akn_storage_medium`, from the storage image's directory, the same fake card the radio and
     LF images use.

   The partition table is production's plus the `emufat` row.
2. **The fake declares the stack and uses none of it.** Its `idf_component.yml` pins
   `espressif/esp_tinyusb` `==3.0.1`, exactly as the real transport does. The test image therefore
   builds the same components and resolves the same sdkconfig, and `check_emu_image.py --image usb`
   compares everything but the two names.
   * **The cost.** The other three test images build the real transport and its stack too, and
     each image's `dependencies.lock` gains the component.
3. **What the fake host proves.**
   * **Decoding.** It decodes each press report through a US table of its own, written
     independently of `akn_hid`'s key map, into a stream: printable characters, `\n` for Enter,
     `\t` for Tab, and 0x01/modifiers/usage for anything else.
   * **Logging.** At uninstall it logs the stream's FNV-1a hash, the report and keystroke counts,
     and whether the last report released every key. It never logs the stream itself.
   * **End to end.** A scene therefore checks the run against the script's expected hash, and that
     the run ends with the keys up (AKN-1206).
4. **Memory on this image is the fake's.** Production must still boot with ≥ 200 000 bytes of
   internal RAM free once the stack is linked (AKN-1205). The armed state's real memory is a
   silicon measurement (ADR-0036 §7).

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Put the fake in the storage, radio or LF image | Their contracts are closed by name; a family image keeps each allowlist small |
| A fake without the stack's dependency | The component sets and sdkconfigs would differ from production, and the image check would need an exception for a managed component, which is a wider hole than declaring an unused dependency |
| Install the real stack in the emulator | esp-emu has no USB OTG peripheral; whether the install fails cleanly there is measured on the production image (AKN-1206), not relied on |

**Consequences.**
* `test/emu/usb_image` gets a build option (`scripts/build.sh --emu-usb`), two CI jobs
  (`emu-usb-image`, `esp-emulator-usb`) and the `test/emu/usb/*.toml` scenes.
* The root `dependencies.lock` and every image's lock gain `espressif/esp_tinyusb` 3.0.1.
* `sdkconfig.defaults` sets `CONFIG_TINYUSB_HID_COUNT=1` and the stack's log level to 0.

**Revisit trigger:** esp-emu gaining a USB OTG model, or a second USB interface (ADR-0036's
revisit).


## ADR-0038 — Power management, first part: an idle policy for the backlight, a hold for visible work, light sleep evaluated in the emulator, the battery deferred to the V1 parts

**Status:** accepted (2026-12-05), AKN-1300. The three V2 feature families are complete
(ADR-0027, ADR-0034, ADR-0036). ROADMAP's V2 candidate scope lists power management first: backlight
dimming, light sleep between inputs, and a battery SoC with a runtime estimate. The owner delegated
product decisions. This ADR takes what can be built and verified now and defers what cannot.

**Context.**
* **The backlight.** The panel's backlight is the largest steady load the firmware controls:
  60–100 mA at full brightness (HARDWARE §3.1). It is already a PWM channel
  (`akn_display_set_backlight`) with a brightness setting.
* **No battery yet.** The DevKit has no cell, charger or gauge. HARDWARE.md names a "TP4056-class
  charger + gauge" for V1, but no part is chosen. A driver for an unchosen part would be guesswork.
* **No measurable sleep.** ESP-IDF's automatic light sleep (`CONFIG_PM_ENABLE`, DFS and tickless
  idle) changes timing everywhere: input, RMT, LEDC, the radios, USB. esp-emu may or may not
  model it, and it has no current to measure. ADR-0010 forbids a simulator conditional, so
  whatever the firmware does, the emulator runs too.
* **The key that wakes the screen.** On a dark screen, a key the user presses to see it must not
  also act on whatever is under it. That matters most on a confirmation dialog (SECURITY_SCOPE
  §4.2, ADR-0036's confirmation).
* **The scenes.** The longest gap between two key presses in today's emulator scenes is 52 s
  (`v05-soak`).

**Decision.**
1. **The idle policy is a pure core: `components/akn_power`, `power_idle`, host-tested.** It has
   three states:
   * **ACTIVE:** the brightness setting.
   * **DIM:** 20 % (or the setting, if lower).
   * **OFF:** backlight 0.

   Every key event resets the idle timer. The policy states the backlight level, and nothing
   else.
2. **One new setting, "Screen off", in place of two timeouts.** The choices are Off, 1, 2, 5 and
   10 min, with 2 min the default. The screen dims at half the time, so 60 s by default. That is
   longer than any gap in the scenes, and a dimmed screen still acts on keys normally.
3. **Only a dark screen swallows the waking key.** A key pressed while OFF wakes the screen and is
   consumed: it never reaches the UI (`power: wake (key consumed)`). A key while DIM wakes the
   screen and is delivered as usual, since the screen was visible. The UI gets a key filter that
   the composition root installs, so akn_ui does not depend on akn_power.
4. **Visible work holds the screen on.** While an app's worker runs, the policy is held ACTIVE:
   * a HID run, which must be visible (ADR-0036 §4);
   * an LF read;
   * a Wi-Fi/BLE scan;
   * a save, a capture or a transmit.

   The hold is counted and released when the worker returns. The composition root wires it, so
   akn_app does not call akn_power.
5. **Light sleep is evaluated, not assumed.** A task enables automatic light sleep with DFS and
   tickless idle in the one firmware, then runs every emulator scene and soak:
   * if every gate holds, it stays, with the radios and USB holding their PM locks while active;
   * if any timing gate breaks, it stays off, and an addendum records the evidence and defers it
     to the V1 current measurements.

   Either way, sleep current is a V1 measurement.
6. **The battery is deferred to the V1 parts task.** The gauge or ADC divider, the cell and the
   charger are chosen with the PCB (ROADMAP "V1 hardware"). The SoC and runtime estimate, its
   status-bar glyph and its capability come then, against a real part, as their own tasks.
7. **Logging.** The log carries `power: dim`, `power: off`, `power: wake (key consumed)`,
   `power: wake`, `power: hold n=<k>` and `power: release n=<k>`. Memory is gated as everywhere:
   the floor is not lowered.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Two settings (dim after, off after) | More menu for little gain; one choice with dim at half keeps the Settings app small |
| Swallowing the waking key also when dimmed | The screen is visible when dimmed; eating a key there surprises the user and breaks scenes whose gaps exceed the dim time |
| Delivering the waking key when the screen is off | A key the user cannot see the effect of could confirm a dialog (a transmit, a HID run) |
| A battery driver for an assumed part now | Guesswork against the "measure the real load profile" rule (ROADMAP sequencing note 5) |
| Deep sleep on idle | It is a reboot: it loses the running app and needs a wake source design (V1 PCB) |
| A simulator-only setting to keep the emulator awake | ADR-0010: no simulator conditionals |

**Consequences.**
* ROADMAP gains "V2 — power management, part 1", and V1 gains exit 17 when the checklist is
  written.
* TASKS opens AKN-1301 … AKN-1305.
* `akn_settings` gains a fifth setting. The Settings app's rows change in their scenes. The
  `settings: loaded` line was kept as it was: the new setting is logged by the power service
  (AKN-1302).
* No code behaviour changes in this ADR's own change set.

**Revisit trigger:**
* The V1 parts task choosing the battery parts.
* Light sleep's evaluation outcome (an addendum here).
* A user report that 20 % dim is too dark or too bright.

**Addendum (AKN-1304): automatic light sleep is left off.**
* **What was tried.** `CONFIG_PM_ENABLE` with FreeRTOS tickless idle, and `esp_pm_configure` at
  boot (80–240 MHz DFS, `light_sleep_enable`), in the one firmware.
* **What it costs in internal RAM.** The production boot's `int_min` was 207 508 B before:
  * ESP-IDF's defaults for the S3, which power the CPU down in light sleep and keep its cache tags,
    allocate their retention buffers: 189 700 B, 17 808 B lower and below the floor;
  * with those two retentions off (the CPU and tags stay powered while asleep): 203 332 B, 4 176 B
    lower, which is the sleep code ESP-IDF places in IRAM.
* **Why it stays off.** The storage test image already had the thinnest margin (201 000 B,
  AKN-1206). With light sleep it boots at 196 792 B, below the floor. The floor is not lowered,
  and a test image is gated like production. The memory gate failed first, so the timing gates
  (key repeat, IR, LF, Sub-GHz) were not reached.
* **A second finding.** ESP-IDF's sleep configuration also enables GPIO isolation in sleep by
  default (`CONFIG_PM_SLP_DISABLE_GPIO`). That would float the outputs (the backlight, chip
  selects, the status LED) during a sleep. Any later attempt must hold those pins.
* **The decision.** The configuration was not committed. The idle policy of part 1 stays and
  needs no sleep. Automatic light sleep is revisited at V1, with the PCB's real RAM budget and its
  current measurements: 4 KB more internal headroom, or a smaller storage test image, would allow
  it.

## ADR-0039 — Host tools for the card's files: one stdlib-only Python package, read-only, held to the firmware by its own written files

**Status:** accepted (2026-12-06), AKN-1400. ROADMAP's V2 candidate scope lists "capture file
format tooling on the host". With the three feature families and power part 1 done, this is the
remaining candidate that needs no hardware. The owner delegated product decisions.

**Context.**
* **What the firmware writes.** Text files on the user's card:
  * IR captures (`captures/ir_NNNN.ir`, docs/ir-format.md);
  * Sub-GHz captures (`captures/rf_NNNN.rf`, docs/subghz-format.md);
  * NFC dumps (`captures/nfc_NNNN.nfc`, docs/nfc-format.md);
  * the Wi-Fi/BLE survey (`logs/wifi_NNNN.txt`), the LF read (`logs/lf_NNNN.txt`) and the HID run
    record (`logs/hid_NNNN.txt`);
  * the user's own HID scripts (`/akn/scripts/*.txt`, docs/hid-format.md).

  Each format is documented, and each firmware parser or writer is host-tested.
* **What is missing.** Nothing reads them on a PC except a text editor: there is no check that a
  file is valid before it goes on the card, and no export to a spreadsheet or JSON.
* **The risk.** A second implementation of each format can drift from the firmware's.

**Decision.**
1. **One package, `tools/akncard`.** Python 3.11 or later, standard library only, the same rule
   as `scripts/`. Invoked as `python3 -m akncard` from `tools/`:
   * `check FILE…` (exit 1 on any invalid file);
   * `show FILE`;
   * `export --json FILE…`.

   The format is recognised by its header line, never by the file name.
2. **Read-only and local.** The tool parses and reports. It never transmits, never writes to a
   device or a card, opens no network connection, and bundles no codes, keys or third-party data
   (SECURITY_SCOPE §3: no bundled databases). The files it reads are the user's own.
3. **The same grammar as the firmware.** Each parser follows its format document and the
   firmware's own parser rules: strict where the firmware is strict (the rf and nfc files), and
   tolerant where the firmware is tolerant (the ir file's unknown keys and comments). Its errors
   name the line.
4. **Held to the firmware by the firmware's own output.** A host-built C program writes one file of
   each kind with the firmware's own pure writers: `lf_log`, `wifi_log`, `hid_record`, the ir and
   rf writers and the NFC dump writer. A CTest runs `akncard check` on them. If a writer changes
   its format without the tool following, the host tests fail.
5. **Documentation.** `docs/host-tools.md`, with a row in docs/DEVELOPMENT.md.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Bind the firmware's C parsers into Python (ctypes or a CPython extension) | A compiler on every user's PC, and the tool would only ever agree with itself; an independent reader held to the firmware's output catches more |
| A GUI | More code than the formats deserve; JSON and the shell compose with any viewer |
| Writing files back to the card, or converting to other tools' formats | Conversion into other tools' capture formats is how a code library starts (§3); the card is the device's |
| Third-party packages (for example `click`, `pydantic`) | The repository's scripts are stdlib-only; one `python3` is all a user needs |

**Consequences.**
* ROADMAP gains "V2 — host tools for the card's files".
* TASKS opens AKN-1401 … AKN-1404.
* The CI host job runs the tool's unit tests through the existing `scripts/test_*.py` discovery,
  and the fixture check through CTest.

**Revisit trigger:**
* A new card format, which comes with its parser in the same task.
* A request for a format the firmware does not write.

## ADR-0040 — USB firmware update: dual-OTA flash, an image verified before it boots, staged over an armed MSC volume; the fourth V2 family

**Status:** accepted (2026-12-10), AKN-1500. ADR-0025's V2 candidate scope lists "OTA/USB firmware
update". With the three feature families, power part 1 and the host tools done, and the battery
parked at the V1 parts (ADR-0038 §6), this is the remaining candidate that advances the product and
needs no new hardware to verify in software and the emulator. The owner delegated product decisions.
This ADR extends ADR-0025, ADR-0028, ADR-0036 and ADR-0037 and reverses none of them.

**Context.**
* **What is missing.** The device can only be updated by a wired flash from a developer's PC
  (`idf.py flash`). There is no path for the owner to update it from a released image, and no
  in-field way to recover from a bad image.
* **The flash today.** `partitions.csv` (AKN-0001) is a single `factory` app of 4 MB on a 16 MB
  part; its own comment says "OTA and storage slots are added by later milestones". There is no
  `otadata`, so the bootloader cannot choose between images and cannot roll back.
* **The USB port.** ADR-0036 brought up `espressif/esp_tinyusb` over TinyUSB on the native USB port
  (GPIO 19/20), armed only from an app, and left the console on UART0. That stack and the
  `akn_usb_transport` seam are reused here.
* **The emulator.** esp-emu models no USB OTG device (ADR-0036), so enumeration and the MSC transfer
  on a real bus are HIL-only. The OTA apply/verify/rollback logic runs against emulated flash, and
  the pure core is host-tested — the same software/emulator-first, physical-at-HIL split as every V2
  family (ADR-0017/0018).
* **Scope.** Updating one's own device from one's own image is product maintenance
  (SECURITY_SCOPE §2, the self-test/diagnostics family); §3's offensive exclusions do not touch it.
  The image is the owner's, the action is armed and confirmed, nothing is sent anywhere.

**Decision.**
1. **USB firmware update is the fourth V2 family and opens now. Wi-Fi OTA is deferred.** The owner
   stages a firmware image over USB; the device verifies it, shows what it is, and applies it only on
   an explicit confirmation. Wi-Fi OTA stays out: the Wi-Fi family is receive-first (ADR-0027, no
   station association), and connecting out to fetch an image is a separate scope decision for a
   later milestone, not this one.
2. **Dual-OTA flash layout.** `partitions.csv` becomes `nvs` (24 K) + `phy_init` (4 K) +
   `otadata` (8 K) + `ota_0` (4 M) + `ota_1` (4 M) + `fwstage` (a 4 M FAT volume for the staged
   image), ≈ 12 MB of the 16 MB part. The bootloader selects the app through `otadata`; a freshly
   applied image boots **pending** and must self-confirm (`esp_ota_mark_app_valid_cancel_rollback`)
   or the bootloader rolls back to the previous slot on the next reset. Anti-rollback is on: an image
   whose secure version is older than the running one is refused. The `factory` slot is dropped;
   every emulator image's partition table follows, since they are all built from the production table
   (ADR-0037).
3. **A pure core, `akn_fwupdate`, host-tested, no ESP-IDF header.** It parses the image's
   `esp_app_desc` (magic, project name, app and IDF version, the 32-byte SHA-256), checks the image
   fits the inactive slot, enforces anti-rollback, and runs the update state machine: `IDLE →
   RECEIVING → VERIFYING → READY → APPLYING → PENDING_VERIFY → CONFIRMED | ROLLED_BACK`. Every
   transition, every rejection (bad magic, wrong chip/project, short image, oversize image, older
   version, SHA-256 mismatch) is a host test. The ESP-IDF adapter (`esp_ota_*`,
   `esp_app_get_description`) sits behind the seam.
4. **Staged over an armed MSC volume; nothing at boot or on a plug.** Like HID (ADR-0028/0036), the
   USB stack is installed only when the owner arms the Firmware Update app and uninstalled when the
   app leaves the armed state. Armed, the device presents **one** USB MSC interface backed by the
   `fwstage` FAT volume; the owner copies `firmware.bin` onto it from any OS with no host driver and
   no third-party tool. The device reads the staged file back, verifies it (decision 3), shows its
   project name, version, size and SHA-256, and applies it to the inactive slot **only** after the
   owner confirms in the app. Honest descriptors (Espressif VID 0x303A, "AKN ONE" strings), as
   ADR-0036 fixed.
5. **An emulator test image and a HIL checklist.** A `fwupdate` test image (ADR-0037's pattern,
   `scripts/check_emu_image.py --image fwupdate`) substitutes a fake host that writes the staged
   image into `fwstage` and keeps the dual-OTA layout in emulated flash. A scenario stages a good
   image → verify → apply → reset → the new slot self-confirms; a second stages a bad image (SHA-256
   mismatch, then an older version) and the device refuses it and stays on the running slot. Real USB
   enumeration, the MSC transfer on a real bus, real flash-write timing and a real power-loss during
   apply are a V1 HIL step (`docs/archive/legacy-bringup/v1-fwupdate.md`), marked UNVERIFIED until then.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A custom USB vendor/bulk or CDC interface with a host sender | Talking to a vendor interface needs libusb/pyusb on the owner's PC (a third-party dependency the repo forbids, like ADR-0039); MSC is driverless on every OS and needs no host tool |
| Stream the image straight into an OTA slot over USB, no staging volume | A staging volume lets the device read the whole image back and verify it before a single OTA byte is written, and makes the owner's copy an ordinary file drop; direct streaming couples the transfer to the write and has no clean verify-before-apply point |
| Keep `factory` and add one OTA slot | OTA needs `otadata` and a second slot to roll back to; a single slot cannot recover from a bad image, which is the whole point of in-field update |
| Wi-Fi OTA now | The Wi-Fi family is receive-first (ADR-0027); outbound station association is a separate scope decision |
| Secure boot / signed images in this milestone | Secure boot is a physical, one-way fuse decision that belongs with the V1 hardware; this milestone verifies integrity (SHA-256), project/chip match and anti-rollback, and records signing as a revisit trigger |

**Consequences.**
* ROADMAP gains "V2 — USB firmware update".
* TASKS opens AKN-1500 … AKN-1507.
* The flash layout changes for every build and every emulator image; AKN-1501 lands it alone,
  before any update logic, with every image's check and every scene still green.
* A new capability bit is not added, for the reasons ADR-0030 gave: the app is always listed, and a
  stack that fails to come up shows as an in-app status.

**Revisit trigger:**
* Secure boot and signed images, when the V1 hardware fixes the fuse policy.
* Wi-Fi OTA, if and when outbound station association is accepted in its own ADR.
* A larger released image than 4 MB, which would resize the slots and the part budget.

## ADR-0041 — The OTA adapter: verify-then-write over a port, self-confirm at a running UI, the emulator apply moves to the fwupdate image

**Status:** accepted (2026-12-12), AKN-1503. Extends ADR-0040 and reverses none of it. The owner
delegated product decisions.

**Context.**
* AKN-1503 asks for the ESP-IDF adapter behind the pure core (`esp_ota_*`,
  `esp_app_get_description`, the self-confirm), and for an emulator run in which a staged good image
  applies, the device resets and the new slot self-confirms.
* Nothing in the firmware can start an apply yet: the owner's confirmation is the Firmware Update
  app's (AKN-1505), and the file reaches `fwstage` through the armed MSC volume (AKN-1504) or,
  in the emulator, the `fwupdate` test image's fake host (AKN-1506, ADR-0040 §5). A trigger
  added in AKN-1503 would be either a production backdoor (an apply with no owner confirmation)
  or the test image built two tasks early.
* `main/selftest_target.c` already called `esp_ota_get_running_partition()` for the Self-Test
  flash check (AKN-0707).
* The order "verify the whole file, then write a single OTA byte" (ADR-0040 §4) is the property
  that matters, and it can be proven on the host if the sequencing is pure.

**Decision.**
1. **Verify-then-write is pure and host-tested (`fw_apply`).** The staged file and the inactive slot
   are reached through a port (`fw_apply_port_t`). `fw_apply_check` reads the whole file and runs the
   verifier with no slot call; `fw_apply_write`, on the owner's confirmation, reads the file again,
   verifies it again while it streams it into the slot, and finishes and selects the slot only when
   the verdict is FW_OK and the size and SHA-256 are those the owner was shown. Any other outcome —
   a refusal in this pass, a file replaced or resized after the check, an I/O or slot failure —
   aborts the write; the running slot and the boot selection are untouched. A fake port in
   `test/host/test_fw_apply.c` proves each case, including "not a slot call for a refused image".
2. **One OTA adapter, and the image confirms itself once the UI runs.** `akn_fwupdate.c` is the
   L3 service and the only file that includes an esp_ota header (`scripts/check.sh`,
   `ota-adapter-only`); the Self-Test flash check reads the running slot through
   `akn_fwupdate_running_slot`. `akn_fwupdate_init` is called by the composition root after the
   UI task starts: a pending image that reaches it is confirmed
   (`esp_ota_mark_app_valid_cancel_rollback`), and one that panics or hangs before it is never
   confirmed, so the bootloader rolls it back on the next reset. The policy an image is checked
   against is the running image's: this chip, its project name, its secure version as the
   anti-rollback floor, and the inactive slot's size. The read-back buffer is one 4 KB sector,
   allocated only while a check or an apply runs.
3. **The emulator apply moves to AKN-1506.** AKN-1503's emulator acceptance (a good image
   applies, resets and self-confirms; a bad one is refused with the running slot untouched) is
   verified by the `fwupdate` test image's scenarios, where the fake host stages the file and the
   app (AKN-1505) confirms it — the path the owner uses. AKN-1503 shows instead: the ordering
   on the host (decision 1), the boot path on the production image in the emulator (`fwupdate: boot
   slot=ota_0 state=normal`, every existing scene still green), and the adapter's build.
4. **The internal floor pays for the adapter out of an app's tables.** Linking the OTA path costs
   about 880 B of internal RAM at boot on the test images:
   * about 800 B static: ESP-IDF's eFuse batch buffer, which anti-rollback's secure-version update
     pulls in; about 160 B of flash and eFuse code that must sit in IRAM; and the service's state;
   * about 80 B allocated at boot.

   The storage image's boot `diag: heap=` fell from 200 768 B to 199 888 B, below the 200 000 B
   floor (ADR-0031), which does not move. None of the ESP-IDF part can move.

   The IR app's browse list and its menu items (about 1.5 KB) move to PSRAM with
   `EXT_RAM_BSS_ATTR`, as `app_hid`'s tables did (ADR-0036 addendum). Against ADR-0031 §4's audit,
   they are data, not a stack:
   * the worker only writes names into them (`snprintf`), sorts them and reads their flags;
   * a file is read into `irapp_work`, which stays internal;
   * no DMA, ISR or flash-operation code touches them.

   The host UI port gains an `esp_attr.h` shim that defines the attribute as nothing.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A test-only trigger in AKN-1503 (a GDB-poked flag, a constructor task) that applies a staged file | Either a path to an unconfirmed apply in the production image, or a second, throw-away emulator harness ahead of the real one in AKN-1506 |
| Verify inside the adapter while writing, with no separate check pass | Bytes would reach the slot before the image is known good; ADR-0040 §4 wants a refusal before any OTA byte |
| Trust the check pass and skip the second verification | The staging volume is the owner's: the file can change between the check and the confirmation |
| Put the service's own state (`s_fw`, the mutex) in PSRAM | About 240 B: the floor would be met by about 100 B, and AKN-1504/1505 add more |
| Confirm the image as the first thing app_main does | An image whose display or UI fails to come up would be kept; the UI running is the least the owner needs to update again |

**Consequences.**
* TASKS: AKN-1503's emulator ACs read as verified by AKN-1506's scenarios; AKN-1506's AC 2
  names them.
* `main` requires `akn_fwupdate` instead of `app_update`.

**Revisit trigger:** a self-test richer than "the UI runs" as the confirmation criterion (for
example the Self-Test app's automated checks), if a V1 HIL run shows an image that reaches the UI
and is still not usable.

## ADR-0042 — The staging volume over USB: one MSC component, one owner of the volume at a time, 512-byte sectors

**Status:** accepted (2026-12-12), AKN-1504. Implements ADR-0040 §4 and reverses none of it. The
owner delegated product decisions.

**Context.**
* AKN-1504 asks for one USB MSC interface backed by the `fwstage` FAT volume, installed only when
  armed from the app and uninstalled on leave, with honest descriptors.
* ADR-0036 made `akn_usb_transport` the only user of the USB stack, with one boot-keyboard
  interface, and `scripts/check_hid_policy.py` enforces exactly that.
* esp_tinyusb 3.0.1 (the pinned stack) has an MSC storage layer over a wear-levelled partition. It
  maps the volume to one LUN, answers READ10/WRITE10, and moves the FAT mount between the host and
  the device. Two of its properties matter:
  * It refuses an endpoint buffer smaller than the wear-levelling sector. That buffer is TinyUSB's,
    static, internal and DMA-capable (`_mscd_epbuf`), and the IDF default sector is 4 KB.
  * Once MSC is compiled in, it defines TinyUSB's `tud_msc_*` callbacks itself. Its SCSI INQUIRY
    answer is fixed: "TinyUSB", "TEST MSC Storage".
* A FAT volume written by two parties at once is corrupted. The host and the device must never both
  have it mounted.
* The internal-RAM floor is 200 000 B (ADR-0031). The storage test image's boot heap was 200 864 B
  after AKN-1503.

**Decision.**
1. **A sibling component, `akn_usb_msc` (L1), owns the `fwstage` volume and its USB interface.**
   It sits beside the keyboard's `akn_usb_transport` rather than inside it. Each component
   declares one interface and is checked on its own, and the emulator images can substitute either
   one alone (the USB image fakes the keyboard; AKN-1506's `fwupdate` image will fake the
   volume's host). The volume has exactly one owner at a time:
   * **exported**: the stack is installed and the host owns the volume;
   * **mounted**: the stack is uninstalled and the device reads FAT at `/fwstage`;
   * **off**: neither.

   Moving between the two owners always passes through "the host has no medium". Mounting for the
   device first answers the host "medium not present", then leaves the bus. A volume with no FAT is
   formatted before its first export, so the host always sees a ready disk.
2. **Armed only by the app, through the firmware-update service.** `akn_fwupdate` is the only
   caller of `akn_usb_msc`:
   * `arm` exports the volume (if the stack does not come up, the machine stays IDLE and the error
     is returned for the app to show);
   * `check` mounts it for the device before reading `AKN_FWUPDATE_STAGED`
     (`/fwstage/firmware.bin`);
   * a refusal, a decline, an apply (either outcome) and a disarm close it.

   `akn_fwupdate_arm` may be called only from `apps/app_fwupdate` (AKN-1505). `main/` may call
   `akn_fwupdate_init` but nothing that reaches the volume. Nothing installs either USB component
   at boot or on a plug, and only one of them is installed at a time. A second install is refused
   by the stack and reported as AKN_ERR_BUSY.
3. **Honest descriptors.**
   * USB descriptors: Espressif's VID 0x303A; esp_tinyusb's MSC-only PID 0x4002 (different from the
     keyboard's 0x4004, so a host never sees one VID/PID with two interface sets); "AKN ONE"
     strings; no serial number; exactly one MSC interface and nothing else.
   * SCSI identity: the stack's fixed INQUIRY answer is replaced through the linker
     (`-Wl,--wrap=tud_msc_inquiry_cb`, the component's CMakeLists), so the host sees vendor "AKN"
     and product "AKN ONE stage".
4. **512-byte FAT and wear-levelling sectors, everywhere** (`CONFIG_FATFS_SECTOR_512`,
   `CONFIG_WL_SECTOR_SIZE_512`, safety mode). The reasons:
   * The host sees 512-byte blocks, which every OS mounts. A 4 KB-block USB disk is not reliably
     mounted by every host.
   * The MSC endpoint buffer is 512 B, not 4 KB. That buffer is static internal RAM from boot,
     armed or not, and 4 KB would have cost the floor 4 KB.
   * Every mounted FAT volume's window and every open file's buffer shrink from 4 KB to 512 B. SD
     cards have 512-byte sectors already.
   * Safety mode loses no data if power fails during a sector erase. The price is more flash
     operations per write.

   `CONFIG_TINYUSB_MSC_BUFSIZE` is 512, and the class's asynchronous worker task is off;
   `scripts/check_hid_policy.py` holds both.
5. **The floor.** On the storage image, compiling MSC in costs about 600 B of static internal RAM:
   the 512 B endpoint buffer plus the class's state. That left 256 B over the floor. The
   diagnostics app's row text (864 B) and the NFC view's copy of a read (about 900 B) move to PSRAM
   (`EXT_RAM_BSS_ATTR`, ADR-0041 §4's pattern). Both are formatted, copied and drawn only on the UI
   task; no DMA, ISR or flash-operation code touches them (ADR-0031 §4's audit). The storage image
   boots at 202 032 B. Production's DIRAM `.bss` falls by 912 B, because the FAT sector change
   outweighs MSC.
6. **The policy gate grows, in the same PR.** `scripts/check_hid_policy.py` now also checks:
   * the USB stack may be called only in the two components;
   * `akn_usb_msc_*` may be called only from `akn_fwupdate.c`;
   * `akn_fwupdate_arm` may be called only from the app, and `main/` may reach nothing that
     touches the volume;
   * the MSC component declares exactly one MSC interface, Espressif's VID and no serial number;
   * the sdkconfig enables MSC only with a 512 B buffer and no worker.

   Each rule has a unit test.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Keep 4 KB sectors and a 4 KB MSC buffer | 4 KB of static internal DMA RAM from boot, for a feature used minutes a year; it would have to be paid for by moving 4 KB of other state to PSRAM; and some hosts do not mount a 4 KB-block disk |
| Our own `tud_msc_*` callbacks over the raw partition | esp_tinyusb defines the same symbols once MSC is enabled, so two strong definitions would fight at link time; we would also re-implement the host/device mount hand-over the stack already has |
| Put MSC inside `akn_usb_transport` | One component with two interface sets: the keyboard's "exactly one HID interface" check gets a mode, and the emulator could no longer substitute the keyboard and the volume separately |
| Leave the stack's INQUIRY strings | The host would show a "TinyUSB TEST MSC Storage" disk: not ours, and not what the device is |
| Let the device and the host share the mounted volume | Two FAT writers corrupt it; esp_tinyusb's own model is one owner at a time |

**Consequences.**
* Every image's FAT and wear-levelling sector is 512 B. The storage test image's seeded volume is
  generated with it (`fatfs_create_spiflash_image` follows the sdkconfig).
* Every image's `dependencies.lock` gains the new manifest's hash.
* Writes to a wear-levelled flash volume cost more. In safety mode each 512-byte write erases a
  4 KB flash sector, so a volume write is about 4x slower in emulated time: the storage image's
  100 KB write test now renders 28 frames, not 7. `v02-remove-mid-write` pulls the "card" at 2 s
  instead of 1.5 s, so the write is under way when the pull comes (28 672 B in), and it runs 14 s.
  SD cards are not wear-levelled and are unaffected. On the device this cost falls on the
  firmware copy into `fwstage`; its real duration is a V1 measurement (revisit trigger).
* Real enumeration, the transfer on a real bus and the host's view of the volume are HIL-only
  (esp-emu has no USB OTG device, ADR-0036): AKN-1507's V1 checklist.

**Revisit trigger:**
* esp_tinyusb offering an INQUIRY hook (drop the `--wrap`).
* A larger staged image than the 4 MB volume.
* A V1 measurement showing the 512-byte safety-mode writes too slow for a 1.4 MB copy.

## ADR-0043 — The Firmware Update app: one worker job at a time, a stop between chunks, a confirm that names the image

**Status:** accepted (2026-12-12), AKN-1505. Builds on ADR-0040…0042 and reverses none of them.
The owner delegated product decisions.

**Context.**
* AKN-1505 asks for the app: arm, check the staged `firmware.bin`, show its identity, apply only
  after an explicit confirmation, show progress and the result, and tell the rollback story.
* A check reads the whole file twice over (about 1.4 MB, seconds), and an apply reads it twice and
  writes it once. Neither may run on the UI task.
* The app worker is joined within `CONFIG_AKN_APP_WORKER_JOIN_MS` (1 s) when the app stops, and
  is deleted past that. A worker deleted in the middle of `esp_ota_write` would leave the OTA
  handle open and the service lock held.
* The service held its lock through a check or an apply, so `akn_fwupdate_state()` blocked the UI
  task for seconds.
* The task asks for the app "under the line budget". No numeric budget is defined anywhere in the
  plan.

**Decision.**
1. **One app component, one file.** `apps/app_fwupdate/app_fwupdate.c` (about 460 lines), with one
   line in `main/app_registry.c`. It is filed under "USB" beside HID Keyboard. "Update firmware"
   sorts after "HID Keyboard", so no existing launcher row moves up. There is no capability gate:
   the USB port and the flash are onboard. In place of the undefined line budget, the app stays one
   file, smaller than the HID app (546 + 305 lines).
2. **The flow.** The rows are Running, Arm, Check and Apply. Each is one worker job, and only one
   job runs at a time:
   * **Arm** exports the volume, and its row follows the host ("waiting" or "connected").
   * **Check** shows a progress screen, then either "Verified" (project, version, size, the first 8
     bytes of the SHA-256) or "Refused: <verdict>. Nothing was written; still running <version>".
   * **Apply** works only on a verified image. Its confirm dialog names the project, version, size
     and the full SHA-256, and says "Only an image you trust". Cancel declines the image.
   * After a successful apply, a second dialog offers the restart. It says the device goes back to
     this firmware by itself if the new one does not start.
   * Opening the app after a rollback shows the story once. The Running row always tells it.
   * Leaving the app disarms or declines whatever is open.
3. **A stop between chunks.** `akn_fwupdate_check` and `akn_fwupdate_apply` take a
   `akn_fwupdate_stop_fn`, polled before each 4 KB read. The app passes
   `akn_app_worker_should_stop`.
   * A stop returns the new L1 code `AKN_ERR_CANCELLED`, added at the end of the enum so existing
     values are stable.
   * In an apply, the core then aborts the slot (ADR-0041's port contract), so the boot selection
     and the running slot stay as they were.
   * Leaving the app during a pass therefore ends within one chunk, well inside the join timeout.
4. **State without the lock.** The service keeps a copy of the machine's state, updated at each
   unlock, so `akn_fwupdate_state()` never blocks. `akn_fwupdate_progress()` reports the bytes
   of the current pass. Both are read on the UI task's 250 ms tick.
5. **Restart is the service's.** `akn_fwupdate_restart()` reboots only in PENDING_VERIFY. The app
   never calls `esp_restart` itself.
6. **Keys on the progress screen are swallowed.** A stray press does not stop a pass. Leaving the
   app (long-BACK) still stops it cleanly between chunks (§3).
7. **The USB test image's fake gains the HID class callbacks.** The app links esp_tinyusb into
   every image through `akn_usb_msc`, and tinyusb's HID class driver needs the three
   `tud_hid_*` callbacks, which the production transport defines.
   `test/emu/usb_image`'s fake transport now defines inert copies. esp-emu has no USB OTG device,
   so they never run. The image's substitution set is unchanged.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Run the check and apply on the UI task | Seconds of frozen UI; the power policy and the status bar stop |
| Let the join timeout delete a busy worker | An OTA handle left open and the service lock never released: the next arm hangs |
| A cancel key on the progress screen | A half-written slot is harmless (the boot selection only changes at the end), but a stray press costing a re-copy is worse than holding the screen; leaving the app still cancels |
| Show only a short hash in the confirm | The owner compares the full SHA-256 with the one their build printed; a prefix is what an attacker would grind |
| Restart automatically after apply | The owner may want to read the result first; the image is selected either way and boots at the next restart |

**Consequences.**
* `akn_err_t` gains `AKN_ERR_CANCELLED` ("Cancelled"). The exhaustive switches (`akn_err.c`,
  `uart_views.c`) and `test_err.c` cover it.
* The service API gains a parameter on `check` and `apply`, plus `running_version`,
  `host_connected`, `progress` and `restart`.
* Nothing here runs in the emulator yet. The app's scenarios are AKN-1506's fwupdate image, and
  real USB is AKN-1507's V1 checklist.
* **Scene schedules.**
  * Launcher rows after HID Keyboard move down one. Scenes that walk past the USB rows take one more
    press ("past Update firmware"); later presses and `end_ms` move by 120 ms.
  * The image grows now that the MSC path is linked, not garbage-collected. The bootloader's image
    check runs a few emulated ms longer, and the input task's first sample moves from 337 ms to
    340 ms. A press at 300 ms then got four samples, one short of the 20 ms debounce.
  * The 24 scenes whose first press was at 300 ms start 200 ms later. Every later `at_ms` and
    `end_ms` moves with it; each phase reboots, so phases shift alike.
  * A scene's first press now lands at least 160 ms after the first sample, instead of relying on a
    3 ms margin.

**Revisit trigger:**
* A plan-wide numeric line budget for apps.
* A V1 measurement showing a check or an apply so slow that a progress bar needs an estimate.
* A second app needing to cancel a long service call (generalise the stop callback).

## ADR-0044 — The firmware-update test image: the staging volume's fake host, a seed made from the image itself, resets the firmware does itself

**Status:** accepted (2026-12-12), AKN-1506. Implements ADR-0040 §5 and ADR-0041 §3, and reverses
neither. The owner delegated product decisions.

**Context.**
* AKN-1506 asks for a `fwupdate` test image (ADR-0037's pattern) with a fake host that stages an
  image into `fwstage` and the dual-OTA layout in emulated flash. Two scenarios are asked for:
  * stage → verify → apply → reset → self-confirm;
  * a rejected image (a SHA-256 mismatch, then an older version) refused.
* esp-emu models no USB OTG device (ADR-0036), so the real `akn_usb_msc` cannot run there.
* Production's secure version is 0 (`CONFIG_BOOTLOADER_APP_SECURE_VERSION=0`), and every test image
  must resolve production's sdkconfig exactly (`check_emu_image.py`).
* The harness's resets were its own (`control = reset`, a new esp-emu run per phase). An apply ends
  in a reset the firmware does itself (`esp_restart`), which restarts emulated time inside one run.

**Decision.**
1. **One substitution, production's partition table.** `test/emu/fwupdate_image` builds the
   repository's main, every app and every component. It replaces `akn_usb_msc` and nothing else,
   and uses production's `partitions.csv` row for row; `check_emu_image.py --image fwupdate` holds
   both. The fake keeps the real API and ownership:
   * an export mounts the volume as "the host" and puts the chosen file in place;
   * a device mount and a release behave as in production.
2. **A seed made from the image itself.** `stage.py` runs after the image's binary is built and
   writes three files into the `fwstage` FAT image, which is flashed with the rest:
   * `good.bin` is the binary itself.
   * `badhash.bin` is the binary with the last byte of its appended SHA-256 flipped. Every check
     passes until the hash.
   * `other.bin` is the first 64 KB with another project's name in the descriptor.

   At export, the host renames the file the GDB poke `emu_fw_file` picks to `firmware.bin`. It
   renames rather than copies: the 4 MB volume has no room for a second full copy, and a copy would
   only measure the emulator.
3. **"Older version" cannot be staged; "wrong project" is the second bad image.**
   * With a running secure version of 0, no image is older under anti-rollback. Raising it only in
     the test image would break the identical-sdkconfig contract, and the emulated eFuse would then
     carry it.
   * The refusal stays host-tested (`test_fw_image.c`, FW_REJ_OLDER_VERSION). The emulator shows the
     second refusal on a wrong-project image instead, which is refused at the descriptor.
4. **Resets the firmware does itself.**
   * A scenario may declare `soft_resets = N` with `reset_by_ms`. GDB counts boots by `now_ms`
     going back, and presses and pokes take a `boot` index.
   * Every boot before the last must reset by `reset_by_ms`; `end_ms` applies to the last boot.
   * esp-emu 1.5's GDB stub survives an in-process reset, which 0.44.0's did not.
   * The harness's unit tests cover the generated schedule.
5. **CI.** There are two jobs: `emu-fwupdate-image`, which builds the image, checks the lock and
   runs `check_emu_image`, and `esp-emulator-fwupdate`, which runs `test/emu/fwupdate/*.toml`. Two
   scenes of about 70 s need no shards.

**What the first run found.** The good image was refused as "image too large". On this target
`off_t` is a signed 32-bit type, so the adapter's `st.st_size > (off_t)UINT32_MAX` compared against
-1 and clamped every file to 4 GB. Every update on the device would have been refused. The host
tests could not see it: the port is ESP-only. `akn_fwupdate.c` now widens the size to an unsigned
64-bit value, and a refusal logs the file and slot sizes.

**Measurements (emulated, this image only).**
* For 1 418 848 B, the check takes about 2 s and the apply about 3.5 s. Emulated flash timing says
  nothing about real flash: UNVERIFIED, AKN-1507.
* The lowest internal `int_min` is 200 452 B, during the apply: the 4 KB read-back buffer and the
  FAT mount. It is above the 200 000 B floor by 452 B (revisit trigger).

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| A test-only secure version > 0 in the fwupdate image | Breaks the identical-sdkconfig contract every image is checked against; the emulated eFuse would carry it |
| Have the fake copy the file through the FAT at export | 1.4 MB of 512-byte safety-mode writes: minutes of emulated time measuring the emulator, and no room on the volume for a second copy |
| Model the reset as a harness phase (`control = reset`) | The reset is the firmware's own, after the owner's confirmation: driving it from outside would not test `akn_fwupdate_restart` |
| Stage a hand-made image | It would not boot; the self-confirm needs a real image of this project |

**Consequences.**
* `scripts/build.sh --emu-fwupdate` and `test_emu.sh --image fwupdate` are added; `test_emu.py`
  gains `soft_resets`, `reset_by_ms` and `boot`.
* AKN-1503's emulator acceptance (ADR-0041 §3) is met by `v15-fw-apply` and `v15-fw-refused`.
* The emulator cannot cover real enumeration, the transfer, flash timing or a power loss during the
  apply. These are AKN-1507's V1 checklist.

**Revisit trigger:**
* A production secure version above 0: stage an older image here.
* The apply's `int_min` margin under 512 B, or any later task adding to it.

## ADR-0045 — The breadboard kit: the owner's ST7789 panel and RC522 reader, as a board variant

**Status: SUPERSEDED for AKN ONE V1 (attack-oriented direction; see SECURITY_SCOPE.md).**

**Status:** accepted (2026-12-13), AKN-1600. It extends ADR-0001 (the DevKitC-1 target), ADR-0004
(the panel) and ADR-0020 (NFC), and reverses none of them. The owner chose to adapt the firmware to
the parts they have rather than buy the ILI9341 and the PN532.

**Context.**
* The owner's breadboard has an ESP32-S3-DevKitC-1 N16R8, the target board. Two parts differ from
  the V0 design:
  * the panel is a GMT130-V1.0: 1.3", 240×240, ST7789, SPI, and its CS is tied low on the module;
  * the NFC reader is an RC522 (NXP MFRC522) on SPI, not a PN532 on I²C.
* A panel without CS treats every byte on its bus as its own, so it cannot share SPI2 with the
  card. It needs SPI mode 3, because with no CS edge to frame a transfer, the clock idles high.
* The UI already takes its size from `akn_display_width()`, and the theme forbids the literal
  320/240 in apps (AKN-0103). The height stays 240, so only the width changes.
* akn_nfc's reader, writer and dump flows sit on four PN532 calls (poll, reselect, exchange,
  release), which is a natural seam.

**Decision.**
1. **A board variant, not a fork.** `AKN_BOARD_DEVKITC1_KIT` ("devkitc1-kit") is a second pin map
   in `components/akn_board`. `boards/devkitc1-kit/sdkconfig.defaults` selects it and the panel,
   and `scripts/build.sh --kit` builds it into `build/kit`. The default board, the production
   image and every emulator image are unchanged. No feature `#ifdef`: the board and the panel are
   Kconfig choices, like the orientation already is.
2. **The kit's pin map** (normative in HARDWARE §2.5):
   * Every V0 pin is kept.
   * The panel moves to its own **SPI3** bus: SCLK 10 (the old TFT_CS), MOSI 3, with DC 9, RST 14
     and BL 21, and no CS.
   * SPI2 (12/11/13) keeps the card (CS 8) and gains the RC522: CS 40, RST 41.
   * The kit has no module connector or ID EEPROMs, so both module slots are unwired (-1). That
     frees 40/41.
   * GPIO 3 is a strapping pin that matters only with a JTAG eFuse this project never burns.
3. **The panel is a Kconfig choice:** ILI9341 320×240 (default) or ST7789 240×240, through ESP-IDF's
   `esp_lcd`. The logical size comes from the choice. Inversion, mirroring and the RAM gap are
   Kconfig values, confirmed at bring-up.
4. **Every screen lays out from the width.** Screens that assumed 320 px derive from the content
   rectangle. A host test renders them at 240×240, and at 320 px nothing changes.
5. **An NFC frontend seam.** Below it are the unchanged PN532 driver and a new pure RC522 driver:
   ISO/IEC 14443-3 type A REQA, anticollision and select for cascade levels 1–3, CRC_A, and the NTAG
   READ, WRITE and GET_VERSION commands. Its transport is an SPI port on SPI2. Detection tries the
   PN532 first exactly as today, then the RC522 when the board wires it.
   * SECURITY_SCOPE holds. There is no MIFARE Classic authentication, no key handling, no UID
     change and no emulation. Classic and ISO-DEP are identified only, as on the PN532 path.
6. **The owner's build guide** is `docs/archive/legacy-bringup/kit/`, in Turkish because the owner reads Turkish.
   It covers every connection with its voltage, the diagrams, the build order with a check per step,
   flashing, troubleshooting and a blank checklist. It renders to a PDF with headless Chrome.
7. **What is verified.**
   * The kit image is build-verified in CI.
   * The narrow layout and the RC522 driver are host-tested.
   * esp-emu models an ILI9341 and a PN532 only, so the emulator never runs the kit image.
   * Everything on the kit's hardware is UNVERIFIED until the owner runs the guide's checklist.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Buy a 2.8" ILI9341 and a PN532 | The owner chose to use the parts they have |
| Share SPI2 with the CS-less panel | The panel would take the card's and the reader's bytes as pixels and commands |
| A 240×240 window onto a 320×240 frame buffer | A quarter of every screen would be off the glass |
| Choose the NFC chip at build time | Detection at run time keeps one image per board and the PN532 path unchanged |
| A second firmware tree for the kit | One firmware, board variants (ADR-0025) |

**Consequences.** The kit cannot take a CC1101 or an ID-EEPROM module until the owner wires a
module connector; that is a later pin-map revision. The default board's documents and checklists
stand as they are. The kit's own checklist is the guide's.

**Revisit trigger:**
* The owner's bring-up finds a panel or reader default wrong: fix the Kconfig default and record it.
* A module is added to the kit: give it pins in a revised kit map.

## ADR-0046 — Kit route B on a wide ESP32 board: nothing on J3, RC522 and IR left out

**Status.** Accepted (2026-12-15, AKN-1610).

**Context.** The owner's ESP32-S3 N16R8 board has its headers 1.0 inch apart, not the 0.9 inch
that the kit guides assumed. On one breadboard only one header keeps a free hole beside it. Route
B is meant to build the core device on the 830-point board alone.

**Decision.**
1. **Placement.** J1 goes in row i with its free holes in j. J3 goes in row a, with no free hole,
   and nothing in route B is wired to it.
2. **Core device.** Its pins are all on J1, except two that are on J3:
   * The display's BLK (GPIO21) goes to the 3V3 rail instead, so the backlight is always on.
     The firmware still drives GPIO21, which reaches nothing.
   * The bottom − rail took its GND from a J3 pin. It now takes it from the top − rail over a
     long jumper.
3. **RC522 and IR are left out of route B.** Their GPIOs (40, 41, 47, 48) are all on J3.
4. **The pin map does not change.** J1 has one spare GPIO (46, a strapping pin), and the five
   J3 signals do not fit into it. A remap would also break route A and wiring.pdf.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Route A instead | The 400-point board has the same geometry, so it shows the same problem |
| Wires laid under the ESP32 before pressing it in | Fragile, and hard for a first build |
| J3 hanging past the board's edge, reached with female leads | Needs the board raised; left for later |
| Remap the J3 signals to J1 | Not enough free J1 GPIOs |

**Consequences.** Route B builds a working core device plus LED, buzzer and SD. NFC and IR need
another layout, such as two boards with the ESP32 spanning the gap.

**Revisit trigger:** the owner wants NFC or IR on the wide board.


## ADR-0047 — Kit route B as the owner built it: wires under the ESP32, active buzzer, direct IR LED

**Status.** Accepted (2026-12-15, AKN-1611). Amends ADR-0046 items 1 and 3.

**Context.** The owner started route B and sent photos. Their ESP32 stands on its header
spacers, which leaves about 2.5 mm under the board. Their display header is in i19…i25, not
f20…f26. Their buzzer is an active type, and solid wire is now on hand.

**Decision.**
1. **J3 by wires under the board.** Before the ESP32 goes in, four flat solid wires are laid
   under it, one per row (e, d, c, b), from the columns of GPIO41, 40, 48 and 47 out to columns
   38, 37, 36 and 35. The wires never cross. GPIO21 stays unwired; BLK stays on 3V3.
2. **NFC and IR come back into route B.** RC522 and the IR receiver module sit on the table.
3. **Everything else goes on the 830-point board.** The small board is dropped.
   * The SPI2 junction is in columns 36–38.
   * The LED is in columns 34–35, with its 330 Ω on the GND side.
   * The buzzer straddles the channel at column 31.
   * SD takes 5V straight from the ESP32's 5V hole, so the board has no 5V rail.
4. **Active buzzer on the pin, no resistor.** The firmware's PWM tones come out rough on an
   active buzzer, but clicks and alerts are audible. Route A's passive buzzer is unchanged.
5. **IR LED driven from the pin through 100 Ω** (≈ 20 mA), with no BC337. The logic is the same
   (pin high = LED on), so the firmware does not change. Range is about 1–3 m.
6. **The layout follows the owner's.** The display is at i19…i25. OK and BACK sit in the left
   corners, so the buttons fill columns 1–10. Their legs are two rows apart (OK i/g, BACK d/b),
   which keeps rows j and a open for their wires and LEFT's. (AKN-1611 first had OK in j/g and
   BACK in d/a, which put wires under button bodies; AKN-1612 fixed it.)

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Two boards with the ESP32 across the gap | Needs a full rebuild; the under-board wires reuse the owner's layout |
| BC337 driver for the IR LED | Its parts do not fit in columns 31–38 next to the buzzer and junction |
| Firmware mode for the active buzzer | Firmware scope; the tone drive already sounds |

**Consequences.** Every kit peripheral works on the wide board. Fitting or rerouting a front-row
wire means taking the ESP32 out. wiring.pdf §4.10 shows the two circuit differences.

**Revisit trigger:** the owner reports that a front-row wire does not fit under the board, or that
the IR range is too short.


## ADR-0048 — The cyberdeck direction: active-on-our-own-devices, and Faz 0 (launcher & identity)

**Status: SUPERSEDED for AKN ONE V1 (attack-oriented direction; see SECURITY_SCOPE.md).**

**Status:** accepted (2026-12-16), AKN-1700. It extends ADR-0025 (receive-first radios),
ADR-0009/ADR-0016 (the static registry and the launcher) and ADR-0021 (capability gating), and
reverses none of them. Faz 0 changes presentation only. The three capability phases (1–3) each need
their own ADR before any code lands; this ADR records the direction and the guardrail, not their
design.

**Context.**
* The owner built the V1 breadboard kit (ADR-0045) and runs the firmware. Their report: it reads as
  a toy. The launcher opens on test and example apps (categories `Tests`, `Examples`), the real
  tools are buried below them, and the onboard radio is receive-only (ADR-0025), so nothing feels
  active.
* The launcher already groups by `akn_app_t.category` and orders the categories by the first
  appearance of an app in the registry (akn_app.h, AKN-0107). Categories in use today: `Device`,
  `Examples`, `Lab`, `System`, `Tests`, `USB`. The registry lists the test and example apps first,
  so their categories sort to the top.
* The status bar (`ui_statusbar.c`, AKN-0017) is a 16 px row: a title and a storage icon.
* SECURITY_SCOPE is binding and unchanged. Own devices, our own test hardware, the lab, and systems
  we are authorised to test (§1). Deauthentication, jamming, flooding, frame injection,
  evil-portal/credential capture, and cloning or emulating identifiers we do not own are
  non-features (§3): a PR implementing one is rejected regardless of quality.
* The owner chose the scope **active test on our own / authorised devices** and wants a real
  cyberdeck, and may add spare boards: an ESP32-S3-DevKitC-1 with an external antenna ("ESP32-U")
  and an ESP32-S3 Super Mini.

**Decision.**
1. **A four-phase cyberdeck track**, recorded in ROADMAP. Faz 0 is active now; Faz 1–3 are planned
   and each is gated on its own ADR. No phase weakens SECURITY_SCOPE §3.
2. **Faz 0 — launcher & identity — is presentation only.** It adds no transmit, connect, associate
   or inject path, so the receive-only CI gate (`scripts/check_radio_rx.py`, AKN-1009) stays green.
   a. **Category taxonomy and order: tools first.** Radio, Lab and the Device/USB tools sort to the
      top; About, Hello and the display/input/buzzer/app test apps collect under a single
      `Developer` category that sorts last. Done by editing each app's `.category` and the registry
      order, with at most an explicit category-order list in the launcher — no launcher-engine
      rewrite.
   b. **A home/identity surface.** The status bar carries the power source, SD and clock, plus an
      honest radio indicator (survey state in Faz 0 — there is no IP until Faz 1), and a boot
      identity splash.
   c. **A cyberdeck theme** through the existing `AKN_THEME_*` tokens. The width-driven layout
      rule (AKN-0103, AKN-1602) holds: no literal 240/320 in apps.
3. **Faz 1 — active Wi-Fi on our own network — is DEFERRED to its own ADR.** Planned: station-mode
   connect to a network the user configures, LAN host/port/service discovery, and pcap export of the
   existing receive-only capture. That ADR will amend ADR-0025's gate to allow a station connect
   while `check_radio_rx.py` keeps failing on any inject, deauth, advertise or AP/softAP-mode call.
   No code before it.
4. **Faz 2 — BLE GATT client on our own devices — is DEFERRED to its own ADR.** Planned: connect to
   our own device and enumerate and read its services and characteristics; advertise and inject stay
   refused.
5. **Faz 3 — companion-board architecture — is DEFERRED to its own ADR.** Planned: a link transport
   (ESP-NOW or UART) to a second board (the external-antenna DevKitC-1, the S3 Super Mini) as a
   remote radio or sensor, fitting the existing `akn_*_transport` seam. The link carries data,
   never an out-of-scope command.

**Consequences.**
* Faz 0 ships visible value — a real launcher and identity — without touching the scope or the
  radios, and the receive-only gate stays green.
* The scope line is explicit and unchanged. The three capability phases cannot land silently: each
  is blocked on an ADR a reviewer sees, and each keeps the §3 non-features out.

**Revisit trigger:** a Faz 1–3 ADR is written and accepted (it supersedes the matching deferral
here), or the owner changes the chosen scope.


## ADR-0049 — V1 radio policy: receive transports stay receive-only, transmit lives in attack ports

**Status.** Accepted (AKN-0001 AC 4). Supersedes ADR-0027 decision 3 ("radios stay receive-only
by construction") and replaces the `scripts/check_radio_rx.py` lock with
`scripts/check_radio_policy.py`.

**Context.** ADR-0048 opened the attack-oriented direction. The V1 feature set (deauth, beacon
spam, evil twin, PMKID capture, BLE advertising spam, RC522 MIFARE Classic authentication) needs
transmit primitives that the previous receive-only gate refused everywhere. Locking them out
globally is now wrong; leaving them uncontrolled is also wrong.

**Decision.**
1. The receive transports (`components/akn_wifi_transport`, `components/akn_ble_transport`) stay
   receive-only: their call set is unchanged, the BLE discovery stays passive
   (`params.passive = 1`) and the Wi-Fi transport stays in `WIFI_MODE_NULL`.
2. Transmit-capable calls (`esp_wifi_80211_tx`, the Wi-Fi radio control calls and the BLE
   advertising calls) are allowed only inside the attack components
   (`components/akn_wifi_attack`, `components/akn_ble_attack`), in their `port/` layer.
3. The pure cores of the attack components stay pure: no ESP-IDF header, no radio call; frame
   builders never name EAPOL/PMKID/passphrase-class key material.
4. `scripts/check_radio_policy.py` enforces all of the above on every CI run (replacing
   `check_radio_rx.py`); a new radio call is added to its lists in the same change as the ADR
   that permits it.
5. Every attack app keeps the SECURITY_SCOPE §8 rules: explicit target, explicit confirmation,
   bounded duration, immediate stop, no hidden background continuation.

**Consequences.** The V1 Wi-Fi/BLE attack features can be implemented without weakening the
receive-only guarantees of the survey and scanner paths. The radio does not become generally
writable: only the attack ports may transmit, and they are covered by their own tests and the
policy check.

**Amendment (AKN-0010, ADR-0053).** The BLE advertising port's NimBLE calls are named in
`TX_CALLS` for `components/akn_ble_attack` only: the advertising start/stop/active calls,
the advertising data setters (`ble_gap_adv_set_data`, `ble_gap_adv_rsp_set_data`,
`ble_gap_adv_set_fields`, `ble_gap_adv_rsp_set_fields`), the identity helpers
(`ble_hs_synced`, `ble_hs_id_infer_auto`, `ble_hs_id_copy_addr`) and
`esp_bt_controller_get_status`. The radio-call pattern now also covers the `ble_hs_` prefix,
so identity calls outside that port are findings. The receive transport, its passive scan
check and its receive-only call set are unchanged.

**Amendment (AKN-0012, ADR-0062).** The BLE GATT client port's calls are named in a new
`GATT_CALLS` set for `components/akn_ble_gatt/port` only: `ble_gap_connect`,
`ble_gap_terminate`, `ble_gap_conn_cancel`, `ble_gap_disc`/`ble_gap_disc_cancel`, the client
discovery/read prefix `ble_gattc_*`, and the host/identity helpers connection setup needs
(`ble_hs_synced`, `ble_hs_id_infer_auto`, `ble_hs_mbuf_to_flat`, `esp_bt_controller_get_status`).
Every other place is a finding, including the GATT component's pure core, the receive
transports and the attack ports. The receive transport's passive scan check and receive-only
call set are unchanged.

**Amendment (AKN-0025, ADR-0069).** The Wi-Fi attack TX/monitor port
(`components/akn_wifi_attack/port/wifi_attack_port.c`) now opens the radio in
`WIFI_MODE_STA` as an unassociated station interface (no `esp_wifi_connect`, no station
config written, RAM storage) because ESP-IDF's `esp_wifi_80211_tx` precondition requires
station, AP or station/AP mode; `WIFI_MODE_NULL` silently refused raw TX on the field
device. The receive transport stays receive-only and `WIFI_MODE_NULL`, the evil-twin AP
port stays `WIFI_MODE_AP` and the net toolkit port stays station-only. The radio policy
script now pins each port's mode as well as its call set.

**Revisit trigger.** A component outside the attack directories needs a transmit call, or a V2
companion radio changes the policy.


## ADR-0050 — Internal-flash storage on SPIFFS with SD-first selection

**Status.** Accepted (AKN-0002). Extends ADR-0018 (the storage medium port) and supersedes the
"LittleFS/SPIFFS" open choice in docs/V1_PLAN.md §2.4 with SPIFFS.

**Context.** V1 has no microSD card. The storage service already mounts one volume at
`/sd` through the `akn_storage_medium` port (FAT on microSD). The 16 MB flash has ~3.9 MB free
after the dual-OTA/fwstage layout, and ESP-IDF v6.1 ships the `spiffs` component in-tree, so an
offline build needs no managed component download.

**Decision.**
1. **SPIFFS, built-in component.** The internal-flash backend (`medium_spiffs.c`) mounts the
   `storage` data partition (subtype `spiffs`) at `AKN_STORAGE_ROOT` through `esp_vfs_spiffs`.
   The rest of the storage service is unchanged: the same POSIX VFS file calls, paths, five
   folders, atomic temp+rename, append, list/remove and space API.
2. **Partition size 2 MB.** `partitions.csv` gains `storage,data,spiffs,,2M,` after `fwstage`
   (no move of existing partitions). It leaves ~1.9 MB spare in production and, with the 1 MB
   `emufat` row every emulator image appends, still fits the 16 MB flash. `gen_esp32part.py`
   validates alignment/overlap/size at build time.
3. **SD first, flash fallback.** `akn_storage_medium_mount()` tries microSD first (unchanged,
   never formats); when the card does not answer (`NOT_FOUND` or an SD bring-up `IO` error) and
   `CONFIG_AKN_STORAGE_INTERNAL_FLASH` is enabled (default y), it mounts internal flash. A card
   that answers without FAT (`NOT_SUPPORTED`) does not fall back. Once a card has answered in
   this boot, the selector never silently switches to flash, so removal/reinsertion keeps the
   existing `card removed` → mounted behaviour. The pure policy is host-tested
   (`medium_select_core.c`).
4. **Blank/corrupt internal partition is formatted on mount.** Unlike a user card, the
   `storage` partition is ours and blank after flashing; `format_if_mount_failed = true`
   gives a usable first boot and recovers a damaged volume. Mount/format failure is returned as
   an error (`AKN_ERR_NOT_SUPPORTED` for a missing partition, `AKN_ERR_IO` otherwise), never a
   crash. Internal flash cannot be pulled: while mounted its probe is always `OK`.
5. **Names and directory-less layout.** `CONFIG_SPIFFS_OBJ_NAME_LEN=64` fits
   `/sd/akn/captures/<32>.tmp`. SPIFFS VFS `mkdir` returns `ENOTSUP`; `storage_files_prepare()`
   treats that as success because the folders exist implicitly in the object path, and
   `opendir` on an empty virtual folder returns no entries.
6. **Kconfig.** `CONFIG_AKN_STORAGE_INTERNAL_FLASH` (default y) enables the fallback; a board
   with an SD slot or the internal-flash fallback is "fitted", and disabling both gives
   `NOT_FITTED`.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| LittleFS managed component | Needs a registry download; offline build safety (and the built-in component already covers V1 file sizes). |
| 3 MB storage partition | With emulator images' 1 MB `emufat` row it overflows the 16 MB flash by 128 KB; changing `emufat` breaks the emulator contract. |
| Format the SD card when mount fails | A user card's data is not ours to destroy (ADR-0018 §6). |
| Fall back to flash after a card is removed | Hides the removal and stops detecting reinsertion; selection is at init/first mount. |
| New file system seam for SPIFFS | The VFS already presents POSIX calls; the single tolerated difference is `mkdir`/`ENOTSUP`. |

**Consequences.** V1 persistent storage works without a card: logs, captures, config and scripts
use the same API and dirs, and free-space reports the SPIFFS data area. The emulator storage
image keeps its FAT substitute (existing removable-card scenarios unchanged) and the production
image exercises the real SPIFFS backend with no card modelled. USB MSC export (AKN-0003) can
target the same `storage` partition.

**Revisit trigger.** A V2 card path needs concurrent SD+flash selection, a larger capture store
outgrows 2 MB, or USB MSC requires a block-device filesystem rather than SPIFFS.


## ADR-0051 — USB MSC export of the internal-flash storage partition on FAT

**Status.** Accepted (AKN-0003). Supersedes ADR-0050 §1, §2 and §5 on the filesystem and
partition subtype (SPIFFS → wear-levelled FAT); keeps ADR-0050 §3 (SD first, flash fallback),
§4 (format a blank/corrupt internal partition on mount) and §6 (Kconfig). Extends ADR-0042
(the `fwstage` MSC path) to a second volume.

**Context.** AKN-0003 requires a PC to see one removable drive containing the device's
storage partition, with files written by apps readable and writable from the PC. A PC cannot
mount SPIFFS. The board has no microSD card in V1, so the internal-flash `storage` partition
is the only V1 storage volume, and the firmware already links esp_tinyusb's MSC storage layer
plus wear-levelled FAT (ADR-0042's `fwstage` volume) with 512-byte sectors.

**Decision.**
1. **Storage partition is FAT, not SPIFFS.** `partitions.csv` (and every emulator image table)
   declares `storage` as `data, fat, 2M`, the same size and position as before. The
   internal-flash medium backend (`medium_flash_fat.c`) mounts it through
   `esp_vfs_fat_spiflash_mount_rw_wl` (wear-levelling, 512-byte sectors, `format_if_mount_failed`).
   The storage service, its paths, directories and file API do not change. Medium name becomes
   `flash-fat` (`storage: mounted flash-fat total=...`).
2. **`akn_usb_msc` takes a volume.** `akn_usb_msc_export(volume)` chooses
   `AKN_USB_MSC_VOLUME_FWSTAGE` (`fwstage` partition, base `/fwstage`, SCSI product
   "AKN ONE stage") or `AKN_USB_MSC_VOLUME_STORAGE` (`storage` partition, base `/usbexport`,
   "AKN ONE storage"). The device still presents one MSC interface, Espressif's VID, the
   MSC-only PID and no serial number. Only one volume is exported or held at a time; a second
   request for the other volume, or while the HID keyboard owns the USB stack, returns
   `AKN_ERR_BUSY`. The firmware-update service keeps its own `fwstage` export unchanged and
   never touches user storage.
3. **Explicit arming and a quiesced storage service.** USB export is requested only from the
   Storage app's **USB export** row (`akn_storage_request_export()`), never at boot and never
   from `main/`. The storage task checks admission in the pure
   `storage_core_export_check(state, internal_flash, open_files)`: only `MOUNTED`, only the
   internal-flash medium and only with zero open handles (`AKN_ERR_STATE` /
   `AKN_ERR_NOT_SUPPORTED` / `AKN_ERR_BUSY` otherwise). On admission it flushes the log,
   invalidates handles, unmounts the storage VFS, exports `storage` through `akn_usb_msc`, and
   enters `AKN_STORAGE_EXPORTED` (`storage: usb export active`, event published). A refusal or
   USB failure logs `storage: export refused/failed: <reason>`, republishes the unchanged state
   so the UI alerts the user, and remounts if the volume had already been unmounted.
4. **App file calls are refused while exported, never queued.** The file engine's environment
   gains an `exported` predicate; with no volume mounted, open/remove/list/rename return
   `AKN_ERR_BUSY` when `EXPORTED` (plain `AKN_ERR_STATE` otherwise), and handles opened before
   the export are stale (`AKN_ERR_IO`). There is no shadow cache or live sync: the PC owns the
   FAT volume until stop.
5. **Stop is always accepted.** `akn_storage_request_export_stop()` (the row becomes **Stop USB
   export**, and leaving the Storage app requests it) releases the MSC volume through
   `akn_usb_msc_release()` and remounts the storage volume via the normal mount path, so the
   device returns to `MOUNTED` (or reports a mount failure honestly).
6. **Policy and emulator contract.** `scripts/check_hid_policy.py` allows `akn_usb_msc_*` calls
   only in `akn_fwupdate.c` and `akn_storage.c` (the two volume owners), restricts
   `akn_storage_request_export*` to `apps/app_storage/` and refuses them on the boot path
   (`main/`). The USB emulator image gains a third substitution, a fake `akn_usb_msc` that
   models the volume host; its allowlist cap rises from 2 to 3 (`ADR-0037`/`ADR-0051`).

**Limits.**
- **SD card export is refused in V1** (`AKN_ERR_NOT_SUPPORTED`): a user card is not ours to
  reformat and its removal/reinsertion would need a separate host-facing path. Only the
  internal-flash partition is exported.
- Export and the HID keyboard cannot run together (one USB stack); the UI reports the `Busy`
  refusal. `fwstage` and `storage` are mutually exclusive as well.
- The volume is exported raw: a host-side format or corruption is seen on the next device
  mount, and FAT's lack of atomic rename (ADR-0007) still applies. Unmounting the device
  without stopping on the device is not detected (no media-change signal from the PC);
  Stop on the device or leaving the app is the safe path.
- Emulator evidence covers state, refusal and remount with a fake host; real PC enumeration
  and file copy are HIL.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Keep SPIFFS and build a FAT shadow image for USB | Needs a sync layer and double storage; PC writes would not reach SPIFFS without a merge/reformat. |
| Export through a custom file-backed MSC LUN | esp_tinyusb's MSC storage takes a block device; a new block shim over POSIX/VFS is more code and risk than migrating to FAT. |
| Reuse `fwstage` for user storage | AC 4 forbids reusing or breaking the firmware staging volume (ADR-0042). |
| Queue app writes until stop | Could lose data silently or fill RAM; refusing with `AKN_ERR_BUSY` and a UI message is explicit and bounded. |
| Export the SD card as well | No card in V1, no reliable removal handling on a PC-mounted card, and user media must never be formatted. |

**Revisit trigger.** V2 adds SD export, a larger capture store, live host/device sharing, or a
requirement to expose `fwstage` and `storage` simultaneously.


## ADR-0052 — Full-frame promiscuous RX, bounded capture/history rings and the PCAP writer

**Status.** Accepted (AKN-0004). Extends ADR-0027/0028/0031 on the Wi-Fi analysis seam;
reverses none of them and leaves ADR-0049's radio policy unchanged (no transmit path).

**Context.** The receive seam copied only 128 bytes of each promiscuous frame
(`AKN_WIFI_FRAME_MAX = 128`), silently cutting every larger 802.11 frame before the
dissector. V1 needs complete frames for the survey/security audit, handshake capture and
PCAP export, plus a channel-hopping/RSSI history shared by Wi-Fi features, within the
200 kB internal-RAM floor (ADR-0031) and without copying captures through the UI task.

**Decision.**
1. **Complete frames up to 2346 octets.** The transport copies a frame up to
   `AKN_WIFI_FRAME_MAX = 2346` — the documented 802.11 maximum MPDU length (2304-octet MSDU
   plus MAC header, LLC/SNAP and FCS). `akn_wifi_rx_frame_t` carries `len` (captured),
   `wire_len` (on-air, incl. FCS), `rssi`, `channel`, `truncated` and an `esp_timer`
   `timestamp_us`. A frame longer than the bound (or than the caller's cap) is copied
   truncated with `truncated = true` and the true `wire_len`; nothing is ever parsed from a
   truncated capture. The RX queue is fixed at four frames (10 KiB budget) and allocated
   from PSRAM through the caps allocator with an internal fallback; one static callback
   staging frame keeps the 2.3 KiB copy off the Wi-Fi task's stack.
2. **Full-frame capture record and ring (pure `capture_core`).** A record is
   `{timestamp_us, len, wire_len, rssi, channel, truncated, data[2346]}`. The ring keeps 8
   records, oldest overwritten, inside `wifi_svc_t`, which already lives in `extram_bss`
   PSRAM (ADR-0031 §4). Fixed budget: 8 × `sizeof(record)` <= 20 KiB, checked with
   `_Static_assert`, and the whole `wifi_svc_t` <= 24 KiB. Pushes copy straight into the
   ring slot (`capture_ring_push_raw`), so the service never builds a 2.3 KiB temporary on
   its task stack. A truncated capture is stored with its flag and counted in
   `truncated_frames`/history, but is never handed to `dot11_parse` or the survey; a
   complete frame is parsed once and feeds both the existing survey/summary path and the
   full-frame ring.
3. **Deterministic channel hopping and history (pure `history_core`).** The service scans
   channels 1..14 with a dwell of `CONFIG_AKN_WIFI_HOP_MS` (default 250 ms), advancing from
   the `esp_timer` microsecond timestamp rather than a tick count. Every elapsed dwell
   window closes into a 32-entry bounded ring of `{timestamp_us, channel, frames,
   rssi_min/max/last}`; empty windows are recorded too, the count saturates, and a large
   clock jump does bounded work (only the last ring entries are computed). Host tests feed
   a fake clock. The service retunes through the receive-only transport
   `akn_wifi_transport_set_channel` only while running; start/stop remain explicit and
   symmetric.
4. **PCAP writer (pure `pcap_writer`).** Classic libpcap little-endian files: a 24-byte
   global header (magic `0xa1b2c3d4`, version 2.4, snaplen 2346, `LINKTYPE_IEEE802_11 = 105`)
   and 16-byte per-packet headers (`ts_sec`, `ts_usec`, `incl_len = len`, `orig_len =
   wire_len`) followed by the raw captured octets. Truncated captures are truthful: the
   original on-air length stays in `orig_len`. Encoding is byte-level host-tested; I/O is
   a caller sink (storage writes the file via AKN-0002/0003 in the feature task). The PCAP
   file-export UI is explicitly out of scope (TASKS.md).
5. **Consumers read the ring in place.** `capture_ring_visit` / `pcap_write_ring` and the
   service's `akn_wifi_capture_visit` hand record pointers to the parser/PCAP writer oldest
   first without copying the ring through the UI task. The existing UI snapshot
   (`akn_wifi_capture_copy`, summaries only) is unchanged.
6. **Tests and emulator.** Host tests cover the record layout and truncation flag, ring
   overwrite/visit math, history/hop determinism and large jumps, PCAP byte vectors, and
   the complete/truncated service paths. The radio test image's fake transport uses the
   full-frame API and appends a vendor IE so its stream beacons exceed the old 128-byte
   bound; all six existing radio emulator scenarios pass on the rebuilt image (no new
   scenario file and no HIL run is claimed here).

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Keep an inline fixed field in the existing 64-entry summary ring | 64 × 2.3 KiB = ~150 KiB, far over budget and mostly empty; summaries stay separate from frames. |
| Variable-length byte ring for frames | More complex overwrite/iteration math and consumer pointers can split records; fixed slots give compile-time budget and contiguous zero-copy records. |
| Allocate frames per receive with malloc | Allocation on the RX path, fragmentation and leaks; rings are fixed and allocation-free after init. |
| Timestamps from FreeRTOS ticks in the core | Tick-rate dependent and not host-testable; the core takes explicit microseconds, the port reads `esp_timer`. |
| Copy frames to the app/UI before parsing or PCAP writing | Defeats the consumer path and puts 2.3 KiB frames through PSRAM-to-PSRAM snapshots; consumers visit the ring in place instead. |
| Add a TX/channel-injection path here | Out of scope; ADR-0049 keeps the receive transport receive-only. |

**Consequences.** The analysis path sees complete frames up to 2346 octets and flags
anything larger; channel/RSSI history and the PCAP core are available to later Wi-Fi
features. Internal RAM cost is one 2.3 KiB staging frame plus a bounded PSRAM-backed queue;
the capture ring and service state live in the existing PSRAM linker fragment. The old
128-byte truncation assumption is gone from the transport, service and docs.

**Revisit trigger.** The documented maximum frame length changes, real-radio HIL shows the
queue/staging internal budget threatening the 200 kB floor, or a capture feature needs a
larger ring than 8 frames (then measure and revise the budget explicitly).

---

## ADR-0053 — BLE advertising TX infrastructure: pure builders, bounded policy/arbiter and a NimBLE non-connectable port

**Status.** Accepted (AKN-0010 AC 1–5). Implements the transmit side permitted by ADR-0049
without changing the receive-only BLE observer. Amends ADR-0049's TX call list and
ADR-0032/ADR-0033's radio test-image substitution list by name (fourth name:
`akn_ble_attack`).

**Context.** AKN-0011 (BLE scanner + advertising spam) needs to transmit valid legacy BLE
advertisements (flags, UUID lists, local names, manufacturer data, iBeacon, Eddystone) while
keeping the existing passive scanner unchanged and bounded. The ESP32-S3 has one 2.4 GHz
radio shared by Wi-Fi and BLE: scanning and advertising cannot own it concurrently, and an
unbounded advertiser would be a hidden background transmitter. The observer-only NimBLE
build had both the broadcaster role and the controller advertising feature disabled.
ADR-0049 already reserved `components/akn_ble_attack` and `ble_gap_adv_start/stop/active`
for this task; the remaining radio/build list entries and the emulator seam are added here.

**Decision.**
1. **New component `akn_ble_attack` (L3), split core/port.** Pure, host-tested cores live
   in the component root (`adv_build.c`, `adv_policy.c`, no ESP-IDF headers, no radio call);
   the only NimBLE caller is `port/ble_attack_port.c`. `scripts/check_layers.py` and
   ARCHITECTURE.md §10 classify it at L3, with the same core/port rules as
   `akn_wifi_attack`.
2. **Pure advertising payload builders (`adv_build.c`).** Byte-level AD-structure builders
   append Flags (0x01), 16-bit UUID lists (0x02/0x03, little-endian on air), 128-bit UUID
   lists (0x06/0x07), Local Name (0x08/0x09), Manufacturer Specific Data (0xFF) and 16-bit
   Service Data (0x16). Complete frame builders compose Flags (0x06) with Apple iBeacon
   (`0x004C`, `0x0215`, 16-byte UUID, big-endian major/minor, signed TX power) and
   Eddystone-URL/UID (`0xFEAA` service data, frame types `0x10`/`0x00`; URL scheme and
   reserved-suffix encoding). Every builder refuses to exceed the caller's capacity or the
   31-octet legacy advertising payload limit (`AKN_BLE_ADV_MAX`). Format details and test
   vectors are in `docs/ble-format.md`.
3. **Pure policy limits and single-radio arbiter (`adv_policy.c`).** Fixed header constants,
   not runtime tunables: interval clamped to 100–10240 ms (160–16384 × 0.625 ms units,
   rounded up), duration capped at 60 s, payload burst at 32 per run, at most 8 run starts
   per 60 s window, and a 1 s restart cool-down. A zero request field is invalid rather than
   a default; out-of-range values are clamped so callers cannot exceed the limits. The
   arbiter owns one radio mode (IDLE/SCAN/ADV): `scan_begin` is refused with `AKN_ERR_BUSY`
   while advertising owns the radio and `adv_begin` is refused while scanning (or already
   advertising), and `scan_end` cannot release advertising's ownership. Duration expiry is a
   deterministic timestamp check the caller must honour. The arbiter applies the policy
   itself, so no caller-supplied interval/duration/burst reaches the port unchecked.
4. **Thin NimBLE port (`port/ble_attack_port.c`).** Starts/stops non-connectable,
   non-discoverable undirected advertising (`BLE_GAP_CONN_MODE_NON`/`BLE_GAP_DISC_MODE_NON`,
   interval from the policy-clamped effective parameters, duration as the stack's
   `duration_ms`), using `ble_gap_adv_set_data`, `ble_hs_id_infer_auto`,
   `ble_gap_adv_start`, `ble_gap_adv_stop` and `ble_gap_adv_active`. Start is refused while
   active or when the host is not synced; stop is symmetric and safe when inactive. The
   stack is initialised lazily on first start, never at boot, and reuses the observer
   transport's session if it already brought NimBLE up (`esp_bt_controller_get_status`).
   `sdkconfig.defaults` enables `CONFIG_BT_NIMBLE_ROLE_BROADCASTER` and
   `CONFIG_BT_CTRL_BLE_ADV`; central/peripheral roles stay off, so the port cannot create
   connections. The existing `akn_ble_transport` is untouched and stays passive
   (`params.passive = 1`).
5. **Radio policy update (ADR-0049 amendment).** `scripts/check_radio_policy.py` adds the
   NimBLE advertising data/identity and controller-status calls
   (`ble_gap_adv_set_data`, `ble_gap_adv_rsp_set_data`, `ble_gap_adv_set_fields`,
   `ble_gap_adv_rsp_set_fields`, `ble_hs_synced`, `ble_hs_id_infer_auto`,
   `ble_hs_id_copy_addr`, `esp_bt_controller_get_status`) to `TX_CALLS` for
   `components/akn_ble_attack` only, and extends the radio-call pattern with the `ble_hs_`
   prefix so identity calls are policed too. The receive transport's receive-only set and
   passive scan check are unchanged. ADR-0049 records the amendment.
6. **Emulator fake seam.** The radio test image substitutes `akn_ble_attack` with a
   test-only fake port (`test/emu/radio_image/components/akn_ble_attack/`) that implements
   the same start/stop/active API without NimBLE, making the image's closed substitution
   list four names (ADR-0032/ADR-0033 amended by name). The production firmware and the
   radio image both compile the component; nothing calls the port at boot. The radio image
   contract check and its unit tests are updated for the fourth name.
7. **Tests.** Host suites cover every builder with byte vectors and a round-trip through
   akn_ble's receive dissector, policy clamping/units/invalid inputs, and the arbiter's
   mutual exclusion, expiry, burst, cool-down and rate-window boundaries. Firmware, kit and
   radio emulator images build. No HIL/phone observation is claimed here (AKN-0011 and its
   HIL gate cover on-air behaviour).

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Expose the advertising port from `akn_ble_transport` | Breaks the receive-only transport guarantee and its policy lock; TX belongs in the attack component (ADR-0049). |
| Let the app compute the interval/duration it sends to NimBLE | Callers could exceed the bounds and bypass host tests; the pure policy owns clamping and the arbiter applies it. |
| Runtime tunable limits through Kconfig | A safety bound an operator could raise is not a bound; fixed constants keep host tests deterministic. |
| Include iBeacon/Eddystone as NimBLE `ble_hs_adv_fields` only | The fields struct cannot express iBeacon's Apple header or Eddystone's service data; raw AD bytes make byte vectors exact and NimBLE-independent. |
| Start advertising automatically at boot or from the port's init | ADR-0049/§8 requires explicit user action and no hidden background TX; the port is lazy and only the future app arms it. |
| Allow scan and advertising together | One 2.4 GHz radio; concurrent ownership is undefined and would break the passive scan semantics. |
| Keep the radio image at three substitutions and compile the real port only | The emulator has no BLE controller; a fake seam keeps the image runnable and lets AKN-0011 test UI flows without RF, matching the existing transport fakes. |

**Consequences.** BLE spam/spoofing features can build valid payloads and start bounded
non-connectable advertising through one audited port; the passive scanner remains
receive-only and concurrency is refused by a pure arbiter. The firmware enables the NimBLE
broadcaster role and controller advertising feature, raising BT code/RAM slightly (measured
in the build; the 200 kB internal-RAM floor stays a build gate). All radio calls stay inside
the attack port by `check_radio_policy.py`. `docs/ble-format.md` documents the payload
layouts and limits; `docs/SECURITY_SCOPE.md` §3.3 notes the advertising-only, bounded,
explicitly-started boundary.

**Revisit trigger.** A V1.1 connection-flood task needs the peripheral/central role (new ADR
and policy entries), real-radio HIL shows NimBLE interval/duration behaviour differs from
the documented legacy mapping, or the limits need a feature-specific exception (new ADR,
never a silent Kconfig change).

---

## ADR-0054 — RC522 MIFARE Classic MFAuthent driver: hardware Crypto1, dictionary dump and gated block writes

**Status.** Accepted (AKN-0013 AC 1–5). Supersedes the read-only clauses of ADR-0020 §5 and
ADR-0045 §5 for the RC522 path; Type 2 NDEF and identification behaviour is unchanged.

**Context.** The V0.x RC522 driver deliberately named no MFAuthent command and handled no key
(ADR-0045 §5). V1's NFC/RFID ISO14443A toolkit (TASKS.md AKN-0013) needs MIFARE Classic
authentication with supplied/default keys, block read/write and a dump flow. The MFRC522
performs Crypto1 in hardware: the driver writes the `MFAuthent` command (0x0E) with the
command byte (0x60 Key A / 0x61 Key B), block address and 6-byte key into the FIFO, and the
chip authenticates and encrypts/decrypts subsequent frames. Implementing Crypto1 in software
would be both wrong for this chip and would duplicate documented hardware.

**Decision.**
1. **Driver commands (`rc522.h`/`rc522.c`).** Add `RC522_CMD_MFAUTHENT` (0x0E),
   `RC522_MF_AUTH_KEY_A/B`, `RC522_MF_READ` (0x30), `RC522_MF_WRITE` (0xA0) and
   `Status2Reg.MFCrypto1On` (0x08). `rc522_authenticate()` clears any earlier Crypto1 state,
   flushes the FIFO, sends the 8-byte MFAuthent frame in one burst and reports
   `rc522_auth_result_t` separately from the `akn_err_t`: `OK`, `FAILED` (tag answered,
   key rejected; card back in IDLE), `NO_ANSWER` (no tag, with `AKN_ERR_NOT_FOUND`) or
   `ERROR` (transport/chip error; `AKN_ERR_IO`/`AKN_ERR_TIMEOUT`). `rc522_crypto_on()` and
   `rc522_deauthenticate()` expose/clear the bit. `rc522_read_block()` checks the 16-byte
   reply (exactly 16, CRC_A checked). `rc522_write_block()` performs the MIFARE two-phase
   WRITE (0xA0+block -> 4-bit ACK, then 16 data bytes + CRC_A -> ACK). Existing 25 ms tag
   timer and 50 ms chip deadline stay in force for both.
2. **Pure MIFARE core (`mifare.h`/`mifare.c`).** No software Crypto1/PRNG/parity cipher:
   geometry (Mini 5×4, 1K 16×4, 4K 32×4 + 8×16), block/sector/trailer/access-group
   mapping, access-bit decoding with the inverted-redundancy check and the datasheet
   read/write/trailer permission tables, the built-in default key dictionary (13
   factory/documented defaults), command byte codec, a dictionary auth session that tries
   Key A then Key B per sector, re-activates the same UID after a rejected key (aborting on
   removal with `AKN_ERR_NOT_FOUND`, another card with `AKN_ERR_STATE`, chip timeout with
   `AKN_ERR_TIMEOUT`), `mifare_read_block`/`mifare_write_block`, the full dictionary dump
   flow and the `akn-mifare 1` text format with `mf_NNNN.mfd` naming. A sector trailer write
   is refused with `AKN_ERR_NOT_SUPPORTED` unless `trailer_armed` is true.
3. **Service and app.** `akn_nfc` exposes asynchronous `akn_nfc_request_mifare_dump()`,
   `akn_nfc_mifare_write_block(block, data, trailer_armed)` and result getters, plus
   `akn_nfc_mifare_supported()` (true only on the RC522 path; the PN532/emulator path reports
   unsupported honestly). New events `AKN_NFC_EVT_MIFARE_DONE/FAILED`; requests are mutually
   exclusive with NDEF write/dump (`AKN_ERR_BUSY`). The NFC app adds a `MIFARE tools` row
   for Classic tags with `Dump sectors` (confirm, dictionary dump, save to
   `captures/mf_NNNN.mfd`) and per-block write rows (confirm naming UID/block/bytes; sector
   trailers require a second explicit `ARM trailer write` confirmation). A disabled row
   states `No emulation (RC522)`.
4. **Safety boundaries.** No card emulation, no UID change/spoofing, no dump restore, no
   on-device nested/hardnested recovery (main scope unchanged; the MFRC522 cannot emulate).
   Trailer writes are gated in the pure core, the service and the UI; direct callers cannot
   bypass the `trailer_armed` flag, and the UI only sets it after two separate confirmations.
   Every request names the tag UID and requires a fresh OK; operations abort on card removal
   and keep partial dump counters truthful.
5. **Fake MFRC522 and tests.** `test/fake/fake_rc522.c` models Classic tags behind the same
   register seam: per-sector Key A/B, 256-block memory, MFAuthent success/failure with
   Crypto1On and IDLE-on-failure, authenticated READ/WRITE (command ACK then data ACK),
   and counters (`mfauthent_ok/fail`, `classic_reads/writes`). New `test_mifare.c` covers
   geometry, access bits, codec byte vectors, dictionary flow (Key A and Key B hits, misses,
   re-selection), read/write round trips, trailer gating (1K and 4K), dump/format/name,
   card removal and chip timeouts mid-dump, and driver-to-register transaction boundaries
   (8-byte MFAuthent FIFO burst + 0x0E write, 4-byte READ frame/18-byte reply, two-phase
   WRITE bursts). Existing Type 2/RC522 suites keep their no-MFAuthent assertions unchanged;
   the UI suite adds the MIFARE dump/write/ARM flow.
6. **Docs and locks.** `docs/nfc-format.md` §3 documents the dump; `SECURITY_SCOPE.md` §3.4,
   `ARCHITECTURE.md` §6.9e, `docs/V1_PLAN.md` §3.5, README and TASKS.md record the change.
   There is no NFC read-only script lock to weaken; `check_lf_ro.py` and the radio policy
   checks are untouched. The PN532 path remains the emulator-verified one; RC522 MIFARE is
   host-verified and UNVERIFIED on hardware until HIL with a real RC522 and verified cards.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Implement Crypto1 in software on the ESP32 | MFRC522 has the Crypto1 unit and MFAuthent; software Crypto1 would be redundant, slow and untestable against the actual chip. |
| Expose `rc522_authenticate` directly to apps | Would let a caller bypass the dictionary/trailer gates and the single-owner NFC task; the pure core and service own the flow. |
| Let trailer writes through on a single confirmation | A trailer write can change keys/access bits and permanently lock a card; a separate ARM step makes the risk explicit. |
| Allow MIFARE tools on the PN532 path silently | The PN532 path in this firmware has no MIFARE auth implementation; showing `RC522 only` is the honest capability UI (SECURITY_SCOPE §8.7). |
| Add a software card emulator / UID change | MFRC522 cannot emulate a card; emulation is V2 (PN532/PN7160). |

**Consequences.** V1 MIFARE Classic dictionary auth, block read/write and dump work on the
RC522 path within the existing Type 2/NDEF flows; Crypto1 stays in hardware. The dump is a
new capture format (`mf_NNNN.mfd`) carrying keys that opened sectors, stored on device only.
HIL with real cards (MFAuthent timing, failed-auth IDLE behaviour, clone quirks, trailer
arming on verified test cards) remains to be run.

**Revisit trigger.** HIL shows a clone's MFAuthent failure leaves a different tag state than
re-selection handles, a V1.1 task needs on-device key recovery (new ADR), or the PN532 path
gains a MIFARE implementation (extend the service and this ADR).

## ADR-0055 — Kit-accurate lab guards: board-driven 3.3 V level, no module EEPROMs and RC522 on SPI

**Status.** Accepted (AKN-0019 AC 1–5). Extends ADR-0045's kit pin map; lab rules of ADR-0023
are unchanged for the default board.

**Context.** AKN-0019 accepts V1's hardware lab on the breadboard kit. The lab rules were
written against the default DevKitC-1 map: the PN532 at 0x24 is refused while NFC is confirmed,
module ID EEPROMs at 0x50/0x51 are never written, and a 3.3 V lab UART was only documented.
On the kit the NFC reader is an RC522 on SPI (not on I2C), there is no module connector and no
ID EEPROMs, and the CP2102 adapter must be 3.3 V TTL. A board-agnostic guard would refuse a
real 0x24 device or 0x50 EEPROM on the kit's empty I2C bus, and the firmware had no machine-
readable way to reject a 5 V level. The kit map also still named the default board's EEPROM
addresses and caused the module task to probe address 0.

**Decision.**
1. **3.3 V is a board fact, checked twice.** `akn_board_pins_t` gains
   `int lab_uart_level_mv`, set to `AKN_BOARD_LAB_UART_LEVEL_3V3` (3300) on both board maps.
   `akn_board_validate()` returns `AKN_ERR_NOT_SUPPORTED` when a board wires a lab UART at any
   other level; the transport's shared inline guard `akn_lab_uart_pins_ok()` (used by the
   hardware transport, the host shim and the emulator fake) also requires
   `akn_lab_uart_level_ok()`. The UART app renders `AKN_ERR_NOT_SUPPORTED` as
   `pins not offered, 3.3 V only`. A board with no lab pins (`-1`) has no level to restrict.
2. **Kit has no module ID EEPROMs.** `board_devkitc1_kit.c` sets both slots'
   `eeprom_addr = 0`; `akn_board_module_has_eeprom()` (inline in `akn_board.h`) treats 0 as
   absent. `module_core_tick()` does not call the bus probe when a slot's wire address is 0,
   and the lab I2C core/transport (`akn_lab_i2c_is_module_eeprom()`, refusal table) refuse a
   write only when the address belongs to a slot with an EEPROM. On the kit a foreign device
   at 0x50/0x51 is ordinary I2C: readable, and writable after the usual arm/confirm.
3. **PN532 refusal follows the NFC transport.** `akn_board_nfc_on_i2c()` (inline) is true only
   when the board has I2C pins and no RC522 on SPI (`nfc_spi_cs < 0`). The lab I2C core caches
   this at init (`nfc_i2c`) and the transport guard calls it on every transaction. On the kit
   0x24 is just an address and is not refused while `AKN_CAP_NFC` is set; on the default board
   the PN532 rule is unchanged. Both helpers are pure header inlines so host suites that stub
   `akn_board_pins()` need not link `akn_board.c`.
4. **Self-test export distinguishes busy from absent.** `selftest_export_run()` returns
   `AKN_ERR_BUSY` while the active storage volume is `EXPORTED` over USB MSC and
   `AKN_ERR_STATE` when no storage is mounted. The Self-Test app shows `No storage` /
   `Storage exported` dialogs and logs `export skipped (no storage)` /
   `export skipped (storage exported)`; the flash-readonly rule is untouched (no flash,
   partition or NVS write in the self-test files).
5. **Tests and HIL honesty.** Existing host suites gain kit-map cases: board validation and
   facts, kit I2C (empty bus, no EEPROM/NFC refusals, armed write to a foreign EEPROM), kit
   UART service (monitor/send/loopback/auto-baud on 38/39, 5 V refused with nothing held) and
   UI, kit GPIO/PWM/measure (only 38/39 offered, 40/41/42 refused, hi-Z on release), and
   selftest export EXPORTED/absent UI. `scripts/check_pins.py` and `gpio-centralized` stay
   green: no GPIO number is added outside the board sources. Physical kit checks remain open
   in `docs/VALIDATION.md` §3.10a and `docs/V1_PLAN.md` §6.3.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Special-case the kit inside `akn_lab`/`akn_lab_transport` with `CONFIG_AKN_BOARD_*` | The board component is the one source of wiring; lab tools should read the map, not the Kconfig symbol. |
| Keep kit `eeprom_addr` at 0x50/0x51 and only hide the refusal in the UI | The module task would still probe nonexistent EEPROMs and the service/transport would still refuse a real 0x50 device. |
| Drop the 0x24 PN532 refusal on every board | The default board's PN532 belongs to the NFC driver while confirmed; refusing it there is a safety rule. |
| Return `AKN_ERR_STATE` for exported storage too | Hides an actionable state (stop USB export and retry) behind "no storage". |
| Enforce 3.3 V only in documentation/UI text | A wrong board map or caller must be refused in firmware, not merely labelled. |

**Consequences.** The lab tools obey the kit's real wiring with no kit-specific branches in
their rules: I2C 1/2 is an ordinary bus, the RC522's 40/41 are never offered as GPIO, the lab
UART is pinned to 3.3 V TTL, and report export tells "no storage" apart from "exported". The
default board behaviour is unchanged. HIL on the kit (CP2102 at 3.3 V, a real I2C device, bench
frequency measurement, self-test report on internal FAT storage) remains to be run and is
listed honestly in the validation checklist.

**Revisit trigger.** The kit gains a PN532 on I2C (then the device map, not a hard rule, must
say which address belongs to the driver), or a board variant wires a 5 V-tolerant lab UART
level shifter (add a new level constant and its own guard).

## ADR-0056 — Wi-Fi survey security audit: pure IE observer, AP table and survey v2

**Status.** Accepted (AKN-0005 AC 1–5).

**Context.** AKN-0004 gave the receive-only Wi-Fi service full-frame capture, channel/RSSI
history and a PCAP writer, and AKN-1007/1008 gave the WiFi/BLE app a numbered AP list, a detail
alert with header fields and a save that wrote aggregate/header lines to `logs/wifi_NNNN.txt`.
V1 feature 1 needs the AP's identity and observed radio/security configuration on the screen:
SSID, BSSID, channel, RSSI, band/PHY and first/last seen, a channel/RSSI history graph, and a
passive audit of RSN/WPA/WPS elements (cipher suites, AKM, PMF capability/requirement, open/WEP
flags, WPS presence/enabled state) phrased as observations, never exploit claims. The saved
survey must be read back, while identifiers stay on the screen and on the operator's card, never
in console logs (SECURITY_SCOPE §2). The existing BLE views and save path must keep working.

**Decision.**
1. **Pure `sec_audit` core.** `components/akn_wifi/sec_audit.c/.h` parses a beacon/probe-response
   IE section and capability field: RSN element (tag 48), WPA vendor element (00:50:F2:1) and
   WPS vendor element (00:50:F2:4, attributes 0x104A/0x1044/0x1057). It reports group and
   pairwise cipher selectors (WEP-40/104, TKIP, CCMP/256, GCMP/128/256, unknown), AKM selectors
   (802.1X, PSK, FT, SHA-256, SAE, suite-B, OWE, WPA1), PMF from RSN Capabilities MFPC (bit 7)
   and MFPR (bit 6), open/WEP/privacy from capability Privacy (bit 4) plus element absence, and
   WPS presence/configured/locked/enabled. Malformed or early-ending elements set flags and
   stop safely; no read crosses the IE section. `dot11_frame` exposes `capability` and the IE
   section as views.
2. **Careful findings.** `sec_audit_findings()` emits only observed statements: `open (no privacy
   bit, no RSN/WPA IE)`, `WEP (privacy bit set, no RSN/WPA IE)`, `PMF absent (RSN MFPC=0)`,
   `PMF capable (not required)`, `PMF required (802.11w)`, `PMF absent (no RSN IE)`, `WPS
   enabled`, `WPS locked`, `WPS configured`, `TKIP cipher advertised`, `WPA (legacy) IE
   advertised`, malformed-element notes. WPS is "enabled" only when the IE is present,
   well-formed and not AP-setup-locked. No finding names a vulnerability, exploit or crack.
3. **AP detail table in the survey core.** `survey.h` gains a bounded 32-entry `wifi_ap_t` table
   (BSSID, 32-byte SSID copy, hidden flag, channel, band 2.4 GHz, PHY from rates/HT element,
   RSSI last/min/max, frame count, first/last capture timestamp, latest `sec_audit_t`).
   `survey_add_at(..., timestamp_us)` updates it; `survey_add` is the timestamp-0 wrapper and
   `wifi_svc_on_rx` feeds the frame timestamp. The `wifi_svc_t` fixed budget rises from 24 KiB
   to 32 KiB (static-asserted); the state stays in PSRAM `extram_bss`.
4. **Survey file v2 with read-back.** `wifi_log_line()` writes `# akn-one wifi survey v2`, then
   per-AP `ap=` lines (SSID as hex, channel, band, PHY, RSSI, frames, first/last) and `sec=`
   lines (mode label, group, cipher/AKM masks, PMF bits, WPS state, open/WEP/IE flags), before
   the existing capture summaries and BLE section. `wifi_log_parse_line()` parses `wifi`, `chan`,
   `ap` and `sec` lines back into a survey snapshot. The save worker reads the written file and
   compares the parsed survey field for field with the snapshot in addition to length and
   FNV-1a hash; a mismatch fails the save. `tools/akncard` reads both v2 and the old v1 seeds.
5. **App UI, no new app copy.** The existing `apps/app_wifi` keeps its id `wifi`, title
   `WiFi/BLE` and BLE views, and moves to launcher category `WiFi`. It gains a custom AP list
   screen (mono10, three-row entries with SSID/channel/RSSI, BSSID/band/PHY and first/last,
   scrolling, no identifier in any log), a custom AP detail screen showing identity, radio
   fields and the security summary/findings in full on 240×240, a History bar-graph screen from
   the AKN-0004 history core, and a `History` home row after `Save to card` (existing row order
   kept). The AP list logs only numbered `menu: sel=<n> "AP <n>"` lines; detail/audit logs
   carry header numbers and security labels, never SSID/BSSID.
6. **Privacy and storage.** Identifiers remain screen/card-only; the console log carries counts,
   numbers, filenames, sizes, hashes, security labels and findings. Saving uses the existing
   AKN storage API path (`AKN_DIR_LOGS` → `logs/wifi_NNNN.txt`), which works on the internal
   flash FAT partition without a microSD card. The save snapshot and read-back survey live in
   PSRAM (`linker.lf`).
7. **Tests and emulator fakes.** `test_sec_audit.c` covers spec-derived RSN/WPA/WPS vectors,
   PMF capable/required, open/WEP, WPS enabled/locked, a full beacon and every-byte truncation;
   `test_wifi_survey.c` covers the AP table; `test_wifi_log.c` covers v2 lines and round-trip
   parsing; `test_ui_wifi.c` renders and drives the real app on the 240×240 panel, including
   save/read-back against the in-memory card and a no-identifier log scan. The radio test
   image's fake beacons carry RSN (and AP 1 a WPS IE) and its detail scenario is updated for
   the new detail screen.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Parse RSN/WPA/WPS inside `app_wifi.c` | The audit must be a host-tested pure core reusable by the service/survey and tested on spec vectors independently of the UI. |
| Claim "WPS vulnerable" or "PMF missing = deauthable" | Findings are observations of advertised IEs; exploitability depends on unobserved client/AP behaviour and would violate AC 3. |
| Copy a second V1 app and leave `app_wifi` alone | The task keeps one WiFi/BLE app; duplicating would fork the BLE views and the save worker. |
| Make SSID/BSSID menu labels | `ui_menu` logs every selected label at INFO, which would put identifiers on the console (SECURITY_SCOPE §2). |
| Keep the AP detail as a 4-line dialog | At 240×240 the full identity + security summary + findings does not fit; a dedicated screen shows everything honestly. |
| Append fields to v1 without a version bump | The v1 grammar has no per-AP/security lines; a versioned header keeps the old seed and tooling unambiguous. |

**Consequences.** Passive security configuration of each AP is visible in the app and saved in a
machine-readable v2 file that is read back and compared on every save. The service state budget
is 32 KiB in PSRAM. The radio emulator image exercises the new fake-frame audit; HIL with real
APs (observing actual WPA2/WPA3/WPS networks and the 240×240 panel rendering) remains to be run
and is listed in `docs/VALIDATION.md`/`docs/V1_PLAN.md`.

**Revisit trigger.** HIL shows RSN/WPS encoding variants (e.g. multiple RSN elements, RSNXE/PMF
details, WPS attribute sets) the observer must decode, or a later V1 feature needs the AP table
extended (e.g. client lists for deauth) beyond the 32-entry bound.

## ADR-0057 — Wi-Fi deauth/disassoc: pure bounded controller, symmetric radio port and confirmed app

**Status.** Accepted (AKN-0006 AC 1–5).

**Context.** AKN-0001/0049 already provide pure 802.11 deauth/disassoc frame builders and the
only permitted Wi-Fi TX call (`esp_wifi_80211_tx`) behind `akn_wifi_attack`'s port. V1 feature 2
requires a UI-driven attack against an authorised survey target: AP BSSID + client MAC or a
channel broadcast, deauth or disassoc, reason code, interval and bounded duration; an explicit
confirmation naming target and parameters; live sent/elapsed/remaining/channel/mode counters;
an honest WPA3/802.11w PMF warning; immediate stop on BACK/OK or app exit with the radio returned
to a safe closed state and no hidden background continuation (SECURITY_SCOPE §3.1/§8). The
existing survey did not record clients per AP, and the port had no open/close lifecycle, channel
setter or TX counters.

**Decision.**
1. **Pure `deauth_ctrl` core.** `components/akn_wifi_attack/deauth_ctrl.c/.h` is a
   target-agnostic state machine (IDLE → CONFIRMED → RUNNING → STOPPED) driven by an external
   time value (`now_us`, fake clock on host) and a TX callback supplied by the caller. It owns
   no radio calls and includes no ESP-IDF headers. `confirm()` validates the configuration:
   kind deauth/disassoc, channel 1–14, reason 1–255, interval 50 ms–5 s, duration 100 ms–60 s,
   non-zero/non-multicast BSSID and client (broadcast config requires a unicast or broadcast
   BSSID), client ≠ BSSID. `tick()` builds each due frame through `dot11_mgmt_build` (targeted:
   addr1/2/3 = client/BSSID/BSSID; broadcast: addr1 = broadcast and addr2/3 = BSSID or all-FF)
   and passes it to the callback; a TX error moves to STOPPED/ERROR and returns the error.
   Counters track frames sent, TX calls/errors, elapsed and remaining time. At the deadline the
   run stops DONE without emitting a frame; a stalled clock past the deadline plus a 1 s grace
   stops TIMEOUT. `stop_user()` stops immediately; stop reason is reported as a string.
   `deauth_ctrl.h` defines its own MAC/kind types to avoid the `DOT11_MGMT_*` macro clash with
   `dot11_frame.h` when the app includes the survey headers.
2. **Symmetric radio port.** `akn_wifi_attack_port.h` exposes
   `akn_wifi_attack_open(channel)`, `akn_wifi_attack_close()`,
   `akn_wifi_attack_set_channel(channel)`, `akn_wifi_attack_tx(frame, len)`,
   `akn_wifi_attack_monitor(enable)`, `akn_wifi_attack_monitor_exit()` and a stats snapshot
   (open/monitor/channel/tx_ok/tx_err). `port/wifi_attack_port.c` remains the only caller of
   `esp_wifi_*` TX/lifecycle calls: open creates the default event loop if needed, initialises
   Wi-Fi in `WIFI_MODE_STA` as an unassociated station interface (no `esp_wifi_connect`, no
   station config written; changed from `WIFI_MODE_NULL` by AKN-0025/ADR-0069 so
   `esp_wifi_80211_tx` meets its STA/AP/APSTA precondition) with RAM storage, starts it,
   disables promiscuous and sets the channel; close disables promiscuous, stops and
   deinitialises in reverse order, and any failure path tears down what was opened. Monitor enable requires an open port and is idempotent;
   disabling it is safe when already off. TX validates open state, length 1…2346 and counts
   successes/errors. No new TX call types were added to `check_radio_policy.py`; the existing
   allowance for `akn_wifi_attack` port owns them.
3. **Bounded client discovery in survey.** `wifi_ap_t` gains up to four unicast client MACs
   (`WIFI_AP_CLIENTS_MAX`), populated from management frames (addr3 BSSID with addr1/addr2 peer)
   and ToDS/FromDS data frames, ignoring multicast/broadcast/zero/BSSID/duplicates. The entry
   stays inside the existing 32 KiB `wifi_svc_t` budget (static-asserted), so AP+client targets
   can be chosen without a new service or unbounded memory.
4. **App flow and honesty.** `apps/app_wifi_attack` (id `deauth`, title `WiFi: Deauth`, launcher
   category `WiFi`, registered in `main/app_registry.c`) runs TARGET → SETUP → RUNNING → STOPPED.
   TARGET lists survey APs (numbered, SSID/channel/BSSID/PMF/clients) plus a channel-broadcast
   row; SETUP selects target, client (broadcast or a recorded client), channel (broadcast only),
   mode, reason (1–8, 15), interval (100/250/500/1000 ms) and duration (5/10/30/60 s) with
   defaults deauth/reason 7/250 ms/5 s. Starting opens a confirmation dialog that spells out
   target BSSID/client (or broadcast channel), mode, reason, interval, duration and the PMF
   warning; the dialog is the only path to `start_confirmed()`. Before opening the attack radio
   the survey service is stopped; the timer (`attack_tick`, a 20 ms esp_timer publishing
   `AKN_EVT_TICK`) runs only while RUNNING and is cancelled on stop or app exit. RUNNING shows
   active mode, target class/channel, BSSID/client or broadcast, reason/interval, sent/elapsed/
   remaining, `BACK stops now` and the PMF warning. BACK/OK during RUNNING stops the run; STOPPED
   shows stop reason and final counters; app exit (`on_stop`) stops the controller, closes the
   radio and cancels the timer even if the user holds BACK for the long-exit path. Identifiers
   are screen-only; logs carry counts, modes and status only.
5. **Tests.** `test_deauth_ctrl.c` covers validation, state/stop transitions, targeted/broadcast
   deauth/disassoc and channel-broadcast byte vectors, interval/counter accounting, deadline
   DONE without extra frame, stalled-clock TIMEOUT, TX error and argument/clock errors.
   `test_wifi_survey.c` covers bounded client tracking and filtering. `test_ui_wifi_attack.c`
   drives the real app at 240×240 with fake survey/attack ports and a fake clock: targeted
   disassoc with client selection, broadcast channel run, duration end, user stop, radio open
   failure, TX error, long-BACK exit during a run (radio/timer closed) and a no-identifier log
   scan. Radio policy/layer checks now pass with the new app and pure core.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Put the controller loop inside `app_wifi_attack.c` | State machine, timing, counters and frame emission need host tests without UI; a pure module with an injected clock/TX callback is directly testable. |
| Let the controller call `esp_wifi_80211_tx` directly | Violates layering/radio policy and breaks host tests; only the port may touch the radio. |
| Allow AP-only or unbounded continuous deauth | SECURITY_SCOPE §3.1/§8 requires target choice, duration bound and explicit stop; bounds live in the pure core, not only in the UI. |
| Keep promiscuous monitor on while transmitting | Not needed for TX, costs receive buffers and leaves an extra radio state to tear down; the port enables it only on request and close disables it. |
| Log target identifiers for debugging | Console logs are not screen-only (SECURITY_SCOPE §2); tests scan logs for identifiers. |
| Keep a background timer alive when leaving the app | SECURITY_SCOPE §4.1/§8 forbids hidden background continuation; `on_stop` and long-BACK stop the run and close the radio. |
| Expose a separate client-list API to the app | Keeping the bounded list in the existing AP entry avoids new service memory and keeps survey as the single source for targets. |
| Add new TX primitives to `check_radio_policy.py` | The existing `esp_wifi_80211_tx`, init/deinit/mode/start/stop/channel/promiscuous allowances in the attack port already cover the feature; no policy widening was needed. |

**Consequences.** The feature is host-verified (controller unit tests, UI tests on 240×240 with
sanitizers, survey client tracking, firmware Docker and kit builds). Real over-the-air client
disconnection and behavior against WPA2/WPA3-PMF APs remain hardware/HIL checks and are not
claimed as verified; the radio emulator image does not yet include a deauth scenario or fake
attack-port substitution, so emulator TOMLs and launcher row indices for the new app are not
updated/run. See `docs/VALIDATION.md` and `docs/V1_PLAN.md`.

**Revisit trigger.** HIL shows that a four-client bound misses needed targets, that 20 ms
tick granularity cannot meet the minimum interval, or that a real AP/client requires extra
802.11 frame fields (e.g. protected/management variants); or when an emulator deauth scenario
requires a fake attack-port substitution in the radio test image.

---

## ADR-0058 — Wi-Fi beacon spam / probe flood: pure builders and controller, honest frame-level app

**Status.** Accepted (AKN-0007 AC 1–5).

**Context.** AKN-0001/0057 provide pure 802.11 management builders (deauth, disassoc, legacy
probe request), the only permitted Wi-Fi TX port (`esp_wifi_80211_tx` behind
`akn_wifi_attack`) and a bounded deauth controller. V1 feature 3 requires configurable beacon
spam and probe request flood: fixed SSID list, generated random SSID and wildcard/list probe
modes, bounded rate and duration, channel selection and hopping, an explicit confirmation, a
visible channel and sent/elapsed counters, an immediate stop that returns the radio to a safe
state, and an honest statement that this is frame-level traffic, not continuous RF jamming
(SECURITY_SCOPE §3.1/§3.5/§8).

**Decision.**
1. **Pure frame builders.** `dot11_mgmt.c` adds `dot11_beacon_build()` (24-byte management
   header with broadcast addr1 and BSSID in addr2/3, 12-byte fixed parameters: LE64 timestamp,
   LE16 beacon interval, LE16 capability, then SSID, supported-rates and DS-channel IEs) and
   `dot11_probe_build()` (probe request header with broadcast addr1/addr3, raw SSID or empty
   wildcard, explicit channel). `dot11_mgmt_build()` keeps its legacy callers and vectors.
2. **Pure `flood_ctrl` core.** `components/akn_wifi_attack/flood_ctrl.c/.h` is an injected-
   clock/injected-callback state machine (IDLE → CONFIRMED → RUNNING → STOPPED) with no
   ESP-IDF headers or radio calls. Modes: `BEACON_FIXED` (cycles a bounded SSID list),
   `BEACON_RANDOM` (xorshift32 generated SSID, length 4–16 over the fixed `a–z0–9` alphabet,
   with a random locally administered unicast BSSID), `PROBE_WILDCARD` (empty SSID) and
   `PROBE_LIST` (cycles the SSID list). Bounds are validated in the core: interval 10–1000 ms,
   duration 100–60000 ms, dwell 100–10000 ms, 1–14 channels in 1–14, up to 8 SSIDs of ≤32
   octets (list modes require ≥1). Each tick applies the initial channel, hops on the dwell
   schedule (`step = elapsed / dwell`, independent of tick jitter), and sends at most one frame
   when due, scheduling the next due time as `now + interval`; stop reasons are done, user,
   error and timeout (deadline plus 1 s grace), with counters for frames sent, TX calls/errors,
   channel switches, elapsed and remaining time clamped to the duration. A zero RNG seed is
   replaced by a fixed default so the generator never locks at zero.
3. **App flow and honest label.** `apps/app_wifi_beacon` (id `beacon`, title
   `WiFi: Beacon/Probe`, category `WiFi`, registered in `main/app_registry.c`) has SETUP rows
   for mode, preset SSID count (2/4/6 from a fixed on-device list), channel (single 1–14 or
   hopping presets `1,6,11` / `1-13` at 500 ms dwell), rate (10/25/50/100/250/500/1000 ms),
   duration (5/10/30/60 s) and Start. Every screen carries `frame-level spam — not continuous
   RF jamming`. The confirmation names mode, channel, rate and duration before the radio is
   opened. RUNNING shows active mode, current channel and hop, SSID class, rate/duration,
   sent/elapsed/remaining, `BACK stops now` and the honest footer; the 10 ms `beacon_tick`
   esp_timer publishes `AKN_EVT_TICK` only while RUNNING. BACK/OK stops immediately (reason
   user); STOPPED shows reason and final counters. `on_stop` stops the controller, closes the
   radio and cancels the timer even on long-BACK exit. Preset SSID names are screen-only; logs
   carry mode labels, counts, channel/rate/duration and status only.
4. **No new radio calls.** The existing `akn_wifi_attack` port allowances (open/close,
   `set_channel`, TX) cover beacon/probe; `flood_ctrl` uses the same injected TX/channel
   callbacks, and `check_radio_policy.py`/`check_layers.py` pass unchanged.
5. **Tests and emulator TOMLs.** `test_dot11_mgmt` adds beacon/probe byte vectors and invalid
   arguments; `test_flood_ctrl` covers bounds, state, rate math, deadline/timeout, errors,
   hopping, list cycling, RNG/SSID limits and byte vectors; `test_ui_wifi_beacon` drives the
   real app at 240×240 with the fake port and clock (setup, confirmation, all modes, hops,
   duration/user/error/exit paths, no-SSID log scan). Explicit launcher-row references in
   emulator TOMLs were shifted for the added row (Settings 28, Storage 29, Modules 27); the
   emulator scenarios were not run.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Build frames and timing inside the app | Timing, bounds, SSID generation and frame bytes must be host-testable without UI or radio; the pure controller + builders follow the ADR-0057 pattern. |
| Reuse only the legacy `dot11_mgmt_build` probe path | It hard-codes DS channel 6 and has no beacon fixed parameters; separate pure builders keep explicit channel/timestamp/interval and leave legacy vectors intact. |
| Use `rand()` or an OS RNG for random SSIDs | Host tests need determinism; an explicit xorshift32 state seeded from config and zero-seed guard makes output reproducible and portable. |
| Allow alternate-channel or arbitrary SSID entry in V1 | A bounded on-device preset list and fixed hop presets keep the UI inside 240×240, avoid free-text scope, and enforce list limits in the core; arbitrary SSIDs can be revisited. |
| Call it a jammer or leave the label generic | SECURITY_SCOPE §3.5/§8 requires honest capability wording: valid 802.11 frames only, not continuous RF jamming. |
| Keep the tick running after stop/exit | SECURITY_SCOPE §8 forbids background continuation; the timer is cancelled and the radio closed on stop or `on_stop`. |

**Consequences.** Feature 3 is host-verified (builders, controller, UI on 240×240 with
sanitizers, firmware Docker + kit builds, policy/layer checks). Real over-the-air frame
observation on a second device and true TX timing remain HIL checks and are not claimed; the
radio emulator image has no beacon/probe scenario or fake attack-port substitution, so emulator
scenarios were not run and pre-existing UP-walk TOMLs remain stale from AKN-0006. See
`docs/VALIDATION.md` and `docs/V1_PLAN.md`.

**Revisit trigger.** HIL shows the generated frames or rate need extra IEs/fields (e.g. RSN or
extended rates), the 10 ms tick cannot meet the minimum interval on target, or the app needs
operator-entered custom SSIDs/channels; or when an emulator beacon/probe scenario requires a
fake attack-port substitution in the radio test image.

## ADR-0059 — Evil twin + captive portal: pure portal/DNS/controller cores, one AP/HTTP/DNS port and a confirmed single-radio app

**Context.** TASKS.md AKN-0008 (feature 4) needs a rogue softAP that serves a built-in captive
portal, redirects DNS to the device portal address and stores explicitly submitted forms on V1
storage, while keeping the radio policy (receive transports stay receive-only, attack code in
`akn_wifi_attack`) and the device's strict layer/no-IDF rules for pure cores. The same radio
cannot host the AP and run deauth/monitor at once, the board has one 240×240 panel, and no
captures may be silently lost or misreported when storage is exported or busy.

**Decision.**

1. **Pure cores in `components/akn_wifi_attack`.** `portal_core` embeds two short templates
   (`Wi-Fi login`, `router update`, POST `/submit` fields `username` and `password`, sized for
   the panel and self-contained), parses bounded `application/x-www-form-urlencoded` bodies
   (≤2048 bytes, ≤8 fields, names ≤24 `[A-Za-z0-9_.-]`, values ≤64, `+` and `%XX`, invalid
   escapes/NUL/empty segments rejected, output zeroed on error), escapes HTML, and formats the
   capture line with timestamp/client and escaped field values (`\"`, `\\`, `\xNN`).
   `captive_dns_core` parses a single uncompressed question (QR=0, opcode 0, qdcount=1,
   bounds-checked labels) and answers A/IN with the portal IP 192.168.4.1 (TTL 0, pointer
   answer, RD copied) and non-A queries NOERROR with no answers, tolerating trailing bytes.
   `portal_ctrl` is the IDLE→AP_STARTING→AP_UP→STOPPED state machine with config validation
   (SSID 1–32, channel 1–14, template id, open ignores password, WPA2 PSK 8–63 printable
   chars with NUL inside 64), client/capture counters, user/error stop reasons and
   caller-supplied timestamps (elapsed saturates rather than wrapping).
2. **One target-only port for AP, HTTP and DNS.** `components/akn_wifi_attack/port/wifi_ap_port.c`
   validates the config, starts the softAP (open or WPA2-PSK, `WIFI_MODE_AP`, RAM storage),
   `esp_http_server` (GET wildcard renders the template, POST `/submit` enforces the body
   bound, rejects malformed forms, gets the client IP from `getpeername` and invokes the
   capture callback) and a lwIP UDP/53 socket bound to the AP address. Partial failures unwind
   through one teardown path; `akn_wifi_ap_close()` is idempotent and stops DNS, HTTP, Wi-Fi
   and the netif together. Nothing runs before `akn_wifi_ap_open()` — never at boot.
   `esp_wifi_set_config` and `esp_wifi_ap_get_sta_list` were added to the radio-policy
   transmit allowlist for the Wi-Fi attack port with unit tests; no receive transport gained
   new calls.
3. **Capture store and app.** `portal_store` (in `apps/app_wifi_evil_twin`) carries captures over
   a bounded single-producer/single-consumer queue with atomics from the HTTP task to a worker
   started via `akn_app_worker_start`. The worker requires MOUNTED storage (exported maps to
   Busy, others to an error), picks the next free `portal_NNNN.txt` by scanning the captures
   directory, writes atomically via `akn_storage_open` and logs only the file name or error.
   `app_wifi_evil_twin` (id `eviltwin`, title `WiFi: Evil Twin`, category `WiFi`) selects a
   survey SSID or a manual SSID (bounded alphabet editor), channel 1–14, open/WPA2 with
   password editor, and template. The confirmation names SSID/channel/security/template, says
   captures are saved to storage and warns that the same radio cannot run the evil twin AP and
   deauth/monitor together; it stops the survey service before opening the AP. The running
   screen shows AP state/channel/security, SSID, portal `192.168.4.1`, clients, captures and
   saved count, a save-error line, and `BACK stops now`; a 500 ms tick refreshes it and starts
   the store worker while captures are pending. BACK/OK or `on_stop` stops the tick, closes
   AP/HTTP/DNS and flushes pending captures, with no background continuation. Logs never carry
   SSIDs, passwords or captured values.
4. **Tests and configuration.** `CONFIG_ESP_WIFI_SOFTAP_SUPPORT=y` is set in
   `sdkconfig.defaults` for both production and emulator images; `esp_http_server`, `esp_netif`,
   `lwip` and `esp_timer` are IDF components of the port's `PRIV_REQUIRES`. Host tests add
   `test_portal_core`, `test_captive_dns_core`, `test_portal_ctrl` and `test_ui_wifi_evil_twin`
   (240×240 with a fake AP/tick port, in-memory storage, confirmation line-fit, capture naming,
   busy error, WPA2 and exit-while-running); the radio-policy unit tests cover the two new
   allowlist entries. Explicit launcher-row references in five emulator TOMLs were shifted for
   the new app row (Settings 29, Storage 30).

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Serve templates from a filesystem or long HTML strings in the app | Two short embedded templates keep the portal inside the 2 KB buffer, fit the 240×240 device scope, and are host-testable without storage or lwIP. |
| Put HTTP/DNS/AP logic in the app or the pure cores | The radio policy and layer rules require all radio and network startup in the attack port; pure cores stay ESP-IDF-free for byte-level host tests. |
| Use `INADDR_ANY` for the DNS socket | Binding to the AP address keeps the responder on the AP interface and avoids answering on other interfaces. |
| Use a spinlock shared with the HTTP task for the capture queue | A worker flushing while the HTTP task queues under a spinlock risks priority inversion on the single core; a bounded SPSC atomic ring keeps the HTTP path wait-free and explicitly counts drops. |
| Trust the cumulative store counters as per-run captures | Store counters span the app session; the app snapshots the baseline at run start so a second run shows its own captures. |
| Auto-start the AP on app open or keep it after BACK | Explicit confirmation and stop/no-background rules in SECURITY_SCOPE §8 require confirmation before AP start and full teardown on stop or app exit. |

**Consequences.** Feature 4 is host-verified (pure cores, byte-level DNS vectors, UI on 240×240
with sanitizers, firmware and kit Docker builds, 152 host tests, 30/30 checks). HIL verification
of real phone association, captive DNS redirect and a portal POST on an owned network has not
been run and is not claimed; the radio emulator image has no fake AP/HTTP/DNS substitution, so
emulator scenarios were not run. The portal is plain HTTP by design (no HTTPS interception),
and WPA2-PSK passwords are held only in the app configuration and never logged.

**Revisit trigger.** HIL shows phone captive-portal detection needs additional DNS/probe
responses or redirects, storage throughput/queue limits are too small for bursty submissions,
or V1.1 wants user-stored portal templates, a client list view, or an emulator test image with
a fake AP/HTTP/DNS port.

## ADR-0060 — PMKID / EAPOL 4-way capture, trigger and hashcat-22000 / PCAP export

**Context.** TASKS.md AKN-0009 (feature 5) needs passive PMKID / EAPOL 4-way handshake capture
from the existing full-frame receive path, an optional short deauth trigger, and export of
hashcat mode 22000 lines plus PCAP files to V1 storage, while keeping the receive-only
transports untouched, the radio policy intact, pure cores ESP-IDF-free and every identity or
key material off the console. Offline cracking must stay a PC task; WPA3/SAE is out of scope;
the same radio cannot run capture/trigger and the evil-twin AP together.

**Decision.**

1. **Pure EAPOL/PMKID dissection in `components/akn_wifi`.** `eapol_core` parses a complete
   802.11 Data/QoS-Data frame (ToDS xor FromDS, unprotected, header length incl. QoS/HT where
   present), requires LLC/SNAP `AA AA 03 00 00 00 88 8E`, EAPOL type 2 and RSN descriptor
   type 2, bounds-checks the declared EAPOL/Key Data lengths, classifies M1–M4 from Key Info
   install/ack/secure/mic bits, reads replay counter, nonce, MIC, AP/STA MACs from the DS
   bits, and extracts a PMKID KDE (`0xDD 0x14 00 0F AC 04` + 16 bytes) from Key Data.
   Management frames (WPA3/SAE auth), protected/encrypted data, non-EAPOL payloads and other
   descriptor types return `NOT_FOUND` (skipped); malformed/truncated frames return
   `INVALID_ARG`; EAPOL frames over `EAPOL_MAX_LEN` (512) return `NOT_SUPPORTED`.
   `eapol_handshake_t` pairs messages per (AP, STA), resetting on a peer change, and exports
   the best available pair with ANonce from M1/M3 and MIC/EAPOL from M2/M4 using hashcat
   message pair codes 00 (M1+M2), 01 (M1+M4), 02 (M2+M3), 03 (M3+M4). `eapol_survey_ssid()`
   reads the ESSID for a BSSID from the existing survey snapshot.
2. **Pure hashcat 22000 writer/validator.** `wpa22000` formats the PMKID form
   `WPA*01*PMKID*MAC_AP*MAC_STA*ESSID***` and the EAPOL form
   `WPA*02*MIC*MAC_AP*MAC_STA*ESSID*NONCE_AP*EAPOL*MESSAGEPAIR` with lowercase hex, fixed
   field lengths (32/12/12/≤64/64/2·EAPOL/2), and validates lines on read-back (signature,
   kind, field count, hex lengths, empty trailing fields on PMKID lines, message pair 0–3).
   The EAPOL field is the complete EAPOL frame including its 4-octet header.
3. **Trigger wrapper and capture radios.** `trigger_ctrl` (in `akn_wifi_attack`) wraps
   `deauth_ctrl` with a short handshake-trigger policy: reason 7, interval 100–1000 ms and
   duration 500–3000 ms (a 5 s deauth legal in AKN-0006 is refused), same MAC rules,
   confirmation/PMF wording and immediate user stop; frames still come from
   `dot11_mgmt_build()`. Passive capture keeps the survey receiver running and pins it to the
   target channel (`akn_wifi_pin_channel`/`wifi_svc_pin_channel`) while the app visits the
   full-frame ring (`akn_wifi_capture_visit`). Trigger mode stops the survey first, opens the
   existing attack port (the only `esp_wifi` caller) on the channel, enables monitor mode and
   polls a new bounded 4-frame RX queue filled by the port's promiscuous callback (PSRAM with
   internal fallback; one staging frame in BSS) while the trigger sends its burst; both paths
   close/unpin the receiver and stop the tick on stop or app exit. No new radio-policy call
   is introduced (`set_promiscuous_rx_cb`/`set_promiscuous_filter` were already allowlisted
   for the attack port).
4. **Capture app and storage export.** `app_wifi_pmkid` (id `pmkid`, title
   `WiFi: PMKID/Handshake`, category `WiFi`) selects a survey AP, channel 1–14, Passive or
   Trigger (1/2/3 s), and confirms with SSID/channel/BSSID, bounded-deauth target (client or
   broadcast), the AKN-0006 PMF warning, and `same radio: no AP mode`. Setup/running footers
   state `single radio: no AP mode` and `cracking is a PC task`; the running/stopped screens
   show frame/EAPOL counters, capture type `PMKID` vs `handshake`, and the export path, with
   `BACK stops now`. A run finishes when a PMKID KDE or a pairable handshake is captured, or
   after trigger duration + 3 s grace, on user stop, or on radio/trigger error.
   `pmkid_store` writes `captures/<ssid up to 8 safe chars>_<bssid4>_<pmkid|hs>_NNNN.22000`
   and the matching `.pcap` (existing `pcap_writer` core, LINKTYPE_IEEE802_11) through
   `akn_storage`, then reads both back: the line is parsed/compared field by field and the
   PCAP global/packet headers and EOF are checked; failures remove partial files and report
   Busy/State/I/O. Logs carry counts, modes, capture type and error labels only — never
   SSIDs, MACs, PMKIDs, MICs or EAPOL bytes.
5. **Tests and emulator TOMLs.** `test_eapol_core`, `test_wpa22000`, `test_trigger_ctrl` and
   `test_ui_wifi_pmkid` (240×240 with fake survey/attack/storage ports, export read-back and
   no-identifier log scan) plus the pinned-channel check in `test_wifi_svc`; explicit
   launcher-row references in emulator TOMLs were shifted for the added app row (Settings 30,
   Storage 31, Modules 28). Emulator scenarios were not run.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Put EAPOL parsing or line formatting in the app | Pure cores in `akn_wifi` are host-testable without UI/radio and follow the existing dissector/writer layout; the app only orchestrates. |
| Parse the EAPOL payload inside `dot11_frame` / the guarded survey path | The survey path intentionally never surfaces frame bodies; a separate pure core keeps SECURITY_SCOPE §2's survey rule and the radio policy checks intact. |
| Pair handshake inside the port or UI callbacks | Pairing and message-pair selection are byte-level state that must be host-tested deterministically; `eapol_handshake_t` is pure and carrier-free. |
| Reuse deauth_ctrl directly from the app with no wrapper | The trigger must enforce a shorter duration policy than general deauth and keep the same confirmation/stop language; `trigger_ctrl` makes that refusal host-testable. |
| Add a second radio init path in the app | All `esp_wifi` calls stay in `akn_wifi_attack`'s port; adding the RX queue there reuses its lazy open/close symmetry and keeps the receive transport untouched. |
| Emit hashcat lines from a partially captured EAPOL or without read-back | Hashcat silently rejects malformed lengths; strict field/hex validation, write + read-back comparison and PCAP header checks make a reported save trustworthy. |
| Use a different PCAP writer for EAPOL frames | The existing `pcap_writer` already emits LINKTYPE_IEEE802_11 records with truthful lengths; reusing it avoids divergent formats. |

**Consequences.** Feature 5 is host-verified (parser/writer/trigger vectors, pairing, UI on
240×240 with sanitizers, firmware and kit Docker builds, 156 host tests, 30/30 checks,
radio/layer policy green). HIL on an owned WPA2 network — real PMKID/M1–M4 capture, hashcat
mode 22000 reading the exported file and a pcap tool parsing the `.pcap` — has not been run
and is not claimed; the radio emulator image has no fake attack-port RX substitution, so
emulator scenarios were not run. Key material stays in bounded RAM/PSRAM until exported and
is never logged; offline cracking remains a PC task.

**Revisit trigger.** HIL shows the single-port RX queue drops handshake messages (needs a
larger/PPS-aware queue or a dedicated callback into the capture store), the 20 ms tick cannot
service trigger sends promptly, hashcat rejects a field variation from real-world M1–M4
frames, or the emulator gains a fake attack-port RX substitution to script the capture path.

## ADR-0061 — BLE Scanner + Advertising Spam: parsed advertisements, pure spam controller and single-radio app

**Context.** TASKS.md AKN-0011 (feature 6) needs a passive BLE scanner that exposes the
advertisement contents beyond address/name/RSSI, and an advertising-spam app that drives the
AKN-0010 builders and policy/arbiter through explicit confirmation, bounded parameters and
visible counters. The single 2.4 GHz radio cannot scan and advertise at the same time, the
passive scan transport must stay receive-only, and spoofed device names must stay neutral
rather than impersonating real brands.

**Decision.**

1. **Scanner AD parsing in `components/akn_ble`.** `ble_adv` now parses 16-bit and 128-bit
   UUID lists (complete/incomplete), Service Data `0x16` and exposes
   `ble_adv_parse_ad()` for a raw AD section; `ble_adv_t` carries the 128-bit UUID list,
   service-data bytes and a `ble_beacon_t` detection (iBeacon manufacturer `0x004C` with
   `02 15` header, Eddystone `0xFEAA` service data split into UID frame `0x00`, URL frame
   `0x10` or other) with `ble_beacon_str()`. `ble_svc_on_report_at()` adds `last_seen_ms`,
   `seen_count` and the latest raw AD (clamped to 31 octets) to each bounded scan-table
   entry; the L3 service passes `akn_hal_now_us()/1000` and the old callback wraps it with
   `now_ms = 0`. The scan path stays passive/receive-only.
2. **Pure spam controller in `akn_ble_attack`.** `ble_spam_ctrl` owns the five modes
   (`ADV_FLOOD`, `UUID_SPAM`, `NAME_SPOOF`, `IBEACON`, `EDDYSTONE`), default parameters and
   two presets (iBeacon UUID/major/minor/TX and Eddystone URL/TX overrides), and composes
   every payload through the existing `adv_build` builders. `NAME_SPOOF` uses only neutral
   example names (bench/demo/sensor labels), never real brand names. `confirm()` validates
   the mode, applies the AKN-0010 policy and builds the first payload; `start()` calls
   `ble_radio_adv_begin()`; `tick(now_us, tx, ctx)` uses caller-supplied time, sends on the
   effective interval, renews the burst allowance via `ble_radio_adv_renew_payload()` only
   when the payload changes (an unchanged iBeacon payload reuses the configuration), counts
   sent advertisements and elapsed/remaining time, and transitions
   `IDLE → CONFIRMED → RUNNING → STOPPED` with `NONE/DONE/USER/ERROR/BURST` stop reasons;
   every stop releases the arbiter. `scan_begin()`/`scan_end()` forward to the shared
   arbiter so TX is refused while the scan owns the radio.
3. **Single-radio hand-off in `app_ble`.** On entry the app starts the passive scan and
   claims scan ownership. A confirmed spam start stops the scan, releases scan ownership and
   only then begins advertising; a refused/failed start restores the scan. Stopping by
   BACK/OK, duration end, burst/error or app exit stops the tick, closes the advertising
   port and releases the arbiter, then resumes the scan when returning to the scanner; the
   app never starts scanning or TX at boot.
4. **New app and UI.** `app_ble` (id `ble`, title `BLE: Scanner/Spam`, category `Bluetooth`,
   launcher list row) has scanner list (address/type/name/RSSI/last seen/seen count, final
   spam row), device detail (address, type/RSSI, name, last seen/seen count, flags, UUID16,
   UUID128, manufacturer data, service data, beacon label), spam setup (mode, preset,
   interval, duration, burst, start), an explicit confirm dialog naming mode/rate/burst/
   duration and `TX while scanning is not possible`, a running screen (mode, rate/burst, sent,
   elapsed/remaining in tenths, `scan off: TX owns radio`, `BACK stops now`) and a stopped
   screen (stop reason, counters, scan resumed/off). Device names, addresses and payload
   bytes never enter console logs.
5. **Tests and docs.** `test_ble_adv` adds 128-bit UUID/Service Data/Eddystone and iBeacon/
   `parse_ad` vectors; `test_ble_svc` covers timestamp/count/latest-AD; new
   `test_ble_spam_ctrl` covers presets, all payload modes, confirm/arbiter refusal, tick
   schedule/stop reasons, burst budget, error and restart policy; new `test_ui_ble` (240×240
   with fake scan/attack/tick ports) covers scanner/detail, setup/confirm, running counters,
   stop/done/error/exit, scan stop/resume and no-identifier logs. `docs/ble-format.md`,
   `SECURITY_SCOPE.md` §3.3/§8, README, V1_PLAN, ARCHITECTURE and VALIDATION stay in sync;
   emulator TOML registry/launcher references are updated best-effort. No radio-policy
   allowlist change (the attack port's NimBLE calls are unchanged).

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Put spam modes/payload selection in the app | Pure host-testable controller keeps every mode vector and policy interaction deterministic without UI or NimBLE. |
| Use real consumer brand names for name spoofing | SECURITY_SCOPE §3.3 boundary and safer behaviour: neutral example names demonstrate the mode without impersonating real devices. |
| Let the app start advertising without releasing the scan arbiter | The shared radio and AKN-0010 arbiter must refuse TX while scanning; explicit hand-off keeps the refusal host-testable and prevents hidden corruption. |
| Renew the burst allowance on every tick | An iBeacon payload is constant; renewing per tick would burn the 32-payload budget in seconds without changing the advertisement. |
| Extend the scan transport with active scanning or TX | The BLE scan transport is receive-only by policy; only `akn_ble_attack/port` may advertise. |

**Consequences.** Feature 6 is host-verified (158/158 host tests, including the new spam
controller and 240×240 UI suites, firmware and kit Docker builds, 30/30 checks, radio/layer
policy green). HIL observation of the emitted advertisements with a phone BLE scanner has
not been run and is not claimed; emulator scenarios were not run (launcher TOMLs were
already stale for earlier added apps and only best-effort updated). Scanner and spam state
remain bounded static/PSRAM memory; no identifiers or payloads are logged.

**Revisit trigger.** HIL shows a phone cannot observe a mode due to payload/interval
mismatch, the scanner table needs more than its bounded capacity on real deployments, or
the app/controller split needs an explicit stop reason for radio eviction when Wi-Fi or
another BLE service claims the shared radio.

## ADR-0062 — BLE GATT Explorer: pure formatting/model/state core, audited NimBLE client port and confirmed app flow

**Context.** TASKS.md AKN-0012 (feature 7) needs the ESP32-S3 to connect to an owned BLE
peripheral, enumerate its GATT services and characteristics with UUIDs and decoded
properties, optionally read one characteristic explicitly, and disconnect cleanly on
BACK/timeout. The passive scan transport stays receive-only (ADR-0027/0049), advertising TX
belongs to the attack port (ADR-0053), the 2.4 GHz radio is single-owner, and the scanner
app already holds the confirmed target list. The emulator models neither the BT controller
nor RF, so the GATT port needs its own fake seam; HIL against an owned peripheral is a
separate physical gate.

**Decision.**

1. **New L3 component `components/akn_ble_gatt`.** `gatt_core.c` is a pure, host-tested
   core: UUID text formatting (`0xXXXX` for 16-bit, `0xXXXXXXXX` for 32-bit, full dashed
   lowercase for 128-bit; little-endian 128-bit conversion from NimBLE), property bit-mask
   decoding into `BROADCAST/READ/WRITE_NO_RSP/WRITE/NOTIFY/INDICATE/SIGNED_WRITE/EXTENDED`,
   a bounded model (12 services, 32 characteristics, flat arrays with per-service ranges),
   service/characteristic/value line formatting, and the `IDLE→CONNECTING→DISCOVERING→READY→
   DISCONNECTED` state machine with wrap-safe 10 s connect/discovery deadlines, user cancel
   and remote/error disconnect reasons. No ESP-IDF header and no radio call. `check_layers.py`
   and ARCHITECTURE §10 classify it L3.
2. **NimBLE client port in `port/ble_gatt_port.c`.** Target-only, lazy host bring-up that
   reuses the observer transport's session when already enabled; connects to the selected
   address with `ble_gap_connect` (central role, 10 s duration), discovers all primary
   services (`ble_gattc_disc_all_svcs`) and each service's characteristics
   (`ble_gattc_disc_all_chrs`), copies the bounded model and status under a short critical
   section, and disconnects with `ble_gap_conn_cancel`/`ble_gap_terminate`. One optional
   `ble_gattc_read` is exposed after explicit user confirmation; there is no write,
   notify-subscribe, pairing or hidden GATT call in the API. `sdkconfig.defaults` adds
   `CONFIG_BT_NIMBLE_ROLE_CENTRAL=y` and `CONFIG_BT_CTRL_BLE_MASTER=y` (the host still never
   starts at boot).
3. **Radio policy and single-radio arbiter.** `scripts/check_radio_policy.py` allows
   `ble_gap_connect`, `ble_gap_terminate`, `ble_gap_conn_cancel`, `ble_gap_disc*`,
   `ble_gattc_*`, `ble_hs_synced`, `ble_hs_id_infer_auto`, `ble_hs_mbuf_to_flat` and
   `esp_bt_controller_get_status` only under `components/akn_ble_gatt/port`; the receive
   transports stay unchanged. The shared arbiter in adv_policy.c gains `BLE_RADIO_CONNECT`:
   scan and advertising are refused while connected, a connection is refused while scanning
   or advertising, and only `connect_end()` releases it. The app stops and releases the
   passive scan before connecting and resumes it after disconnect.
4. **UI inside `app_ble`.** Device detail gains `OK: GATT explore`; it opens an explicit
   confirmation (`connect to <addr>`, `owned/target device only`, `scan stops while
   connected`). Screens: CONNECTING / DISCOVERING (timeout countdown, `BACK: cancel`),
   SERVICES (UUID, handle range, characteristic count), CHARS (UUID, value handle, decoded
   properties), CHAR detail (`OK: read` only when READ is set; write-only characteristics
   refuse with an alert; separate read confirmation dialog; `READING...` then `VAL <hex>`),
   and DISCONNECTED (`REASON user/timeout/remote/error` with message, `OK/BACK: scanner`).
   BACK steps up and BACK on SERVICES disconnects; app exit cancels an active connection.
   Console logs carry indices, handles, counts and the explicit read result only — never
   addresses, names or UUIDs.
5. **Tests, emulator seam and docs.** `test_ble_gatt` covers UUIDs, properties, model bounds,
   lines/values and every state-machine transition/timeout boundary; `test_ble_adv_policy`
   covers connect arbiter refusals; `test_ui_ble` (240×240) covers the full GATT flow,
   read confirm/result, write-only refusal, user cancel, connect/discovery timeouts,
   synchronous failure, remote disconnect and the no-identifier log scan. The radio
   emulator image gets a fifth substitution, `akn_ble_gatt` from
   `test/emu/radio_image/components/` (fake port with the production pure core), with the
   `check_emu_image.py` contract/tests updated and scenario `test/emu/radio/v10-ble-gatt.toml`).
   `docs/ble-format.md`, SECURITY_SCOPE §3.3/§8, README, V1_PLAN, ARCHITECTURE and VALIDATION
   stay in sync.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Put connect/discovery formatting and state transitions in the app | Pure host-testable core keeps UUID/property/model/timeout behaviour deterministic without UI, NimBLE or a radio. |
| Give the GATT client its own transport directory or reuse `akn_ble_transport` | The scan transport is receive-only by policy; a separate `akn_ble_gatt` component with its own port and policy allowance keeps the receive-only guarantee intact and is classified as an observation/defence tool rather than an attack port. |
| Expose GATT write/notify-subscribe or pairing | Out of scope and risky: explicit read is the only operation needed; keeping the port API free of writes prevents hidden side effects and matches SECURITY_SCOPE §3.3. |
| Allow scanning while connected | The ESP32-S3 has one 2.4 GHz radio; the same arbiter refuses scan during connect and the app stops/releases the scan first. |
| Compile the GATT port into the production image without a fake seam | The emulator has no BT controller; an explicit fake seam in the radio image keeps the fake path contract-checked and separate from the real port. |

**Consequences.** Feature 7 is host-verified (UUID/property/model/state tests, 240×240 UI
flow including confirm/read/timeouts/errors, radio/layer policy and emulator-contract tests,
firmware, kit and radio emulator builds). The new emulator scenario was written but not
executed; HIL connect/service discovery against an owned BLE peripheral has not been run
and is not claimed. `check_emu_image.py --image radio` reports a pre-existing
`SPIFFS_OBJ_NAME_LEN` difference between the committed root sdkconfig and fresh defaults,
unrelated to this change. Model/status memory is bounded static/PSRAM; no device identity
is logged.

**Revisit trigger.** HIL shows a real peripheral needs a different connection parameter,
MTU/notification handling, or a larger service/characteristic table; or the product needs
authenticated reads/writes, which requires its own ADR and security review.

---

## ADR-0063 — NFC/RFID ISO14443A Toolkit completion: inferred type actions, verifiable metadata dump and block reads

**Status.** Accepted (AKN-0014 AC 1–5). Extends ADR-0054's MIFARE core and ADR-0020's Type 2
core; no card emulation, UID change/spoofing, DESFire or LF work is added.

**Context.** AKN-0013 delivered the RC522 MFAuthent driver, dictionary dump/write flow and
the `akn-mifare 1` format, but the toolkit was incomplete against AKN-0014: the tag view did
not show the UID length, inferred-type labels could not distinguish unknown from
unsupported, actions were not type-gated, the Type 2 NDEF capacity was not visible on screen
and write errors only reached the console; MIFARE dump metadata had no timestamp or explicit
per-sector status, there was no parser/read-back check and no app-level block read. The UI
also carried only a single `No emulation (RC522)` row instead of the two required limits.

**Decision.**
1. **Pure type labels and action masks.** `nfc_types.h`/`nfc_ident.c` gain
   `nfc_tech_label()` (`MIFARE Classic 1K/4K/Mini`, `NTAG213/215/216`,
   `MIFARE Ultralight`, generic `Type 2 tag`, `unsupported (ISO-DEP)`, `unknown` — never a
   guessed product) and `nfc_tech_tools()` (Type 2 → NDEF read/write/dump; Classic →
   MIFARE tools; unknown/unsupported → none). The tag view shows `Type`, `UID (N B)`,
   ATQA/SAK, geometry (`pages`/`blocks`), `NDEF cap`, NDEF summary/records and a `Status`
   row; actions are emitted only for the inferred mask. Type 2 write outcomes map to
   `too big`, `protected`, `verify failed`, `tag gone`/`tag changed` on that row as well as
   the existing console logs. `nfc_writer.c` needed no protocol change; host tests add the
   WRITE status-NAK/ACK failure and capacity-refusal-no-write cases.
2. **MIFARE dump metadata, parser and read-back verification.** `mifare_dump_t` gains
   `uptime_s` (monotonic seconds since boot — the board has no RTC) and `sector_ok[]`.
   `akn-mifare 2` adds header lines `date uptime <n>s`, `keys <n>`, `failed <n>` and a
   trailing `ok|fail` on each sector line; the dictionary (13 documented defaults) is listed
   in `docs/nfc-format.md`. `mifare_dump_parse_feed()/finish()` and the one-shot
   `mifare_dump_parse()` validate header, geometry, dictionary index/key match, statuses,
   metadata counts and every block, rejecting malformed, truncated or trailing input. The
   app worker reads the saved `captures/mf_NNNN.mfd` back through the parser, compares it
   field-for-field with the dump and logs `mifare saved <name> read back match` only on an
   exact match (`mifare verify failed <name>` otherwise).
3. **Block read on the service and app.** `akn_nfc_mifare_read_block(block, out)` and
   `akn_nfc_mifare_read_result()` reuse the dictionary session and existing MIFARE
   events/busy gating; the MIFARE tools list `Read block <n>` and `Write block <n>` rows
   (trailer write still double-confirmed with the explicit ARM step). The tag view and
   MIFARE screen carry two one-line disabled notices that fit 240×240 whole:
   `No card emulation (MFRC522)` and `Nested/hardnested: PC only`.
4. **Tests and docs.** `test_nfc_ident` covers labels/action masks for every inferred type;
   `test_mifare` covers `akn-mifare 2` metadata, one-shot and byte-wise parser round trips
   and malformed/truncated/trailing rejection; `test_ui_nfc` and `test_ui_narrow_nfc`
   (240×240) cover the new rows, status/capacity, block read/write/ARM flow, dump parse and
   the honesty notices. `docs/nfc-format.md`, `SECURITY_SCOPE.md` §3.4, `VALIDATION.md`,
   `V1_PLAN.md`, `README.md`, `ARCHITECTURE.md` and `TASKS.md` stay in sync.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Keep `akn-mifare 1` and append metadata outside a versioned format | A changed line set needs a strict parser contract; `akn-mifare 2` lets the parser reject old/incomplete files and verify metadata counts. |
| Store a wall-clock date | The board has no RTC and no time source; a fabricated calendar date would be dishonest. Monotonic uptime seconds is truthful and documented. |
| Verify the dump only by length/hash | The strict parser proves the keys/geometry/statuses/blocks are readable and internally consistent, matching the project's read-back pattern for other captures. |
| Add a separate block-read screen | Two rows per block on the existing MIFARE tools list keeps one navigation model and makes read/write obvious without extra UI state. |
| Show long paragraph notices | The 240×240 menu holds compact single-line rows; the chosen wording states both limits whole without clipping. |

**Consequences.** AKN-0014 is host-verified end to end over the existing fake PN532/RC522
and UI ports; firmware and kit builds pass and no radio/layer/LF lock changes. Real-card
behaviour (MFAuthent timing, clone quirks, card types present) remains unverified until HIL
with a real RC522; the type list is the documented inference, not a guarantee for unknown
SAK/ATQA combinations.

**Revisit trigger.** HIL shows a real card's SAK/GET_VERSION needs a new inferred type or
action, a newer dump field is needed (bump `akn-mifare`), or card emulation/key recovery is
requested (new V2 scope and ADR).

---

## ADR-0064 — IR Learn/Replay and `.ir` profile manager completion

**Status.** Accepted (AKN-0015 AC 1–5). Builds on ADR-0019; the timing/codec core, RMT
port, `.ir` format and transmit gate are unchanged in substance.

**Context.** V0.3 delivered the NEC/NECX/RC5/RC6/SIRC/raw codecs, RMT receive/transmit and
the basic receive-first IR app; AKN-0305/0306 added receive, auto-numbered save, browse and
confirmed replay. AKN-0015 (feature 9) requires a complete learn flow (protocol,
address/command and a scrollable raw timing view, capture timeout/cancel, raw captures
labelled honestly), replay with a stop path and on-screen result, named `.ir` profiles
(list/save-as/rename/delete with clean name/conflict/storage-busy errors), honest absent
hardware messages, and host tests.

**Decision.**
1. **Pure profile naming (`ir_profile.c/h`).** A profile is `<base>.ir`; the base is
   1–29 characters of `[A-Za-z0-9._-]`, not starting with `.`, so the full name stays
   inside the storage 32-character rule and cannot leave `captures/`. Conflicts are
   compared case-insensitively (FAT). Invalid names return a short reason (`empty`,
   `too long`, `starts with .`, `bad char`). The `akn-ir 1` file format is unchanged;
   a capture no decoder accepts is written as `protocol RAW` and shown as
   `unknown (raw)` on screen. `akn_storage_rename()` becomes a public file call next to
   remove/list (honouring the EXPORTED `AKN_ERR_BUSY` rule).
2. **Learn view and raw timing detail.** The learn view has explicit `Learn`
   (listening/idle/timeout), `Save last`, `Save as...`, `Browse saved`, the always-on
   hardware notes (`IR HW optional`, `Flying Fish not IR RX`) and the captures with
   `unknown (raw)` for undecoded signals. A target-only 200 ms tick (`ir_tick.c`, no-op
   host stubs) drives a 15 s learn timeout that stops RX, logs `irapp: learn timeout` and
   clears the listening state; a capture resets the deadline and the `Learn` row cancels
   and restarts listening. OK on a capture opens its detail menu: Protocol, Address,
   Command (or `-`), Carrier, Durations, then the full mark/space timing list as
   selectable menu rows so UP/DOWN scrolls it on 240×240, plus Send / Save / Save as.
3. **Optional hardware, per direction.** `akn_ir_init()` brings RX and TX up
   independently and exposes `akn_ir_rx_available()` / `akn_ir_tx_available()`;
   `akn_ir_fitted()` is both. A missing pin or failed channel logs
   `ir: receiver not fitted` / `ir: transmitter not fitted` (neither: `ir: not fitted`).
   `module_bridge` confirms the TX and RX capability bits separately; the IR app has no
   `caps_required` so it opens and reports `IR receiver not detected` /
   `IR transmitter not detected` (disabled rows) and refuses Learn/Send with the same
   wording instead of disappearing from the launcher. Detection is channel-level (board
   pin wired and RMT channel up): a passive receiver/LED cannot be sensed electrically,
   so an unwired module is never claimed as present. Flying Fish obstacle sensors are
   never used as an IR receiver; the UI and docs state this.
4. **Replay stop path and visible result.** `akn_ir_transmit_stop()` sets a stop flag;
   the IR task waits in 20 ms slices and aborts the RMT channel, logging `ir: tx stopped`
   and publishing `AKN_IR_EVT_TX_STOPPED`. The transmit gate (≤ 1 s total, ≤ 3 repeats,
   30–60 kHz, ≥ 1 s interval, odd durations ≥ 50 µs) and the confirmation naming the
   signal and `Own devices only` remain enforced before every send. A profile's action
   screen has `Send`, `Stop TX` (enabled only while sending), `Rename`, `Delete` and a
   `TX status` row (idle/sending/sent/stopped/failed/busy/no transmitter) updated with the
   result; logs read `irapp: sent|send failed|send stopped: <name>`.
5. **Profile manager.** Browse lists valid `.ir` names (invalid parsed files stay
   disabled), with a `Status` row (ready/no card/exported/profile result). Selecting a file
   opens its actions; Rename and Save as open a modal name editor (LEFT/RIGHT cursor,
   UP/DOWN character, OK confirm, OK long delete, BACK cancel). Save-as writes atomically
   on the app worker; rename/delete check existence/conflicts case-insensitively and
   re-list. Storage not mounted or exported over USB is refused with
   `irapp: <op> refused: storage busy: exported over USB` and an on-screen
   `busy: exported` status; worker failures log `irapp: <op> failed: <why>`.
6. **Tests and docs.** `test_ir_profile` covers name rules/build/base extraction and the
   `.ir` round-trip for NEC/NECX/RC5/RC6/SIRC-12/15/20, NEC repeat and raw; `test_ui_ir`
   (320-wide port) covers learn/decode/detail/raw rows, timeout/cancel, absent hardware
   both/partial, browse/send/cancel/busy/guard refusals, stop path, save-as/rename/delete,
   invalid/conflict names and exported/BUSY storage; `test_ui_narrow_ir` asserts the
   240×240 rows and scrollable raw timing detail. `docs/ir-format.md`, `TASKS.md`,
   `README.md`, `docs/V1_PLAN.md`, `docs/VALIDATION.md`, `ARCHITECTURE.md` and
   `SECURITY_SCOPE.md` stay in sync.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Keep auto-numbered `ir_NNNN.ir` only and hide rename/delete behind undocumented keys | The feature's profile manager must be discoverable on a 6-key UI; an explicit action screen with a visible editor is testable and clear at 240×240. |
| Keep `caps_required = IR_TX | IR_RX` and let the launcher dim IR when a half is absent | Then the operator never reaches the screen that could explain which half is missing; optional external hardware deserves an in-app honest message. |
| Abort RMT from the calling task with `rmt_disable()` | RMT handle ownership is the IR task's; a cooperative stop flag checked in short wait slices keeps one owner and still aborts within 20 ms. |
| New `.ir` version for profile metadata | The format is deliberately timings-first and re-derived; names live in the file system, so no format bump is needed and V0.3 files round-trip unchanged. |
| Use the Flying Fish obstacle sensors as a remote receiver | They are proximity/obstacle sensors, not 38 kHz demodulating IR receivers; the UI and scope list state the limit. |

**Consequences.** AKN-0015 is host-verified end to end (160 host tests, production and kit
firmware builds, repository checks); the `.ir` format stays round-trip compatible with V0.3
fixtures. HIL with a real 38 kHz receiver module and an IR LED/BC337-40 driver remains the
physical gate and was not run; optical IR, carrier/duty and real-remote decoding are not
claimed. Existing emulator v03 scenarios' key sequences follow the new profile action
screen and were not re-run for this change.

**Revisit trigger.** HIL shows decoding/timing needs a protocol variation or wider
tolerance, a real remote needs repeat-frame replay beyond the guard limits (which requires
a security review and new ADR), or profile metadata (labels/notes) is wanted in the file
format (would bump `akn-ir`).

---

## ADR-0065 — Network Toolkit core: station connect, bounded discovery and `akn-net 1`

**Status.** Accepted (AKN-0016 AC 1–5). Extends ADR-0049's radio policy with a station-only
call set; uses ADR-0002 storage for the result report.

**Context.** V1 feature 10 needs station-mode network discovery on local authorised
networks while the Wi-Fi receive transport stays receive-only (`WIFI_MODE_NULL`) and the
attack ports remain unchanged. The ESP32-S3 has one radio: STA cannot run with monitor, AP
or the Wi-Fi attack apps. The core must be host-testable with no ESP-IDF/lwIP headers, and
every network operation must be bounded, stoppable and honest about failures.

**Decision.**
1. **Component and layering.** New L3 component `akn_net_toolkit`: pure cores
   `net_subnet.c` (IPv4 parse/format, CIDR/mask math, sweep plan), `net_portscan.c`
   (range parse, bounded plan/results), `net_dns_codec.c` (A/AAAA/PTR query and response
   parser with compression safety), `net_conn.c` (STA state machine, credential validation,
   reason-code mapping), `net_op.c` (operation state machine with external `now_us` and
   send/reply callbacks), `net_fmt.c` and `net_report.c`; `port/net_toolkit_port.c` is the
   only file that calls `esp_wifi`, `esp_netif` or lwIP. The port brings the station up
   lazily on a confirmed connect in `WIFI_MODE_STA`, learns the IPv4/prefix/gateway/DNS from
   DHCP, uses `esp_ping` for bounded ICMP echo, lwIP `etharp_get_entry()` for the ARP
   snapshot, a non-blocking TCP connect with `select` timeout, and the component's own
   UDP/53 query/response codec (A, AAAA and PTR; lwIP `dns_gethostbyname` supports only A).
   Successive port calls are bounded (ICMP timeout, TCP timeout, DNS timeout); disconnect
   or app exit unregisters handlers, stops/deinitialises Wi-Fi, destroys the netif and
   resets the state to idle. No HTTP/TLS here (AKN-0017).
2. **Radio policy amendment.** `scripts/check_radio_policy.py` adds a `STA_CALLS` set for
   `components/akn_net_toolkit/port` only: the Wi-Fi init/mode/config/start/connect/
   disconnect calls (`esp_wifi_scan_start` listed for the same station path), `esp_netif_*`
   station/netif calls and `esp_ping_*`. The radio-call pattern includes `esp_netif_` and
   `esp_ping_`; the evil-twin port's existing `esp_netif_*` calls are listed in its
   unchanged attack-port set. A mode check requires the toolkit port's `esp_wifi_set_mode`
   to be `WIFI_MODE_STA` only; the component's pure cores are checked to contain no
   ESP-IDF/lwIP header and no radio call. The receive transports, the `WIFI_MODE_NULL`
   rule and the attack ports are unchanged. Unit tests cover all of these.
3. **Bounded operations and stop paths.** Ping sweep accepts at most a `/24` (254 targets),
   a 200 ms per-host timeout and a 45 s overall cap; TCP connect scan accepts at most 1024
   ports, a 300 ms per-port timeout and a 60 s cap; DNS lookup has a 3 s timeout and stores
   at most 8 answers; ARP stores at most 16 entries. Scans run on the app worker with
   atomic progress counters and stop on BACK/OK (or worker stop); the pure `net_op`
   machine and bounded plans are host-tested for the same limits.
4. **App.** `apps/app_net_toolkit` (`id = nettool`, title `Net: Toolkit`, category
   `Network`, `caps_required = 0`): SSID/password editors with sample defaults, a confirm
   dialog whose message names the SSID and states `single radio: STA only - Wi-Fi attack
   apps cannot run at the same time`, connecting/connected/error (wrong password, no AP,
   timeout) states with the learned IP, tools (ping sweep with subnet entry, ARP table,
   TCP port scan with target/range, DNS A/AAAA/PTR, subnet calculator with address and
   mask/prefix, save results, disconnect), and honest empty/error screens. Back on the
   tools screen or disconnect closes the station. Console logs carry counts, types and
   state labels only; SSID, password, IP/MAC addresses, DNS names and results stay on
   screen and in the user's storage.
5. **Result format.** `Save results` writes the next free `captures/net_NNNN.txt`
   atomically through `akn_storage`: the documented `akn-net 1` text format
   (`docs/net-format.md`, 4096-byte bound, optional `local`/`subnet`/`ping`/`arp`/
   `portscan`/`dns` sections); storage absent/exported-over-USB is refused with a clear log.
6. **Emulator seam and tests.** The radio test image adds a sixth substitution,
   `akn_net_toolkit`, whose `components/akn_net_toolkit` builds the production pure cores
   plus a fake station/socket port (canned connected IP, ping/ARP/TCP/DNS answers) and logs
   open/close; `check_emu_image.py` and its contract tests allow exactly six radio-image
   substitutions. Host tests: `test_net_toolkit` (pure cores), `test_ui_net_toolkit` and
   `test_ui_narrow_net_toolkit` (240×240); `check_radio_policy.py` and `check_layers.py`
   unit tests are extended (the component is L3).

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Pick the SSID from the Wi-Fi survey (starting the promiscuous receiver) | Would need two Wi-Fi roles on one radio and tie the connect screen to the receive-only survey; manual entry with sample defaults keeps STA exclusive and works without a prior scan. |
| lwIP `dns_gethostbyname` | Resolves A only; the feature requires A, AAAA and PTR, so the component owns a minimal UDP/53 codec shared with host tests. |
| Blocking socket probes on the UI task | A 1024-port scan or 254-host sweep would freeze the UI and leave no stop path; probes run on the app worker with bounded timeouts and counters. |
| Reuse `akn_wifi_transport` or the attack port for STA | The transport is receive-only by policy and the attack ports are TX/monitor/AP paths; a separate station-only port keeps both guarantees intact. |
| Log connection parameters/results for debugging | Identifiers and credentials belong on screen/storage only (SECURITY_SCOPE §2); tests assert no SSID/IP/MAC/DNS name reaches the console log. |

**Consequences.** AKN-0016 is host-verified end to end (163/163 host tests, production and
kit firmware builds, repository checks); the radio policy now has an explicit station-call
allowlist and its pure-core lock. HIL on an owned lab AP/subnet (connect, ping sweep, ARP,
port scan, DNS against real hosts) remains the physical gate and was not run; HTTP client
and TLS inspection stay in AKN-0017. The emulator fake seam is written and the image
contract updated and the radio image built (the image check reports only the pre-existing `SPIFFS_OBJ_NAME_LEN` root-sdkconfig difference), but no emulator scenario for the app was executed in this change.

**Revisit trigger.** HIL shows a probe/DNS timeout or ARP API mismatch, a tool needs
IPv6/ICMPv6 or UDP scanning (new bounds and ADR), or AKN-0017 adds HTTP/TLS to the same
station port.

## ADR-0066 — Network Toolkit HTTP client and TLS certificate inspection

**Status.** Accepted (AKN-0017 AC 1–4). Extends ADR-0065's station port with the HTTP/TLS
call set; uses ADR-0002 storage only indirectly (HTTP/TLS results are screen-only).

**Context.** Feature 10's remainder adds a bounded HTTP GET/HEAD client and a TLS certificate
inspector for authorised endpoints on the already-confirmed station connection. The device
has one radio and a 4 kB app-worker stack, no synced wall clock in general, and a security
scope that forbids web vulnerability scanning, exploit payloads and certificate installation.
The HTTP parser and TLS metadata formatting must stay host-testable with no ESP-IDF, lwIP or
mbedTLS headers in the pure cores, and every network/TLS call must stay inside the toolkit
port.

**Decision.**
1. **Pure HTTP core (`net_http.c`, `net_http.h`).** Parses an operator URL or bare host
   (`http://`/`https://`, default 80/443, default path `/`, no whitespace/control/IPv6, bad
   labels and ports refused), builds bounded GET/HEAD requests with
   `Host: host[:port]`, `User-Agent: AKN-ONE/1`, `Accept: */*` and `Connection: close`
   (CR/LF injection refused), and parses a bounded response: status line and HTTP/1.0 or
   1.1, up to 12 stored header lines (truncation flagged), Content-Length, simple chunked
   decoding with a `chunked (preview only)` flag when the body is incomplete or larger than
   the 512-byte preview, binary-body detection (control bytes other than TAB/CR/LF), and
   honest `body N/M B (incomplete)`, `body N B (preview M B)` and `binary body` summaries.
   Errors classify into none, dns, connect, timeout, tls, http malformed, stopped, not
   connected and i/o. Parsing rejects malformed status/headers/chunk lines and bounds all
   copies; host tests run every prefix of a valid response and a deterministic fuzz loop.
2. **Pure TLS metadata core (`net_tls_fmt.c`, `net_tls_fmt.h`).** The port fills plain fields
   from mbedTLS (leaf/issuer CN/O/OU, validity fields, SAN DNS names, RSA/EC key type and
   bits, chain issuer entries) and the pure core formats: `YYYY-MM-DD HH:MM:SS UTC` times,
   validity state (valid / expired / not yet valid / clock unknown when the device clock is
   before 2000 or past 2100 / unknown), subject and issuer, SAN list with truncation mark,
   key description, header summary and chain summary/lines. `verify: not verified
   (inspection)` is a pure formatting constant for the inspection posture. No trust store is
   read or written and no certificate is installed.
3. **Port (`port/net_toolkit_port.c`, only mbedTLS/PSA caller).** Resolves hostnames with
   the existing DNS codec (IPv4 literals skip DNS), opens a non-blocking TCP connection with
   bounded connect timeout, sends plain HTTP over TCP or upgrades through an mbedTLS client
   (`SNI` hostname, `MBEDTLS_SSL_VERIFY_NONE`, no CA chain; `psa_crypto_init()` supplies the
   RNG in mbedTLS 4.x) with a custom BIO over non-blocking `select` slices. Connect/read/
   handshake are bounded at 5 s (DNS 3 s) and cancellation is polled in 100 ms slices so
   BACK/OK or app exit yields `NET_HTTP_ERR_STOPPED` and the UI task never blocks. TLS
   inspection extracts the kept peer certificate after the handshake. `CONFIG_MBEDTLS_SSL_
   KEEP_PEER_CERTIFICATE=y` is added to `sdkconfig.defaults` because mbedTLS frees the peer
   certificate otherwise and its verify callback is not called under `VERIFY_NONE`. Dynamic
   receive and mbedTLS session buffers live on the heap so the 4 kB app-worker stack stays
   safe.
4. **Radio/TLS policy lock.** `scripts/check_radio_policy.py` now refuses `mbedtls/` and
   `psa/` includes in `akn_net_toolkit` pure cores and allows `mbedtls_{ssl,pk,x509,ctr_drbg,
   entropy}_*` and `psa_crypto_init` only under `components/akn_net_toolkit/port`, with unit
   tests. `check_layers.py` is unchanged (the component stays L3; `mbedtls` is a platform
   component in `PRIV_REQUIRES`). The station-only `WIFI_MODE_STA` rule and receive/attack
   call sets are unchanged.
5. **App UI.** `apps/app_net_toolkit` adds a scrolling 10-row tools list with
   `HTTP GET/HEAD` (URL/host editor, GET/HEAD toggle, confirmation naming method/target and
   `authorised endpoints only`, result screen with status/headers/body summary/preview,
   binary/long markers, Stop on BACK/OK) and `TLS inspect` (host:port editor, confirmation,
   result screen with summary, subject, issuer, validity, expiry state, SAN, key and chain
   lines, header status `verify: not verified (inspection)`, Stop on BACK/OK), plus timeout/
   TLS/DNS/connect/HTTP-malformed failure labels. HTTP/TLS use the existing worker + tick and
   note; leaving the app or disconnecting closes the station and cancels the worker. Console
   logs carry counts/types/status labels only (hosts, URLs, headers, bodies, subjects, SANs
   and certificate fields never reach the log or the `akn-net 1` report).
6. **Emulator and tests.** The radio test image's fake `akn_net_toolkit` port implements
   `akn_net_http_request` (canned 200 + 5-byte body) and `akn_net_tls_inspect` (canned
   certificate/chain) and logs `emu-net: http ...` / `emu-net: tls chain=2
   verify=inspection`; a new `test/emu/radio/v10-net-http-tls.toml` scenario opens the app,
   connects, runs both tools and closes the station, and was executed (PASS, integration
   only). Host tests add `test_net_http_tls` (pure cores + vectors + truncation/fuzz bounds)
   and extend `test_ui_net_toolkit` and `test_ui_narrow_net_toolkit` (240×240 screens,
   dialogs, stop and error paths): 164/164 host tests.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| `esp_tls` wrapper instead of mbedTLS directly | Adds another abstraction over verification/SNI and still needs inspection-mode auth off; direct mbedTLS in the audited port keeps the SNI/verify/no-trust-store posture explicit and testable by the policy script. |
| Verify certificates during inspection | Would require a CA trust store read and could only report a single verified/failed bit, while the feature is certificate inspection; verification is disabled, no trust store is touched and the result is labelled honestly. |
| Verify callback instead of kept peer certificate | mbedTLS skips the verify callback when `authmode == VERIFY_NONE`, so the certificate would be unavailable; keeping the peer certificate is the documented inspection path. |
| Buffer the whole HTTP body | Unbounded memory and hang risk; a 512-byte preview with Content-Length/chunked flags and honest `preview only`/`incomplete` labels bounds RAM and time. |
| Blocking sockets on the UI task | A 5 s handshake/read would freeze the UI and leave no stop path; the worker plus 100 ms cancellable select slices keeps the UI responsive. |
| Write HTTP/TLS results into `akn-net 1` | The report is an existing documented format for discovery results; HTTP/TLS output is verbose and unstructured, so it stays screen-only in V1. |

**Consequences.** AKN-0017 is host-verified and emulator-integration-verified: 164/164 host
tests, production/kit/radio-emulator Docker builds and `scripts/check.sh`; the new emulator
scenario passes. The TLS inspector can display real certificate metadata only after HIL on an
owned local HTTPS endpoint (real DNS/TCP/mbedTLS handshake); that HIL was not run and no real
endpoint was contacted. `CONFIG_MBEDTLS_SSL_KEEP_PEER_CERTIFICATE=y` slightly increases TLS
RAM retention while a session is open. The radio emulator image's boot heap is below the
200 kB gate in the new scenario's environment (the fake image's baseline), so the scenario
does not assert a heap floor; production HIL/emulator memory gates are unchanged.

**Revisit trigger.** HIL shows an mbedTLS API/handshake or certificate-extension gap (for
example SAN or key type unavailable), HTTP needs POST/redirects/keep-alive, TLS verification
with a CA bundle becomes a requirement (new policy/ADR for trust handling), or the tools list
outgrows the scrolling pattern.

---

## ADR-0068 — Fixed launcher category order and V1 UI acceptance pass

**Status:** accepted

**Context.** AKN-0020 requires the V1 apps to sit under clear, stable launcher categories with
test/example apps grouped separately and sorted last, while preserving the existing baseline
apps and their launch paths. Before this change the catalog ordered categories by their first
appearance in the static registry, so adding an app could move a category or shift every
launcher row. Emulator scenarios, golden render hashes and narrow (240×240) tests referenced
those row numbers directly.

**Decision.**
1. `app_catalog.c` ranks known categories by a fixed table:
   `WiFi → Bluetooth → NFC/RFID → Infrared → Network → System → Tools → Developer`.
   Unknown categories follow after the fixed table in registry first-appearance order; titles
   still sort case-insensitively within a category, and category header rows remain visible
   but non-selectable.
2. App descriptors were moved to the canonical categories: `NFC`/`RFID/1-Wire` under
   `NFC/RFID`, `IR` under `Infrared`, network analysis under `Network`, system utilities
   under `System`, GPIO/I2C/SPI/UART and Crypto under `Tools`, and test/example apps
   (`App Test`, `Buzzer Test`, `Display Test`, `Hello`, `Input Test`) under `Developer`
   sorted last.
3. The visible stop affordance audit fixed the one missing label (IR Learn shows
   `Stop learn` while listening); every run screen already exposes a stop key and post-stop
   result summary, and unavailable-hardware states are covered in host UI tests.
4. Existing emulator TOMLs are migrated to the row layout derived from the fixed order
   (category headers included), and V1 smoke scenarios launch all apps across the production,
   storage (NFC + Sub-GHz with fake-module pokes) and LF test images.

**Alternatives rejected**

| Option | Why rejected |
| --- | --- |
| Keep registry-order categories | Adding or moving an app silently reorders categories and invalidates every stored TOML row and render golden; the required category grouping was not explicit. |
| Put Developer/Test apps first or mixed by title | Test and example apps would sit among production tools; the acceptance criteria require them grouped separately and last. |
| Hide category headers entirely | The existing launcher design and tests rely on header rows for context; keeping headers non-selectable preserves navigation behavior while making the grouping explicit. |
| Hard-code row indices in apps | Apps are found by catalog lookup; rows stay derived from the catalog so tests and launcher agree. |

**Consequences.** Category order is now a documented, host-tested invariant. Launcher row
indices are stable for existing categories as long as this table is preserved; adding a new
category requires appending it to the table or placing it deliberately. Emulator scenarios
and render goldens must be updated together when categories change. This task changes no
attack behavior and runs no physical HIL: HIL checks remain open for AKN-0021 and the V1
checklists.

**Revisit trigger.** A user-facing category edit that cannot be represented in the fixed
table, a V2 feature requiring a new top-level category, or HIL feedback that the launcher
grouping does not match the physical device workflow.

---

## ADR-0069 — Raw 802.11 TX needs an associated-capable interface mode: attack port runs WIFI_MODE_STA unassociated, receive transport stays WIFI_MODE_NULL

**Status:** accepted (AKN-0025; amends ADR-0049 and ADR-0057). V1 fix.

**Context.** Field testing reported that Wi-Fi deauthentication did not work. The attack
port (`components/akn_wifi_attack/port/wifi_attack_port.c`) opened the radio in
`WIFI_MODE_NULL` with the comment "no station, no AP, no association". ESP-IDF's
"Wi-Fi Vendor Features → Wi-Fi 80211 Packet Send → Preconditions" states that
`esp_wifi_80211_tx` requires the Wi-Fi mode to be station, AP or station/AP; in
`WIFI_MODE_NULL` the call fails with `ESP_ERR_WIFI_MODE`/`ESP_ERR_WIFI_IF`, so deauth
(AKN-0006), beacon/probe flood (AKN-0007) and the PMKID trigger (AKN-0009) never put a
frame on the air. The same port is not used by the evil-twin app, which opens
`WIFI_MODE_AP` in `wifi_ap_port.c`.

**Decision.**
1. **Attack TX port runs unassociated STA.** `wifi_attack_port.c` calls
   `esp_wifi_set_mode(WIFI_MODE_STA)` instead of `WIFI_MODE_NULL`. It remains a bare
   radio: `WIFI_STORAGE_RAM` only, no `esp_wifi_connect()`, no `esp_wifi_set_config()`,
   no association; promiscuous receive stays off until requested, the channel is tuned
   after start, the monitor RX callback/filter are unchanged, and close still stops and
   deinitialises the radio. The PMKID capture path continues to run promiscuous RX on
   this interface without change.
2. **Other ports keep their modes.** The Wi-Fi receive transport stays receive-only in
   `WIFI_MODE_NULL`. The evil-twin port stays `WIFI_MODE_AP`. The net toolkit port stays
   station-only in `WIFI_MODE_STA` (ADR-0065).
3. **Radio policy pins modes per port.** `scripts/check_radio_policy.py` now requires
   `components/akn_wifi_attack/port/wifi_attack_port.c` to call `esp_wifi_set_mode` with
   `WIFI_MODE_STA` only and `wifi_ap_port.c` with `WIFI_MODE_AP` only, in addition to the
   existing `WIFI_MODE_NULL` rule for `wifi_transport.c` and the `WIFI_MODE_STA` rule for
   `net_toolkit_port.c`; unit tests cover a NULL-mode attack port and an STA-mode AP port.
4. **TX diagnostics in the apps.** Deauth, beacon/probe and PMKID-trigger flows show an
   alert with the error text (`akn_err_str`, e.g. `radio error: I/O error`) when the radio
   fails to open/start rather than logging only; running/stopped screens show the port
   counters `TX ok: N  err: M` from `akn_wifi_attack_port_stats`; the first TX failure
   shows a one-time honest warning (`TX failing: <reason>` / `(radio mode/policy)`) and
   logs it once; the deauth run screen keeps the PMF warning and adds the unicast hint
   (`for phones pick AP + client,` / `not broadcast`).

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Keep `WIFI_MODE_NULL` and call `esp_wifi_80211_tx` anyway | Violates the documented ESP-IDF precondition; TX fails silently from the user's point of view (the field bug). |
| Connect the station to an AP to satisfy the precondition | Needs credentials/target and mutates device state; association is not required — an unassociated STA interface is an allowed TX mode. |
| Enable AP mode in the attack port | Conflicts with the evil-twin AP port and the single-radio guarantees; STA is the minimal mode that satisfies the precondition. |
| Leave the check implicit | Without a per-port mode rule a later edit could silently restore `WIFI_MODE_NULL`; the policy check now pins it with tests. |
| Add a controller-side error counter instead of port stats | `deauth_ctrl`/`flood_ctrl` already count TX errors and the port already exposes `tx_ok`/`tx_err`; using the port snapshot keeps the UI honest about actual radio calls. |

**Consequences.** `esp_wifi_80211_tx` meets its mode precondition and deauth/flood/PMKID
trigger can transmit on the real radio; the receive transport and its `WIFI_MODE_NULL`
lock are untouched. Host tests cover the policy rule, the TX counters (success and
failure), the error alerts, the first-TX-failure warning and the deauth PMF/unicast
guidance; builds (production and kit) and `scripts/check.sh` pass. Real over-the-air
deauth/beacon/trigger behavior is **not** verified by host tests: field HIL retest is
required, including checking the target AP's PMF/WPA3 state and preferring a unicast
client target over broadcast.

**Revisit trigger.** HIL still shows no frames on air in STA mode (driver policy or
regulatory restriction), a future ESP-IDF version changes the `esp_wifi_80211_tx`
preconditions, or another attack flow needs a different interface mode.

---

## ADR-0070 — Two-level launcher: categories first, attacks first inside; plain list, tiles deferred

**Status:** accepted (AKN-0026). V1 fix.

**Context.** The V1 launcher was one flat `ui_menu_t` with a header row per category and
29 app rows (37 rows total at the full registry). On the 240×240 panel only nine rows are
visible, so common Wi-Fi attack apps (Deauth, Beacon/Probe, Evil Twin, PMKID/Handshake) sat
deep in the list and inside WiFi the alphabetical title order put `WiFi: Survey` and the
attack apps in an order unrelated to use priority; the title `WiFi/BLE` also no longer
described the V1 survey app. A visual grid/tile redesign was explicitly out of scope: the
task keeps the plain list style and existing widget.

**Decision.**
1. **Top level is categories only.** The root menu titled `AKN ONE` lists one row per
   category that has at least one available app, in the fixed V1 order **WiFi, Bluetooth,
   NFC/RFID, Infrared, Network, System, Tools, Developer** (unknown categories after, in
   registry first-appearance order). Each label is `"<category> (<available apps>)"`
   (`WiFi (5)`, `System (8)`); the label fits the existing `ui_menu_item_t` label buffer.
   An all-unavailable category is hidden and unavailable apps inside a category are dimmed;
   the count reflects available apps only.
2. **OK pushes the category app list.** The category menu reuses the existing list style
   (`ui_menu_t`; same rows, icons and scroll window) with the category name as title. Rows
   follow a fixed id priority table, not alphabetical titles: WiFi — deauth, beacon,
   eviltwin, pmkid, wifi (attacks first, survey last); Bluetooth — ble; NFC/RFID — nfc, lf;
   Infrared — ir; Network — nettool; System — storage, settings, diagnostics, modules, hid,
   fwupdate, selftest, about; Tools — crypto, subghz, uart, i2c, spi, gpio; Developer —
   alphabetical (apptest, buzzertest, displaytest, hello, inputtest). Unknown ids follow
   known ids alphabetically and equal keys keep registry order.
3. **Navigation and selection memory.** OK on an app launches it. BACK from the category
   list pops to the top list with the same category selected; closing an app returns to its
   category list with the same app selected (the manager restores it silently with the new
   `ui_menu_select()`); BACK on the top list is the root no-op. The last used category is
   remembered in RAM (not NVS) and boot selects row 0 (WiFi); no extra keyboard shortcut is
   added.
4. **Pure catalog API.** `app_catalog.c` exposes `app_catalog_sort()` (category rank then
   priority rank then title), `app_catalog_categories()` (available-only counts, omitting
   empty categories) and `app_catalog_in_category()` (the category's apps in priority
   order); all are host-tested without ESP-IDF. `akn_app_set_caps()` refreshes both menus
   when no app is open.
5. **Naming.** The `wifi` app title becomes `WiFi: Survey` (id `wifi` unchanged so stored
   settings, logs (`app: start wifi`) and emulator expectations keep working); docs, host
   tests and emulator TOMLs are renamed consistently.
6. **Evidence and scope.** `test_app_catalog` covers category order, priority, naming and
   empty-category hiding; new `test_ui_narrow_launcher` covers the 8 top rows/labels, the
   WiFi order, Bluetooth list, BACK/app-exit selection and every category list at 240×240;
   launcher goldens are updated. All emulator TOMLs (press schedules, `menu: sel=`
   expectations, paths such as `WiFi → (category) → WiFi: Deauth`) are remapped
   mechanically and the hardware-log fixture refreshed, but the emulator is not run in this
   environment. No visual grid/tile work is done here.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Keep one flat list with category headers | 37 rows scroll on a nine-row 240×240 panel; attack apps stay deep and the ordering is title-driven, not use-priority. |
| Add a tile/grid home screen | Visual/frontend redesign explicitly out of scope and would not fit the plain-list/narrow-panel constraints; deferred to a later UI task. |
| Rename the `wifi` app id too | Breaks stored settings, logs and scenarios keyed on `wifi`; the title is the user-facing label only. |
| Sort attacks alphabetically inside WiFi | Puts Survey ahead of Deauth/PMKID; a deterministic id table encodes the workflow priority independent of titles or registry order. |
| Show every category even when empty | Wastes top-level rows and suggests unavailable hardware; hiding empty categories with available counts is honest and shorter. |
| Persist the last category in NVS | The task asks for RAM memory only; avoids settings schema/flash writes. |

**Consequences.** The root screen shrinks to the present categories (8 at full registry,
7 on the V1 production image with NFC/RFID hidden), Wi-Fi attacks are the first rows after
one OK, and the survey is last in WiFi; System keeps storage/settings/diagnostics first.
One reusable category `ui_menu_t` is pushed/popped on the existing UI stack; the plain list
style is unchanged. The title rename and two-level navigation change all launcher-related
render goldens and emulator `menu: sel=` expectations. Host tests, firmware and kit builds
and repository checks pass; the emulator scenarios are remapped but not executed here and
physical HIL remains open.

**Revisit trigger.** A later UI task adopts tiles/grid; a category grows beyond the visible
nine-row window on 240×240; or product needs a persistent shortcut / NVS category memory.

---

## ADR-0071 — Raw 802.11 data TX + ARP spoofing/poisoning scope and restore

**Status:** accepted (AKN-0022 AC 1–3, V1.1). Extends ADR-0049's radio policy with a raw-L2
attack port; builds on ADR-0069's unassociated `WIFI_MODE_STA` TX precondition.

**Context.** lwIP has no raw L2 TX/RX, and V1.1 AKN-0022 requires an 802.11 data-frame/LLC/SNAP
codec and ARP request/reply codec over the Wi-Fi attack radio, then bounded ARP
poisoning/restoration on an authorised local network. The receive transports must stay
receive-only and `WIFI_MODE_NULL`; the existing attack/STA ports and their policy rules must be
unchanged; the pure codecs and the poisoning state machine must be host-testable with no
ESP-IDF headers; the UI must stay honest about limits (authorised lab only, no stealth, no
autorun) and must restore the real ARP mappings on stop, duration end and app exit.

**Decision.**
1. **Component and layering.** New L3 component `akn_net_attack`: `net_l2.c` builds a
   24-octet non-QoS 802.11 data header (FC type data with ToDS/FromDS bits, addr1/2/3,
   sequence control) plus LLC/SNAP `AA AA 03 00 00 00` + EtherType (`0x0806` for ARP) and
   payload (≤1500 octets), and parses received data frames with WDS address-4, QoS Control
   and HT Control offsets and bounds-checked SNAP extraction; `net_arp.c` builds/parses the
   28-octet Ethernet/IPv4 ARP request/reply and extracts ARP only when the SNAP EtherType is
   `0x0806`; `net_arp_ctrl_*` is a pure state machine over external `now_us` and a TX
   callback. `port/net_attack_port.c` is the only esp_wifi caller in the component.
   `check_layers.py` and ARCHITECTURE §10 classify the component as L3.
2. **Radio port and policy.** The port opens a bare unassociated `WIFI_MODE_STA` interface
   (RAM storage, no connect/config, one channel from the picker), sends raw frames with
   `esp_wifi_80211_tx`, stages promiscuous RX (mgmt+data+ctrl filter) in a bounded queue, and
   closes symmetrically (promiscuous off, stop, deinit). `scripts/check_radio_policy.py`
   adds a raw-L2 call set allowed only in `components/akn_net_attack/port`, pins that port's
   `esp_wifi_set_mode` to `WIFI_MODE_STA` only, and keeps the pure-core check (no ESP-IDF
   header, no radio call). Receive transports and existing ports are unchanged; unit tests
   cover the new port and mode rules.
3. **Controller, poison and restore.** The controller validates the explicit victim/gateway
   IP+MAC pair, attacker MAC, channel 1–14, interval 500–5000 ms and duration 1000–60000 ms.
   Each poison round sends two ARP replies over 802.11 data frames: FromDS to the victim
   claiming the gateway IP at the attacker MAC, and ToDS to the gateway claiming the victim
   IP at the attacker MAC. Stop, duration end (with a 1 s stall grace → `timeout`) or app
   exit sends restore rounds with the real mappings (victim's gateway entry → real gateway
   MAC; gateway's victim entry → real victim MAC) repeated 3 times each (6 frames) and the
   result reports `restore: ok` only if all were accepted; a TX failure stops with `error`
   and still attempts restore. `poison-only` is the default and is labelled honestly
   `POISON ONLY: traffic disrupted`; `forward` mode polls RX and rewrites a victim→gateway
   ToDS data frame with `addr2 = attacker MAC` (same LLC/SNAP payload and sequence control,
   loop guard on attacker MAC, bounded batch per tick) without return-path forwarding.
4. **App flow.** `apps/app_net_attack` (`id = arpspoof`, title `Net: ARP Spoof`, category
   `Network`, `caps_required = 0`; catalog priority after `nettool`) implements: warning
   screen (`authorised lab network only`, no stealth, no autorun) → channel picker (survey
   APs or manual 1–14) → setup rows (victim IP/MAC, gateway IP/MAC, attacker MAC, mode,
   interval, duration) with character editors → explicit confirmation naming the
   targets/mode/parameters and `authorised lab network only` → running screen (mode,
   channel, poison sent/errors, RX, forwarded, elapsed/remaining, `BACK stops and restores`)
   → stop → result (`restore: ok`/`err`, counters). BACK on the running screen stops and
   restores; long-BACK/app exit also restores and closes; nothing starts at boot and no
   state persists. Logs carry counts, channel and state labels only, never IP/MAC.
5. **Emulator and tests.** `test/host/test_net_attack.c` covers byte vectors, bounds,
   QoS/HT/WDS offsets, ARP codec, validation, poison/restore/forward/counters and error
   paths; `test_ui_arp_spoof` and `test_ui_narrow_arp_spoof` cover the full flow and
   screens at 320×240 and 240×240, including no identifiers in logs. The radio test image
   adds a seventh substitution, `akn_net_attack`, with a fake port seam that counts TX,
   stages one canned RX frame and logs open/close; `check_emu_image.py` and its contract
   tests allow exactly seven radio substitutions; `test/emu/radio/v11-arp-spoof.toml`
   drives the launch/run/stop/restore/exit flow (written, not run here). Existing emulator
   TOMLs asserting the Network app count are updated to `Network (2)`.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Put raw-L2 frames through an lwIP raw socket / `esp_netif` | lwIP has no raw 802.11 data TX/RX and the station socket APIs cannot send unassociated L2 frames; the task explicitly needs raw 802.11 data frames. |
| Reuse `wifi_attack_port.c` for ARP TX | Keeps one TX port but mixes the ARP attack's RX queue/state with the Wi-Fi attack apps; a separate audited port with its own `WIFI_MODE_STA` rule keeps both policies explicit and untouched. |
| Pin `WIFI_MODE_NULL` on the ARP port | Same ESP-IDF precondition bug fixed in AKN-0025/ADR-0069: `esp_wifi_80211_tx` requires STA/AP/APSTA; unassociated STA is the minimal mode. |
| Restore only when the user presses stop | Duration end and app exit would leave poisoned caches; restore runs on all three exit paths and the result reports its outcome. |
| Send a single restore frame per mapping | Lossy RF frames can be dropped; 3 repeats per mapping (6 frames) gives a bounded, testable restore while keeping the stop path fast. |
| Silent/auto ARP poisoning or background daemon | Violates SECURITY_SCOPE §4.1/§4.2 and the AC: no stealth, no autorun; explicit warning, setup, confirmation and stopped result only. |
| Full MITM proxy/return-path forwarding | Out of scope and unbounded; a simple bounded victim→gateway rewrite with an honest `poison only` option is enough for the lab tool. |
| Log IP/MAC for debugging | Identifiers stay on screen only (SECURITY_SCOPE §2); tests assert no IP/MAC reaches the console log. |

**Consequences.** AKN-0022's pure cores, port, app and tests are host-verified (173/173 host
tests, firmware + kit builds, `scripts/check.sh` 30/30); the `Net: ARP Spoof` app adds a
30th launcher entry and the Network category count becomes `Network (2)`. The raw-L2/ARP
codec is reusable for the remaining V1.1 DNS/DHCP work (AKN-0023) without changing the
receive transports. Real over-the-air poisoning depends on the AP accepting unassociated
ToDS frames and hosts accepting ARP replies; static ARP/DAI or AP drops are documented
limits. HIL-33 (victim `arp -a`/gateway ARP table poisoning, forwarding, restore and
network recovery) was not run; the emulator scenario was written but not executed here.

**Revisit trigger.** HIL shows the AP drops unassociated ToDS frames (needs association or a
different injection mode — new ADR), restore frames are insufficient for a lab gateway,
forwarding needs return-path/sequence handling, or AKN-0023 adds DNS/DHCP codecs to the same
raw-L2 port.

---

## ADR-0072 — DNS spoofing + bounded DHCP starvation over the raw-L2 attack port

**Status:** accepted (AKN-0023 AC 1–3, V1.1). Builds on ADR-0071's raw-L2 port/ARP
controller and ADR-0069's unassociated `WIFI_MODE_STA` TX precondition.

**Context.** AKN-0023 requires DNS spoofing over the raw-L2 MITM position (matching query
IDs and returning configured A records, host vectors) and bounded DHCP starvation with
randomized MACs at a bounded rate where stop ends traffic and the network recovers honestly.
`akn_net_toolkit` is also L3, so `akn_net_attack` may not require its DNS codec
(`check_layers.py` has no same-layer edge); the receive transports, existing ports and the
radio policy must stay unchanged; the pure cores must stay host-testable with no ESP-IDF
headers; every run needs explicit warning/setup/confirmation, duration limits and a stop path.

**Decision.**
1. **Pure cores in `akn_net_attack` (L3, no new component/dependency).**
   `net_ip_udp.c` implements the 20-octet IPv4 header builder/parser (ones-complement header
   checksum) and 8-octet UDP datagram builder/parser (checksum 0 accepted on receive;
   pseudo-header checksum computed on transmit). `net_dns_spoof.c` parses one uncompressed
   DNS question (ID, RD, QNAME, QTYPE/QCLASS, question end; compression pointer/reserved
   bits refused in the question), matches up to 8 exact case-insensitive rules
   (`domain → IPv4`, no wildcard/suffix) and builds an A response with the same ID, QR=1,
   AA=1, RD copied, RA=0, RCODE=0, the original question bytes and one answer (pointer
   `C0 0C`, type A, class IN, TTL 60, 4-byte IPv4); unmatched or non-A/non-IN queries
   produce no packet. `net_dns_ctrl_*` wraps `net_arp_ctrl_*` (mode `forward` required):
   matching victim→gateway UDP/53 A queries get a FromDS frame (`addr1=victim`,
   `addr2=addr3=gateway MAC`) carrying UDP 53→victim sport and IPv4 gateway→victim with
   computed checksums, are not forwarded, and advance `dns_queries`/`dns_answers`; every
   other frame goes through `net_arp_ctrl_forward`; stop/duration/exit restores ARP.
   `net_dhcp_flood.c` builds BOOTP DHCPDISCOVER (op=1, htype=1, hlen=6, random xid,
   broadcast flags 0x8000, chaddr=MAC, magic cookie `63 82 53 63`, options 53=1, 55 parameter
   list, optional 12/60/50, end, padded to 300), wraps it in a broadcast 802.11 data frame
   (ToDS=0, addr1/3 broadcast, addr2=MAC, LLC/SNAP 0x0800, IPv4 0.0.0.0→255.255.255.255,
   UDP 68→67), generates xorshift32 locally-administered MACs with a 32-entry no-repeat
   ring, and runs a bounded controller (5–50 pps, 100–1000 ms bursts with fractional carry,
   ≤60 s duration, external `now_us`, TX callback, stop/timeout/error, counters).
2. **Radio port and layers.** `port/net_attack_port.c` is unchanged and remains the only
   radio caller (`WIFI_MODE_STA`, raw TX, promiscuous RX queue); DNS spoof uses the existing
   RX queue and DHCP reuses the TX path, so `check_radio_policy.py`'s allowlist is unchanged
   and `check_layers.py` keeps `akn_net_attack` at L3 without any sideways dependency.
3. **One app, two tools.** `apps/app_net_dnsdhcp` (`id = dnsdhcp`, title `Net: DNS/DHCP`,
   category `Network`, `caps_required = 0`, catalog priority after `arpspoof`; Network
   becomes `Network (3)` and the registry has 31 apps) opens a tool menu: `DNS Spoof (MITM)`
   (lab warning → channel picker → victim/gateway IP+MAC, attacker MAC, rules text editor
   `domain=ipv4;...`, duration 5–60 s → explicit confirmation naming targets/parameters and
   `authorised lab network only` → ARP poison/forward/spoof run with poison/RX/DNS/forward
   counters and `BACK stops and restores` → result with `restore: ok`/`err`) or
   `DHCP Starve` (lab warning, `no rogue DHCP server offered` → channel → rate 5/50 pps
   presets and duration → confirmation → broadcast DHCPDISCOVER run with sent/unique-MAC
   counters and `BACK stops` → result with the honest `pool may stay full after stop` /
   `wait or restart lab DHCP` note). Logs carry counts, channel and state labels only —
   never IP, MAC or domain.
4. **Tests and emulator.** New host suites `test_net_dns_dhcp` (IPv4/UDP vectors, DNS
   query/response/rules/frame/controller, DHCP fields/MAC uniqueness/rate/duration/stop),
   `test_ui_dnsdhcp` and `test_ui_narrow_dnsdhcp` (240×240); launcher tests updated to
   `Network (3)`/31 apps. The radio-image `akn_net_attack` fake seam (same seventh
   substitution) stages a canned `example.test` UDP/53 query for RX and classifies ARP/DNS/
   DHCP TX on close; new `test/emu/radio/v11-dns-dhcp.toml` drives both tools (written, not
   executed here). Existing emulator TOMLs asserting the Network count were updated to
   `Network (3)`.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Require `akn_net_toolkit`'s `net_dns_codec` from `akn_net_attack` | Both are L3; `check_layers.py` forbids unlisted sideways dependencies. The toolkit's parser handles responses for the STA client, not uncompressed query→A-answer spoofing. |
| Reuse `captive_dns_core` in `akn_wifi_attack` | Same-layer sideways dependency and portal semantics (TTL 0 redirect); a small pure spoof core in `akn_net_attack` keeps the layer boundary and test vectors explicit. |
| Separate DNS and DHCP apps | TASKS.md asks for two tools and the task brief specifies one app with a tool menu; one app shares channel/warning/radio lifecycle and keeps the Network category compact. |
| Forward matched DNS queries too | Would send the query to the real resolver and may race the spoofed answer; matched A queries are answered locally, everything unmatched keeps normal forwarding. |
| Answer all query types / wildcard or suffix rules | AC limits answers to configured A records; exact case-insensitive matching avoids surprising interception and is deterministic for host vectors. |
| Rogue DHCP server / DHCP OFFER | Explicitly out of scope in TASKS.md AC and SECURITY_SCOPE; the tool only floods DHCPDISCOVER. |
| Fixed MAC or unlimited rate | Defeats starvation separation and violates the bounded-rate AC; xorshift + local-admin bit + 32-entry ring and 5–50 pps/≤60 s bounds make behavior deterministic and testable. |
| Claim instant DHCP pool recovery on stop | Stop ends traffic immediately, but the router's existing leases may keep the pool occupied; the UI and docs state `pool may stay full after stop` instead of overclaiming. |
| Log IP/MAC/domain for debugging | SECURITY_SCOPE §2; UI tests assert none of them reach the console log. |

**Consequences.** AKN-0023's pure cores, app and tests are host-verified (176/176 host
tests, firmware + kit builds, `scripts/check.sh` 30/30); the `Net: DNS/DHCP` app adds a
31st launcher entry and the Network count becomes `Network (3)`. No receive transport,
existing port, radio-policy allowlist or layer classification changed; the raw-L2 port's
DNS/DHCP reuse is integration-only in the emulator (no RF), and real on-air DNS answers,
ARP restore and DHCP pool drain/recovery remain HIL-34/35 (not run). Rogue DHCP server,
DNSSEC bypass, stealth and IPv6 NDP stay explicitly out of scope.

**Revisit trigger.** HIL-34/35 shows the AP drops unassociated spoofed DHCP frames, the
victim rejects the spoofed DNS response (for example DNSSEC/EDNS dependencies), DHCP pool
recovery needs a resume/rate control, or DNS spoofing needs CNAME/AAAA or return-path
forwarding (new ADR).

## ADR-0073 — BLE connection flood + probe/beacon variants

**Status:** accepted (AKN-0024 AC 1–3, V1.1). Builds on ADR-0069's BLE port/adv-policy
bounds and ADR-0015/AKN-0007's flood policy.

**Context.** AKN-0024 (rescoped, ADR-0074) adds two radio-lite extensions: BLE connection
flood against one explicitly owned device (bounded interval/timeout/duration/attempts,
stop cancels the active connection, no passive scan during attempts, logs without addresses)
and extra probe/beacon patterns within the existing AKN-0007 policy (hidden SSID, 32-byte
and UTF-8 SSIDs, RSN-IE look, mixed probe request). Both need pure host-testable cores, thin
ports, honest UI labels and no new radio-policy exceptions if avoidable.

**Decision.**
1. **BLE connection flood core.** New pure `components/akn_ble_attack/conn_flood_ctrl.c/h`
   with its own `ble_radio_arbiter_t`: one explicit target address + type (0–3), interval
   500–3000 ms, connect timeout 1000–5000 ms, duration 1–60 s, max attempts 60, external
   `now_us`, connect-attempt and cancel callbacks, attempt result callback. State machine
   `IDLE → CONFIRMED → RUNNING → STOPPED` with stop reason `DONE/USER/TIMEOUT/ERROR`;
   counters for attempts/connected/errors/elapsed/remaining; start rate limit 8 starts per
   60 s, 1 s restart gap, 1 s timeout grace; stop cancels the active attempt via the stored
   cancel callback and releases the arbiter; `scan_begin/scan_end` helpers guarantee no
   passive scan concurrently with attempts (arbiter reports BUSY otherwise).
2. **GATT port seam.** `components/akn_ble_gatt/port/ble_gatt_port.c` (already the only
   BLE GATT NimBLE caller) implements `akn_ble_gatt_port_conn_attempt`, `conn_cancel` and
   `conn_status_copy`: validates timeout bounds, ensures host, rejects overlap with a GATT
   connect, uses the existing `ble_gap_connect` parameters, discards a cancelled in-flight
   connect, classifies `BLE_HS_ETIMEOUT` as TIMEOUT else FAILED, and immediately terminates
   a successful lightweight link. No new NimBLE call is introduced, so
   `scripts/check_radio_policy.py`'s GATT allowlist is unchanged.
3. **BLE app.** `apps/app_ble` detail screen adds `RIGHT: conn flood`; the setup screen edits
   interval/timeout/duration/attempts for the selected scanner device, shows the footer
   `owned device only` and `scan stops during flood`, a confirmation dialog names the target
   and parameters, the running screen shows counters/elapsed/remaining with `BACK stops now`
   and stops on BACK/exit (cancelling the active connection and resuming scan). Console logs
   carry numeric fields and state only — no address.
4. **Probe/beacon variants.** `akn_wifi_attack` adds pure `dot11_ie_append` and builders in
   `dot11_mgmt.c` for hidden-SSID beacon (empty SSID IE), 32-byte full-length and UTF-8
   SSIDs, an RSN-IE "look" beacon advertising WPA2-PSK-CCMP or WPA3-SAE AKM (IE only, no
   crypto, capability ESS|PRIVACY, honest label `RSN IE look only` / `open/no encryption`)
   and a mixed probe request (SSID list + wildcard, supported/extended rates and DS IE).
   `flood_ctrl` adds presets `BEACON_RSN_LOOK`, `BEACON_HIDDEN`, `BEACON_UTF8`, `PROBE_MIX`
   under the unchanged 10–1000 ms rate, ≤60 s duration and channel-hop limits with a
   `frame_index` cycling the built-in SSIDs/variants. `apps/app_wifi_beacon` lists all 8
   modes with per-mode confirm text.
5. **Tests and emulator.** Host suites: new `test_ble_conn_flood` (5 tests), added
   `dot11_mgmt`/`flood_ctrl` byte vectors, `test_ui_ble` conn-flood flow and
   `test_ui_wifi_beacon` variants (177/177). The radio image's `akn_ble_gatt` fake seam
   implements conn attempt/cancel/status; `test/emu/radio/v11-ble-conn-flood.toml` and
   `v11-beacon-variants.toml` were written and harness-validated but not executed here. The
   radio image has no `akn_wifi_attack` fake substitution (only the streaming Wi-Fi receive
   transport is faked), so the beacon scenario compiles the real component and is
   integration-only; over-the-air verification stays HIL-36/37.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Separate BLE flood port/component with new NimBLE calls | The existing `akn_ble_gatt` port already owns the GATT NimBLE allowlist; adding the lightweight attempt there avoids a new radio-policy exception. |
| Allow passive scan during connection attempts | Single BLE radio cannot scan while connecting; arbiter ownership keeps the state machine deterministic and avoids controller conflicts. |
| Real WPA2/WPA3 crypto in the variant frames | Out of scope (honest `IE look only`); key-material identifiers are forbidden in frame builders by the radio policy. |
| Fake a `wifi_attack` emulator port | Would require a new eighth radio substitution and duplicate the real pure code; the radio image compiles the real component, so the scenario is integration-only. |
| Log the target address for debugging | SECURITY_SCOPE §2; UI tests assert no address reaches the console. |

**Consequences.** AKN-0024's cores, ports, apps and tests are host-verified (177/177,
firmware + kit + emu-radio builds, `scripts/check.sh` 30/30); no radio allowlist or layer
change. WPS was split into AKN-0027 (pure PIN core) and AKN-0028 (on-air port) by ADR-0074.
Real BLE peer behaviour, controller timing at the 500 ms/1 s bounds and phone-visible beacon
variants remain HIL-36/37 (not run); the emulator scenarios were not executed here.

**Revisit trigger.** HIL-36 shows the controller cannot complete/terminate attempts cleanly
or needs different `ble_gap_connect` parameters, interval/timeout bounds prove too tight or
too loose, a BLE GATT connect conflicts with the lightweight attempt in a new path, or a
phone rejects the RSN-look/hidden/UTF-8 frames differently from expectations.

## ADR-0074 — Split WPS out of AKN-0024 into AKN-0027 (PIN core) and AKN-0028 (on-air port)

**Status:** accepted (scope decision, V1.1).

**Context.** AKN-0024 originally bundled WPS PIN brute force with BLE connection flood and
probe/beacon variants. WPS needs a WSC/EAPOL-WSC codec, PIN checksum/iterator, lockout
backoff and an 802.11 auth/assoc + EAPOL exchange port — a much larger, security-sensitive
body of work than the other two items, and it cannot be honestly verified to the same depth
in the same step. The rescope removes WPS from AKN-0024 and tracks it as two PLANNED V1.1
tasks.

**Decision.**
1. **AKN-0024** is redefined as "BLE connection flood + probe/beacon variants"; the WPS AC
   and WPS files are removed; its status records the split.
2. **AKN-0027 — WPS PIN core** is PLANNED: pure WSC/EAPOL-WSC M1–M8 codec, PIN checksum,
   split PIN iterator and lockout backoff with host vectors.
3. **AKN-0028 — WPS on-air port** is PLANNED: auth/association + EAPOL-WSC M1–M8 exchange
   over raw 802.11 on top of AKN-0022/AKN-0027, bounded/confirmed/stoppable, HIL required.
4. No WPS code, calls, allowlist entries or UI are added by AKN-0024.

**Consequences.** WPS is not available in V1/V1.1 builds until AKN-0027/0028 are scheduled;
SECURITY_SCOPE and the user guide keep it out of scope. AKN-0024 stays bounded and
host-verifiable; the WPS radio/port work gets its own ADR when implemented.

## ADR-0075 — Pure WPS/WSC PIN core; crypto and on-air port stay in AKN-0028

**Status:** accepted (AKN-0027, V1.1). Builds on ADR-0074's split.

**Context.** AKN-0027 is the pure host-testable half of WPS PIN brute force: WSC vendor IE and
attribute TLV codec, M1–M8 classification/validation, M1/M2 skeleton builders, PIN checksum
and split-PIN iterator, and the lockout/backoff state machine. It must be honest and verifiable
without any radio, crypto stack or UI, while AKN-0028 will own auth/association, EAPOL-WSC
transport, DH/AES/HMAC key derivation and the on-air exchange.

**Decision.**
1. **Two pure files in `components/akn_wifi_attack`.**
   `wps_core.c/h`: WSC vendor IE (`DD len 00 50 F2 04 payload`, single IE ≤ 251 payload
   octets; multi-IE fragmentation deferred to AKN-0028), big-endian attribute TLV constants,
   atomic bounded encoder, bounds-checked parser (truncated rejection, unknown attributes kept
   with id/len/offset, duplicate-ID flag), safe typed readers, Message Type table for
   M1..M8/M2D/ACK/NACK/MSG/Done with required-attribute validation, and M1/M2(D) skeleton
   builders. Encrypted Settings, Public Key, Credential and nonces are opaque raw blobs.
   `wps_pin.c/h`: PIN checksum (weights 3,1,3,1,3,1,3; `12345670` valid, `12345671` invalid,
   `00000000` valid with a separate `trivial` flag left to caller policy), 8-digit validation,
   deterministic split-PIN candidates (FIRST 10,000 digits 1–4 with digits 5–7 `000`; SECOND
   1,000 after `WPS_SEND_HALF_FOUND`), and a scanner `IDLE→ITERATE→BACKOFF→ITERATE/LOCKED` plus
   `DONE/STOPPED/ERROR` driven by external `now_us` and a send callback. Defaults: 3 consecutive
   failures, max 3 lockouts, 30 s × lockout_count backoff (parametric with bounds 1..10,
   1..10, 1..3,600,000 ms); AP lockout latch; stop from every state; separate resume/restart;
   attempted/sent/backoff/lockout/elapsed counters; no key material logged.
2. **No crypto, no EAPOL-Key framing, no radio/on-air code, no UI** in AKN-0027. Pixie Dust is
   out of scope; AKN-0028 remains PLANNED and HIL-gated, and must honour the scanner's
   backoff/lockout policy and owned/authorised-AP confirmation.
3. **Verify-marked constants.** Attribute IDs and Message Type values transcribed from the
   task table/protocol memory are marked "doğrulanması gereken" in `docs/wps-format.md` (including
   ACK/NACK/MSG/Done values and M3–M8 required sets); AKN-0028 must confirm against the WSC
   specification and add real-capture vectors before transmitting.
4. **Tests.** New host suites `test_wps_core` (TLV/IE/builders/classification) and `test_wps_pin`
   (checksums, all 11,000 candidates, first/second half transition, timing, lockout, stop/resume/
   restart, bad inputs), registered with the existing `akn_wifi_attack` wat foreach.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Include EAPOL-Key framing and DH/AES/HMAC in AKN-0027 | Explicitly split to AKN-0028 (ADR-0074); crypto needs the port's key lifecycle and cannot be honestly host-verified without the full exchange; AKN-0027 must stay pure and crypto-free. |
| Auto-accept `00000000` | Checksum holds but it is a trivial PIN; exposing a separate `trivial` flag lets the caller/UI decide policy without silently rejecting a checksum-valid value. |
| Fixed 30 s backoff without lockout counter | Ignores AP lockout behavior and makes the bounded policy untestable/unrealistic; `base × lockout_count` with max-lockout LOCKED and an AP-lockout latch matches the AC. |
| Log PINs/nonces for debugging | SECURITY_SCOPE §2 and AKN-0027 AC: core logs no key material; only states/counters are held. |
| Split into more than two files (`wps_tlv`, `wps_msg`, `wps_scan`) | Two cohesive pure units (codec + PIN/scanner) keep the host test seam simple and match the existing `portal_core`/`flood_ctrl` scale. |

**Consequences.** AKN-0027 is host-verified as a pure core (179/179 host tests, firmware + kit
builds, `scripts/check.sh` 30/30); no radio call, allowlist, layer, app or UI change. WPS still
has **no on-air path** until AKN-0028; the survey continues to observe advertised WPS state
only. Real WSC capture vectors, EAPOL framing, crypto and HIL remain AKN-0028.

**Revisit trigger.** AKN-0028 confirms different attribute IDs/Message Type values or M3–M8
attribute sets, needs multi-IE fragmentation or streaming parse for larger Encrypted Settings,
or finds the backoff/lockout defaults incompatible with real AP lockout behavior; any change
to crypto/key handling requires a new ADR.

## ADR-0076 — ESP-NOW helper-node protocol v1 and a separate ESP32-C3 node firmware target

**Status:** accepted (AKN-0029, start of V2 with existing hardware only). Complements ADR-0069
(unassociated-STA raw TX precondition).

**Context.** V2 begins without purchases, using the two spare ESP32-C3 Super Mini boards as
ESP-NOW helper nodes: a second 2.4 GHz Wi-Fi radio that can scan, send bounded deauth or beacon
floods on request while the ESP32-S3 keeps its own AP/STA role (docs/V2_PLAN.md). The node
needs a wire protocol, a separate firmware target (the C3 is not an S3 app), and its own radio
policy. ESP-NOW shares the node's Wi-Fi channel/PHY and is plain/unencrypted; PMF blocks deauth
and is not bypassed. The AKN main-side Node Link port and Node app are a separate task
(AKN-0030) and must not be added to the main firmware in AKN-0029.

**Decision.**
1. **Pure protocol component `components/akn_node_proto`** (L1 pure in `check_layers.py`, no
   ESP-IDF headers, host-tested): frame ≤ 250 octets with magic `AKN2` (41 4B 4E 32), version
   1, type, flags (`REPLY` informational), node_id (0 = any node), seq, length, payload
   ≤ 235 octets and CRC16-CCITT (poly 0x1021, init 0xFFFF) last. Big-endian fields. Twelve
   message types: PING/PONG, STATUS_REQ/STATUS (uptime, channel, last_error, tx_ok, tx_err —
   no temperature/RSSI), SCAN_REQ/SCAN_RESULT (chunks ≤ 6 APs AND payload ≤ 235, max 32 APs;
   record bssid/channel/rssi/ssid_len/ssid/flags), DEAUTH_REQ (unicast bssid, client or
   broadcast flag, channel 1..14, non-zero reason, duration 100–3000 ms, interval 20–500 ms) /
   DEAUTH_DONE (sent/tx_ok/tx_err/reason), BEACON_START (channel, interval 20–1000 ms, 1..4
   SSIDs ≤ 32 B) / BEACON_STOP / ACK, ERROR. Strict bounds everywhere: invalid structure/
   bounds → `AKN_ERR_INVALID_ARG`, unknown type → `AKN_ERR_NOT_SUPPORTED`, CRC mismatch →
   `AKN_ERR_IO`; corrupt frames are dropped without reply. Format in
   `docs/node-protocol.md`.
2. **Separate ESP-IDF project `node/` (target `esp32c3`).** `node/CMakeLists.txt` is its own
   project with `EXTRA_COMPONENT_DIRS` pointing at the pure `akn_err` and `akn_node_proto`
   components and a `FATAL_ERROR` guard unless `IDF_TARGET=esp32c3`; it compiles the pure
   `dot11_mgmt.c` unchanged. `components/akn_node`: `node_radio.c` is the only `esp_wifi_*`
   caller (unassociated `WIFI_MODE_STA` + `esp_wifi_start`, channel change,
   `esp_wifi_80211_tx` deauth/beacon, active scan ≤ 32 AP / 3 s, TX ok/err counters; never
   connects; no TX at boot); `node_espnow.c` is the only `esp_now_*` caller (broadcast peer on
   the current channel, receive callback → 8-entry queue, send ≤ 250 B); `node_cmd.c` command
   state machine (PING→PONG, STATUS_REQ→STATUS, SCAN_REQ→chunked SCAN_RESULT,
   DEAUTH_REQ→bounded timer→DEAUTH_DONE, BEACON_START/STOP→ACK with 60 s auto-stop,
   errors→ERROR, busy→`NODE_ERR_BUSY`, channel save/restore around operations); `node_main.c`
   boot and 5 ms loop. `scripts/build_node.sh --docker` builds in `espressif/idf:<.idf-version>`
   with `idf.py -DIDF_TARGET=esp32c3 build` into `node/build/` (`akn-node.bin`, `flash_args`).
   NimBLE is off and a single app partition is used.
3. **Node radio policy is separate from the AKN main policy.** `scripts/check_radio_policy.py`
   keeps scanning only `components/`, `apps/`, `main/`; `scripts/check_node_policy.py`
   (check.sh check 31, unit-tested by `scripts/test_check_node_policy.py`) enforces
   `esp_wifi_*` only in `node_radio.c`, `esp_now_*` only in `node_espnow.c`,
   `esp_wifi_set_mode` with `WIFI_MODE_STA` only, no `esp_wifi_connect`, no IP-stack calls,
   `akn_node_proto` pure, and the esp32c3 CMake guard. The main firmware has **no** `esp_now`
   caller (AKN-0030).
4. **Security stated plainly.** ESP-NOW here is unencrypted with no session, key or replay
   window: any device on the control channel can send commands. Lab channel and owned devices
   only ("ESP-NOW şifresizdir; lab ağı, yabancı cihazla çalıştırma"); operations are bounded
   and the node never connects. An encrypted/authenticated session is a later ADR.
5. **Channel model.** ESP-NOW rides the node's Wi-Fi channel: the node boots on control
   channel 1, sends nothing until a valid command, saves the control channel, tunes to the
   operation channel for DEAUTH/BEACON, and restores the control channel before/while reporting
   back; SCAN restores it before sending results. Main side must be on the control channel;
   deauth has no mid-run cancel in v1 (ends at duration_ms).

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Add the node as an app inside the AKN S3 firmware | The helper is a separate ESP32-C3 board with its own radio; an S3 app cannot run on it and sharing the S3 image would drag UI/board dependencies into a 4 MB C3 node. |
| Use Wi-Fi AP/STA connection (TCP/UDP) between S3 and node | Needs a network/IP stack, association and a second AP; ESP-NOW is connectionless and works unassociated, and the node must stay connection-free (ADR-0069 precondition). |
| Encrypted ESP-NOW / session key in v1 | Adds key provisioning/storage and pairing the task does not define; honest lab-only plain protocol documented, encryption is a later ADR. |
| 6 AP records per chunk without a payload cap | 3 + 6 × (10 + 32) = 255 > 235 payload octets would exceed the 250-octet ESP-NOW frame; chunking is both ≤ 6 records and ≤ 235 octets, with greedy packing on the node. |
| Put `esp_now` Node Link in the main firmware now | Explicitly split to AKN-0030; AKN-0029 keeps the main firmware untouched and its radio policy unchanged. |
| One check script for both firmwares | Main firmware has its own port allowlists (Wi-Fi/BLE/STA/GATT/raw-L2) that would need node/ exceptions; a dedicated node policy script keeps both simpler and testable. |

**Consequences.** AKN-0029 adds `components/akn_node_proto` (42 components, layer L1 pure),
the separate `node/` ESP32-C3 firmware, `scripts/build_node.sh`, `scripts/check_node_policy.py`
(+14 unit tests), `test/host/test_node_proto.c` (8 tests; host 180/180), check.sh 31/31, docs
and HIL-39. Node ESP32-C3 build verified to `node/build/akn-node.bin`; main firmware and kit
builds unchanged. No main-firmware `esp_now` path, no Node app, no emulator scenario for the
node (separate target); HIL-39 is written but not run. V2 purchases remain out of scope.

**Revisit trigger.** AKN-0030 needs discovery/addressing (node MAC list, unicast replies)
beyond broadcast, a mid-operation cancel, or a different channel policy; a future version adds
an encrypted/authenticated session; the node gains BLE/RC522/IR (V2.3); or real HIL shows
ESP-NOW frame loss/channel timing needing retries or a different frame layout (protocol
version bump).

## ADR-0077 — Main-side Node Link: single-owner ESP-NOW port and single-radio policy

**Status:** accepted (AKN-0030, V2.1). Builds on ADR-0076 (node protocol + C3 firmware) and
ADR-0069 (unassociated `WIFI_MODE_STA` precondition).

**Context.** AKN-0029 delivered the pure `AKN2` protocol and the separate ESP32-C3 helper-node
firmware, leaving the AKN S3 main firmware free of `esp_now`. AKN-0030 adds the main-side
client: discovery, ping/status, chunked scan assembly, bounded deauth and beacon controls. The
S3 has **one Wi-Fi radio** shared with the existing receive transport, raw-L2 attack ports and
STA/AP attack ports, so the new port needs the same single-owner discipline and an explicit
radio-policy allowlist. ESP-NOW is plain/unencrypted and rides the S3's unassociated STA
channel; the node's own radio also saves/restores its control channel around operations.

**Decision.**
1. **New L3 component `components/akn_node_link`** (pure core + port). `node_link.c/h` has no
   ESP-IDF header and is host-tested: node table (≤8 entries keyed by `node_id`, source MAC,
   last-seen, last PONG uptime, last STATUS uptime/channel/tx counters/last error, optional
   RSSI), outbound frame queue, seq allocation and reply matching with reply timeout (1 s),
   2 retries for single-reply requests (scan waits 4 s attempt/5 s window; deauth does not
   retry while the node runs it), late/duplicate reply rejection, discovery (broadcast PING,
   2–5 s window), STATUS, SCAN chunk assembly (≤32 APs, duplicate/overlap/total mismatch and
   missing-chunk timeout are errors), bounded DEAUTH (100–3000 ms, interval 20–500 ms) with
   `DEAUTH_DONE` counters/timeout, BEACON_START/STOP (1 SSID, 20–1000 ms, 5–60 s; main sends
   BEACON_STOP at requested duration, at 60 s the node auto-stop is reported), ERROR code →
   `akn_err_t`/string, and local `stop()` from any state.
2. **Single ESP-NOW owner port `components/akn_node_link/port/node_link_port.c`.** The only
   `esp_now_*` caller in the main firmware and the only Node-link caller of `esp_wifi_*`
   (`init/deinit/set_storage/set_mode/start/stop/set_channel`): lazy open at app action (never
   at boot), unassociated `WIFI_MODE_STA` with RAM storage and no connect/config, broadcast
   peer plus unicast node MAC peers up to the 20-peer ESP-NOW limit, receive callback → queue
   for the app tick, send ≤250 octets, send-status counters, symmetric close (`esp_now_deinit`
   then Wi-Fi stop/deinit). `scripts/check_radio_policy.py` adds `NODE_LINK_CALLS`, pins the
   port to `WIFI_MODE_STA` only, and keeps the pure `akn_node_link` core free of ESP-IDF
   headers/radio calls; existing transport/port allowlists are unchanged.
3. **Single-radio ownership at the app boundary.** One app runs at a time; the Node app opens
   the link on accepting the warning and closes the port on exit. While open the Node link
   owns the S3 Wi-Fi radio (no survey/attack/STA port runs concurrently on the S3; the screen
   states "single radio: node link owns Wi-Fi"). The C3 node is a separate radio and keeps
   running: leaving the Node app releases the S3 radio so another app (e.g. evil twin) can
   run, while an already-started node deauth/beacon continues to its own bound (deauth
   duration; beacon 60 s auto-stop) — logged as "node keeps running; radio released".
4. **Node app `apps/app_node` (`Node: Link`, Network 4th, 32 apps).** Warning (authorised lab
   only + ESP-NOW is unencrypted) → open → Discover nodes (broadcast PING, 3 s) → node list
   (node_id + MAC + uptime) → command menu: Ping, Status, Scan APs (SSID/channel/RSSI/BSSID),
   Deauth (broadcast or BSSID+client hex editor, channel 1–14, duration 100/500/1000/2000/
   3000 ms, confirmation summary, "waiting for node...", DEAUTH_DONE counters), Beacon spam
   (channel, 1 SSID, interval 20/100/500/1000 ms, duration 5/10/30/60 s, confirmation with
   "node will auto-stop at 60 s", elapsed/status, Stop). Every result/timeout is shown; logs
   contain numbers and state labels only (never SSID/MAC).
5. **Emulator seam.** `test/emu/radio_image/components/akn_node_link` substitutes the port
   with a fake answering PONG/STATUS/two SCAN_RESULT chunks/DEAUTH_DONE/BEACON ACK; the radio
   test image allowlist becomes eight names (ADR-0032/0033/0053/0062/0065/0071/0077) checked by
   `check_emu_image.py`; `test/emu/radio/v2-node-link.toml` drives the full app flow.
   Integration evidence only: no RF/channel behavior is modelled; two-board behavior is
   HIL-39.
6. **Security stated plainly.** ESP-NOW remains unencrypted with no session/key/replay window;
   lab channel and owned devices only. No crypto/key handling was added.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Call `esp_now_*` directly from the app | Breaks the single-owner port pattern and the radio policy: every radio call stays in one allowlisted port, and pure state machines stay host-testable. |
| Open ESP-NOW at boot or keep it open across apps | The S3 has one Wi-Fi radio; holding it would block survey/attack/STA apps and contradict the no-TX/no-radio-at-boot rule. The link opens only on an explicit app action and closes on exit. |
| Use the existing net_toolkit/attack port for esp_now | Their allowlists are STA/lwIP or raw-802.11 TX; adding `esp_now_*` there would widen unrelated ports. A dedicated port keeps each allowlist minimal. |
| Block another app until the node's 60 s beacon ends | The C3 is a separate radio and keeps its bounded command; the S3 radio is free immediately for a new app. Honest on-screen/log notice states the node continues its own bound. |
| Retry DEAUTH_REQ like single-reply requests | A retried deauth while the node runs would get `NODE_ERR_BUSY`; the operation is bounded and reports `DEAUTH_DONE` at its end, so the client waits duration + margin and reports a timeout honestly. |
| Add ESP-NOW session encryption in v1 | Out of scope (AKN-0030 AC) and needs key provisioning/pairing; the plain lab-only posture is stated on the warning screen and docs. |

**Consequences.** AKN-0030 adds `components/akn_node_link` (layer L3: pure core + ESP-NOW
port), `apps/app_node` (32 apps; Network `Node: Link` after `dnsdhcp`), the radio-policy
allowlist/mode pin and tests, layer classification, host tests `test_node_link.c`,
`test_ui_node.c`, `test_ui_narrow_node.c`, the radio emulator fake component + `v2-node-link`
scenario and the Network (4) updates in existing scenarios, and ADR-0077. Verified: host
183/183, firmware + kit + emu-radio builds, `scripts/check.sh` 31/31, emulator scenario PASS.
**HIL-39 is not run** (two C3 boards + S3 real ESP-NOW; see HIL_CHECKLIST). V2 purchases and
C3 BLE remain out of scope; AKN-0028 WPS on-air remains PLANNED.

**Revisit trigger.** Real HIL shows ESP-NOW frame loss needing a different retry/timeout or
unicast-reply addressing; a mid-run node operation cancel is added; a multi-node scheduler
replaces the one-node command table; or an encrypted/authenticated session is designed
(protocol version bump + new ADR).

---

## ADR-0078 — Node BLE second radio (AKN-0031): protocol version 2, NimBLE observer+broadcaster, single-radio busy rule

**Status.** Accepted (AKN-0031, V2.2).

**Context.** The ESP32-C3 helper node already exposes a second 2.4 GHz Wi-Fi radio over the
ESP-NOW helper protocol (ADR-0076/0077). AKN-0031 makes the C3's BLE radio a second, remotely
driven capability (passive BLE scan and advertisement spam) over the same plain ESP-NOW link,
and adds BLE tools to the main-side **Node: Link** app. The C3 has a single 2.4 GHz radio
shared by Wi-Fi and BLE (coexistence), so Wi-Fi operations and BLE operations cannot run at the
same time; existing v1 nodes must remain compatible with the main side.

**Decision.**
1. **Protocol version 2, backward compatible.** Keep magic `AKN2`, frame ≤ 250 octets, header
   and CRC unchanged. Original Wi-Fi types 1..12 stay on the wire with version **1**; new BLE
   types 13..16 carry version **2**: `BLE_SCAN_REQ` (duration 1–5 s), `BLE_SCAN_RESULT`
   (`chunk_idx`/`chunk_total` 1..24, `count` ≤ 6, records of addr 6 B, addr_type 0..3, rssi i8,
   adv_len ≤ 31, raw AD bytes; ≤24 devices, greedy packing ≤6 records and payload ≤ 235),
   `BLE_ADV_START` (channel 0/37/38/39, mode 1..5 FLOOD/UUID_SPAM/NAME_SPOOF/IBEACON/EDDYSTONE,
   interval 100–1000 ms, duration 5–60 s [node auto-stop at 60 s]), `BLE_ADV_STOP` (empty) and
   `ACK`/`ERROR`. `type_min_version()` maps types; the decoder accepts versions 1..2 and
   rejects a version below the type minimum (e.g. v1 frame with a BLE type) and versions
   0/3; unknown type is `NOT_SUPPORTED` before CRC/version checks. Strict exact-length and
   field-bound validation on every BLE decoder.
2. **Node BLE (`node/components/akn_node/node_ble.c`).** NimBLE with **observer +
   broadcaster only** (`sdkconfig.defaults`: `CONFIG_BT_ENABLED=y`, NimBLE enabled, central and
   peripheral off, observer/broadcaster on). Lazy host init on the first BLE command (nothing
   at boot). Passive scan (`ble_gap_disc`, `passive = 1`, 1–5 s, first-seen dedupe by
   address+type, latest RSSI/AD, ≤24 devices). Advertising is non-connectable and
   non-discoverable (`BLE_GAP_CONN_MODE_NON` / `BLE_GAP_DISC_MODE_NON`) and reuses the audited
   pure `adv_build`/`adv_policy`/`ble_spam_ctrl` builders and controller from
   `components/akn_ble_attack` unchanged (neutral name-spoof examples; bounded interval,
   duration and 60 s auto-stop). `BLE_ADV_STOP` or the node's own duration/60 s stops it.
   `scripts/check_node_policy.py` restricts `ble_gap_*`/`ble_hs_*`/`nimble_port_*` calls to
   `node_ble.c` only, forbids connect/security/GATT and central/peripheral mode tokens,
   requires passive scan + non-connectable adv start/stop, and pins the sdkconfig role keys.
3. **Single radio — explicit busy.** Wi-Fi commands (`SCAN_REQ`, `DEAUTH_REQ`,
   `BEACON_START`) and BLE commands (`BLE_SCAN_REQ`, `BLE_ADV_START`, `BLE_ADV_STOP`) never run
   together: `node_cmd.c` checks both directions and answers the conflicting request with
   `ERROR(BUSY)` (`NODE_ERR_BUSY`); `node_cmd_busy()` includes `node_ble_adv_active()`.
   `BLE_SCAN_REQ` is a blocking 1..5 s passive scan like `SCAN_REQ`.
4. **Main-side link (`components/akn_node_link`).** `node_link_ble_scan()` arms a
   `BLE_SCAN_REQ` with a hard 6 s window and no retries; chunks are assembled into ≤24 devices
   with a chunk mask, rejecting duplicate chunks, chunk-total mismatch, index overflow and
   total-device overflow; completes when every chunk arrived, otherwise timeout. The link's
   BLE scan state is `BLE_SCAN` and devices hold raw AD bytes; name/UUID/manufacturer/beacon
   parsing stays on the main side via the existing `akn_ble` `ble_adv_parse_ad`. BLE adv:
   `node_link_ble_adv_start()` validates bounds, waits for `ACK(BLE_ADV_START, NONE)` →
   `BLE_ADV_ACTIVE` with a 60 s local deadline; requested duration < 60 s triggers
   `BLE_ADV_STOP` with reason `DURATION`; user stop requests `BLE_ADV_STOP` with reason `USER`;
   `ACK(BLE_ADV_STOP, NOT_RUNNING)` reports `AUTO_STOP`; `ERROR(BUSY)` maps to
   `AKN_ERR_BUSY`; a late reply in active state is counted. No new port/radio call: BLE rides
   the existing `esp_now_*` port and protocol.
5. **App (`apps/app_node`, `Node: Link`).** Command menu gains two rows: **BLE scan** (running
   screen with "passive 3 s window 6 s", list of ≤24 devices with name/address/RSSI, detail
   screen via `ble_adv_parse_ad` showing type/RSSI/len, flags, name, optional UUID16/UUID128/
   mfg/svc16 and beacon class) and **BLE adv spam** (setup: mode/channel/interval/duration/
   Start; confirmation dialog with "authorised lab only" and "node will auto-stop at 60 s";
   running screen with mode/channel/interval/duration, elapsed, "auto-stop at 60 s",
   `OK/BACK: stop`, "exit: node keeps running"; result `stopped: user/duration`,
   `auto-stop at 60 s`, busy/other errors; all logs carry counts/state only — no address or
   name). Link owns the S3 radio as before; fire-and-forget exit keeps the node's bounded BLE
   adv running to its duration/60 s auto-stop.
6. **Emulator seam.** `test/emu/radio_image/components/akn_node_link/node_link_port_fake.c`
   answers `BLE_SCAN_REQ` with two `BLE_SCAN_RESULT` chunks (3 devices, including name/mfg and
   Eddystone URL data) and `BLE_ADV_START`/`BLE_ADV_STOP` with `ACK`; new scenario
   `test/emu/radio/v2-node-link-ble.toml` drives BLE scan list/detail and BLE adv start/stop.
   Integration evidence only: no real BLE radio or ESP-NOW RF is modelled; real hardware is
   HIL-39.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Bump all frames to version 2 | Breaks the v1 wire compatibility requirement; per-type minimum version keeps old Wi-Fi frames byte-identical and only BLE types at v2. |
| Parse BLE advertisements on the node | Duplicate parser and loses field richness; the main side already has the audited `akn_ble` `ble_adv` parser. The node returns raw AD bytes so detail/beacon classification stays in one tested pure core. |
| Allow Wi-Fi and BLE commands concurrently | The C3 has one 2.4 GHz radio with coexistence; overlapping scan/adv and deauth/beacon risks radio failures/timeouts. Explicit mutual exclusion with `ERROR(BUSY)` is deterministic and testable. |
| Enable central/peripheral/GATT on the node | Out of scope and expands attack surface; observer+broadcaster cover scan and adv only and are pinned by the policy check. |
| New ESP-NOW/BLE transport protocol or second port | BLE rides the existing Node Link/ESP-NOW port and v2 frames; no new radio allowlist or background service is needed. |

**Consequences.** AKN-0031 adds protocol v2 constants/structs/codecs/decoders and host tests
(`test_node_proto.c`), `node_ble.c/h` + `node_cmd.c` busy handling + `sdkconfig.defaults`
NimBLE observer/broadcaster + policy/tests, link BLE scan/adv state machines and host tests
(`test_node_link.c`), app BLE scan/adv screens and UI/narrow tests
(`test_ui_node.c`, `test_ui_narrow_node.c`), host UI fake port BLE replies, emulator fake seam
BLE replies + `v2-node-link-ble.toml`, ADR-0078, and docs updates (`node-protocol.md`,
`V2_PLAN.md`, README, V1_USER_GUIDE, HIL-39, SECURITY_SCOPE, VALIDATION, ARCHITECTURE,
TASKS). Verified: host suite, `scripts/check.sh` 31/31, node build (esp32c3), AKN prod + kit
builds. **HIL-39 is not run** (needs C3 board + phone BLE scanner + S3); emulator scenario
written and run only if esp-emu is available.

---

## ADR-0079 — Passive PMKID/handshake capture on the C3 helper node (AKN-0032): protocol v2 types 17..20, promiscuous RX + pure EAPOL core, Node: Link PMKID tool

**Status.** Accepted (AKN-0032, V2.3).

**Context.** The V2 ESP32-C3 helper node (AKN-0029/0030/0031) is a second 2.4 GHz radio for the
owned lab. AKN-0032 makes it capture PMKID/4-way handshake material **passively** while the S3
keeps its own role, relay each hashcat 22000 line over ESP-NOW, and expose a confirmed
`PMKID capture` tool with `.22000` export in the main-side **Node: Link** app. No deauth or
association trigger is added in this task: capture depends on real EAPOL traffic on the
selected channel.

**Decision.**

1. **Protocol v2 extension (types 17..20).** `PMKID_START` (channel 1..14, duration 5..60 s),
   `PMKID_RESULT` (fragmented line: `chunk_idx`/`chunk_total` 1..16, `total_len` 1..1400,
   kind 1 PMKID / 2 HS, `ssid_len` 0..32 + SSID, `bssid` 6, line bytes ≤191 with a 32-byte
   SSID; payload ≤235), `PMKID_STOP` (empty) and `PMKID_DONE` (rx/eapol frames, pmkid/hs
   counts ≤16, tx/rx errors, reason COMPLETED/STOPPED/ERROR/ABORTED). Same `AKN2` frame and
   CRC; the new types keep wire version 2 (`type_min_version`), strict exact-length and
   bounds decoders, unknown type 21 `NOT_SUPPORTED`. Lines longer than the 235-octet payload
   are split into ordered chunks because a hashcat 22000 EAPOL line can reach ~1223 bytes.
2. **Node promiscuous RX is isolated in `node_radio.c`.** The existing unassociated
   `WIFI_MODE_STA` interface gains a bounded promiscuous queue (MGMT+DATA+CTRL filter, 8
   frames × 600 B, dropped counter) enabled only by a capture and disabled symmetrically on
   stop/expiry; it remains the only `esp_wifi_*` caller. `node_pmkid.c` is passive: it does
   not reference `node_radio_send_deauth`/`node_radio_send_beacon`/`node_radio_tx_frame`.
   `check_node_policy.py` pins the promiscuous calls/mask to `node_radio.c`, pins
   `eapol_parse_frame`/`eapol_handshake_*`/`wpa22000_format_*` to `node_pmkid.c`, forbids TX
   there and requires the pure `eapol_core.c`/`wpa22000.c` sources in the node CMake. The
   pure Wi-Fi sources (`eapol_core`, `wpa22000`, `survey`, `dot11_frame`, `sec_audit`) are
   compiled unchanged from the repository; no ESP-IDF header is needed by them.
3. **Capture flow and channel handoff.** `PMKID_START` is validated and busy-checked (PMKID is
   mutually exclusive with every other node command; all existing busy checks include it).
   The node prepares promiscuous RX on its control channel, sends `ACK(PMKID_START, NONE)`,
   then tunes to the capture channel on the next 5 ms tick (so the ACK is not lost to the
   channel change). Received management frames teach a bounded BSSID→SSID table; data frames
   go through the existing pure `eapol_core` (M1 PMKID KDE, M1–M4 pairing, WPA3/protected
   frames skipped) and `wpa22000` writer. New findings are deduplicated by PMKID/MIC, capped
   at 16, stored with ≤1400-byte lines, and sent as `PMKID_RESULT` chunks on the capture
   channel. Four handshake peer slots bound multi-client interleaving. On `PMKID_STOP` or
   duration expiry the node stops promiscuous RX, sends `PMKID_DONE` (with the stop request's
   `seq` for user stop, the start `seq` for duration/error) on the capture channel, then
   restores its control channel. The main-side Node app switches its Node Link radio to the
   capture channel after the START ACK and back to channel 1 after DONE.
4. **Main-side link core.** `node_link_pmkid_start/stop` add states
   `PMKID_START/PMKID_RUNNING/PMKID_STOP`: START ACK → running with duration+3 s local
   deadline; `PMKID_RESULT` assembly is strictly ordered (first chunk index 0, matching
   header/kind/length/SSID/BSSID, no gaps/overlaps, exact total length), capped at 16
   findings and 1400-byte lines; `PMKID_DONE` maps COMPLETED/STOPPED/ERROR/ABORTED and stores
   counters; `PMKID_STOP` answers with DONE or `ACK(NOT_RUNNING)` (auto-stop); ERROR(BUSY)
   maps to `AKN_ERR_BUSY`; local `stop()` aborts without sending a frame (the node finishes
   its own duration).
5. **Node: Link app.** Command menu adds `PMKID capture`: setup Channel (1..14, default
   strongest AP from the last Scan APs or 6) and Duration (5/10/30/60 s) with `passive
   capture` / `no deauth from node`; confirm dialog (`authorised lab only`, `passive capture
   - no deauth from node`, `exit: node keeps running`); running screen (channel/duration,
   elapsed, live found pmkid/hs, `BACK stops`, `Stopping capture...`); result screen (counts,
   rx/eapol, stop reason + tx/rx errors, findings `PMKID`/`HS` + SSID + BSSID list); Save
   `.22000` writes `captures/node_pmkid_NNNN.22000` through the storage API with atomic write
   and byte-exact read-back validation (`apps/app_node/node_pmkid_save.c/h`), continuing the
   highest existing index, and shows the path plus `cracking is a PC task` / `hashcat -m
   22000`. Logs contain numbers/state only. The existing `pmkid_store` is tied to the
   Wi-Fi PMKID app's per-job pcap/name layout, so a small dedicated writer is used.
6. **Emulator and docs.** The radio-image fake port answers PMKID_START/STOP with canned
   chunked results + DONE; new scenario `test/emu/radio/v2-node-pmkid.toml` runs the app flow
   and save end to end on the emulated FAT card (no RSSI/channel model, integration evidence
   only). The dual-radio "S3 evil twin + C3 capture" recipe and its honest limits (no
   deauth/trigger from the node in AKN-0032; results are delivered only while the Node app
   is open on the capture channel) are documented in `docs/V2_PLAN.md` §8.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Trigger deauth from the node in this task | The task scope is passive capture; adding an 802.11 TX path would need its own policy/rate/confirmation design and risks client disruption. Passive capture is safe and testable; trigger remains a future step. |
| Send the 22000 line in one ESP-NOW frame | ESP-NOW caps payload at 250 octets; EAPOL 22000 lines reach ~1223 bytes. Ordered fragments with a strict decoder + ordered assembler preserve the frame format and give bounded, testable assembly. |
| Parse EAPOL/format 22000 in the app or node from scratch | The repository already has audited pure `eapol_core`/`wpa22000` cores (AKN-0009); the node compiles them unchanged. Duplicating them would risk divergent parsing. |
| Put promiscuous RX in `node_pmkid.c` | Radio policy keeps every `esp_wifi_*` call in `node_radio.c`; a queue API keeps the policy allowlist narrow and the symmetric start/stop checkable. |
| Keep the node on its control channel during capture | ESP-NOW rides the Wi-Fi channel; a passive capture on another channel requires tuning. The explicit control-channel ACK → capture-channel chunks/DONE → restore handoff is documented and handled by the app. |
| Reuse `pmkid_store` for node saves | It writes per-job `<ssid>_<bssid4>_...` + PCAP with a worker; the node flow needs all findings in `captures/node_pmkid_NNNN.22000`. A small atomic writer with read-back is simpler and testable. |

**Consequences.** AKN-0032 adds protocol v2 types 17..20 + codecs/decoders/tests;
`node_radio.c` promiscuous queue; `node_pmkid.c/h`; `node_cmd.c` busy/handlers; policy script
+ 6 tests; link PMKID state machine + 2 tests; app PMKID screens + `node_pmkid_save.c/h` +
2 UI tests + 1 narrow test; host fake/emulator fake replies + `v2-node-pmkid.toml` (PASS);
ADR-0079; docs updates. Verified: host 183/183 (cases increased), `scripts/check.sh` 31/31,
node build, AKN prod + kit + emu-radio builds, emulator v2-node-pmkid PASS. **HIL-39 is not
run** (owned C3 + S3 + WPA2 AP/client + PC hashcat).

---

## ADR-0080 — Emulator compatibility after V1/V2 (AKN-0033): PSRAM placement for boot heap, `--elf` BLE controller model, host diagnostic filter, IR RMT timeout and scenario baseline

**Status.** Accepted (AKN-0033, V2 maintenance).

**Context.** The Tier 3 emulator suite (30 production scenarios) had fallen to 0/30 as the
V1/V2 apps, BLE/NimBLE libraries and launcher grew. The failures were a mix of real firmware
regressions exposed by the emulator, an emulator harness gap, and stale scenario expectations:

1. **Boot internal heap 115 180 B < 200 000 B floor.** Not BT boot init: V1/V2 apps added
   large zero-initialised statics to internal `.bss` (`app_node` link/PMKID state ~27.5 KB,
   `app_net_toolkit` buffers ~26 KB, `app_ir` ~12.2 KB, DNS/DHCP and attack receive frames
   ~2.3 KB, etc.). The board has 8 MB PSRAM enabled under ADR-0031; the 200 000 B internal
   floor stays the acceptance gate, so lowering it would hide a real regression.
2. **`btController` task watchdog hang on WiFi app start.** esp-emu 1.5 models the BLE
   controller by intercepting the application ELF's BT symbols; `scripts/test_emu.py` did
   not pass `--elf`, so the controller never got its emulated backend and spun until the task
   watchdog fired (`v0-boot-and-menu`, `v1-smoke-core` schedule never reached `end_ms`).
3. **esp-emu host diagnostics in the UART stream.** esp-emu writes `[INFO  module]` /
   `[WARN  module]` lines (e.g. `Panic intercept: ...`, DNS upstream `192.168...`) to the same
   stream as the firmware serial log, causing forbidden-word false positives; a real firmware
   abort still emits unbracketed `Firmware abort:` plus `Backtrace:`.
4. **IR RMT TX `flush timeout` error logs.** `akn_ir` slices `rmt_tx_wait_all_done` waits in
   20 ms steps; ESP-IDF's driver logs `E rmt: rmt_tx_wait_all_done(...): flush timeout` for
   frames longer than one slice (normal NEC ~68 ms), also on hardware. The loopback still
   decodes 7/7 protocols; there is no TX failure or mismatch. The scenario forbade the bare
   word `timeout`, turning the driver's informational error log into a failure.
5. **Self-test RAM check and heap delta.** The RAM block/floor logic was correct (32 KiB
   block, 128 KiB floor); it failed only because the boot heap was low. Walk keys landed
   during the automated checks, so the app never stopped and its 1.2 KB state leaked into the
   `heap_delta_max` window.
6. **Stale scenario baselines.** Registry is now `n=32`; launcher is two-level (category row
   indices differ between production and storage image, hidden/dimmed rows skipped); NFC
   NDEF bytes/pages and Classic dump availability changed; radio fake classified only DNS
   queries (`dport 53`) not responses (`sport 53`); BLE flood device list refreshes on the 1 s
   diag tick; some expected log orders were wrong.
7. **Real firmware defects exposed while fixing scenarios.** `akn_storage` could call
   `xTaskNotifyGive(s_task)` from an I/O error before the storage task handle assignment
   (boot-time assert), now guarded; DNS/DHCP and raw-L2 attack apps put a ~2.3 KB receive
   frame on the UI task stack (`A stack overflow in task akn_ui`), now a PSRAM static; the
   radio fake's DNS counting was fixed for responses.

**Decision.**

1. **Large zero-init statics live in PSRAM via `EXT_RAM_BSS_ATTR`.** App/component buffers
   that are zero-initialised and not needed by DMA/IRAM code use the ESP-IDF
   `.ext_ram.bss` section attribute (`CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y` in
   `sdkconfig.defaults`, inherited by production, kit and every emulator image). ESP-IDF v6.1
   defines the macro as an empty macro when that config is off, so a PSRAM-less build still
   compiles safely (the statics remain in internal `.bss` and the internal heap floor is then
   not guaranteed). The host shim (`test/host/port/include/esp_attr.h`) keeps it empty. Other
   components/apps with big zero-initialised display/IR/UI buffers follow the same placement
   where safe. The 200 000 B internal RAM floor (ADR-0031) is unchanged.
2. **The harness passes the image ELF to esp-emu.** `scripts/test_emu.py` always adds
   `--elf <image.elf>` for production and test images; no firmware conditional disables BT.
   BLE/NimBLE continues to start on the production path under emulation; RF still uses the
   radio image's substituted transports. Esp-emu host lines matching `^\[(INFO|WARN|ERROR|
   DEBUG|TRACE)\s+\S+\]` are dropped before scenario assertions; `Firmware abort` is added to
   the default forbidden output so runtime aborts still fail.
3. **IR timeout interpretation.** `v03-ir-loopback` no longer forbids the bare word
   `timeout`; it keeps `mismatch`, `ir: tx failed`, all 7 decoded `ok` lines and `done 7/7`.
   The ESP-IDF driver error log on sliced waits is documented as normal for long frames.
4. **Scenario baselines updated honestly, not weakened.** Registry expectations match `n=32`
   and current order; `heap_min`/`mem_min` stay 200 000; selftest walk timings start after
   automated checks finish (~7.4 s emulated) and `end_ms` covers the first periodic diag line
   after app stop (heap delta 0); two-level menu navigation, NFC NDEF/page counts, radio
   ordering, fake DNS counter and BLE flood timing are corrected. Storage/fwupdate images
   keep their own scenario baselines.
5. **Test-image-only FAT formatting fix.** The fwupdate image's 4 MB `fwstage` seed (two
   2 026 192 B app copies + 65 536 B bad-project file) did not fit IDF's default two-FAT /
   512-root-entry FAT layout (`NoFreeClusterException`). The test image now formats that
   volume with one FAT table and 128 root entries (same 512-byte sectors, wear levelling,
   partition table and sdkconfig); production partitions and firmware are untouched.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Lower `heap_min` below 200 000 or delete the gate | Hides a real 95 KB internal-RAM regression on a board with PSRAM (ADR-0031); moving large zero-init statics to PSRAM restores the baseline with no functional change. |
| Disable BT/NimBLE in emulator builds or skip the WiFi app | Changes the firmware under test and stops exercising the real startup path; esp-emu 1.5 models BLE when given `--elf`. |
| Ban `timeout` from all logs or change `akn_ir` to one long blocking wait | The driver log is normal ESP-IDF behaviour for long RMT frames; splitting the wait is deliberate responsiveness for UI. Assert the real outcomes (7/7 decode, no tx failure) instead. |
| Add a sixth/more substitutions or alter production partition table for fwstage | Violates ADR-0023/ADR-0044 image contracts; only the test volume's FAT formatting changed. |
| Make `EXT_RAM_BSS_ATTR` unconditional in firmware | Would produce `.ext_ram.bss` without PSRAM and break link/placement; rely on the IDF-provided conditional macro. |

**Consequences.** AKN-0033 moves large zero-init app/component statics to PSRAM (boot heap
`115 180 -> 211 452 B`, internal `int_min 211 300 B` on production; storage ~204.9 KB, radio
~216.5 KB), adds `--elf` and host-diagnostic filtering to `scripts/test_emu.py` (harness tests
updated), fixes the storage boot notification race and UI-stack receive-frame overflow, fixes
the radio fake DNS response count, updates production/radio/storage scenarios and the
fwupdate test-image FAT layout, and adds this ADR plus TESTS/VALIDATION/TASKS/docs notes.
Final verified results are recorded in `docs/VALIDATION.md` §3.26 and TASKS.md AKN-0033.

---

## ADR-0081 — WPS on-air engine: self-contained crypto, EAPOL/EAP framing, bounded attempt state machine, non-QoS raw data TX and NACK→wps_pin feedback

**Status:** accepted (AKN-0028, V1.1). Builds on ADR-0074/0075 (WPS split and pure PIN core).

**Context.** AKN-0027 delivered the pure WSC TLV codec, M1/M2 skeleton builders and the
split-PIN scanner, explicitly leaving crypto, EAPOL/EAP framing and the radio port to
AKN-0028. AKN-0028 was re-scoped (this ADR) to **engine + port only**: UI, emulator scenario
and HIL-38 execution moved to AKN-0034 because a UI with no verified on-air path would
misrepresent capability and inflate the task. The repo has no crypto library on the pure
host build and `check_radio_policy.py` forbids ESP-IDF headers in pure attack cores, so the
WPS crypto must be self-contained C11 and the radio isolated in one port.

**Decisions.**

1. **Clean, self-contained crypto primitives in `wps_crypto.c/h`.** FIPS 180-4 SHA-256,
   RFC 2104 HMAC-SHA256, FIPS 197 AES-128 with CBC (zero IV), the WSC KDF (label
   `"Wi-Fi Easy and Secure Key Derivation"`, 80 octets → AuthKey 32 / KeyWrapKey 16 / EMSK
   32), and the WSC derivations. Following the WSC/hostap reference (not the loose task
   summary), `DHKey = SHA-256(g^AB mod p)` over the 192-octet shared secret and
   `KDK = HMAC-SHA256(DHKey, N1 || MAC_E || N2)`; the Authenticator and Key Wrap Authenticator
   are the first 8 octets of HMAC over the previous message plus the current message prefix
   *before* the Authenticator attribute (Key Wrap Auth covers the decrypted plaintext prefix
   before the KWA attribute, keyed by KeyWrapKey). Encrypted Settings are AES-128-CBC with a
   16-octet zero IV prefix and WPS `0x80 0x00…` padding; the decoder accepts WPS padding and
   PKCS#5-style padding for interoperability. No heap, no logging.
2. **DH group 5 in `wps_dh.c/h`.** RFC 3526 §2 1536-bit prime, g = 2, fixed 48 × 32-bit
   limb Montgomery exponentiation (n0inv = 1 because p ≡ -1 mod 2^32), 192-octet big-endian
   zero-padded public keys, peer and private scalars validated in `[2, p-2]`, and generated
   private exponents from the caller's RNG retried until the top 1024 bits are non-zero
   (RFC 3526 §1 rejects short exponents). No heap; host KATs against independent Python
   vectors and mutual shared-secret equality.
3. **Framing split into pure builders/parsers in `wps_air_core.c` + bounded state machine
   in `wps_air_sm.c`.** 802.11 open-system auth request/response parse, association request
   (SSID, supported rates 1/2/5.5/11 + 6/9/12/18, extended rates 24/36/48/54, fixed WSC
   Request Type IE `DD 0E … 10 4A 00 01 10 10 3A 00 01 02`) and response parse; non-QoS data
   frames with LLC/SNAP 0x888E; EAPOL-Start, EAP-Response/Identity, EAP-Response Expanded
   (vendor 00:37:2A, type 0x00000001 Simple Config, opcode byte), EAP-Request parse and
   EAP-Failure/Success parse; Enrollee M1/M3/M5/M7 builders and Registrar M2/M4/M6/M8 +
   ACK/NACK/Done parsers with per-message required attributes; Credential parse/build and
   Encrypted Settings KWA verification. The state machine is a single PIN attempt:
   `IDLE → AUTH → ASSOC → EAPOL_START → IDENTITY → M1_SENT → M3_SENT → M5_SENT → M7_SENT →
   DONE/FAILED/STOPPED`. All I/O is callbacks (`now_us`, TX, RNG); each step retransmits up
   to 3 times at 600 ms spacing, each attempt has a hard 5 s deadline (per-PIN-attempt ≤ 5 s),
   `stop()` works from every state and wipes key material, and the report exposes PIN/SSID/PSK
   only on a successful M8 credential. Malformed/truncated frames are rejected and counted
   without changing state. M7 includes optional SSID/Auth/Encr/Network Key in its encrypted
   settings when `include_m7_settings` is set (protocol-correct default off).
4. **NACK/EAP-Failure/timeout feed `wps_pin`.** `wps_air_scan_feedback()` maps SUCCESS →
   `WPS_SEND_FOUND`, HALF_FOUND → `WPS_SEND_HALF_FOUND`, PIN_FAILED/TIMEOUT →
   `WPS_SEND_FAILED` (failure counter/backoff/lockout in `wps_pin.c`), AP_LOCKED →
   `WPS_SEND_FAILED` plus `ap_lockout = true` (port calls `wps_scan_ap_lockout`), ERROR/
   STOPPED/NONE → `WPS_SEND_ERROR`. In the FIRST split-PIN phase an M4 whose R-Hash1 matches
   the candidate PSK1 ends the attempt as HALF_FOUND and triggers EAP-Failure; a mismatching
   R-Hash1/R-Hash2 or a WSC NACK (config error 15 → AP_LOCKED, otherwise PIN_FAILED) is a
   failed attempt. The port drives `wps_scan_tick()` with a send callback that runs one
   bounded attempt synchronously and returns the mapped result, so the existing 3 failures /
   30 s × lockout / max 3 lockouts policy and AP-lockout latch are honored unchanged.
5. **Non-QoS raw data TX rules and port ownership.** `port/wps_air_port.c` is the only new
   `esp_wifi_*` caller: unassociated `WIFI_MODE_STA` (no `esp_wifi_connect`, no station
   config), RAM storage, promiscuous RX filtered to MGMT+DATA on one channel, raw TX via
   `esp_wifi_80211_tx` with ToDS=1/FromDS=0 non-QoS data frames and at least 100 ms between
   frames, `esp_fill_random`/`esp_timer`, explicit `open/start/step/stop/close` with nothing
   at boot and radio stop+deinit on stop/close/terminal states. Logs carry state/counters
   only. `check_radio_policy.py` pins `wps_air_port.c` to `WIFI_MODE_STA`, allowlists the
   shared call set, and rejects any `esp_*` call in pure attack cores.
6. **Corrected AKN-0027 IDs.** The WSC reference confirms Enrollee Nonce `0x101A` and
   Registrar Nonce `0x1039` (AKN-0027 had `0x1016`/`0x101A`), and protocol-correct M3–M8
   required sets (M3 Registrar Nonce + E-Hash1/2; M4 Enrollee Nonce + R-Hash1/2 + Encrypted
   Settings; M5/M7 Registrar Nonce + Encrypted Settings; M6/M8 Enrollee Nonce + Encrypted
   Settings). `wps_core.{c,h}` and `test_wps_core.c` were corrected; values still need a
   live-capture confirmation on the owner's AP (HIL-38, AKN-0034).
7. **Scope split.** AKN-0028 is bench-only (engine + port); AKN-0034 owns the WPS UI app,
   emulator fake seam/scenario and HIL-38; AKN-0035 owns the other emulator image package
   repair; AKN-0036 holds the C3 spare RC522/IR V2.4 idea.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Use mbedTLS/ESP-IDF crypto in the pure engine | Violates the layer rule (pure cores must compile on the host without ESP-IDF) and gives no host-testable KATs without mirroring config; a small self-contained implementation is auditable and fast enough for 1536-bit DH on the S3. |
| Copy hostap/reaver code | Reference is BSD but the repo requires clean independent implementations; only the protocol layout and test vectors are followed. |
| Keep `KDK = HMAC(shared, …)` without SHA-256 | Contradicts WSC/hostap; real APs derive `DHKey = SHA-256(shared)` first, so the simplified form would never interoperate. |
| PKCS#5-only or WPS-only padding | Real implementations differ; encrypt with WPS `0x80 0x00` padding, accept both on decrypt, and always verify Key Wrap Auth. |
| Drive `wps_air` asynchronously and add failure setters to `wps_pin.c` | The scanner's send callback is synchronous by design; running one ≤5 s attempt inside the port's send callback keeps `wps_pin` unchanged and its backoff/lockout unit-tested. |
| QoS data frames or FromDS frames for TX | ESP-IDF `esp_wifi_80211_tx` requires ToDS=1/FromDS=0 non-QoS data for an unassociated STA; QoS/4-address layouts are rejected by the parser and not built. |
| Add the WPS UI in the same task | UI needs confirmation/result flows and an emulator seam that do not belong to the pure engine/port; separating them (AKN-0034) keeps this task verifiable host-side and honest about HIL. |

**Consequences.** `akn_wifi_attack` gains three host-tested pure WPS modules and one target
port; host suite 187/187, checks 31/31, prod/kit builds clean. On-air interoperability
remains HIL_OPEN until AKN-0034 runs HIL-38 against the owner's AP with WPS PIN enabled
(including the AP's lockout/3-error warning). The exact verified results are in
`docs/VALIDATION.md` §3.27 and TASKS.md AKN-0028.

---

## ADR-0082 — `WiFi: WPS PIN` app, save-with-confirmation result record, port API additions and the ninth radio-image substitution

**Status:** Accepted (AKN-0034).

**Context.** AKN-0028 (ADR-0081) delivered the pure WPS on-air engine and the ESP-IDF port
as bench-only code with no UI, and the emulator radio image had no WPS seam. AKN-0034 had
to make the on-air path operator-facing without changing the pure engine semantics, keep
PIN/PSK/SSID/BSSID out of logs, let the operator save a successful result only on explicit
confirmation, and make the flow testable in host UI/narrow tests and the radio emulator.

**Decision.**

1. **Extend the existing port additively.** `akn_wps_air_port.h` keeps the existing
   `open/start/step/stop/close/status` contract and adds
   `akn_wps_air_port_start_single(cfg, pin)` for the single-PIN UI mode (checksum
   validated with `wps_pin_validate`, wiped on stop/close/terminal, run as one M1–M8
   attempt under the same scanner backoff/lockout policy). `akn_wps_air_port_status_t`
   gains live `stage`, `last_outcome`/`last_reason`, `candidate_index`, `first_half`,
   `consecutive_failures`, `lockout_count` and `retry_after_ms` so the running/result
   screens show honest progress, NACK vs timeout and the `retry after X s` countdown.
   The AKN-0027 scanner and AKN-0028 pure engine files are unchanged except for symbol
   renames resolving link-time collisions with ESP-IDF `wpa_supplicant` globals:
   `wps_pin_checksum` → `akn_wps_pin_checksum` (radio image), and `wps_kdf`,
   `wps_derive_keys`, `wps_derive_psk` → `akn_wps_kdf`, `akn_wps_derive_keys`,
   `akn_wps_derive_psk` (production build once the app pulls the port/engine).
2. **App and safety flow.** `apps/app_wps` (`id = "wps"`, title `WPS: PIN`, WiFi category,
   last row) is a pure-UI state machine over the port: owned-AP warning
   (`authorised lab only`, `3 wrong PINs can lock WPS`, `PIN/PSK are not logged`), survey
   target list (WPS IE APs, channel 1–14) plus manual BSSID/channel, split (10,000+1,000)
   or checksum-validated single PIN mode, explicit confirmation naming target/bounds, live
   running screen with immediate BACK stop, result screens DONE/LOCKED/NACK/TIMEOUT/
   EXHAUSTED/STOPPED/ERROR, and a `WPS port unavailable` alert when the port cannot open.
   Logs carry state/count/mode/channel only; host tests and the emulator scenario assert
   no PIN/PSK/SSID/BSSID appears.
3. **Result file policy.** `captures/wps_result_NNNN.txt` (`akn-wps-result 1`) is written
   only after a second explicit confirmation (`Save WPS result?`) that states the file
   contains PIN/SSID/PSK in plain text and is for authorised tests only. Writes are atomic
   with byte-exact read-back; non-printable bytes are replaced with `.`; the first free
   index 0001–9999 is used. A separate confirmation avoids silent secret persistence and
   makes the plain-text risk explicit on screen.
4. **Radio-image seam.** The emulator radio image adds a **ninth** substitution,
   `akn_wifi_attack` (allowlist cap 9, ADR-0082 added to `check_emu_image.py`): the
   radio image's own component builds the production pure WPS cores and the existing
   `wifi_attack_port.c`/`wifi_ap_port.c`, and substitutes only `wps_air_port.c` with a
   fake driven by the pokable `emu_wps_scene` (`RADIO_POKE_VARS`) producing fake M2/M4/M6
   replies, NACK, lockout, timeout, error, split/single success and unavailable outcomes.
   Its `emu-wps:` logs carry counters/channel only.
5. **Emulator scenario and TOML updates.** `test/emu/radio/v2-wps-pin.toml` covers
   warning, manual target, split run to DONE, save confirm, saved, a second run stopped by
   BACK and exit, and forbids PIN/PSK/SSID/BSSID in the serial log. Existing emulator
   TOMLs were updated for the sixth WiFi row (`WPS: PIN`) navigation order.
6. **Verification and honesty.** Host tests `test_ui_wps.c` + `test_ui_narrow_wps.c`
   (240×240 pixel assertions) and the radio scenario cover the UI/port seam; HIL-38 on a
   real owned AP with WPS PIN enabled (lockout observation, PSK verification, log capture)
   remains **HIL_OPEN**.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Add a separate single-PIN entry point in the pure engine | Would duplicate the bounded-attempt state machine; the port can run one explicit PIN through the existing engine and scanner policy. |
| Save the result file automatically on DONE | Persists PIN/PSK without a separate, explicit consent; the dialog warning and second confirmation are the safer operator flow required by the task. |
| Log the found PIN/PSK/SSID for convenience | Violates the no-key-material-in-logs rule; the UI and the result file are the only places secrets appear. |
| Substitute the whole `akn_wifi_attack` component in the radio image | Would drop the production attack/AP ports and pure cores used by the other radio scenarios; only `wps_air_port.c` is faked. |
| Keep the WPS port header unchanged and infer progress in the UI | The UI cannot distinguish NACK vs timeout vs backoff/lockout countdown honestly from the old status; the live fields are small additive changes. |
| Rename the existing WPS port file or wrap it | Renaming would break AKN-0028 references; the `akn_wps_pin_checksum` rename is minimal and keeps the engine/port API otherwise intact. |

**Consequences.** The `WiFi: WPS PIN` app is in the registry/launcher (33 apps total,
WiFi category 6 rows), the radio-image emulator suite includes `v2-wps-pin`, and the
result record format is documented in `docs/wps-format.md`. HIL-38 remains open; no
on-air interoperability claim is made from host/emulator evidence. Verified results are
in `docs/VALIDATION.md` §3.28 and `TASKS.md` AKN-0034.

---

## ADR-0083 — Emulator image packages repair: WPS port state in PSRAM, single-seed fwupdate staging, and stale scenario/timing baselines

**Status:** Accepted (AKN-0035).

**Context.** AKN-0033 (ADR-0080) verified only the production emulator package (30/30);
AKN-0034 added the WPS UI/port and a sixth WiFi row. Re-running the remaining image
packages (radio 16, storage 41, lf 8, usb 8, fwupdate 2) plus the 13 soak and 3 power
scenarios exposed one real firmware regression and several stale scenario/seed baselines:

1. **Internal RAM floor (real regression).** The AKN-0034 WPS port's zero-initialised
   statics (`s_rx_stage` 1 026 B and `s_air` 2 712 B in `port/wps_air_port.c`) pushed the
   fwupdate image's check point to `int_min=197 160 B`, below the 200 000 B ADR-0031 floor
   (`v15-fw-*` `diag: mem fw-check`). The production boot baseline also moved down.
2. **fwupdate seed capacity.** The production application image grew to 2 067 504 B
   (fwupdate image binary) / 2 071 232 B (production). Seeding three full copies into the
   4 MB `fwstage` FAT volume no longer fit (`NoFreeClusterException`).
3. **Stale USB-HID baseline.** The seed `hello.txt` is 4 lines / 23 keys (22 characters +
   Enter), 460 ms estimated, 46 reports, done at 450 ms, stream hash `0xb8a088d0`. Three
   USB/soak TOMLs still expected the old 25-key / 500 ms / 50 reports / 490 ms /
   `0xeb8e85c5` baseline.
4. **Stale soak navigation/timing after UI growth.** `v03-soak` still used the pre-AKN-0015
   IR menu; `v10-soak` did not account for the sixth WiFi row (`WPS: PIN`); `v04-soak`
   expected 7-page NFC writes, one dump, and old post-NFC navigation; `v05-soak` had an
   overlapping OK/DOWN press window that opened HID instead of Modules; `v07-soak` started
   its self-test walk at 6.8 s while the current 2 MB image's automated checks finish at
   ~7.5 s (the passing `storage/v07-selftest` already starts at 9.7 s).

**Decision.**

1. **Move the WPS port state to PSRAM (firmware fix).** Include `esp_attr.h` and mark
   `s_rx_stage` and `s_air` with `EXT_RAM_BSS_ATTR`, consistent with ADR-0080. They are
   zero-initialised, task-context only, never DMA/IRAM. No host test can observe ESP-IDF
   section placement; the regression guard is the existing `int_min >= 200 000` gates in
   `v15-fw-apply`/`v15-fw-refused`/`soak/v15-soak` and the production `v0-boot` floor.
   Result: fwupdate lowest `int_min` 200 524 B (apply) / 200 580 B (refused); production
   boot heap 212 952 B, `int_min` 212 800 B.
2. **One good.bin seed on `fwstage`; derive refused variants in place.** `stage.py` seeds
   only `good.bin` and removes stale `badhash.bin`/`other.bin` from the seed directory;
   `usb_msc_fake.c` selects `PICK_GOOD`/`PICK_BADHASH`/`PICK_OTHER` and, when the named
   file is absent, starts from `good.bin` and patches it in place (one-sector last-byte
   flip for SHA mismatch; 32-byte NUL-padded project field at offset 80 for wrong project).
   The production partition table and `check_emu_image.py --image fwupdate` contract are
   unchanged.
3. **Correct the USB-HID baselines.** Update `test/emu/usb/v12-hid-run.toml`,
   `v12-hid-refused.toml`, `test/emu/soak/v12-soak.toml` and `docs/measurements.md` to
   23 keys / 460 ms / 46 reports / 450 ms / `0xb8a088d0`; the seed file was never changed,
   the old values were stale.
4. **Repair stale soak scenarios only (no harness change).** `v03-soak` rewritten to the
   current IR profile-manager flow (Learn/Save last/Browse/actions/Send confirmation, the
   eight protocol replays, save ir_0001/ir_0002, then App Test IR self-test, Storage write
   test and Settings); its forbid list no longer forbids bare `timeout` (ESP-IDF RMT logs
   `flush timeout`). `v10-soak` navigates UP twice past the sixth WiFi row. `v04-soak`
   expects `nfc: write ok 6 pages`, two dumps with widened tag windows, the real emission
   order, and walks back through the root to IR/Storage. `v05-soak` moves its DOWN press
   from 1300 to 1400 ms (after OK's 60 ms hold). `v07-soak` shifts every press after
   `Run all`, every non-boot poke and `end_ms` by +2900 ms so the walk starts at 9.7 s,
   matching the proven `v07-selftest` timing, preserving all contention/wire/PWM alignment.
   Because the module table polls every 1 s and needs two identical reads, the shifted
   phase moved the slot-0 withdrawal detection past the old alert-close key; the slot-0
   poke is moved 100 ms earlier (34 100 ms, shortly after pin 40 is armed at ~34 000 ms)
   and the close-alert/leave-GPIO/I2C keys +500 ms, leaving SPI and the next poke timings
   unchanged. Pass 2 keeps its +61 690 ms key / +61 450 ms poke offsets plus an extra
   +2 900 ms on its walk/body keys (indices 161-306), pokes 19-34 and `end_ms`
   (138 660 ms) so its run-all at 67 190 ms to walk at 74 290 ms keeps the same ~7.1 s
   check gap (the global +2 900 ms shift had moved its run-all too but not pass 1's).
   The UART text-scene pokes move after monitor open (62 020 / 126 610 ms): the monitor
   opens the driver and then clears its ring, and with the scene already active at open
   the first byte could be drained (1 299 B, CRC `0x8dbfe7b7` instead of 1 300 B,
   `0x26ff6cd1`); setting the scene while the monitor is open logs all bytes.
   `scripts/test_emu.py`, `scripts/test_emu.sh` and the shard helper needed no change.
5. **Preserve the gates.** Host 189/189, `scripts/check.sh` 31/31, production 30/30, all
   image packages and all soaks/power scenarios pass; builds stay at zero warnings.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Grow the `fwstage` partition or change the partition table for the test image | Breaks the production partition contract `check_emu_image.py --image fwupdate` exists to protect; deriving refused variants in place is smaller and test-only. |
| Put the WPS port state on the heap or shrink it | Heap costs fragmentation and adds allocation failure paths; PSRAM `.bss` placement is the established ADR-0080 pattern for large zero-init task-context statics. |
| Add a host test for the WPS port memory placement | The port uses ESP-IDF attributes and is not host-built; placement is only observable in the target link/log gates (`v15-fw-*` and `v0-boot`). |
| Speed up or skip the self-test flash hash so 6.8 s works again | Weakens a real self-test check to keep a stale scenario; scenario timing should follow the proven `v07-selftest` timing. |
| Shift only the early `v07-soak` walk keys and keep pokes unchanged | Would break the timed contention/short/wire/PWM alignment; shifting the whole post-run schedule preserves every relative offset. |

**Consequences.** All image packages are verified on rebuilt images: radio 16/16, storage
41/41, lf 8/8, usb 8/8, fwupdate 2/2, production 30/30, soak 13/13, power 3/3. The real
firmware fix restores the internal RAM floor with zero source-level behavior change in the
WPS UI/engine. The known pre-existing `check_emu_image.py` `SPIFFS_OBJ_NAME_LEN` sdkconfig
difference (root 64 vs fresh image defaults 32, VALIDATION §3.16/§3.28) remains and is not
a component/partition change; `scripts/fmt.sh --check` remains unverifiable on this host
(no clang-format). Exact per-image figures and logs are in `docs/VALIDATION.md` §3.29 and
`TASKS.md` AKN-0035.

---

## ADR-0084 — Optional C3 RC522 NFC read and IR capture/transmit over protocol v3

**Status:** Accepted (AKN-0036, V2.4).

**Context.** The ESP32-C3 helper node used only its 2.4 GHz radio (Wi-Fi/ESP-NOW, BLE,
passive PMKID). The owner has a spare RC522 and the V1-class IR receiver/LED/BC337 parts;
V2.4 may wire them to the C3 **without any purchase**. The C3 Super Mini has few clean GPIOs
(2/8/9 strapping, 18/19 USB, 20/21 UART0, 11–17 absent; 0,1,3,4,5,6,7,10 free). The node
command loop is single-threaded, and the existing protocol v2 has no NFC/IR messages. The app
must stay lab-only, bounded, and must not log the UID or IR address/command.

**Decision.**

1. **Protocol v3, backward compatible.** `NODE_PROTO_VERSION = 0x03`; types 1..12 stay wire
   version 1, types 13..20 stay version 2, and five new types 21..25 carry version 3:
   `NFC_REQ` (`timeout_s` 1..5 s), `NFC_RESULT` (ordered chunks ≤4 of one tag record: `found`,
   `uid_len`+UID ≤10, ATQA u16, SAK, card type code 0..9 matching `nfc_tech_t`),
   `IR_CAPTURE_REQ` (`duration_s` 2..10 s), `IR_CAPTURE_RESULT` (protocol 0 RAW/1..7
   NEC/NECX/RC5/RC6/SIRC12/15/20, repeat/toggle flags, address/command bit widths + values,
   raw pulse count ≤256, printable summary line ≤64 bytes) and `IR_SEND_REQ` (protocol,
   toggle flag, address/command, repeats 1..3), answered by `ACK`/`ERROR`. Decoder accepts
   versions 1..3 and enforces each type's minimum; all lengths/fields are strictly bounded and
   the CRC16-CCITT frame is unchanged.
2. **Dedicated node files + pin source.** `node/components/akn_node/node_nfc.c` is the only
   SPI bus/device + GPIO caller (SPI2 4 MHz, RC522 RST/CS, lazy open) and reuses the pure
   `components/akn_nfc/rc522.c` + `nfc_ident.c` unchanged; `node_ir.c` is the only RMT caller
   (RX capture 2..10 s with the pure IR codecs/symbol helpers, TX 1..3 frames through the pure
   `ir_tx_guard`) and reuses the pure `components/akn_ir` codec/timing/symbol/tx-guard
   sources unchanged. Pin numbers live only in `node/include/node_pins.h` (RC522 SCK 4, MOSI
   6, MISO 5, CS 7, RST 3; IR RX 1, TX 0; GPIO10 free), documented in HARDWARE §4.1. Nothing
   is initialised at boot: SPI/RMT open lazily on the first command and the RC522 field is
   switched off after every read. `node_cmd.c` validates bounds and maps RC522/SPI/RMT
   failures to `ERROR(RADIO)` and bad fields to `ERROR(INVALID_ARG)`.
3. **Serialisation instead of concurrency.** NFC (SPI) and IR (RMT) do not share the 2.4 GHz
   radio, but the node loop is single-threaded: a blocking NFC read (≤5 s) or IR capture
   (≤10 s) would starve the deauth/beacon/BLE/PMKID tick timers and ESP-NOW receive path.
   NFC/IR requests therefore get `ERROR(BUSY)` while any radio operation is active, and radio
   commands cannot run during a blocking NFC/IR command. No STOP messages exist because each
   operation is bounded by its request (IR send ≤1 s of signal); boot starts no peripheral.
4. **Policy pins the drivers.** `scripts/check_node_policy.py` pins SPI/GPIO calls and their
   `driver/` headers to `node_nfc.c` (which must call `rc522_bind`/`rc522_detect`/
   `rc522_activate`) and RMT calls/headers to `node_ir.c` (which must create RMT RX/TX channels
   and call the pure IR codec/tx gate), requires `node_pins.h` and the pure NFC/IR sources in
   the node CMake, and keeps the existing radio/NimBLE rules (no `esp_wifi`/`esp_now`/
   `ble_gap` calls outside their files — including in the new files). `scripts/test_check_node_policy.py`
   adds unit tests for each rule.
5. **Main-side link and app.** `components/akn_node_link` gains `NFC`, `IR_CAPTURE` and
   `IR_SEND` states: strict ordered NFC chunk assembly (≤1 record, timeout+margin window,
   no-tag as `DONE_OK`, duplicate/out-of-order/header/record errors), bounded IR capture
   result decode, and IR send ACK/ERROR/BUSY verification; no retries. The **Node: Link**
   command menu (now 11 rows) adds **NFC read** (2 s timeout; result UID/ATQA/SAK/type or
   `no tag`/timeout; **IR capture** (2 s; protocol + address/command + bit widths + flags + raw
   count or `no signal`, RAW for unknown), and **IR send** (setup repeats 1..3 over the last
   decodable captured code, confirmation dialog `Send IR code?` with `authorised lab only` /
   `own devices only`, ACK result). **UID and IR address/command are shown on screen only and
   never written to console logs** (logs carry counts/type code/protocol name/repeats; the
   node logs no UID/code either). The `v2-node-pmkid.toml` navigation was updated for the
   three new rows.
6. **Emulator seam and scenario.** The radio image's `node_link_port_fake.c` answers
   `NFC_REQ` (one NTAG215 record), `IR_CAPTURE_REQ` (NEC 0x10/0x12, raw 68) and `IR_SEND_REQ`
   (ACK first, `ERROR(BUSY)` second). `test/emu/radio/v2-node-nfc-ir.toml` covers NFC read,
   IR capture, IR send, a second send shown as BUSY, and forbids UID/ATQA/IR address/command
   in the serial log. Host UI tests (320×240 + narrow 240×240) cover the new flows and logs.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Spawn a FreeRTOS worker task so NFC/IR can run while deauth/beacon/PMKID ticks run | Adds cross-task ESP-NOW send/state locking and a second failure path for a small spare-peripheral feature; the node already serialises blocking scans, so documented `ERROR(BUSY)` is simpler and honest. |
| Carry full raw IR timings in `IR_CAPTURE_RESULT` | 256 durations exceed the 235-octet payload many times over; the bounded count + decoded fields + summary line is enough for the owned-remote replay flow, and unknown remotes are honestly RAW. |
| Add a new IR codec (Samsung32) beyond the existing pure cores | The repository codecs are NEC/NECX/RC5/RC6/SIRC/RAW; TASKS puts IR databases beyond existing codecs out of scope. |
| Use GPIO18/19 or 20/21 on the C3 to fit more | Gives up USB or the UART log console; seven clean pins suffice and GPIO10 stays free. |
| Log the UID/IR address for convenience | Violates the SECURITY_SCOPE rule: identifiers are screen-only; logs carry counts/type/protocol only. |

**Consequences.** Host suite 189/189 green (new protocol v3, link and UI/narrow tests); check
31/31 (node policy unit tests 33); node build, production/kit/emu-radio builds 0 warnings;
emulator `v2-node-nfc-ir`, `v2-node-link`, `v2-node-pmkid` and `v2-node-link-ble` PASS;
production emulator 30/30. RC522 remains read-only (no card emulation); IR range/calibration
and real tag/remote behavior are hardware-dependent and **HIL-39 NFC/IR steps are written but
not run**. Exact results are in `docs/VALIDATION.md` §3.30 and `TASKS.md` AKN-0036.

---

## ADR-0085 — Web UI core: pure HTTP/1.1 core, bounded server loop, lwIP socket port, own WPA2-PSK softAP, session/CSRF/lockout auth and minimal dashboard

**Status:** Accepted (AKN-0037).

**Context.** ROADMAP's first software-only backlog item is an on-device Web UI on the
device's own softAP (Bruce/Marauder lesson), while keeping AKN ONE's pure-core/thin-port
layering, bounded request handling, explicit operator initiation, stop path and single-radio
rule. AKN-0037 is the core only: login and a minimal status dashboard. Fixed pages/actions,
file listing/download, node status and live updates are AKN-0038. The existing evil-twin
port shows the softAP pattern (`WIFI_MODE_AP`, RAM storage, symmetric teardown, lazy open),
but it uses `esp_http_server` and a captive DNS responder; the Web UI needs its own bounded
HTTP core and socket loop, and the same radio cannot be shared with attack/STA ports.

**Decision.**

1. **Layering.** New L3 component `components/akn_webui`: pure, ESP-IDF/lwIP/socket-free
   `web_http_core.c` (bounded parser, fixed route table, query/form decode, auth/session,
   CSRF, lockout, response builder, HTML/JSON escaping, fixed English pages) and
   `web_server_core.c` (4 client slots, 8 s per-connection deadline, request assembly over
   an ops table, one shared response buffer). Target-only `port/webui_port.c` is the only
   file that starts the Web UI softAP, configures the AP netif or calls lwIP BSD sockets.
   Host tests cover the pure cores, the server loop over an in-memory bidirectional fake
   network, and the app UI (wide + 240×240 narrow).
2. **Limits.** Request ≤8192 bytes total, header block ≤8192 bytes, ≤16 headers, body
   ≤1024 bytes, target ≤512 bytes; malformed → 400, oversized headers/too many headers →
   431, oversized body/total → 413; `HTTP/1.1` only, `Transfer-Encoding` rejected, duplicate
   conflicting `Content-Length` rejected; incomplete requests close at 8 s.
3. **Auth.** SoftAP SSID `AKN-ONE`, channel 6, WPA2-PSK, max 4 stations, default ESP-IDF AP
   netif 192.168.4.1/24 (its built-in DHCP server; no captive DNS). Passphrase: 8 chars
   from `ABCDEFGHJKLMNPQRSTUVWXYZ23456789` (no I/O/0/1), generated on first open with
   `esp_fill_random`, stored in NVS namespace `akn_webui` key `ap_pass` (RAM fallback when
   NVS is unusable), shown unmasked on the device screen, never logged. The same passphrase
   is the single web login password. `GET /login` issues an anonymous CSRF token in the
   `_csrf` form field and `akncsrf` cookie; `POST /login` requires both (constant-time),
   otherwise 403 without counting. Success generates a 128-bit hex `aknweb` session cookie
   (`HttpOnly; SameSite=Strict`) and session CSRF, clears the anonymous token, and redirects
   303 to `/`. Five consecutive wrong passwords lock login for 60 s (429 + `Retry-After`,
   remaining seconds); expiry resets the counter. Password, cookie and token values are
   never logged or echoed.
4. **Responses and pages.** Every response has `Cache-Control: no-store`,
   `X-Content-Type-Options: nosniff`, `X-Frame-Options: DENY` and
   `Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'` (inline CSS,
   no JS, no external origins). Fixed routes: `GET /` (303 to `/login` or dashboard with
   firmware, commit, uptime, free heap, board and node `—`), `GET /login`, `POST /login`;
   404/405 (with `Allow`) pages. All pages are English with
   `authorised lab only — local network`; dynamic status values are HTML-escaped.
5. **Port and memory.** One server task (8192 B stack, core 0, 50 ms poll); 4 × 8 KB
   request buffers and one 4 KB response buffer allocated at open, PSRAM preferred with
   internal fallback, freed at close; accepted sockets non-blocking, send bounded by the 8 s
   deadline. `akn_webui_close()` stops task/sockets, stops/deinits Wi-Fi, destroys the AP
   netif and frees buffers; nothing starts at boot.
6. **Radio ownership and policy.** The app calls `akn_wifi_stop()` before open; only one app
   runs at a time and the Web UI softAP owns the S3 Wi-Fi radio while open (evil twin,
   deauth/beacon/PMKID/WPS, raw-L2 and STA/Node ports cannot run concurrently; BLE is a
   separate controller and unaffected). `scripts/check_radio_policy.py` adds `WEBUI_CALLS`
   (Wi-Fi AP/netif calls) pinned to `webui_port.c` with `WIFI_MODE_AP`, a pure-core check
   (no ESP/lwIP/NVS header, radio call or socket API) and a socket-primitive allowlist.
   Also fixed the checker's comment/string stripper regex so C character literals
   (`'\0'`) are blanked correctly.
7. **Emulator.** esp-emu 1.5 exposes `user-net` (`--net=192.168.4.0/24`), but
   `scripts/test_emu.py` does not pass or bridge host network access to the emulated
   softAP/lwIP; AKN-0037 verifies with host tests (core, fake-network server loop, app UI,
   narrow UI) plus production/kit/radio builds. An emulator scenario is deferred to
   AKN-0038 if the harness exposes a host-net bridge.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Reuse `esp_http_server` (evil-twin port) | No control over the fixed pure-core limits/routes/security headers; task asks for a pure HTTP core plus a lwIP socket port with bounded concurrency/deadlines. |
| A second, separate web password | Two secrets to manage/display; reusing the AP passphrase gives one screen-shown credential and no default password. |
| CSRF token in JavaScript/localStorage | CSP forbids scripts by design; server-rendered hidden field + cookie works in every browser and stays host-testable. |
| Store the passphrase as a typed `akn_settings` u8 | Settings are enumerated u8 values; a string NVS key in the component's own namespace avoids widening the settings contract. |
| Open at boot or STA-join mode | No boot-time service (explicit initiation rule); STA join conflicts with the AP transport and is out of AKN-0037 scope (the Web UI owns the AP radio). |
| HTTPS/TLS | No certificate provisioning/trust story on a local lab AP; WPA2-PSK protects the link, and the scope is an isolated lab network. |
| Per-client FreeRTOS task | 4 × 8 KB request state and 4 stack tasks are unnecessary; a single polled slot loop bounds memory and enforces the 8 s deadline uniformly. |

**Consequences.** 43 components and 34 apps; host suite 193/193 green (13 `web_http_core`,
6 `web_server_core`, 5 `ui_webui`, 3 `ui_narrow_webui` plus updated catalog/launcher tests);
`scripts/check.sh` 31/31 (434 script unit tests including new radio-policy/layer tests);
production/kit/emu-radio builds 0 warnings; production emulator 30/30 PASS. HIL-40 is written
and **not run**. AKN-0038 extends the same core with pages/actions/file download/live updates
under the same auth/CSRF/limits/headers; `docs/webui.md` records architecture, routes, auth,
emulator research and ecosystem notes.

---

## ADR-0086 — Web UI pages: read-only dashboard, saved-survey card, whitelisted file list/download, external JS + CSP, services hooks (AKN-0038)

**Status:** Accepted (AKN-0038).

**Context.** AKN-0037 shipped the pure HTTP core, the bounded server loop and the WPA2-PSK
softAP port with login/CSRF/lockout and a minimal dashboard. AKN-0038 adds the pages the
operator needs from a phone/PC on the lab network: a survey overview, records listing and
download, system/storage summary and live refresh. Two hard constraints shape the design:
the Web UI softAP owns the S3's only Wi-Fi radio while open (single-radio rule), so the
browser cannot trigger a Wi-Fi survey scan or any TX action; and the HTTP core must stay
pure/host-testable without pulling `akn_storage` / `akn_wifi` / `akn_diag` headers into it.

**Decision.**

1. **Read-only pages, no radio actions.** The Web UI never starts a scan/survey and never
   calls an attack/TX port. The dashboard's "Last survey" card reads the newest saved
   survey file from the card (`logs/wifi_NNNN.txt`, saved by the device `WiFi: Survey` app,
   parsed with the existing pure `wifi_log_parse_line`) and shows SSID, BSSID, channel,
   RSSI, security label, WPS and PMF, or the honest message `No survey data — run WiFi:
   Survey on the device`. Helper-node status stays `—` with an explicit note (the Node Link
   port shares the radio). No deauth/beacon/evil-twin/survey buttons exist in any page.
2. **Whitelisted file listing/download.** `GET /files` lists only `captures/`
   (`portal_*.txt`, `wps_result_*.txt`, `*.22000`) and `logs/` (`wifi_*.txt`, `uart_*.log`)
   entries through a pure `web_file_name_valid()`: 1–32 chars of `[A-Za-z0-9._-]`, no
   leading dot, no `..`, no `.tmp`, no slashes/backslashes/spaces/unicode/NUL. Query
   decoding now rejects `%00` for every parameter. `GET /file?name=…` re-validates the
   same way against storage's fixed FAT directories (no API path is accepted, so symlink or
   traversal cannot leave them), serves `application/octet-stream` with
   `Content-Disposition: attachment` + `nosniff` (never HTML), caps bodies at **256 KB**
   without streaming (413 over, 404 missing/invalid, 503 storage unavailable) and never
   logs file contents or names on the wire. `/files` shows directory/name/size only (the
   storage list API has no timestamps, so none are fabricated).
3. **Services hooks keep the core pure.** `web_http_core` takes a `web_http_services_t`
   callback table (`status_extra`, `survey`, `list`, `read`) and owns the bounded
   `web_survey_t`/`web_file_entry_t` state in its context. The target-only
   `port/webui_services.c` implements the hooks over the public `akn_diag`, `akn_storage`
   and `akn_wifi` APIs; host tests inject fakes. The separate file avoids the
   `wifi_band_t` clash between ESP-IDF `esp_wifi_types.h` and the survey header in the same
   translation unit as the lwIP/softAP port. `check_layers.py` allowlists the three
   sideways L3 edges (`akn_webui` → `akn_storage`, `akn_wifi`, `akn_diag`).
4. **Live refresh with one same-origin script.** The dashboard loads `/app.js` (external,
   `defer`, public, no secrets) which polls `/api/status` every 4 s and updates Uptime,
   Free heap, Clients and Last request via `textContent`. The CSP becomes
   `default-src 'none'; style-src 'unsafe-inline'; script-src 'self'; connect-src 'self'`
   (no inline JS, no external origins). Without JavaScript a `<noscript>` 5 s meta refresh
   keeps the dashboard live. `/api/status` returns JSON
   `{uptime_s, heap_free, clients, requests, rejects, last_request}` and 401 JSON without
   a session.
5. **Logout and response memory.** `POST /logout` requires the session cookie plus the
   session CSRF token (rendered only in the hidden sign-out form), clears the session,
   expires `aknweb` (`Max-Age=0`) and redirects to `/login`. Pages render into the
   response buffer behind a 768-byte header reserve; the port's single response buffer is
   `WEB_HTTP_FILE_MAX + 1024` bytes (PSRAM first, internal fallback) so a 256 KB download
   needs no streaming and no second buffer. The server task stack stays 8 KB.
6. **Diagnostics/storage summary.** The dashboard shows a System card group (CPU load,
   heap min, tasks, FPS) only when `akn_diag_snapshot()` succeeds, and a Storage card with
   the real `akn_storage` state and free/total KB when mounted (the internal-flash FAT
   fallback is reported by its real state, never as a fake SD card).
7. **Emulator.** `scripts/test_emu.py` still has no host-net bridge for esp-emu's
   `user-net`; no emulator scenario drives the Web UI and the app's screens/menu are
   unchanged so production TOMLs are untouched. Verification stays host core/server/UI
   tests plus production/kit builds and HIL-40.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Browser-triggered survey scan | Single-radio rule: the softAP owns the S3 radio; a scan would drop the AP and conflict with the security scope. The saved-survey card is honest and uses existing records. |
| Inline script in the dashboard HTML | Requires `script-src 'unsafe-inline'`; an external same-origin `/app.js` with `script-src 'self'` is narrower and testable. |
| Streaming file downloads | More server-loop complexity (partial sends, chunk state); a 256 KB bound fits one PSRAM response buffer and is enough for capture/log records. |
| Direct `akn_storage` includes in `web_http_core.c` / `webui_port.c` | Breaks pure-core host testability and clashes with ESP-IDF `wifi_band_t`; callbacks in a separate target-only file keep layering clean. |
| Power-on default password or per-file ACLs/accounts | Single screen-shown passphrase and physical AP ownership are the V1 access model; no accounts/multi-password in scope. |
| Upload/delete actions | Out of scope: read-only lab interface, no write surface in the browser. |

**Consequences.** New routes `/files`, `/file`, `/api/status`, `/app.js`, `POST /logout`;
new pure `web_file_name_valid()` and services hooks; target-only `webui_services.c`;
CSP widened to `script-src 'self'; connect-src 'self'`; response buffer raised to
256 KB + headers; `check_layers.py` sideways allowlist extended by three documented L3
edges. Docs updated: `docs/webui.md`, SECURITY_SCOPE, HIL-40, VALIDATION §3.32, README,
ROADMAP, TASKS AKN-0038. HIL-40 extended and still **not run**.

---

## ADR-0087 — Serial CLI over USB-Serial/JTAG: read-only line CLI, shared record helpers (AKN-0039)

**Status:** Accepted (AKN-0039).

**Context.** ROADMAP's second software-only backlog item is a Marauder-style Serial CLI on
the native USB-Serial/JTAG port: text commands for operators and scripting that complement
the screen UI. Two constraints shape this first version. The security scope keeps radio
actions behind the UI's explicit confirmation/target/duration/stop flow and the single-radio
rule, so a v1 CLI must be read-only: no scan/sniff/deauth/TX, no writes/deletes. And the
Web UI (AKN-0038) already carries a record-name whitelist (`web_file_name_valid()`) and a
saved-survey parser (`webui_services.c`); copying either into a second component would let
the two interfaces drift. The S3 console is configured on UART0
(`CONFIG_ESP_CONSOLE_UART_DEFAULT`, secondary none), leaving USB-Serial/JTAG free for the
CLI without mixing logs into command output.

**Decision.**

1. **New L3 component `components/akn_cli` with pure core + thin port.** `cli_core.c/h`
   contains no ESP-IDF header and is host-tested: a ≤256-byte line buffer (CR/LF submit,
   backspace, Ctrl-U clear, >255-char line refused), a whitespace/single-or-double-quote
   tokenizer (≤16 tokens), a fixed 11-command table with argument rules, a line-framed
   writer (frames ≤256 bytes, binary-safe, never splits a valid UTF-8 sequence), and a
   `cli_io_step()` poll step over a read/write ops table. `port/cli_port.c` is the only
   `usb_serial_jtag_*` caller: installs the IDF 6.1 `esp_driver_usb_serial_jtag` driver
   (128 B RX / 512 B TX), starts one low-priority boot task (`akn_cli`, 4096 B stack, prio
   2, core 0, 50 ms read block), feeds bytes into the core and writes responses back to the
   same port. Console logs stay on UART0; no command output or file content is logged.
   `port/cli_services.c` implements read-only hooks over `akn_diag`/`akn_storage`/
   `akn_board` (`info`, `storage`, `survey`, `selftest`, `list`, two-pass streamed `read`
   with the 4096-byte cap, `reboot`). Large CLI state (line buffer, survey table, selftest
   rows) and the survey parser scratch live in PSRAM (`EXT_RAM_BSS_ATTR`, ADR-0031 pattern)
   so the internal-RAM heap floor stays above 200 kB. `main` starts the CLI last in
   `app_main` (non-boot-critical, log `cli: serial cli ready`); there is no close path —
   the CLI is passive and always on. USB-HID/USB export take the same native USB connector
   through TinyUSB on demand, dropping the CLI connection until the next boot (documented).
2. **Read-only v1 command set.** `help`, `info` (fw version/commit/build/board/uptime/
   heap/min/reset reason), `status` (uptime/heap/storage/last survey summary), `ls [dir]`
   (root counts or whitelisted `captures/`/`logs/` entries), `cat <file>` (whitelist-only,
   ≤4096 bytes, otherwise `file too large (N bytes > 4096)` with no content emitted),
   `survey` (newest saved `logs/wifi_NNNN.txt` AP table: SSID/BSSID/channel/RSSI/security/
   WPS/PMF, or `no survey data`), `selftest` (read-only registered rows via
   `akn_selftest_results()`, never runs a check), `version`, `uptime`, `echo <text>`, and
   `reboot` which only acts with the explicit two-token `reboot confirm` (`esp_restart()`);
   bare `reboot` only prints the hint. No command starts Wi-Fi/BLE, scans, transmits,
   writes, deletes or renames storage. `cat` prints user-requested bytes raw to the USB
   port and never logs them; no secret/PIN/PSK/NVS value is read or shown.
3. **Shared pure record helpers (`components/akn_records`).** Extracted from the Web UI,
   not copied: `record_names.c` holds the single whitelist
   (`captures/`: `portal_*.txt`, `wps_result_*.txt`, `*.22000`; `logs/`: `wifi_*.txt`,
   `uart_*.log`; 1–32 chars `[A-Za-z0-9._-]`, no leading dot, no `..`, no `.tmp`) and
   `record_survey.c` holds the bounded saved-survey parser (64 KB, ≤32 APs, caller-owned
   scratch) over `akn_wifi`'s pure `wifi_log_parse_line`/survey/security parsers.
   `web_file_name_valid()` now delegates to `akn_record_name_valid()` and
   `webui_services.c` uses `akn_record_survey_read()`, so both interfaces show the same
   records and survey rows. `akn_records` is L3 because it reuses `akn_wifi`'s pure cores
   over an allowlisted sideways edge.
4. **Policy and layers.** `scripts/check_layers.py` classifies `akn_cli` and `akn_records`
   as L3 and allowlists the sideways edges (`akn_records → akn_wifi`, `akn_webui →
   akn_records`, `akn_cli → akn_records/storage/wifi/diag`).
   `scripts/check_radio_policy.py` pins all `usb_serial_jtag_*` calls to
   `cli_port.c`, checks the pure CLI core for ESP-IDF headers/radio calls, and requires the
   CLI port file. No radio call exists in `akn_cli`. `check_layers.py`/radio-policy unit
   tests extended.
5. **Emulator.** esp-emu 1.5 boots the firmware with the USB-Serial/JTAG driver installed
   and the CLI task running (`cli: serial cli ready` in the log), but the repository
   harness has no host bridge to the emulated USB-Serial/JTAG serial endpoint, so emulator
   scenarios cannot type commands or read output. Verification is host tests over fake
   I/O/services, tests of `akn_records`, production/kit builds with the real port, and
   production emulator smoke scenarios (menu/registry/TOMLs unchanged). HIL-41 covers the
   real USB port.

**Alternatives rejected.**

| Option | Why rejected |
| --- | --- |
| Moving the record whitelist/survey parser into `akn_cli` and importing it from the Web UI | Sideways L3 edge into a CLI component for Web UI logic; a neutral pure `akn_records` helper is the honest home and keeps both callers symmetric. |
| Copying the Web UI whitelist/parser into the CLI | Two rules to drift; a file accepted by one interface and rejected by the other is a security bug. |
| Marauder-style radio commands in v1 | Violates the security scope's explicit UI confirmation/target/duration/stop flow and the single-radio ownership rules; deferred honestly, not stubbed. |
| Echoing typed characters from the device | Pollutes scripted output; terminals with local echo (miniterm) or scripts stay clean. |
| A second task/queue or dynamic buffers for cat | A streaming two-pass read with a 512-byte port scratch keeps the task stack at 4 KB and emits nothing for oversized files. |
| Keeping state in internal BSS | Survey/selftest tables in internal RAM would erode the 200 kB heap gate; PSRAM BSS follows the Web UI/ADR-0031 pattern. |
| A CLI login/password | Read-only physical USB interface with no state change except explicit reboot; no new secret to manage or leak. |

**Consequences.** New components `akn_cli` and `akn_records` (44 → 46 components), pure
`akn_records` extraction from `akn_webui` (Web UI tests/behavior unchanged), boot-time
passive CLI task; main requires `akn_cli`. Host suite 195/195 (new 16-test `cli_core` and
7-test `record_core` executables); `scripts/check.sh` 31/31 (437 script tests); production
and kit builds 0 warnings; production emulator smoke (`v0-boot`, `v0-boot-and-menu`,
`v01-diag`, `v12-hid-prod`, `v02-storage-boot`) PASS with lowest `int_min` 203756 ≥ 200000
and TOMLs untouched; full 30/30 not re-run. HIL-41 written and **not run**. Docs updated:
`docs/cli.md`, README, SECURITY_SCOPE, HIL_CHECKLIST, VALIDATION §3.33, ARCHITECTURE,
ROADMAP, TASKS, `docs/webui.md`.


## ADR-0088 — ESP-NOW link on real hardware: replies unicast to the sender, radio power-save off (AKN-0040)

**Status.** Implemented (HIL: Discover + Ping PASS on S3 + C3 Super Mini).

**Context.** First real two-board bring-up of Node: Link: the S3 broadcast PING reached the C3
and the C3's decodes + broadcast PONG were sent (tx callback OK), but the S3's ESP-NOW receive
callback never fired; meanwhile unicast frames from the C3 were received. The S3 radio also
missed frames while idle until `esp_wifi_set_ps(WIFI_PS_NONE)` was called (default
`WIFI_PS_MIN_MODEM`).

**Decision.** (1) Node replies (PONG/STATUS/SCAN/DEAUTH/ACK/ERROR/…) go to the MAC of the
request sender (`info->src_addr` carried through the node queue into
`node_cmd_set_reply_peer()` → `node_espnow_send_to()`), never broadcast. (2) Both the node and
the S3 node-link port call `esp_wifi_set_ps(WIFI_PS_NONE)` after `esp_wifi_start()`.
(3) `CONFIG_ESP_WIFI_STA_DISCONNECTED_PM_ENABLE=y` stays at the IDF default: setting it to `n`
made the unassociated S3 station deaf to ESP-NOW frames.

**Evidence (observed serial logs).** S3 broadcast PING → C3 `rx frame len=15` → C3 replies;
S3 callback silent. C3 unicast test frames → S3 `node_link: rx len=19` every 2 s after
`WIFI_PS_NONE` (none before). After the unicast-reply change: S3 `Discover` lists the node and
`Ping` succeeds on the real boards (HIL-39 partial PASS).

**Consequences.** Protocol unchanged (frame layout/IDs identical); one API change on the node
(`node_espnow_poll` also returns the sender MAC, `node_cmd_set_reply_peer`), docs/HIL updated;
no host-test impact.
