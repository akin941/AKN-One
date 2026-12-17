> **ARCHIVED (legacy V0 bring-up, read-only programme). Superseded by [docs/V1_PLAN.md](../../V1_PLAN.md) and [Baslangıc.md](../../../Baslangıc.md). Not a current requirement.**

# V1 bring-up — Wi-Fi/BLE analysis (deferred V2 radio gates)

These are the physical half of ROADMAP "V2 — Wi-Fi / BLE analysis" exit 5, carried to the V1
prototype by ADR-0031 §7 and listed as ROADMAP V1 exit 14. **Nothing here has been done.**

The V2 Wi-Fi/BLE software/emulator checks are **HOST_VERIFIED / EMU_VERIFIED**; physical checks remain **HIL_OPEN**. The evidence for that is
host vectors for the 802.11 and BLE advertising dissectors, the survey, the capture record and
the survey file; the production image built with both radio stacks linked and booting in
esp-emu with ≥ 200 000 B of internal RAM; and the whole app path (open, scan, lists, detail,
save to card, stop, a radio that does not come up) on the radio test image, whose Wi-Fi and
BLE transports are fakes (ADR-0032, ADR-0033; docs/VALIDATION.md §3.11). esp-emu 0.44.0 runs
no 802.11 RF and not the BLE controller, so **no figure from the radio test image is evidence
for the real radio stacks**, and none of the checks below is covered by it. A row is PASS only
with the measurement or observation written in it.

**Scope (docs/SECURITY_SCOPE.md §2, §3).** This is a receive-only procedure on our own
equipment. The access points and BLE advertisers that the checks name are ours: a travel router
or a phone hotspot we own, an nRF52 or ESP32 board we own advertising a known name. Third-party
networks and devices that are on the air anyway are counted, never identified in this document
or in any file committed to the repository: a survey file of a real place is a private file on
our own card, and only its counts and the checks' figures go into the result columns. Nothing
is transmitted by the device in any check (check 7 proves it); no check is passed by
associating, connecting, pairing, deauthenticating or sending anything.

## Setup

| Item | Value | Source |
| --- | --- | --- |
| Board | ESP32-S3-DevKitC-1 N16R8 (16 MB flash, 8 MB octal PSRAM), the V1 prototype when it exists | HARDWARE.md |
| Firmware | production image, the main SHA under test: `________` | — |
| Card | a microSD we own, FAT32, the V0.2 card checks passed first (`docs/archive/legacy-bringup/v1-core.md`) | — |
| Own access point | a 2.4 GHz AP we own on a fixed channel (1, 6 or 11), its BSSID and beacon interval written here only as "own AP" plus channel: `________` | — |
| Own BLE advertiser | a board we own advertising a known local name at a known interval (100 ms), public or random address: `________` | — |
| Instruments | a second Wi-Fi adapter in monitor mode on a PC we own (Wireshark), or an SDR covering 2.4 GHz; a BLE sniffer or a phone scanner app; USB power meter or current probe; a shielded box or a quiet room for the noise floor | — |

## What the software cannot show

* **The real stacks' memory.** `esp_wifi_init`, the PHY calibration and the BLE controller
  take internal RAM at start that the fake transports never take. The production boot figure
  (211 364 B, `diag: mem boot`) is measured; the figures at `wifi-start`, during the scan and
  after `wifi-save` with real radios are not.
* **PSRAM task stacks under flash writes.** The `akn_wifi` and `akn_ble` stacks and state
  live in PSRAM (ADR-0031 §4); the audit says those tasks never start a flash operation. Only
  silicon shows a settings save, an NVS write and a card write while both radios scan.
* **Promiscuous receive and channel hopping on real air**: the RX callback rate, the queue
  under a busy channel, frames lost, the hop dwell.
* **Passive BLE discovery on the real controller**: no scan request is ever sent; duplicates
  arrive as the survey needs.
* **Coexistence** of Wi-Fi and BLE on one antenna, RSSI calibration, power and timing.

## Checks

Checks 1-8 come first, in order: a failing one stops the rest.

| # | Check | How | Pass criterion | Result | Evidence |
| --- | --- | --- | --- | --- | --- |
| 1 | Boot heap with both stacks linked | Cold boot, serial log | `diag: mem boot` int ≥ 200 000 and int_min ≥ 200 000; PSRAM found (8 MB); record all six figures against the emulator's 211 364 / 211 292 | | |
| 2 | Wi-Fi comes up | Open the Wi-Fi/BLE app | `wifi: scan` state, no `wifi: radio did not come up`; `diag: mem wifi-open`, `wifi-start` recorded; int and int_min ≥ 200 000 at both | | |
| 3 | BLE comes up | Same session | No `ble: controller did not come up`; the device count rises within 5 s with our advertiser on; no task watchdog | | |
| 4 | Internal heap during simultaneous scanning | Both radios scanning for 10 min in a place with ≥ 10 APs; diagnostics every 10 s | Every `diag: mem` point and every akn_diag line: int ≥ 200 000 and the all-time int_min ≥ 200 000. Record the lowest. Below 200 000 is FAIL, not a reason to lower the floor | | |
| 5 | Stop returns the memory | Leave the app after check 4; reopen and leave 10 times | `diag: mem wifi-stop` the same within 512 B on every cycle (the emulator's spread is 0); the heap returns to its pre-open value within 1 kB | | |
| 6 | PSRAM stacks under flash writes | Both radios scanning; change and save a setting 20 times (NVS); save the survey to the card 10 times | No crash, no `Cache disabled but cached memory region accessed`, no watchdog; every save logs `read back match` | | |
| 7 | Receive never transmits | Monitor-mode adapter or SDR next to the device through a whole session: open, scan 5 min, lists, detail, save, leave | No frame from the device's MAC (no probe request, no association, no data, no deauthentication) and no BLE scan request or advertisement from its address; record the capture's duration and the zero count | | |
| 8 | Radio failure is in-app state | Open with the Wi-Fi radio forced to fail (no RF calibration data, or the PHY init failing on a damaged board, if we have one); otherwise N/A | `wifi: radio did not come up`, the other radio still scanning, no reboot. If it cannot be provoked, N/A and say why | | |
| 9 | Own AP found on its channel | Own AP on, 1 m | The AP list holds it; its detail shows its channel and a beacon (`t=0/8`); the sequence number advances between two detail views | | |
| 10 | Channel hop covers 1-13 | A survey of 2 min, then the saved file on a PC | `chan=` lines for every channel on which the monitor-mode adapter saw a frame in the same 2 min; record the channels missed | | |
| 11 | Frame counts against a reference | Monitor-mode adapter fixed on the own AP's channel; the device scanning | The device's frame count for that channel is within the ratio its dwell time predicts (dwell × channels); record both counts and the ratio | | |
| 12 | RSSI against distance (own AP) | Own AP at 0.5, 1, 2, 4 and 8 m | The detail's RSSI falls as the distance grows, monotonically within ±3 dB; record every distance next to the monitor adapter's RSSI | | |
| 13 | Busy air | A place with ≥ 30 APs, or a traffic generator of our own on the own AP | No `drops=` other than 0 on akn_diag lines; the 32-AP table stops at 32 without a fault; the capture ring reports `held < pushed` once full | | |
| 14 | Own BLE advertiser found | Own advertiser at 1 m | The device list holds it; its detail shows its address type and its name (non-printable bytes as `.`) | | |
| 15 | Passive discovery | BLE sniffer through check 14 | No SCAN_REQ from the device's address; record the sniffer's duration | | |
| 16 | BLE RSSI against distance | Own advertiser at 0.5, 1, 2, 4 and 8 m | RSSI falls with distance, monotonically within ±3 dB; record every distance | | |
| 17 | Many advertisers | A place with ≥ 40 advertisers | The 32-device table stops at 32 without a fault; reports keep counting | | |
| 18 | Coexistence | Both radios scanning, own AP and own advertiser at 1 m, 10 min | Both keep counting (no radio starved for more than 5 s; record the longest gap in each); no coexistence error in the log | | |
| 19 | Survey file on a real card | Save after check 18; open the file on a PC | The format of docs/wifi-format.md v1, `-- end --` present, the size and FNV-1a hash on the PC equal the `wifi: capture saved` line, no line over 79 bytes; the file is not committed anywhere | | |
| 20 | Card pulled during a save | Pull the card while `wifi: capture start` is logged | `capture failed` or a refusal, no partial `wifi_NNNN.txt` on the card afterwards (atomic write), no crash; the next save after the card returns works | | |
| 21 | No identifier on the console | The serial log of checks 9-20 | No BSSID, address or advertised name in the log (only `AP n` / `Device n` labels, counts and header numbers) | | |
| 22 | Console and UI while scanning | Panel redraw rate and key latency with both radios scanning | Within the V1 frame-rate and key-to-pixel targets of docs/measurements.md; no input lost | | |
| 23 | Stack peaks on silicon | After check 18, the fill-pattern dump (AKN-0606 method) | `akn_wifi`, `akn_ble`, `app_worker`, `akn_storage` peaks recorded against their sizes; none within 256 B of its end | | |
| 24 | Current draw | USB power meter: idle at the launcher, Wi-Fi only, BLE only, both | Record the four figures; the V2 power work starts from them | | |
| 25 | Antenna and enclosure | Check 12 repeated with the board in its enclosure | Record the RSSI change at 1 m and 4 m | | |

## Pass rules

* A check is done only with our own AP and advertiser as the identified subjects; anything
  else on the air is a count.
* Any frame or advertisement sent by the device (check 7 or 15), any internal heap figure below
  200 000 (checks 1-6), or a crash under flash writes (check 6) stops the bring-up and is a
  defect, not a result to record and move past. The floor is not lowered and no watchdog is
  disabled to make a check pass.
* Results also go into `docs/measurements.md` → "Hardware (gated, V1 prototype)", Wi-Fi/BLE
  rows, and every FAIL is a task in TASKS.md before V1 closes.
