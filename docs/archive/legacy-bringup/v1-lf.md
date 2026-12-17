> **ARCHIVED (legacy V0 bring-up, read-only programme). Superseded by [docs/V1_PLAN.md](../../V1_PLAN.md) and [Baslangıc.md](../../../Baslangıc.md). Not a current requirement.**

# V1 bring-up — 125 kHz RFID and 1-Wire (deferred V2 RFID/1-Wire gates)

These checks are the physical half of the exit criteria in ROADMAP "V2 — 125 kHz RFID and 1-Wire".
ADR-0034 §6 carries them to the V1 prototype, and ROADMAP lists them as V1 exit 15. **Nothing here
has been done.**

The software/emulator checks are **HOST_VERIFIED / EMU_VERIFIED**; physical checks remain **HIL_OPEN**. The evidence for that is:
* host vectors for the EM4100, HID Prox and 1-Wire cores, each against an independent Python
  reference;
* the module-owner decision, the read and scan sessions, and the card file, all host-tested;
* the production image built with the LF code linked, booting with ≥ 200 000 B of internal RAM;
* the whole path on the LF test image, whose LF transport is a fake. The path covers the module
  claimed, a read of each tag kind, the scan, the save and a hot-plug (ADR-0035;
  docs/VALIDATION.md §3.12).

esp-emu has no coil, no envelope, no 1-Wire line and no card in front of the module, so none of
the checks below is covered by that evidence. A row is PASS only with the measurement or
observation written in it.

**Scope (docs/SECURITY_SCOPE.md §2, §3).** Every tag, card, iButton and sensor used below is
**ours**. A tag we do not own is not read to run any check. An ID or ROM code read here goes into
this document only as "own tag A" / "own sensor B" plus its type. The firmware cannot emulate, clone
or write a tag or a 1-Wire device, and check 9 proves it on the bench. If a check would need one of
those, it is not done.

## Setup

| Item | Value | Source |
| --- | --- | --- |
| Board | ESP32-S3-DevKitC-1 N16R8, the V1 prototype when it exists | HARDWARE.md |
| LF module | 125 kHz coil (the V1 parts task's inductance and Q), a driver from `MOD_IRQ0`, an envelope detector and comparator into `MOD_IRQ1`; a 1-Wire contact (iButton probe) and a 3-pin header on `MOD_CS` with a 4.7 kΩ pull-up to 3V3; 24C02 at 0x50 programmed with catalogue entry 35 (id 0x0C01, caps 0x318) | ADR-0034, ADR-0035, HARDWARE.md §6 |
| Firmware | production image, the main SHA under test: `________` | — |
| Own tags | an EM4100/EM4102 card or fob we own (its printed number, if any, written here as "own tag A"); a HID Prox 26-bit card we own ("own card B") | — |
| Own 1-Wire devices | a DS18B20 we own (TO-92 or probe), a DS1990A iButton we own | — |
| Instruments | oscilloscope (≥ 50 MHz) with a probe on the coil and on `MOD_IRQ1`; logic analyser with ≥ 4 channels at ≥ 10 MS/s; reference thermometer (±0.2 °C); USB power meter; a microSD we own | — |

## Checks

Checks 1–8 come first, in order: a failing one stops the rest.

| # | Check | How | Pass criterion | Result | Evidence |
| --- | --- | --- | --- | --- | --- |
| 1 | Module descriptor and claim | Boot with the module in slot 0 | `module: slot 0 LF 125k 1-Wire id=0x0c01 rev=1 caps=0x00000318`, `module: slot 0 claimed by lf`, `lf: module ready slot 0 1-wire idle`, `module: caps` with bits 8 and 9 set; the RFID/1-Wire row is enabled | | |
| 2 | Boot heap with the module | Cold boot, serial log | `diag: mem boot` int and int_min ≥ 200 000; record all six figures | | |
| 3 | No field at idle | Scope on the coil with the app closed and open but idle | No carrier at any time outside a read; record the noise | | |
| 4 | Carrier during a read | Scope on the coil during "Read tag" | A 125 kHz ±1 % carrier for the read's duration only (≤ 3 s, or until the tag is read); record the frequency, the amplitude and the rise and fall times | | |
| 5 | Envelope into RMT | Scope on `MOD_IRQ1` with own tag A on the coil | Clean edges at RF/64 (256/512 µs halves); record the jitter and any glitches under 3 µs (the RMT filter) | | |
| 6 | Comparator threshold | Own tag A moved away until reads fail | Record the distance and the envelope amplitude where reads stop; there must be no false edge with no tag in the field (check 3) | | |
| 7 | 1-Wire idle level and pull-up | Multimeter and scope on `MOD_CS` | The line idles at 3.3 V; the rise time with the bus's capacitance meets the standard-speed slots (record it) | | |
| 8 | 1-Wire slot timing | Logic analyser on `MOD_CS` through a scan | Reset low 480–640 µs; presence sampled 60–75 µs after release; write-1 low 1–15 µs; write-0 low 60–120 µs; read sampled ≤ 15 µs; record each and the worst case under Wi-Fi/BLE off and on | | |
| 9 | Nothing is written | Logic analyser on `MOD_CS` and scope on the coil through a whole session: read, scan, save | Only the command bytes 0x33, 0xF0, 0x55, 0xCC, 0x44, 0xBE appear on the bus; the field is never modulated by the reader (a steady carrier); own tag A reads the same afterwards | | |
| 10 | EM4100 read | Own tag A, 10 reads at the best distance | 10 of 10 read with the same ID (record the rate and frames); the ID agrees with the tag's printed number where there is one | | |
| 11 | EM4100 read range | Own tag A at 0, 1, 2, 3, 5 cm | Record the success rate at each distance | | |
| 12 | HID Prox read | Own card B, 10 reads | 10 of 10 read; H10301 facility and card agree with the card's printed values; record frames. This confirms the FSK2a mapping and the 44-bit layout (AKN-1102) | | |
| 13 | HID read range | Own card B at 0, 1, 2, 3, 5 cm | Record the success rate | | |
| 14 | No tag | 10 reads with nothing near | 10 of 10 report "No tag" in 3 s; no false ID | | |
| 15 | Two tags in the field | Own tags A and B together | A clean failure or one of them, never a mixed ID; record which | | |
| 16 | 1-Wire search | Own DS18B20 and DS1990A on the bus | Both found, CRCs valid, family names right; 10 of 10 scans | | |
| 17 | DS18B20 temperature | Own DS18B20 beside the reference at room temperature, in ice water, in warm water | Within ±0.5 °C of the reference at each (the datasheet's accuracy); record all three | | |
| 18 | iButton contact | Own DS1990A touched to the probe 20 times | 20 of 20 found; a bounce never yields a wrong code (the CRC catches it) | | |
| 19 | Line held low or open | Short `MOD_CS` to GND through 100 Ω; then remove the pull-up | Held low: `1-wire held low`, ONEWIRE not confirmed, the scan refused; no pull-up: an empty scan, no false device | | |
| 20 | Hot-plug | Pull and re-insert the module, with the app closed and during a read | `lf: module lost` / `ready`; a read in progress ends with the carrier off and the change applied after it; no reset | | |
| 21 | Save on a real card | Read + scan + Save, then the file on a PC | docs/lf-format.md v1, `-- end --`, size and FNV-1a equal the log line; the file is not committed anywhere | | |
| 22 | No identifier on the console | The serial log of checks 10–21 | No tag ID, facility/card or ROM code in the log | | |
| 23 | Coexistence | Reads and scans with the Wi-Fi/BLE app's radios having run, and with the display redrawing | No change in checks 10, 12 and 16's success rates; record any | | |
| 24 | Current draw | USB power meter: idle, reading (carrier on), scanning | Record the three figures; the carrier's current within the module's 300 mA budget | | |
| 25 | Heap and stacks on silicon | A 10-minute session, then the diagnostics | int and int_min ≥ 200 000 throughout; the app worker's stack peak recorded (AKN-0606 method) | | |

## Pass rules

* A check is done only with our own tags and devices.
* Any of these stops the bring-up and is a defect, not a result to record and move past:
  * a byte other than the six read and convert commands on the 1-Wire bus;
  * a modulated field from the reader;
  * a carrier outside a read;
  * an ID or ROM code on the console.
* Results also go into `docs/measurements.md` → "Hardware (gated, V1 prototype)", RFID/1-Wire
  rows. Every FAIL becomes a task in TASKS.md before V1 closes.
