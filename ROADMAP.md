# ROADMAP — AKN ONE

Each milestone has an **entry condition**, a **scope**, an **exit criterion** and an
explicit **out-of-scope** list. A milestone is finished when its exit criteria are
demonstrably met in CI (or on the bring-up checklist for hardware milestones) — not
when the code "mostly works".

Ordering rationale is at the end (§sequencing notes); two deviations from the
originally proposed order are argued there.

Since ADR-0017 no milestone depends on Wokwi: where a milestone below names a Wokwi
scenario as its evidence, it reads as the free mapping in
[docs/VALIDATION.md](docs/VALIDATION.md) — an emulator scenario, a host test or test
port, or physical HIL — decided when that milestone is specified.

---

## V0 — Wokwi core prototype

**Goal:** a device that boots, draws, reacts to six keys, beeps, and shows a working
menu — entirely in simulation.

**Entry:** empty repository.

**Scope**

* Repository, toolchain pinning, reproducible build (Docker + local ESP-IDF v6.1)
* CI: build, format check, layer check, host tests, Wokwi smoke scenario
* `stark_err`, `stark_log`, `stark_board`, `stark_hal`
* `stark_event` (core + port), host-tested
* `stark_gfx` (surfaces, primitives, 1bpp font, text), host-tested
* `stark_display` (ILI9341 via `esp_lcd`, band rendering)
* `stark_input` (debounce/repeat core + 5 ms sampling service), host-tested
* `stark_ui` (status bar, screen stack, list menu)
* `stark_app` (explicit static registry, lifecycle, launch/stop — ADR-0009)
* `stark_buzzer` (LEDC tones, UI feedback)
* Status LED heartbeat
* Four trivial apps: About, Input Test, Display Test, Buzzer Test
* `diagram.json`, `wokwi.toml`, one CI scenario

**Exit criteria** — functional and deterministic only; performance is gated at
V1 prototype (ADR-0011).

1. `idf.py build` clean, warnings-as-errors, on a pinned toolchain in CI.
2. Wokwi scenario `v0-boot-and-menu` passes: boot → navigate → launch app → BACK.
3. Host test suite green, ≥ 80 % line coverage over `stark_event`, `stark_gfx`,
   `stark_input_core`, `stark_ui_model`.
4. `boot: ui_ready in <N> ms` is logged, in the right order relative to the other boot
   lines. The value of `<N>` is recorded as informational, **not asserted**.
5. Rendering is correct: no seams at band boundaries, partial updates touch only the
   requested region, a full-screen redraw is visually identical to a partial one.
   Frame rate is logged, not gated.
6. ≥ 200 kB internal heap free at the root menu, and heap after launching/exiting each
   app ten times is within 1 kB of baseline. (Memory is deterministic — it stays a
   simulation gate.)
7. Zero dropped events and zero render errors over the full scenario set.
8. No `#ifdef` referencing the simulator anywhere in the tree.

**Out of scope:** storage, settings, radios, power, LVGL, PSRAM use in firmware,
capability gating / module discovery, Wi-Fi, USB classes.

**Note on the simulated SKU:** the Wokwi board is configured as the physical target
(16 MB flash, 8 MB octal PSRAM) while firmware keeps PSRAM disabled — V0 must be shown
to run on the production SKU without using PSRAM (ADR-0014).

---

## V0.1 — display / input / application architecture hardening

**Goal:** turn the V0 skeleton into something a dozen apps can be built on without
touching core code.

**Entry:** V0 complete (STARK-0021). Tasks: STARK-0100 … STARK-0110 in
[TASKS.md](TASKS.md), which also records how the V0 planning debt was disposed of.

**Scope**

* Damage-tracking refinement: per-widget invalidation, coalescing, frame-overrun stats
* Screen stack semantics: modal dialogs, confirm/alert helper, long-BACK → root
* Menu improvements: categories, icons, paging (a generic "disabled item" *rendering*
  state is fine here; what disables an item — capability bits — arrives at V0.5)
* Text: UTF-8 with Latin-1/Turkish glyph coverage, a second font size, text wrapping
* Input: key-repeat tuning, chord reservation (OK+BACK) for a future soft-reset
* App lifecycle: worker-task helper, `on_stop` join contract, crash containment
  (an app returning an error unwinds to the root menu instead of panicking)
* `stark_diag` v1: heap, task high-water marks, FPS, event drops — surfaced in an app
* Theme/colour constants centralised
* Infrastructure owed by V0, settled first: the layer checker, one STARK Kconfig menu,
  the strict warning flags (STARK-0100)

Interpretations fixed at planning time (TASKS.md has the detail): categories are
section headers in one launcher list, ordered by the registry; key-repeat tuning means
build-time timing configuration (runtime adjustment arrives with settings at V0.2);
`stark_diag` v1 is heap/task/FPS/drops/overruns — self-test and log export stay V0.7.

**Exit criteria**

1. A new "hello" app can be added in a single new component directory, < 120 lines,
   with no edits to `components/` (the registry line lives at the composition root,
   ADR-0016).
2. Modal confirm dialog works and is covered by an emulator scenario (ADR-0017; the
   criterion originally named Wokwi).
3. Event-drop counters are zero over a 60 s scenario. Frame-overrun counts are
   *reported* from simulation but gated only on hardware (ADR-0011).
4. Diagnostics app displays live heap and FPS.

**Out of scope:** storage and settings persistence, runtime-adjustable key repeat,
capability bits or hardware-driven disabling (V0.5), nested submenus, self-test, LVGL,
PSRAM, any radio, any new hardware.

---

## V0.2 — storage & settings

**Goal:** the device remembers things and can write captures.

**Scope**

* `stark_storage`: microSD over shared SPI2 + FATFS, mount/unmount, hot-insert events,
  bus arbitration with the display, safe-eject semantics
* Path conventions: `/sd/stark/{captures,logs,apps,config}`
* `stark_settings`: typed key/value over NVS, defaults, validation, change events
* Settings app: brightness, volume, key repeat, log level, "restore defaults"
* Log-to-file sink for `stark_log` (bounded, rotating)
* Simulation (ADR-0017/0018): emulator scenarios on the production image, plus the
  emulator storage test image (internal-flash FAT behind the storage-medium seam) in
  place of the former Wokwi `sim/diagram.storage.json`

**Status: complete (software-verified), 2026-10-24** — evidence in docs/measurements.md;
the physical halves are ROADMAP V1 exit 8.

**Completion levels (ADR-0018).** *V0.2 complete* = storage and settings **software
logic verified** (host + esp-emulator + deterministic test doubles). Physical microSD
and shared-bus behaviour are verified at the **V1 prototype**; V0.2 never claims them.

**Exit criteria** — each split into the evidence V0.2 requires and the physical evidence
deferred to V1:

| # | Criterion (unchanged) | V0.2 software evidence (required) | V1 physical HIL evidence (deferred) |
| --- | --- | --- | --- |
| 1 | Settings survive reboot (set → reboot → assert) | Emulator, production image: set in the Settings app → chip reset over the esp-emu control channel → the loaded value is logged and applied (NVS in emulated flash); host: NVS faults fall back to defaults | Same flow on the breadboard with a power cycle |
| 2 | A 100 kB file writes and reads back byte-identical while the UI keeps rendering | Emulator storage test image: 100 kB streamed by an app worker and read back with a matching CRC-32 while the UI task keeps rendering and handling keys; host: chunking/streaming and read-back verification on the real POSIX I/O ops | Real microSD on the shared SPI2 bus: byte-identical read-back, display band flushes interleaved with SD commands, worst display stall measured |
| 3 | Removing the card mid-write degrades gracefully (error surfaced, no panic) | Emulator storage test image: medium removed mid-write (harness) → write fails with an error, `storage: card removed`, status bar and app show it, no panic, remount after reinsertion; host: I/O errors, short writes, no-space, rename and commit failures injected at every step | Physical card pulled mid-write; real card-detect/probe timing; reinsertion |
| 4 | Mount failure leaves the device fully usable | Emulator, production image: no card is modelled, so every boot exercises it — every app reachable, settings work, `storage: no card`; host: unusable (non-FAT) card and mount errors | Breadboard with no card, a non-FAT card and a faulty card |

## V0.3 — infrared lab

**Goal:** receive, decode, store and replay IR from **our own** devices.

**Scope**

* `stark_ir` driver on the ESP-IDF v6 RMT driver (`rmt_rx` / `rmt_tx` + carrier)
* Pure codec layer (host-tested against deterministic vectors): NEC, NEC-extended, RC5,
  RC6 (mode 0), Sony SIRC (12/15/20-bit), plus a raw timing capture/replay format
* IR app: live receive view (protocol, address, command, raw timings), save to SD,
  browse saved signals, transmit a saved signal
* Universal-remote-style brute lists are **out of scope** (SECURITY_SCOPE.md)

**Status: complete (software / protocol-verified), 2026-10-24** — evidence in
docs/measurements.md; the physical halves are ROADMAP V1 exit 9 and
`docs/bringup/v1-ir.md`, none of them claimed.

**Completion levels (ADR-0019).** *V0.3 complete* = IR **software / protocol verified**
(host vectors and fault injection, the ESP-IDF build, the production firmware in esp-emu
with its RMT TX looped into RX). The emulator loopback carries the baseband signal only —
no carrier, no light, no receiver — so it is never evidence of optical IR. Physical IR is
verified at the **V1 prototype**.

**Exit criteria** — each split into the evidence V0.3 requires and the physical evidence
deferred to V1:

| # | Criterion (unchanged) | V0.3 software evidence (required) | V1 physical HIL evidence (deferred) |
| --- | --- | --- | --- |
| 1 | Codec host tests pass on ≥ 20 recorded vectors per supported protocol | ≥ 20 deterministic **spec-derived** vectors per protocol (NEC, NEC-ext, RC5, RC6-0, SIRC-12/15/20) incl. jitter, tolerance edges and malformed frames, host-tested; every protocol encoded → RMT loopback → decoded on the production firmware | ≥ 20 vectors **recorded from our own remotes** per protocol (SECURITY_SCOPE §4.7), decoded |
| 2 | Capture from an own remote, save, replay, device responds | Capture → save to SD → browse → replay → captured again, end to end through the RMT loopback on the storage test image; transmit gated, confirmed and logged | A real remote captured through a TSOP-class receiver, replayed through the IR LED, the own device responding; carrier and duty on a logic analyser |
| 3 | Raw capture/replay works for an unsupported protocol | Raw format round trip on the host; a raw-only signal replayed through the loopback and captured back within tolerance | The same with a real remote of an unsupported protocol |

**Out of V0.3:** IR learning databases, brute or sweep transmission, devices we do not own.

---

## V0.4 — NFC lab

**Goal:** read and inspect 13.56 MHz tags we own; write NDEF to our own tags.

**Scope**

* `stark_nfc` driver for a PN532-class module over I²C (SPI fallback)
* Tag detection, UID read, ATQA/SAK reporting, technology identification
* NDEF parse/serialise (host-tested), record viewer, write NDEF to writable tags
* Tag info app; dump to SD in a documented, non-proprietary format

**Explicitly excluded by policy:** key-recovery attacks (nested/darkside/hardnested),
default-key brute forcing against tags we do not own, UID spoofing for access systems,
cloning of credentials. See [docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md).

**Status: complete (software / protocol-verified), 2026-10-25** — evidence in
docs/measurements.md; the physical halves are ROADMAP V1 exit 10 and
`docs/bringup/v1-nfc.md`, none of them claimed.

**Completion levels (ADR-0020).** *V0.4 complete* = NFC **software / protocol
verified**: host tests with spec-derived vectors, the production PN532 driver run
against a test-only fake PN532 at its I²C transport seam (framing, ACK/NACK, checksums,
timeouts, bus errors, recovery, tags appearing and disappearing), the ESP-IDF build, and
the firmware in esp-emu (production image on an empty I²C bus; test image with the fake
transport). Neither the fake nor the emulator is evidence that a real tag was read.
Physical NFC/RF is verified at the **V1 prototype**.

**Exit criteria** — each split into the evidence V0.4 requires and the physical evidence
deferred to V1:

| # | Criterion (unchanged) | V0.4 software evidence (required) | V1 physical HIL evidence (deferred) |
| --- | --- | --- | --- |
| 1 | Reads UID and technology of our own NTAG/ISO14443A tags reliably (≥ 20/20 reads) | ≥ 20 spec-derived tag vectors (4- and 7-byte UIDs; NTAG213/215/216, Ultralight, MIFARE Classic 1K/4K and ISO-DEP by ATQA/SAK) identified through the production driver and the fake PN532; 20/20 consecutive reads with no state leak, on the host and in the emulator test image | 20/20 reads of each of our own tag types on the breadboard, orientation and distance recorded |
| 2 | Writes and reads back an NDEF URI record on a writable tag | An NDEF URI message written to the fake's NTAG memory through the production driver, read back byte-identical and parsed to the same URI; refused for read-only or too-small tags; host and emulator test image | The same on a real writable NTAG of ours, read back by the device and by a phone |
| 3 | Module absence is detected and the app disables itself cleanly | Production image in esp-emu on an empty I²C bus: `nfc: no module`, the app shows it and polls nothing; host: absent, silent, NACKing and corrupt modules, and recovery after re-initialisation | A board without the module; the module unplugged while the app runs |

---

## V0.5 — expansion / module bus

**Goal:** hardware modules become discoverable rather than hard-coded.

**Scope**

* Module connector pinout frozen ([HARDWARE.md §6](HARDWARE.md))
* Module ID EEPROM descriptor format (ID, revision, capability bits, name)
* `stark_module`: enumerate at boot + on hotplug, publish capabilities, arbitrate
  shared SPI CS / IRQ lines
* **Introduction of capability bits and the `stark_app_t.caps_required` field** — this
  milestone owns them end to end; nothing of the sort exists before it (ADR-0009)
* Capability-gated app listing (apps grey out when their module is absent)
* Retrofit IR and NFC as modules behind this interface
* Module inspector app

**Status: complete (software / module-protocol-verified), 2026-11-05** — exits 1 and 2
in software, evidence in docs/measurements.md; exit 3 and every physical half are
ROADMAP V1 exit 11 and `docs/bringup/v1-modules.md`, none of them claimed.

**Completion levels (ADR-0021).** *V0.5 complete* = **software / module-protocol
verified**. Physical module-bus behaviour is verified at the **V1 prototype**.

**Exit criteria**

| # | Criterion (unchanged) | V0.5 software evidence (required) | V1 physical HIL evidence (deferred) |
| --- | --- | --- | --- |
| 1 | Plugging a module changes the app list without a firmware change | Same image, driven through the fake 24C02 and fake PN532: the module appears, NFC enabled; it leaves, NFC dimmed; EEPROM entries follow in the inspector; host and test image | A real module plugged in and removed |
| 2 | Unknown/absent EEPROM yields a "generic module" entry, never a boot failure | Corrupt vectors give generic entries with no capabilities; absent gives a "no ID" slot entry (no presence pin, ADR-0021 §4); production image on an empty bus | A blank and an absent EEPROM on a real connector |
| 3 | Two modules can share the SPI bus without corrupting the display | Software half only: claims and chip-select assignment for two wired slots (host), module traffic alongside rendering (test image). **The criterion itself is a V1 gate (V1 exit 11)** | Two real modules and the panel, with a logic analyser |

---

## V0.6 — Sub-GHz laboratory module

**Goal:** observe and characterise our own 433 MHz devices.

**Scope**

* CC1101-class module driver (SPI + GDO0/GDO2), register profiles for common data rates
* Receive-first feature set: RSSI meter, frequency scan across the SRD band, OOK/2-FSK
  bitstream capture, raw capture to SD, timing/histogram analysis view
* Decoders for **generic, non-security** OOK protocols (e.g. simple fixed-pattern
  sensors) implemented as pure host-tested codecs
* Transmit: limited to replaying **our own** recorded signals from our own test
  transmitters, behind an explicit confirmation, hard duty-cycle limiting and a
  firmware power cap ([HARDWARE.md §7](HARDWARE.md))

**Explicitly excluded by policy:** rolling-code attacks, jamming, de-authentication,
capture-replay against access control, brute-force transmission.

**Status: complete (software / RF-protocol-verified), 2026-11-23** — exits 1-4 in
software, evidence in docs/measurements.md "V0.6 exit criteria"; every physical half is
ROADMAP V1 exit 12 and `docs/bringup/v1-subghz.md`, none of them claimed. No radio has
transmitted or received.

**Completion levels (ADR-0022).** *V0.6 complete* = **software / RF-protocol verified**
against a test-only fake CC1101 at the `stark_subghz_transport` seam, host-tested codecs
and the transmit policy. RF behaviour is verified at the **V1 prototype** (V1 exit 12).
The fixed limits (433.05–434.79 MHz only, `PATABLE` 0x60, 10 % per rolling hour plus a
9× off-time, 2 s per transmission) are in ADR-0022 §5–6.

**Exit criteria**

| # | Criterion (unchanged) | V0.6 software evidence (required) | V1 physical HIL evidence (deferred) |
| --- | --- | --- | --- |
| 1 | RSSI/scan view shows our own transmitter and tracks distance sensibly | RSSI conversion and the scan over the band on the host; the app finds an injected carrier at its frequency and follows its level as the fake's air changes (test image) | Our own transmitter shown at its frequency; the level falls with distance |
| 2 | Raw capture of an own device's transmission reproduces its documented timing | Spec-derived scenes captured through the production pipeline, saved as `rf_NNNN.rf`, parsed back and measured within tolerance (host and test image) | A capture of our own remote matches its datasheet timing |
| 3 | Replay of our own capture triggers our own receiver | The replay leaves GDO0 symbol for symbol and the fake's own receiver captures it back within tolerance (host and test image) | Our own receiver reacts to the replay |
| 4 | TX is impossible without an explicit confirmation and respects the duty-cycle cap | Every refusal on the host (no confirmation, cancel, budget, off-time, length, band, bad file) and on the test image; `PATABLE` never written with any value other than 0x60 | Power and on-air time measured on a spectrum analyser |

---

## V0.7 — diagnostics & GPIO/I²C/UART lab tools

**Goal:** the everyday bench tools — the apps that will get the most real use.

**Entry:** V0.6 complete (STARK-0606). Tasks: STARK-0701 … STARK-0708 in
[TASKS.md](TASKS.md).

**Scope**

* GPIO app: per-pin read/write/toggle/pulse, pull configuration, PWM out, frequency and
  duty measurement (PCNT/MCPWM-free implementation: timestamped edges, ADR-0023 §4),
  safe-pin allowlist
* I²C scanner: bus scan, address list, register read/write, known-device hints
* SPI probe: simple transaction sender/inspector, on a leased module slot only
* UART tools: monitor, loopback "bridge", auto-baud detection, hex/ASCII view, logging to
  SD (a USB-CDC bridge to a host is not built: USB classes are out of scope until V2)
* Self-test/diagnostics app: RAM, flash, SD, display, buttons, buzzer, module bus, and a
  log/report export
* Pin-safety guardrails: reserved pins are not offered; output drive is confirmed

**Out of scope:** any pin, bus or module a lab tool does not own; raw SPI to a driver-owned
module (the Sub-GHz radio's transmit policy would be bypassable); writes to the module ID
EEPROMs; unattended loops; a USB bridge; a device or code database; a lab header (V1
hardware).

**Verification (ADR-0023).** Software / lab-protocol verified through host tests, the
production image in esp-emu, and the emulator test image with a test-only fake behind the
fifth and last substitution, `stark_lab_transport`. Wokwi is optional (ADR-0017) and
`sim/diagram.i2c.json` is not created. Physical electrical behaviour is ROADMAP V1 exit 13.

**Completion levels (ADR-0023).** *V0.7 complete* = **software / lab-protocol verified**.
It never means a pad was driven, a wire was measured or a real peripheral answered. The
fixed limits (the offered pins, weakest drive strength, I²C write refusals, SPI slot rules,
the measurement range, UART formats) are in ADR-0023 §3–7.

**Exit criteria.** The three criteria below are the original ones, reworded from "a Wokwi
scenario" and "simulation" to the evidence ADR-0017 allows; their intent is unchanged.
Criteria 4 and 5 are added because two scope items (measurement, self-test and export) had
none.

| # | Criterion | V0.7 software evidence (required) | V1 physical HIL evidence (deferred) |
| --- | --- | --- | --- |
| 1 | I²C scanner finds devices at the expected addresses (was: "simulated devices … in a Wokwi scenario") | Host: five fake devices at known addresses found exactly, nothing else, with fault injection (NACK, timeout, stuck bus); test image: the same through the production app and service over the fake; production image: esp-emu's one device, 0x50, found and nothing else | Real I²C devices on the breadboard at their addresses; pull-ups and waveform on a logic analyser |
| 2 | UART bridge round-trips data at 115200 (was: "in simulation") | Host: the 64-byte pattern round-trips with zero errors at every standard baud and format, and a baud or format mismatch is reported as errors; test image: the same through the fake peer, plus auto-baud; production image: a host-side peer on `--uart1-tcp` (the STARK-0705 probe passed on the S3 model, which has no baud timing: `v07-uart-prod`) | TX wired to RX, and a USB-serial adapter, at 115200 and at the baud limits; level and series-resistor checks |
| 3 | GPIO app cannot configure a reserved pin (extended to the other tools' guards) | Every GPIO number from -1 to 64 against every call: only the offered pins are accepted, from the core and from the transport; output needs an arm; slot pins withdrawn on hot-plug; I²C writes to module EEPROMs and the SPI probe on a driver-owned slot refused (host and test image) | The offered pins on the board; drive strength, contention and hi-Z on exit measured |
| 4 | Frequency and duty measurement (added) | The pure measurement core against synthetic, jittered edge sets over 1 Hz to 50 kHz within the ADR-0023 §4 tolerances, with overflow and out-of-range reported; host: a PWM out wired to a measured pad reads back its frequency and duty (the GPIO app holds one pin, so the test image measures an external source on a pad through the app instead) | A signal generator into a lab pin and the device's own PWM on a logic analyser (the one-pin app cannot wire `LAB_UART_TX` PWM into `LAB_UART_RX`; ADR-0023 0708 addendum): real accuracy and ISR latency |
| 5 | Self-test and export (added) | Every automated check passes on the host and the test image and fails when its fault is injected (host: all; test image: storage and the module bus); operator-attested checks are recorded `attested`, never `pass`; the report is written, bounded and free of control characters | The same on the breadboard, with each attested check really observed |

**Status: complete (software / lab-protocol-verified), 2026-11-24** — exits 1-5 in software,
evidence in docs/measurements.md "V0.7 exit criteria"; every physical half is ROADMAP V1
exit 13 and `docs/bringup/v1-labtools.md` (36 blank checks), none of them claimed. No pad
has been driven, no wire measured and no real peripheral has answered on real hardware. The
V0.7 binary ceiling was restated at the exit (ADR-0023, 0708 addendum): the plan's +52 kB
became +90 kB, with the boot-heap budget (16 kB, gate 200 kB) unchanged.

---

## V1 prototype — physical breadboard

**Goal:** everything validated in simulation runs on real silicon.

**Parts and instruments:** [docs/bringup/v1-parts.md](docs/bringup/v1-parts.md) (STARK-0802,
ADR-0024), one list for every procedure below, with the prototype circuit values. Exits 2–8
are the procedure [docs/bringup/v1-core.md](docs/bringup/v1-core.md) (STARK-0804, 35 blank
checks), done first. Exit 1 is [docs/bringup/v1-functional.md](docs/bringup/v1-functional.md)
(STARK-0806): the production emulator scenarios replayed on "bench E" and checked by
`scripts/check_hw_log.py`, and every V0–V0.7 criterion traced to its hardware check.

**Scope:** breadboard assembly, hardware bring-up checklist, SPI timing at 20/40 MHz,
display panel configuration (rotation/mirror/BGR), real button bounce, buzzer volume,
SD reliability, IR/NFC/Sub-GHz module bring-up, thermal and current measurements,
performance profiling on hardware.

**Exit criteria** — this milestone owns **all performance gates** deferred from the
simulated milestones (ADR-0011):

1. Every V0–V0.7 functional exit criterion re-verified on hardware where applicable.
2. **`boot: ui_ready` ≤ 600 ms** from reset, first pixel ≤ 400 ms, measured on hardware.
3. **Root menu sustains ≥ 20 FPS**; full-screen refresh ≤ 60 ms at the chosen SPI clock.
4. Key-to-pixel latency ≤ 50 ms for a selection move.
5. No frame overruns during a 60 s navigation session.
6. Measured boot time, refresh time, FPS, latency, free heap, binary size and current
   draw recorded in `docs/measurements.md`, alongside the simulated figures for
   reference (the delta between the two is itself useful data).
7. The pin map survives unchanged, or the changes are merged into `stark_board` and
   `diagram.json` together.
8. **Deferred V0.2 storage gates** (ADR-0018): settings survive a power cycle; a 100 kB
   file on a real microSD reads back byte-identical while the UI renders, with the
   worst band-flush stall during SD commands measured; pulling the card mid-write
   surfaces an error without a panic and reinsertion remounts; no card, a non-FAT card
   and a faulty card leave the device usable; SPI2 shared by panel and SD is stable at
   the chosen clocks (logic-analyser capture of interleaved transactions).
9. **Deferred V0.3 IR gates** (ADR-0019): IR LED drive through its transistor driver at
   the designed current; carrier frequency and duty per protocol on a logic analyser
   (36/38/40 kHz, 33 %); TSOP-class receiver demodulation and timing on silicon;
   ≥ 20 vectors per protocol recorded from our own remotes and decoded; capture from an
   own remote → save → replay → the own device responds; raw replay of an unsupported
   protocol; range, angle, ambient-light and noise behaviour recorded; own-echo
   behaviour while transmitting recorded; GPIO 47/48 signal integrity (and the
   DevKitC-1 v1.0 RGB LED on GPIO 48) checked.
10. **Deferred V0.4 NFC gates** (ADR-0020): PN532 I²C electrical communication and
   initialisation on the board (address 0x24, pull-ups, clock); RF field and antenna;
   detection range and orientation sensitivity; real ISO 14443A timing; ≥ 20/20 UID and
   technology reads of each of our own tag types; an NDEF URI written to our own NTAG
   and read back by the device and a phone; removal timing; weak, noisy and several
   nearby tags; module absent and unplugged while running; current with the field on
   and off; I²C bus sharing with the rest of the device.
11. **Deferred V0.5 module-bus gates** (ADR-0021): real 24C02 communication; pull-ups and
    I²C signal integrity; connector pinout; supply voltage and current limits; physical
    insertion and removal; hotplug electrical safety; bus recovery after disconnection;
    **two modules sharing SPI without corrupting the display** (ROADMAP V0.5 exit 3);
    chip-select isolation; bus contention and timing; module power-up behaviour; IR and
    NFC operating as the final topology has them; `MOD_EN` and second-slot pins allocated.
12. **Deferred V0.6 Sub-GHz gates** (ADR-0022): CC1101 SPI communication and the
    `CHIP_RDYn` wait; GDO0/GDO2 through RMT on the real pins; RSSI of our own transmitter
    against distance; a capture of our own remote against its documented timing; a replay
    triggering our own receiver; conducted and radiated power at `PATABLE` 0x60; on-air
    time and duty cycle on a spectrum analyser; antenna and matching; the module sharing
    SPI with the display and SD. The procedure is `docs/bringup/v1-subghz.md` (28 blank checks).
13. **Deferred V0.7 lab-tool gates** (ADR-0023): the offered pins on the board (38, 39 and
    an empty slot's 40 to 42) and nothing else reachable; weakest drive strength, pulls,
    hi-Z on exit, contention detection and the current into a known load; PWM out
    (100 Hz to 40 kHz) on a logic analyser; frequency and duty accuracy and the GPIO ISR's
    real latency from 1 Hz to 50 kHz, against a signal generator and with the device's own
    PWM read on a logic analyser; the I²C scan and register read/write against real devices at their
    addresses, pull-ups, 100 and 400 kHz waveforms, and the refused writes to the module ID
    EEPROMs; the SPI probe on a SPI breakout slot at 100 kHz to 4 MHz with the panel and SD
    sharing the bus, and its refusal of a Sub-GHz module; UART loopback at 115200 and at the
    baud limits, a USB-serial adapter, auto-baud on a real stream, 3.3 V level and series
    protection, and SD logging of a long stream; the self-test on the breadboard with every
    attested check really observed; flash and RAM checks on silicon. The procedure is
    `docs/bringup/v1-labtools.md` (36 blank checks, written by STARK-0708). The plan's "PWM on
    `LAB_UART_TX` wired into `LAB_UART_RX`" needs two live pins at once, which the one-pin GPIO app
    cannot give; it is restated there as the device's own PWM on a logic analyser and the device's
    measurement of a signal generator (ADR-0023 0703 and 0708 addenda). A lab header of spare pins
    stays a V1 hardware requirement.
14. **Deferred V2 Wi-Fi/BLE gates** (ADR-0027, ADR-0031 §7): both radios coming up on the N16R8;
    internal heap ≥ 200 000 at start, during simultaneous scanning and after a card save with the
    real stacks; PSRAM task stacks under settings, NVS and card writes while scanning; no frame or
    advertisement ever sent by the device (a monitor-mode adapter and a BLE sniffer); our own AP
    and advertiser found, with RSSI against distance; channel coverage and frame counts against a
    reference; busy air and full tables; coexistence; the survey file on a real card and a pull
    during a save; stack peaks, current draw and the enclosure. The procedure is
    `docs/bringup/v1-radio.md` (25 blank checks, written by STARK-1009).
15. **Deferred V2 RFID/1-Wire gates** (ADR-0034 §6, ADR-0035): the LF module's descriptor and claim
    on the board; no field outside a read, and a steady 125 kHz carrier inside one; the envelope
    into RMT and the comparator threshold; 1-Wire levels and slot timing on a logic analyser;
    nothing but the six read and convert commands on the bus, and a field never modulated; our own
    EM4100 tag and HID card read with their range; our own DS18B20 against a reference and our own
    iButton's contact; hot-plug; the read file on a real card; coexistence, current, heap and
    stacks. The procedure is `docs/bringup/v1-lf.md` (25 blank checks, written by STARK-1108).
16. **Deferred V2 USB-HID gates** (ADR-0036 §7, ADR-0037). The checks:
    * enumeration as one boot keyboard with Espressif's VID and no serial, on our own Linux,
      macOS and Windows machines;
    * nothing typed at boot, on a plug, or on arming;
    * typing accuracy at the 10 ms period in a text editor;
    * the abort key's latency, and the keys-up report on an unplug, a suspend and an abort;
    * the console and flashing unaffected while armed;
    * the record on a real card;
    * the armed state's memory, the TinyUSB task's stack and current.

    The procedure is `docs/bringup/v1-hid.md` (22 blank checks, written by STARK-1208).
17. **Deferred V2 power gates, part 1** (ADR-0038). The checks:
    * dim and off on time;
    * the backlight's current at each level;
    * the waking key consumed on a dark screen, held keys and an open dialog included;
    * wake latency;
    * the hold during a HID run, a save and a scan;
    * the setting's persistence;
    * the idle current over an hour.

    The procedure is `docs/bringup/v1-power.md` (14 blank checks, written by STARK-1305).
    Automatic light sleep was left off (ADR-0038 addendum) and is revisited here, with the PCB's
    RAM budget.
18. **Deferred V2 firmware-update gates** (ADR-0040 §5, ADR-0044). The checks:
    * nothing on the native port at boot or unarmed;
    * one removable `fwstage` disk while armed, on our own Linux, macOS and Windows machines;
    * the copy, the check and the apply timed;
    * the refusals, the decline and the first boot with its self-confirm;
    * a power loss during the apply and a rollback from an image that never confirms;
    * the armed memory and current.

    The procedure is `docs/bringup/v1-fwupdate.md` (16 blank checks, written by STARK-1507). The
    older-version check burns an anti-rollback eFuse and is run only on a board set aside for it.

---

## V1 prototype — the breadboard kit (ADR-0045)

**Goal:** the owner's breadboard builds and runs the firmware with the parts they have: an
ESP32-S3-DevKitC-1 N16R8 and a 1.3" ST7789 240×240 panel without CS. It also has an RC522 reader, a
full-size SD module, an IR receiver and an LED driver, six keys, a buzzer and an LED.

**Exit criteria:**
1. `scripts/build.sh --kit` builds the kit image with zero warnings, in CI.
2. Every screen lays out at 240×240 (host-tested). At 320 px nothing changes.
3. The RC522 frontend is host-tested over the PN532 path's flows. The PN532 path and every emulator
   scene are unchanged.
4. `docs/bringup/kit/` (Turkish, with a PDF) gives every connection, voltage and step.
5. The owner's bring-up with the guide's checklist: UNVERIFIED until it is run.

**Tasks:** STARK-1600 … STARK-1605 in [TASKS.md](TASKS.md).

**Status: software complete (build-verified / host-tested), 2026-12-13.**
* Exits 1–4 are met: the kit image builds in CI (`firmware-kit`); 13 narrow-layout suites and 19
  RC522 tests run on the host; every emulator scene is unchanged; the guide and its PDF are in
  `docs/bringup/kit/`.
* Exit 5 is the owner's bring-up and is not claimed: the panel's colour/orientation defaults, the
  RC522's timing and the shared-MISO behaviour are UNVERIFIED until the guide's checklist is run.

---

## V1 hardware — custom PCB

**Scope:** KiCad schematic + 4-layer layout, power tree (USB-C, Li-ion charge,
protection, fuel gauge), ESD, panel and SD connectors, module connector, test points,
DFM review, fabrication, assembly, bring-up per [HARDWARE.md §9](HARDWARE.md).

**Exit criteria:** two assembled boards pass the full bring-up checklist; firmware runs
unmodified except for `STARK_BOARD_PCB_R1`; errata documented.

---

## V1 enclosure — mechanical

**Scope:** 3D-printed clamshell, keypad, light pipe, module bay, port cutouts, fit and
ergonomics iteration; mechanical drawings exported from KiCad first.

**Exit criteria:** device is usable one-handed, buttons have positive feel, no rattle,
assembly takes < 10 minutes with documented steps.

---

## Platform — HAL seam & capability matrix (ADR-0025)

**Goal:** one firmware whose features follow the board and architecture, ready to grow a
second architecture later without a fork. ESP32-S3 stays the only port; this track draws the
boundary and proves it, it does not port anything new.

**Scope:** generalise the existing port seam (`stark_hal`, `stark_board`, `stark_storage_medium`)
into a board-neutral hardware interface that also covers radio, network and USB transports;
make the capability matrix (board flags + ADR-0009 bits) the single source of what a build
offers; keep every app and core free of per-feature and per-target build flags (ADR-0010).
No `#ifdef` per feature, no second binary per platform.

**Exit criteria:**
1. A documented HAL interface list; ESP32-S3 is one port behind it, behaviour unchanged, host
   tests green.
2. The capability matrix (board × feature → present/absent) is defined in one place and read by
   the launcher and the tests; a feature a board lacks is dimmed and unlaunchable, not compiled out.
3. `grep -ri '#ifdef.*\(WIFI\|STM32\|RP2350\|LINUX\)' components/ apps/ main/` stays empty.
4. A written note on what a second port (STM32/RP2350/Linux) would add — the seam's open questions —
   without implementing one. Multi-architecture porting is a later milestone of its own.

---

## V2 — advanced modules & power optimisation

**Candidate scope (re-prioritised at entry):** power management (backlight dimming,
light sleep between inputs, battery SoC and runtime estimate), a second module type,
LVGL re-evaluation (ADR-0005), scripting or macro support, OTA/USB firmware update,
capture file format tooling on the host, and any V0.x item deferred for time.

**Feature families accepted for V2 (ADR-0025), each within [docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md)
and built behind a transport seam like the V0.3–0.7 radios (software + emulator first, physical at HIL):**
* **Wi-Fi / BLE analysis — receive-first.** Scan, snapshot, channel and RSSI survey, packet/frame
  dissection and logging to the user's own card. Uses the ESP32-S3's own radio. The §3 exclusions
  stand: no deauthentication, jamming, flooding, beacon spam or evil-portal capture.
* **125 kHz RFID + 1-Wire — our own tags/devices.** Low-frequency tag read and identification and
  iButton/1-Wire read, of credentials we own; Proxmark3 is the spec reference. No key recovery,
  cloning or spoofing of credentials we do not own (§3).
* **USB-HID ("BadUSB") — our own, consenting machines.** Scripted HID output on a host we own, a
  deliberate confirmed action. Not covert, not an access-control bypass (§3).

---

## V2 — Wi-Fi / BLE analysis (receive-first) (ADR-0025, ADR-0027)

**Goal:** turn the ESP32-S3's own Wi-Fi and BLE radios into a receive-only analysis instrument —
scan, channel/RSSI survey, and frame/advertising dissection of the air around us — with everything
offensive (deauth, jamming, flooding, beacon spam, evil-portal, any injection) absent by
construction, not merely disabled.

**Scope:** a transport seam per radio (`stark_wifi_transport`, `stark_ble_transport`) that is the
only code calling `esp_wifi` / the BLE controller, in promiscuous/observer receive mode with **no
transmit primitive in the type** (ADR-0027 decision 3); pure, host-tested dissectors
(`stark_wifi`, `stark_ble`) that parse IEEE 802.11 frames and BLE advertising PDUs from a byte
buffer; a per-channel survey aggregator and a capture log to the user's own card; two onboard,
driver-confirmed capability bits (`STARK_CAP_WIFI`, `STARK_CAP_BLE`). Credential material of
networks we do not own is classified and counted, never stored (SECURITY_SCOPE §2). The analysis
reference is ESP32-Marauder.

**Exit criteria:**
1. The 802.11 and BLE-advertising dissectors parse spec-derived vectors correctly, host-tested, with
   no ESP-IDF dependency (`scripts/check_layers.py` green).
2. A promiscuous Wi-Fi capture and a BLE scan are exercised against a **fake transport that injects
   captured frames**, in the emulator, with no physical radio (the V0.3–0.7 pattern).
3. The channel/RSSI survey and the AP/device list render in the app; captures write to
   `logs/…` on the card and never to the console.
4. `grep -rn` finds **no** Wi-Fi/BLE transmit, inject, deauth, or beacon primitive anywhere in the
   tree; the transport API exposes only receive. `STARK_CAP_WIFI`/`STARK_CAP_BLE` gate the app and
   are confirmed only when the radio actually comes up.
5. On-air validation (real APs/beacons) is a V1-style HIL step, deferred; everything above is
   software + emulator.

**As decided while building it (2026-12-04).** Exit 4's capability gate is replaced by ADR-0030
(the radios are onboard and unconditional here; a radio that does not come up is in-app state, and
the bits arrive with the first board that lacks the radios). Linking both radio stacks needs the
octal PSRAM, narrowly, to keep the 200 000-byte internal floor (ADR-0031), and a separate radio test
image carries the in-app emulator scenes (ADR-0032). Exit 3's capture-to-card and the detail view
are STARK-1008: the save writes `logs/wifi_NNNN.txt` (docs/wifi-format.md) and is exercised end to
end on the radio image, which gains the storage medium substitute by name (ADR-0033). Added to exit 5's HIL step: the radios' internal heap at start and under
simultaneous scanning, PSRAM task stacks under flash writes, coexistence, timing and power
(ADR-0031 §7, docs/VALIDATION.md §3.11).

**Status: complete (software / emulator-verified), 2026-12-04** — exits 1-4 in software (exit 4 as
amended by ADR-0030), evidence in docs/measurements.md "V2 Wi-Fi/BLE exit criteria"; exit 5, the
on-air half, is ROADMAP V1 exit 14 and `docs/bringup/v1-radio.md` (25 blank checks), none of them
claimed. No frame has been received from real air and no figure from the radio test image is
offered as the real radio stacks'. STARK-1001 … STARK-1009 in [TASKS.md](TASKS.md).

**Guardrails (acceptance criteria in the tasks):** receive-first by construction (no send path);
logging to the card only; no storage of others' credential material; capability-gated, dimmed and
unlaunchable on a build whose radio did not come up. SECURITY_SCOPE §3 exclusions are non-features,
rejected regardless of quality.

---

## V2 — 125 kHz RFID and 1-Wire (read-only) (ADR-0025, ADR-0034)

**Goal:** read and identify our own 125 kHz tags and 1-Wire devices with an LF lab module. The
module has a coil, a carrier and an envelope comparator for EM4100 and HID Prox, and a 1-Wire line
for iButtons and DS18B20 sensors. Cloning, emulation and tag writing are absent by construction,
not merely disabled.

**Scope:**
* An LF lab module on slot 0 (id `0x0C01`), declared by its ID EEPROM. Its pins:
  - `MOD_IRQ0` carries the 125 kHz carrier, from LEDC.
  - `MOD_IRQ1` brings in the demodulated envelope, read through RMT.
  - `MOD_CS` is the 1-Wire line.
* Two driver-confirmed capability bits: `STARK_CAP_LF125` and `STARK_CAP_ONEWIRE`.
* A transport seam, `stark_lf_transport`, with **no emulate, write or modulate primitive**.
* Pure, host-tested cores, clean-room from published specifications:
  - `stark_lf`: Manchester and FSK demodulation, EM4100, HID 26-bit;
  - `stark_onewire`: CRC-8, the ROM search, the DS18B20, and a read-only command table.
* A read log to the user's own card, with nothing identifying on the console.
* The reference is Proxmark3, for behaviour only.

**Exit criteria:**
1. The EM4100, HID FSK and 1-Wire cores decode spec-derived vectors, with jitter and both
   polarities, against an independent reference, host-tested, with no ESP-IDF dependency.
2. A tag read and a 1-Wire search run against a **fake transport** that replays edge timings and a
   modelled bus, in the emulator, on the LF test image.
3. The app shows the tag type and ID, the 1-Wire devices and a temperature. Reads are saved to
   `logs/` on the card, read back and matching, and never printed to the console.
4. `check_lf_ro.py` finds no emulate, clone, tag-write or 1-Wire memory-write primitive in the tree.
   The capability bits gate the app and are confirmed only by the module's driver.
5. Coil coupling, read range, the comparator, 1-Wire timing and real tags and devices are a
   V1-style HIL step and are deferred. Everything above is software and emulator work.

**Tasks:** STARK-1100 … STARK-1108 in [TASKS.md](TASKS.md).

**Status: complete (software / emulator-verified), 2026-12-05.**
* Exits 1–4 are met in software. The evidence is in docs/measurements.md, "V2 RFID/1-Wire exit
  criteria".
* Exit 5 is ROADMAP V1 exit 15 and `docs/bringup/v1-lf.md` (25 blank checks). None of it is
  claimed: no tag, coil or 1-Wire device has been in front of the firmware.
* ADR-0035 amended ADR-0034's module caps to `0x318` and gave one service ownership of the module.
* Its addendum records how the memory floor is applied on the LF test image; the floor is
  unchanged.

**Guardrails:**
* Read and identify only.
* Only tags and devices we own are identified. An ID is shown on the screen and saved to the card
  on a confirmed press, never logged.
* No key recovery, cloning, emulation or writing (SECURITY_SCOPE §3).
* USB-HID, the third V2 family, waits for its own ADR (ADR-0034 decision 1); that is ADR-0036.

---

## V2 — USB-HID on our own, consenting machines (ADR-0025, ADR-0036)

**Goal:** type the user's own scripts into a computer the user owns, as a USB keyboard on the native
USB port, and only as a deliberate, confirmed and visible action. Nothing types at boot or on a plug,
and nothing is covert.

**Scope:**
* A boot-protocol HID keyboard on GPIO 19/20 (the DevKitC's "USB" connector). The console stays on
  UART0.
* `espressif/esp_tinyusb` over TinyUSB (Apache-2.0 / MIT), behind one transport seam,
  `stark_usb_transport`.
* Honest descriptors: Espressif's VID and "AKN ONE". One keyboard interface only: no storage,
  serial, mouse or vendor channel.
* Pure, host-tested cores in `stark_hid`:
  - the `stark-hid v1` script parser;
  - the US key map, from the HID Usage Tables;
  - the runner;
  - `hid_policy`, with the fixed limits of ADR-0036 §4.
* The app: a script list from `/stark/scripts/` on the card, a confirmation screen, a running screen
  with abort, and a run record to `logs/` without the typed text.

**Exit criteria:**
1. The parser, the key map, the runner and the policy are host-tested against an independent
   reference, with no ESP-IDF dependency. Every limit is refused at its boundary, and an abort always
   ends with a keys-up report.
2. On a USB test image, a run, an abort, an unplug, a refused script and a missing card run in the
   emulator against a **fake host**. The fake host receives the reports and decodes them to the same
   hash as the script's text.
3. The app arms the keyboard only on the user's action, types only after a confirmation that names
   the script, shows the run while it types, and records it on the card. It never prints the typed
   text to the console.
4. `check_hid_policy.py` holds in CI: the stack is called only from its seam, there is one keyboard
   interface and no third-party VID, nothing on a boot path reaches the install, and the limits
   match ADR-0036.
5. The production image links the stack and still boots with at least 200 000 bytes of internal RAM
   free. Enumeration on real hosts, typing accuracy, abort latency and the armed state's memory are
   a V1-style HIL step (`docs/bringup/v1-hid.md`). Everything above is software and emulator work.

**Tasks:** STARK-1200 … STARK-1208 in [TASKS.md](TASKS.md).

**Status: complete (software / emulator-verified), 2026-12-05.**
* Exits 1–4 are met in software. The evidence is in docs/measurements.md, "V2 USB-HID exit
  criteria".
* Exit 5:
  * **Met in software:** the production boot with the stack linked is 207 540 B, above the floor.
  * **Not claimed:** the rest is ROADMAP V1 exit 16 and `docs/bringup/v1-hid.md` (22 blank
    checks). No USB host has seen the firmware.
* ADR-0037 sets the USB test image's contract. The ADR-0036 addendum records the launcher
  placement, the no-heap rule for the app, and why the real install cannot run in esp-emu.

**Guardrails (SECURITY_SCOPE §4.8):**
* Our own, consenting machines only.
* One run per confirmation, with no loops, repeats, schedules or autorun.
* The fixed limits, which are not settings.
* Visible while typing; any key aborts.
* No bundled or fetched payloads, and no compatibility with an existing payload language.
* Never covert: no impersonated keyboard and no hidden channel.

---

## V2 — power management, part 1 (ADR-0038)

**Goal:** spend less power without the user ever losing a keypress or the sight of what the device
is doing. The screen dims and then turns off when idle. Visible work keeps it on. Automatic light
sleep is enabled if the timing-sensitive paths prove it harmless in the emulator.

**Scope:**
* A pure, host-tested idle policy, `stark_power`, with three states (ACTIVE, DIM at 20 %, OFF) and
  a counted hold.
* One "Screen off" setting: Off, 1, 2, 5 or 10 min, 2 min by default, dimming at half the time.
* A UI key filter. On a dark screen, the waking key is consumed; on a dimmed one, it is delivered.
* The hold is taken while an app's worker runs.
* An evaluation of automatic light sleep (DFS, tickless idle, PM locks) across every scene and
  soak.

**Exit criteria:**
1. The idle policy is host-tested over every transition, the hold, a setting change and the
   clock's wrap. No ESP-IDF header.
2. In the emulator:
   * the screen dims and turns off on time;
   * a key wakes it, and is consumed only from OFF;
   * a running worker (a HID run, an LF read, a save) holds the screen on;
   * the setting persists.
3. Every earlier scene and soak stays green with the default setting. The 200 000 B floor holds.
4. Light sleep is decided on evidence: either enabled with every gate green, or left off with an
   ADR-0038 addendum that records why.
5. Backlight current at each level, sleep current and wake latency are a V1-style HIL step
   (`docs/bringup/v1-power.md`). The battery waits for the V1 parts (ADR-0038 §6).

**Tasks:** STARK-1300 … STARK-1305 in [TASKS.md](TASKS.md).

**Status: complete (software / emulator-verified), 2026-12-06.**
* Exits 1–3 are met in software. The evidence is in docs/measurements.md, "V2 power part 1 exit
  criteria".
* Exit 4 is decided on evidence: light sleep is left off, because it costs 4 176 B of internal RAM
  and the storage test image then falls below the floor (ADR-0038 addendum).
* Exit 5 is ROADMAP V1 exit 17 and `docs/bringup/v1-power.md` (14 blank checks). None of it is
  claimed.
* The battery waits for the V1 parts.

**Guardrails:**
* A dark screen never acts on a key.
* Visible work is never darkened.
* No simulator conditional (ADR-0010).
* The internal-RAM floor is not lowered.

---

## V2 — host tools for the card's files (ADR-0039)

**Goal:** read, check and export every file AKN ONE writes to the user's card, on a PC, with no
dependency beyond Python, and never out of step with the firmware.

**Scope:**
* `tools/starkcard`, standard library only, with `check`, `show` and `export --json` over:
  * the ir, rf and nfc captures;
  * the Wi-Fi/BLE survey;
  * the LF read;
  * the HID run record and the HID scripts.
* A CTest that checks one file of each kind written by the firmware's own pure writers.

**Exit criteria:**
1. Every format parses its documented example and the firmware-written fixture. Every invalid
   form the format documents is refused with its line.
2. The fixture check runs in CI, and a writer's change breaks it until the tool follows.
3. The tool is read-only: no transmit, no device write, no network, no bundled data.
4. `docs/host-tools.md` documents the commands and the exports.

**Tasks:** STARK-1400 … STARK-1404 in [TASKS.md](TASKS.md).

**Status: complete, 2026-12-10.** `tools/starkcard` reads, checks and exports every card format,
recognised by its header line, standard library only and read-only. It is held to the firmware by
`test/host/gen_card_fixtures.c` (the host test `stark_starkcard_fixtures`), and its own grammar and
rejections are unit-tested in `scripts/test_starkcard.py`. `docs/host-tools.md` documents it.

---

## V2 — USB firmware update (ADR-0040)

**Goal:** the owner can update the device from a released image over USB, and the device can recover
from a bad one. An image is staged over an armed USB volume, verified before it boots, applied only
on an explicit confirmation, and rolled back if it fails to come up.

**Entry:** host tools complete (STARK-1404). The three V2 families, power part 1 and the host tools
are done; the battery is parked at the V1 parts (ADR-0038 §6). This is the remaining V2 candidate
that advances the product and is verifiable in software and the emulator.

**Scope (ADR-0040):**
* A dual-OTA flash layout: `otadata` + `ota_0` + `ota_1` + a `fwstage` FAT volume, replacing the
  single `factory` slot. The bootloader selects through `otadata`; a new image boots pending and
  self-confirms or is rolled back. Anti-rollback on.
* A pure, host-tested core `stark_fwupdate`: the `esp_app_desc` parse, the slot-fit and anti-rollback
  checks, the SHA-256 verify, and the update state machine. No ESP-IDF header. The `esp_ota_*`
  adapter sits behind the seam.
* The Firmware Update app: arm (install the USB stack lazily, ADR-0028/0036), present one USB MSC
  interface backed by `fwstage`, read the staged `firmware.bin` back, show its project/version/size/
  SHA-256, apply on confirmation, surface progress and the result, disarm on leave.
* A `fwupdate` emulator test image (ADR-0037's pattern): a fake host that stages the image and the
  dual-OTA layout in emulated flash.

**Exit criteria:**
1. `stark_fwupdate` is host-tested over every transition and every rejection (bad magic, wrong chip/
   project, short image, oversize image, older version, SHA-256 mismatch). No ESP-IDF header.
2. In the emulator (`--image fwupdate`): a good image stages → verifies → applies → the device resets
   → the new slot runs and self-confirms; a bad image (SHA-256 mismatch, then an older version) is
   refused and the running slot is untouched.
3. The dual-OTA layout builds, and every earlier emulator image and scene and soak stays green with
   it. The 200 000 B internal-RAM floor holds (the USB stack is installed only while armed).
4. The app arms and disarms the USB stack, and nothing in a boot, settings or plug path installs it;
   the apply happens only after an explicit in-app confirmation.
5. Real USB enumeration, the MSC transfer on a real bus, real flash-write timing and a power-loss
   during apply are a V1-style HIL step (`docs/bringup/v1-fwupdate.md`), marked UNVERIFIED until then.

**Tasks:** STARK-1500 … STARK-1507 in [TASKS.md](TASKS.md).

**Status: complete (software / emulator-verified), 2026-12-12.**
* Exits 1–4 are met in software and the emulator. The evidence is in docs/measurements.md, "V2 USB
  firmware update exit criteria".
* Exit 2 deviates in one place (ADR-0044 §3). The production secure version is 0, so no image is
  older and the emulator cannot stage one. Its second refusal is therefore a wrong-project image;
  the older-version refusal is host-tested.
* Exit 5 is ROADMAP V1 exit 18 and `docs/bringup/v1-fwupdate.md` (16 blank checks). None of it is
  claimed.
* The emulator run found one defect that the host tests could not: every staged file was clamped to
  4 GB and refused, a signed 32-bit `off_t` on the target (fixed in STARK-1506).

**Guardrails:**
* An image is verified before a single OTA byte is written, and applied only on confirmation.
* The USB stack is installed only while the app is armed (ADR-0028/0036).
* Anti-rollback is never weakened; a failed image rolls back.
* No simulator conditional (ADR-0010). The internal-RAM floor is not lowered.
* No secure-boot fuse is burned here; signed images wait for the V1 hardware (ADR-0040 revisit).

**Out of scope:** Wi-Fi OTA (needs station association, a separate ADR), secure boot / signed images
(a V1 fuse decision), a released image larger than 4 MB, delta updates, any change to the console or
to wired `idf.py flash`.

---

## Cyberdeck — presentation and own-device active tools (ADR-0048)

A track that turns the V1 kit from a listener into a cyberdeck the owner actually uses,
**without weakening SECURITY_SCOPE §3**. Four phases; Faz 0 is active, Faz 1–3 are planned and
each is gated on its own ADR. The §3 non-features (deauth, jamming, injection, evil-portal, cloning
or emulating identifiers we do not own) stay out of every phase.

### Faz 0 — launcher & identity *(active)*

**Goal:** the device reads as a tool, not a toy — real tools on top, a cyberdeck identity, the
test/example apps out of the way.

**Entry:** V1 kit built (ADR-0045). Tasks: STARK-1700 … STARK-1703 in [TASKS.md](TASKS.md).

**Scope**

* Category taxonomy and order: Radio, Lab and the Device/USB tools sort first; About, Hello and the
  display/input/buzzer/app test apps collect under one `Developer` category that sorts last. Done
  through each app's `.category` and the registry order (ADR-0009/0107), at most an explicit
  category-order list — no launcher-engine rewrite.
* A home/identity surface: the status bar gains the power source, SD and clock and an honest radio
  indicator (survey state — no IP until Faz 1), plus a boot identity splash.
* A cyberdeck theme through the existing `STARK_THEME_*` tokens; the width-driven layout rule
  (STARK-0103, STARK-1602) holds.

**Out of scope:** any transmit, connect, associate or inject path (that is Faz 1+); a launcher-engine
rewrite; new literal screen sizes in apps; any change to SECURITY_SCOPE.

**Verification.** Presentation only, so the radio receive-only gate (`check_radio_rx.py`,
STARK-1009) stays green. Host render tests at 240×240 and 320 px cover the launcher order, the status
bar fields and the splash (STARK-1602 rule).

### Faz 1 — active Wi-Fi on our own network *(planned — needs its own ADR)*

Station-mode connect to a network the user configures, LAN host/port/service discovery, and pcap
export of the existing receive-only capture. The ADR amends ADR-0025's gate to allow a station
connect while `check_radio_rx.py` keeps failing on any inject, deauth, advertise or AP/softAP-mode
call. No code before that ADR.

### Faz 2 — BLE GATT on our own devices *(planned — needs its own ADR)*

Connect to our own BLE device and enumerate and read its services and characteristics. Advertise and
inject stay refused.

### Faz 3 — companion-board architecture *(planned — needs its own ADR)*

A link transport (ESP-NOW or UART) to a second board — the external-antenna DevKitC-1 ("ESP32-U") or
the S3 Super Mini — as a remote radio or sensor, fitting the existing `stark_*_transport` seam. The
link carries data, never an out-of-scope command.

---

## Sequencing notes (deviations and rationale)

1. **Storage (V0.2) before the radios.** Every radio milestone wants to save captures
   and settings. Doing storage first removes a dependency from three later milestones
   and forces the SPI-bus-sharing problem to be solved once, early, while the only
   other bus user is the display. This matches the requested order.
2. **The module bus (V0.5) lands after IR and NFC, not before.** Designing a module
   abstraction before two concrete modules exist would be guesswork; retrofitting two
   known drivers into the abstraction produces a standard that actually fits. The cost
   is one refactor, which is cheaper than the wrong connector standard.
3. **Sub-GHz (V0.6) after the module bus** because it is the first module we will build
   ourselves rather than buy, and it should be the first consumer of a finished
   standard.
4. **Diagnostics/GPIO tools (V0.7) last among the V0.x line, despite being the most
   simulatable.** Argument for moving it earlier: it needs no new hardware and would
   deliver daily-use value sooner. Argument for keeping it last, which wins here: it is
   the milestone that most wants storage, settings, capability gating and a mature UI —
   building it last means building it once. If schedule pressure appears, promoting the
   I²C scanner alone to V0.2 is a cheap, low-risk exception.
5. **Power management deferred to V2.** Optimising power before the real load profile
   (backlight, radios, SD) exists would be measuring noise.
