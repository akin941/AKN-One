> **ARCHIVED (legacy V0 bring-up, read-only programme). Superseded by [docs/V1_PLAN.md](../../V1_PLAN.md) and [Baslangıc.md](../../../Baslangıc.md). Not a current requirement.**

# V1 bring-up — power management, part 1 (deferred V2 power gates)

These checks are the physical half of the exit criteria in ROADMAP "V2 — power management, part 1".
ADR-0038 carries them to the V1 prototype, and ROADMAP lists them as V1 exit 17. **Nothing here
has been done.**

## What part 1's completion rests on

Part 1 software/emulator checks are **HOST_VERIFIED / EMU_VERIFIED**; physical checks remain **HIL_OPEN**. The evidence:
* the idle policy, host-tested to the millisecond;
* the production image dimming, turning off and waking, with the waking key consumed on a dark
  screen;
* the "Screen off" setting;
* the hold while a worker runs, on the USB image and in the soak `soak/v13-soak`.

esp-emu draws the panel but has no backlight current, no human eye and no wall clock. None of the
checks below is covered by that evidence. Automatic light sleep was evaluated and left off
(ADR-0038 addendum), so there is no sleep current to measure in part 1. A row is PASS only with the
measurement or observation written in it.

## Setup

| Item | Value | Source |
| --- | --- | --- |
| Board | ESP32-S3-DevKitC-1 N16R8 with the ILI9341 panel, the V1 prototype when it exists | HARDWARE.md |
| Firmware | production image, the main SHA under test: `________` | — |
| Instruments | a USB power meter (or a shunt and a scope) on the board's supply, a second meter on the backlight's supply where it is separate; a stopwatch or a camera at 240 fps; a light meter or a phone camera at fixed exposure | — |
| Our own | a microSD we own (for the hold during a save); our own HID host (for the hold during a run) | — |

## Checks

| # | Check | How | Pass criterion | Result | Evidence |
| --- | --- | --- | --- | --- | --- |
| 1 | Boot heap | Cold boot, serial log | `diag: mem boot` int and int_min ≥ 200 000; `power: screen off after 2 min` | | |
| 2 | Dim on time | Idle at the launcher with a stopwatch | `power: dim` and a visibly dimmer panel at 60 s ± 1 s | | |
| 3 | Off on time | Keep idling | `power: off` and a dark backlight at 120 s ± 1 s | | |
| 4 | Backlight current | Current at 100 %, at the dim level (20 %) and off | Record the three; off is the board without the backlight's 60–100 mA (HARDWARE §3.1) | | |
| 5 | The waking key, dark | On the dark screen press OK on a row that would open an app | The screen lights; nothing opens (`power: wake (key consumed)`); the next OK opens it | | |
| 6 | The waking key, dim | On the dimmed screen press DOWN | The screen brightens and the selection moves at once | | |
| 7 | No action on a dark screen, held key | Hold a key down on the dark screen past 500 ms | Nothing repeats, no LONG action; the key's release ends the swallow | | |
| 8 | Dark screen over a dialog | Open a confirmation (a save), let the screen go dark, press OK | The screen lights; the dialog is still open; nothing is confirmed | | |
| 9 | Wake latency | Film the key and the panel | The panel lights within 100 ms of the press | | |
| 10 | Hold during a HID run | Run our own slow.txt (70 s) with no key | The screen never dims during the run; `power: release` after | | |
| 11 | Hold during a save and a scan | A storage write test; a Wi-Fi scan with an idle near the dim time | No dim while the worker runs | | |
| 12 | Settings | Screen off: 1 min, 5 min, 10 min, Off; reboot after each | Each timing holds and persists across the reboot; Off never dims | | |
| 13 | Brightness while dimmed | Change Brightness to 10 % and wait for the dim | The dimmed level never exceeds the setting | | |
| 14 | Idle current over an hour | The device left at the launcher for 60 min with the default setting | Record the average current: off-state most of the hour | | |

## Pass rules

* Either of these stops the bring-up. It is a defect, not a result to record and move past:
  * a key acting on a dark screen (checks 5, 7, 8);
  * the screen going dark during visible work (checks 10, 11).
* Results also go into `docs/measurements.md` → "Hardware (gated, V1 prototype)", power rows.
  Every FAIL becomes a task in TASKS.md before V1 closes.
