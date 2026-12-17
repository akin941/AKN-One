> **ARCHIVED (legacy V0 bring-up, read-only programme). Superseded by [docs/V1_PLAN.md](../../V1_PLAN.md) and [Baslangıc.md](../../../Baslangıc.md). Not a current requirement.**

# V1 bring-up — USB firmware update (deferred V2 firmware-update gates)

These checks are the physical half of exit 5 in ROADMAP "V2 — USB firmware update". ADR-0040 §5
carries them to the V1 prototype, and ROADMAP lists them as V1 exit 18. **Nothing here has been
done.**

## What the milestone's completion rests on

The milestone software/emulator checks are **HOST_VERIFIED / EMU_VERIFIED**; physical checks remain **HIL_OPEN**. The evidence:
* `akn_fwupdate`'s pure core, host-tested over every transition and every refusal, older version
  included (`test_fw_image`, `test_fw_sha256`, `test_fw_update`, `test_fw_apply`);
* the production image built on the dual-OTA layout, booting with ≥ 200 000 B of internal RAM, with
  `scripts/check.sh` holding the OTA adapter and the USB policy;
* the whole path on the fwupdate test image, whose host is a fake (ADR-0044):
  * `v15-fw-apply`;
  * `v15-fw-refused`;
  * the soak `soak/v15-soak`, which applies three times, alternating slots.

esp-emu has no USB OTG device. Its flash timing is not real flash, and it cannot lose power in the
middle of a write. None of the checks below is covered by that evidence. A row is PASS only with the
measurement or observation written in it.

## Scope (docs/SECURITY_SCOPE.md)

* **Our own device and our own images.** Only images built from this repository at a known SHA are
  staged. Every computer used is ours.
* **Recovery first.** Before check 1, confirm that a wired `idf.py flash` over the "UART" connector
  works. A wired flash writes `ota_data_initial.bin`, which boots `ota_0` again. It is the way back
  from any state below.

## Setup

| Item | Value | Source |
| --- | --- | --- |
| Board | ESP32-S3-DevKitC-1 N16R8, the V1 prototype when it exists. Its "USB" connector (GPIO 19/20) goes to the host, its "UART" connector to the console | HARDWARE.md, ADR-0036 §1 |
| Firmware A | production image, the main SHA under test: `________` (flashed wired) | — |
| Firmware B | the same tree with a visible change, e.g. another `git describe`: `________` (`build/akn-one.bin`) | — |
| Bad images | B with its last byte changed; another ESP-IDF project's `.bin`; a file larger than 4 MB; for check 14 only, a pair built with secure versions 1 and 0 | — |
| Hosts | our own Linux, macOS and Windows machines | — |
| Instruments | the host's own tools (`lsblk`/`dmesg` on Linux, Disk Utility on macOS, Disk Management on Windows); a USB power meter; a stopwatch; a switchable supply or a USB cable we can pull for the power-loss checks | — |

## Checks

| # | Check | How | Pass criterion | Result | Evidence |
| --- | --- | --- | --- | --- | --- |
| 1 | Nothing at boot | Boot with the "USB" connector in a host | No device from the native port; `fwupdate: boot slot=ota_0 state=normal` | | |
| 2 | Nothing unarmed | Open Update firmware without arming; plug and unplug | No device appears | | |
| 3 | Enumeration | Arm; on each host | One removable disk, its label and size as `fwstage` (4 MB); no other interface | | |
| 4 | Disarm | Leave the app while armed; arm and use Disarm | The disk goes away cleanly (no host "not ejected" warning after an eject) | | |
| 5 | The copy | Copy Firmware B as `firmware.bin`, eject, Check | Verified, with B's project, version, size and the SHA-256 the host computes (`shasum -a 256`) | | |
| 6 | Copy time | Time check 5's copy on each host | Record the seconds and the size | | |
| 7 | Check time | Time Check from the press to "Verified" | Record; the progress screen moves | | |
| 8 | Refusals | Stage each bad image (SHA-256 changed, other project, > 4 MB) and Check | Each refused with its reason; nothing applied; still running A | | |
| 9 | Decline | Verified B, Apply, Cancel | Nothing written (`fwupdate:` shows no `applying`); still A after a reboot | | |
| 10 | Apply time | Apply B; time from the confirmation to "Installed" | Record; "Keep the power on" shown throughout | | |
| 11 | First boot of B | Restart now | B runs from `ota_1`, pending, then `self-confirmed`; the app shows CONFIRMED | | |
| 12 | Power loss while applying | Apply A over B (or B again) and cut the power half-way through; power up | The device boots the slot it ran before, unchanged; no half image runs; Check and Apply work again | | |
| 13 | Rollback | A deliberately broken B: one that never reaches the self-confirm (e.g. it panics before the UI). Apply and restart | The bootloader returns to the previous slot; the app tells the rollback story | | |
| 14 | Older version | Decide with the owner first. It needs a running image with a secure version above 0, and confirming that image burns the anti-rollback eFuse, which cannot be undone. Use only a board set aside for it; then stage an image with the lower version | Refused as older; nothing written | | |
| 15 | Armed memory | Arm, Check, Apply, then the diagnostics | `diag: mem fw-*` int and int_min ≥ 200 000 throughout | | |
| 16 | Current | USB power meter: idle, armed, during the apply | Record the three figures | | |

## Pass rules

* Any of these stops the bring-up. It is a defect, not a result to record and move past:
  * a device on the native port that the owner did not arm (checks 1, 2);
  * an OTA write before a confirmation (checks 8, 9);
  * a device that does not boot after a power loss or a failed image (checks 12, 13).
* Check 14 burns an eFuse. It is never run on the only board.
* Results also go into `docs/measurements.md` → "Hardware (gated, V1 prototype)", firmware-update
  rows. Every FAIL becomes a task in TASKS.md before V1 closes.
