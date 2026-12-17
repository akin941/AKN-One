> **ARCHIVED (legacy V0 bring-up, read-only programme). Superseded by [docs/V1_PLAN.md](../../V1_PLAN.md) and [Baslangıc.md](../../../Baslangıc.md). Not a current requirement.**

# V1 bring-up — USB-HID (deferred V2 USB-HID gates)

These checks are the physical half of the exit criteria in ROADMAP "V2 — USB-HID on our own,
consenting machines". ADR-0036 §7 carries them to the V1 prototype, and ROADMAP lists them as V1
exit 16. **Nothing here has been done.**

## What the family's completion rests on

The software/emulator checks are **HOST_VERIFIED / EMU_VERIFIED**; physical checks remain **HIL_OPEN**. The evidence:
* host vectors for the key map, the parser, the policy and the runner, each against an independent
  Python reference;
* the session's every transition and ending, host-tested;
* the production image built with esp_tinyusb and the HID path linked, booting with ≥ 200 000 B
  of internal RAM;
* the whole path on the USB test image, whose host is a fake (ADR-0037; docs/VALIDATION.md §3.13);
* `scripts/check_hid_policy.py` holding over the tree.

esp-emu has no USB OTG device. None of the checks below is covered by that evidence. A row is PASS
only with the measurement or observation written in it.

## Scope (docs/SECURITY_SCOPE.md §2, §4.8)

* **Our own machines only.** Every computer used below is **ours**, and we consent to it being
  typed into. Each one gets a text editor open and focused, and nothing else on screen that a
  stray key could act on.
* **Our own scripts.** The scripts are our own (the USB test image's seed scripts are a good
  start: harmless text). They type nothing sensitive.

## Setup

| Item | Value | Source |
| --- | --- | --- |
| Board | ESP32-S3-DevKitC-1 N16R8, the V1 prototype when it exists; its "USB" connector (GPIO 19/20) to the host, its "UART" connector to the console | HARDWARE.md, ADR-0036 §1 |
| Firmware | production image, the main SHA under test: `________` | — |
| Hosts (ours) | a Linux machine, a macOS machine, a Windows machine, each with a text editor | — |
| Scripts (ours) | `/akn/scripts/hello.txt` and `long.txt` (from `test/emu/usb_image/seed`), plus one with `KEY CTRL+A` and `DELAY` | docs/hid-format.md |
| Instruments | a USB protocol analyser or the host's own tools (`lsusb -v` / `usbhid-dump` on Linux, System Information on macOS, Device Manager on Windows); a USB power meter; a stopwatch or a camera at 240 fps for latency; a microSD we own | — |

## Checks

Checks 1–6 come first, in order: a failing one stops the rest.

| # | Check | How | Pass criterion | Result | Evidence |
| --- | --- | --- | --- | --- | --- |
| 1 | Nothing at boot | Boot with the "USB" connector in a host | The host sees **no** device from the native port at boot; the console shows no `hid:` line | | |
| 2 | Nothing on a plug | Plug and unplug the "USB" connector with the app closed and open but not armed | No device appears; no key reaches the editor | | |
| 3 | Arming types nothing | Arm with hello.txt loaded, wait 30 s, disarm | The host enumerates a keyboard while armed and loses it after; the editor stays empty; log: `hid: armed`, `hid: host mounted`, `hid: disarmed` | | |
| 4 | Descriptors | The host's tools while armed | One device, one interface: HID, boot keyboard (subclass 1, protocol 1); VID 0x303A, PID 0x4004; manufacturer and product "AKN ONE"; **no** serial number string; no storage, serial, mouse or vendor interface | | |
| 5 | Console and flashing | While armed, watch the UART console and reflash over the "UART" connector after | The console is unaffected; flashing works; the native port's JTAG is gone while armed (expected, ADR-0036 §1) | | |
| 6 | Boot heap | Cold boot, serial log | `diag: mem boot` int and int_min ≥ 200 000; record all six figures | | |
| 7 | A run on Linux | hello.txt, confirmed | The editor holds exactly the script's text and a newline; `hid: run done keys=25`; record `ms` | | |
| 8 | A run on macOS | As 7 | As 7; note any layout prompt (keyboard setup assistant) and its effect | | |
| 9 | A run on Windows | As 7 | As 7 | | |
| 10 | Typing accuracy | long.txt (433 keys) on each host, 3 times | Identical text every time, no dropped or doubled key; if not, record the period that works (ADR-0036 revisit: "10 ms too fast") | | |
| 11 | Combinations | The CTRL+A/DELAY script | The editor selects all; the delay's length within 20 ms | | |
| 12 | Abort latency | Abort long.txt mid-run with a key, filmed | The last character appears within 20 ms of the key; no key left held (the next real keystroke on the host is normal) | | |
| 13 | Unplug mid-run | Pull the cable mid-run | `hid: run aborted ... (unplug)`; plugged back, the host sees no device (disarmed) and no held key | | |
| 14 | Suspend mid-run | Put the host to sleep mid-run | `(suspend)`; on wake, no held key, nothing typed | | |
| 15 | The app stopping | Long-BACK mid-run | The run aborts, keys released, the keyboard gone from the host | | |
| 16 | Refusals | Each refused seed script | Refused before arming with its reason; the keyboard never arms | | |
| 17 | One run per confirmation | After a run, arm again and press Run without confirming | Nothing types without a new confirmation | | |
| 18 | Visible while typing | Watch the screen and the status LED during a run | The "Typing" screen and a steady LED for the whole run, the heartbeat after | | |
| 19 | No text on the console | The serial log of checks 7–17 | No script text and no script name on the console | | |
| 20 | Record on a real card | Save after a run, then the file on a PC | docs/hid-format.md v1; size and FNV-1a equal the log line; no script text in it | | |
| 21 | Armed memory and stacks | Arm, run long.txt, then the diagnostics | int ≥ 200 000 while armed and running; the TinyUSB task's stack peak and the app worker's recorded (AKN-0606 method) | | |
| 22 | Current | USB power meter: idle, armed, typing | Record the three figures | | |

## Pass rules

* A check is done only on our own machines, with our own scripts.
* Any of the following stops the bring-up. It is a defect, not a result to record and move past:
  * a device or a keystroke at boot, on a plug, or on arming;
  * a second interface, another VID, or a serial number;
  * a key left held after any end;
  * script text on the console.
* Results also go into `docs/measurements.md` → "Hardware (gated, V1 prototype)", USB-HID rows.
  Every FAIL becomes a task in TASKS.md before V1 closes.
