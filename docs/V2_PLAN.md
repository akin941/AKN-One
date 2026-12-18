# V2 PLAN — Second Radio with Existing Hardware

V2 begins **without any purchase**. It uses only what is already in the owner's inventory
([HARDWARE.md](../HARDWARE.md) §1): the ESP32-S3-DevKitC-1 main board, two spare **ESP32-C3
Super Mini** boards, the HW-131 USB power board and the CP2102 USB-UART adapter (plus the
spare RC522 and IR parts if a later phase puts them on a C3). Anything that needs a purchase
is listed separately and is **not** part of the existing-hardware V2 scope.

AKN-0029 delivered the plan, the pure protocol
([node-protocol.md](node-protocol.md), `components/akn_node_proto`), the separate ESP32-C3
node firmware (`node/`, ESP-IDF target `esp32c3`), `scripts/build_node.sh` and the node radio
policy (`scripts/check_node_policy.py`). AKN-0030 now delivers the AKN main-side Node Link
port (`components/akn_node_link`) and the **Node** app (`apps/app_node`, `Node: Link`) —
host-verified and emulator-verified. AKN-0031 delivers the **BLE second radio** on the C3
(protocol **version 2**: `BLE_SCAN_REQ/RESULT`, `BLE_ADV_START/STOP`; NimBLE observer +
broadcaster only; passive scan, non-connectable adv spam; single-radio Wi-Fi↔BLE busy rule)
and the **BLE scan / BLE adv spam** tools in `Node: Link` — host/UI/narrow verified, node
build verified; real two-board + phone BLE behavior remains HIL-39.

---

## 1. What the existing inventory makes possible

| Hardware | V2 role | Honest notes |
| --- | --- | --- |
| ESP32-S3-DevKitC-1 (main, N16R8) | Existing AKN firmware; runs the Wi-Fi AP/STA radio as today | One Wi-Fi radio: an AP (evil twin) and the node link share it |
| ESP32-C3 Super Mini #1 | **ESP-NOW helper node** — second 2.4 GHz Wi-Fi radio: active scan, bounded deauth, beacon flood while the S3 keeps its own role | 4 MB flash, no PSRAM, one Wi-Fi radio; shares 2.4 GHz PHY/channel with ESP-NOW (see limits) |
| ESP32-C3 Super Mini #2 | Spare: second node, BLE helper later, or bench replacement | Same board; not flashed by AKN-0029 |
| HW-131 USB power board | 5 V USB power distribution for bench setups | **Power only** — not a battery, not storage. Boards stay USB powered; common GND. C3 Super Mini is 3.3 V logic, powered from 5 V (USB-C / 5 V pad) or 3.3 V pad — never feed 5 V to a 3.3 V pin |
| CP2102 USB-UART adapter | Flash and serial log the node (3.3 V TTL) | **3.3 V TTL only**; C3 Super Mini also exposes native USB-C serial/JTAG. Use one at a time |
| Spare RC522 (SPI) | Optional V2.4: NFC read on a C3 node (AKN-0036) | **Read-only identification** (UID/ATQA/SAK/type); **no card emulation** (RC522 cannot emulate). Wired to free C3 pins per HARDWARE §4.1; 3.3 V only |
| IR receiver + IR LED / BC337-40 | Optional V2.4: IR capture/transmit on a C3 node (AKN-0036) | 38 kHz receiver + LED driver as in V1; captures NEC/NECX/RC5/RC6/SIRC12/15/20 (or RAW count), sends 1–3 repeats; range/calibration not guaranteed |

### How the two radios work together

The S3 and a C3 node talk over **ESP-NOW** (connectionless 802.11 vendor frames). ESP-NOW is
not a separate radio: it rides the node's Wi-Fi channel. The v1 node therefore:

1. boots on a **control channel** (channel 1) with an **unassociated `WIFI_MODE_STA`** radio
   started and **no transmission until a valid command arrives** (the `esp_wifi_80211_tx`
   precondition, ADR-0069, the same as the AKN raw-L2 port);
2. receives a command on the control channel over ESP-NOW;
3. for SCAN/DEAUTH/BEACON, **saves the control channel, tunes to the request channel, runs the
   bounded operation, and restores the control channel** before/while reporting back;
4. replies (PONG/STATUS/SCAN_RESULT/DEAUTH_DONE/ACK) on the control channel.

That gives the S3 a **second radio on another channel**: while the S3 runs an evil-twin AP on
channel X, the C3 can deauth on channel Y, trigger the evil-twin association/PMKID flow on X
via a requested deauth, or scan a channel list and report APs back in chunks. The main-side
port that drives this is AKN-0030; the **Node** app and its radio-policy allowlist
(`esp_now_*`) belong to that task, not to AKN-0029.

```
        ESP-NOW (control channel, plain)                 operation channel (saved/restored)
 ESP32-S3 main  <-------------------------------->  ESP32-C3 node  --- esp_wifi_80211_tx / scan --->  air
 (evil twin AP,                                     (unassociated STA,
  future Node app)                                   node_radio.c)
```

### What V2 can do without buying anything

- **Second 802.11 radio over ESP-NOW**: remote active scan (AP list in chunks), bounded deauth
  (unicast or broadcast, 100–3000 ms, 20–500 ms interval), bounded beacon flood (up to 4 SSIDs
  cycling, 20–1000 ms interval, auto-stop at 60 s).
- **Simultaneous operations** across the two boards: the S3 keeps its AP/STA role while a C3
  node performs deauth or PMKID-trigger actions on the same or another channel (the phone/
  client sees both; see limits for PMF).
- **BLE second radio** on a C3 (ESP32-C3 has BLE 5.0): delivered in AKN-0031 (ADR-0078).
  NimBLE is enabled in `node/sdkconfig.defaults` with **observer + broadcaster only**
  (central/peripheral off); the host starts lazily on the first BLE command (nothing at boot).
  Passive scan 1–5 s (≤24 devices, raw AD back in chunks, parsed on the S3 by `ble_adv`);
  non-connectable/non-discoverable advertising from the existing `adv_build`/`ble_spam_ctrl`
  (modes ADV flood, UUID spam, Name spoof, iBeacon, Eddystone; channels all/37/38/39; interval
  100–1000 ms; duration 5–60 s, node auto-stop at 60 s). The C3's single 2.4 GHz radio is
  shared by Wi-Fi and BLE, so Wi-Fi and BLE commands never run together; the conflicting
  request gets `ERROR(BUSY)`.
- **Optional RC522 / IR** on a C3: delivered in AKN-0036 (protocol v3; read-only NFC
  identification + IR capture/send; wiring and C3 pin budget in HARDWARE §4.1).
- **Bench power and flashing**: HW-131 USB power for two boards; CP2102 (3.3 V) or the board's
  USB-C for flashing/logs.

---

## 2. What needs a purchase (out of V2 existing-hardware scope)

| Item | Why it is not in V2 now | Later phase |
| --- | --- | --- |
| PN532 / PN7160 | Not owned; RC522 cannot emulate cards | Purchase phase / V2+ after ADR + SECURITY_SCOPE review |
| CC1101 Sub-GHz module | Not owned | Purchase phase |
| microSD card (+ HW-203 module) | Card not owned; V1/V2 use internal flash | Purchase phase |
| Battery + charger + fuel gauge | Not owned; boards stay USB powered | V4 portable product |
| SDR / PA / nRF / Ubertooth | Not owned; continuous jamming / 5 GHz / BLE sniffing are out of scope | V3 / separate review |

These items must not gate V2 existing-hardware acceptance, UI availability, or the V2 HIL
checklist.

---

## 3. Phases

| Phase | Task | Content | Status |
| --- | --- | --- | --- |
| V2.0 | **AKN-0029** | V2 plan; pure protocol v1 `components/akn_node_proto` + host tests; separate C3 node firmware `node/` with ESP-NOW transport, radio port and command handler; `scripts/build_node.sh`; `scripts/check_node_policy.py` + unit tests + check.sh (30→31); docs, ADR-0076; HIL-39 written | delivered (AKN-0029) |
| V2.1 | **AKN-0030** | AKN main-side **Node Link** port (`components/akn_node_link`: pure core + the only `esp_now_*` port, radio-policy allowlist + `WIFI_MODE_STA` pin) + **Node** app (`Node: Link`): discovery/ping, status, scan chunk assembly, deauth, beacon start/stop, results; host/UI/emulator tests; ADR-0077 | delivered, HOST_VERIFIED + EMU scenario; HIL-39 not run |
| V2.2 | **AKN-0031** | C3 **BLE second radio** over protocol v2 (NimBLE observer + broadcaster only: passive scan 1–5 s, non-connectable adv spam 100–1000 ms / ≤60 s auto-stop, single-radio Wi-Fi↔BLE `ERROR(BUSY)`), main-side link BLE scan chunk assembly + BLE adv start/stop/auto-stop/busy, Node: Link **BLE scan** (list/detail via `ble_adv`) and **BLE adv spam** (setup/confirm/running/Stop), policy + host/UI/narrow tests, emulator seam + `v2-node-link-ble.toml`; ADR-0078 | delivered, HOST_VERIFIED + node build; emulator scenario written; HIL-39 not run |
| V2.3 | **AKN-0032** | C3 passive PMKID/4-way handshake capture over protocol v2 (busy PMKID_START/STOP, fragmented PMKID_RESULT, PMKID_DONE counters, promiscuous RX only in `node_radio.c`, pure `eapol_core`/`wpa22000` in `node_pmkid.c`, no deauth/trigger TX) + main link chunk assembly/state machine + Node: Link **PMKID capture** (setup/confirm/running/result list/Save `.22000`) + policy/host/UI/narrow/emulator tests; ADR-0079 | delivered, HOST_VERIFIED + node/emu builds; emulator `v2-node-pmkid.toml` PASS; HIL-39 not run |
| V2.4 | **AKN-0036** | C3 optional backup peripherals over protocol **v3** (backward compatible): RC522 read-only NFC (`NFC_REQ/NFC_RESULT`, UID/ATQA/SAK/type chunks, no tag), IR capture (`IR_CAPTURE_REQ/RESULT`, pure NEC/NECX/RC5/RC6/SIRC codecs + bounded raw count) and IR send (`IR_SEND_REQ`, 1–3 repeats, pure tx gate, ACK/ERROR); SPI/GPIO only in `node_nfc.c`, RMT only in `node_ir.c`, lazy init/no boot GPIO; busy with radio commands (`ERROR(BUSY)`); main link states + Node: Link **NFC read / IR capture / IR send** (UID on screen, never logged); policy + host/UI/narrow tests, emulator `v2-node-nfc-ir.toml`; ADR-0084 | delivered, HOST_VERIFIED + node build + radio emulator scenario; HIL-39 not run |
| Purchase phases | separate ADRs | PN532/PN7160, CC1101, microSD, battery, SDR — each with its own ADR, SECURITY_SCOPE review and HIL | out of scope |

---

## 4. Protocol and firmware summary (AKN-0029)

- **Wire protocol**: see [node-protocol.md](node-protocol.md). Frame ≤ 250 octets (ESP-NOW
  limit), magic `AKN2`, big-endian, CRC16-CCITT last. Version 2 is backward compatible:
  Wi-Fi types 1..12 stay wire version 1; BLE types 13..16 (`BLE_SCAN_REQ/RESULT`,
  `BLE_ADV_START/STOP`) carry version 2; decoder accepts 1..2. Strict bounds at every decode;
  unknown types rejected; invalid frames dropped without reply.
- **Pure core**: `components/akn_node_proto/node_proto.c` + `include/node_proto.h`; no ESP-IDF
  headers; layer L1 pure (`scripts/check_layers.py`); shared later by the main-side Node Link
  (AKN-0030). The node firmware also compiles the existing pure `dot11_mgmt.c` unchanged.
- **Node firmware** (`node/`, ESP-IDF target `esp32c3`, NimBLE observer+broadcaster only,
  single app partition):
  - `node_radio.c` — the only `esp_wifi_*` caller: unassociated `WIFI_MODE_STA`, `esp_wifi_start`,
    channel change, `esp_wifi_80211_tx` for deauth/beacon built by the pure `dot11_mgmt`
    builders, active scan on demand (≤ 32 APs, 3 s timeout), TX ok/err counters; never
    connects; no TX at boot.
  - `node_espnow.c` — the only `esp_now_*` caller: init, receive callback → 8-entry queue,
    broadcast peer on the current channel, `esp_now_send` ≤ 250 B.
  - `node_ble.c` — the only NimBLE caller (policy-pinned): lazy host init, passive
    observer scan 1–5 s (`ble_gap_disc`, `passive = 1`, ≤24 devices), non-connectable
    broadcaster adv via the pure `akn_ble_attack` builders/controller (100–1000 ms, ≤60 s
    auto-stop, stop on command); central/peripheral/GATT forbidden.
  - `node_cmd.c` — PING→PONG, STATUS_REQ→STATUS, SCAN_REQ→SCAN_RESULT chunks, DEAUTH_REQ→
    bounded timer loop→DEAUTH_DONE, BEACON_START/STOP→ACK, BLE_SCAN_REQ→BLE_SCAN_RESULT
    chunks, BLE_ADV_START/STOP→ACK, errors→ERROR; busy → `NODE_ERR_BUSY` (including the
    single-radio rule: Wi-Fi commands and BLE commands never run together);
    channel save/restore around Wi-Fi operations.
  - `node_main.c` — NVS, radio on channel 1, ESP-NOW, command state, 5 ms loop (drain queue,
    tick timers). Default node id 1.
  - `scripts/build_node.sh` builds in Docker (`espressif/idf:<.idf-version>`) with
    `idf.py -DIDF_TARGET=esp32c3 build`; output `node/build/akn-node.bin` and `flash_args`.
    `node/CMakeLists.txt` fails the configure step if `IDF_TARGET` is not `esp32c3`.
- **Policy**: `scripts/check_node_policy.py` (wired into `scripts/check.sh` as check 31;
  unit tests `scripts/test_check_node_policy.py`). `check_radio_policy.py` keeps scanning only
  the AKN main firmware (`components/`, `apps/`, `main/`); the node is checked separately.
- **Security (stated plainly)**: ESP-NOW here is **unencrypted and has no session or
  authentication**. Anyone on the control channel who knows the frame format can send
  commands. All operations are bounded and stoppable (deauth ≤ 3 s, beacon auto-stop ≤ 60 s),
  the node never connects to a network and has no IP stack. **Use on an isolated lab channel
  with your own devices only; never operate the node around third-party devices/networks.**
  This is a lab protocol, not a hardened product link; a session/key scheme would be a later
  ADR.

---

## 5. Honest limits and risks

1. **ESP-NOW shares the 2.4 GHz Wi-Fi radio and channel.** A node cannot be on its control
   channel and an operation channel at the same time. While it sends deauth/beacons on the
   request channel, the main device cannot exchange frames with it on another channel; the
   protocol therefore makes each operation self-contained (request in, operation, result out
   after restoring the control channel) and keeps operations short. Deauth has no
   per-operation mid-run cancel from the main side in v1; it ends at `duration_ms` and reports
   `DEAUTH_DONE`. A beacon flood stops on `BEACON_STOP` or after 60 s.
2. **ESP-NOW is plain.** Broadcast peer, no encryption, no replay window, no node
   authentication. A spoofed command on the channel is accepted (node_id check only). Lab
   network/owned devices only. ESP-NOW broadcast has no delivery acknowledgement; a lost
   request/response is retried by the future Node Link (AKN-0030), not by the node.
3. **TX preconditions and PMF.** Raw `esp_wifi_80211_tx` requires the radio started in station
   mode (unassociated `WIFI_MODE_STA` is used, never connected). **PMF (802.11w)** protects
   management frames: deauth frames are ignored by PMF-capable clients/APs and V2 does not
   bypass PMF. PMKID-trigger/evil-twin flows depend on the client attempting association and on
   the AP's key exchange; V2 makes no "always works" claim.
4. **Scan limits.** The node's scan is an active scan in unassociated STA mode, blocking the
   command loop for its duration with a 3 s timeout, returning at most 32 APs in chunks of at
   most 6 records and ≤ 235 payload octets (6 full-32-byte SSIDs do not fit one chunk; the node
   packs greedily, so the main side must accept variable chunk counts). Hidden SSIDs appear
   with `ssid_len = 0`.
5. **Main side now exists (AKN-0030), still lab-only.** The S3 has a single-owner Node Link
   port (`components/akn_node_link/port/node_link_port.c`, unassociated `WIFI_MODE_STA`,
   plain ESP-NOW, nothing at boot) and the **Node: Link** app (discovery, Ping, Status, Scan
   APs, Deauth, Beacon spam). The S3 has one Wi-Fi radio: while the Node app is open the link
   owns it; leaving the app closes the port ("node keeps running; radio released") so another
   S3 app (e.g. evil twin) can run while an already-started node command finishes its own
   bound (deauth duration, beacon 60 s auto-stop). There is still no session/key security;
   HIL-39 has not been run. AKN-0031 adds the C3 BLE second radio on the same single C3
   radio: Wi-Fi and BLE commands are mutually exclusive (`ERROR(BUSY)`), BLE scan is passive
   and BLE adv non-connectable with a 60 s auto-stop; the Node app exposes BLE scan and BLE
   adv spam with lab-only confirmation and no address/name in logs.
6. **Radio regulations and scope.** Deauth/beacon activity is offensive and time-bounded; it is
   permitted only on the owner's isolated lab network with owned devices. Use only where
   local radio law and the project's SECURITY_SCOPE permit it; no continuous jamming, no 5 GHz,
   no third-party targets.
7. **Hardware limits.** C3 Super Mini: 4 MB flash, no PSRAM, BLE and Wi-Fi share the 2.4 GHz
   radio (coexistence limits when both are used), few GPIO pins; there are only two C3 boards.
   No SD card and no battery: logs/state stay in RAM/NVS and boards are USB powered via
   HW-131/USB-C. Flashing through CP2102 needs 3.3 V TTL wiring (never 5 V).
8. **Not verified on hardware yet.** AKN-0029 is host-tested (protocol) and build-verified
   (ESP32-C3 image); HIL-39 (two-board PING/scan/deauth/beacon observed from a phone) is
   written but **not run**.

---

## 6. Verification plan

- Host: protocol vectors, all message round-trips, truncation/corruption/wrong CRC, boundary
  values, chunk limits (`test/host/test_node_proto.c`, ctest `akn_node_proto_tests`);
  `scripts/test_check_node_policy.py` under the script unit-test check. AKN-0030 adds
  `test/host/test_node_link.c` (node table/discovery/retry/late-duplicate/scan chunk errors/
  deauth/beacon auto-stop/stop), `test/host/test_ui_node.c` (320x240 UI flows, no identifiers
  in logs, timeout, exit-while-running) and `test/host/test_ui_narrow_node.c` (240x240).
- Firmware build: `scripts/build_node.sh --docker` → `node/build/akn-node.bin` (separate from
  the S3 production/kit builds); `scripts/build.sh --docker` and `--kit` remain green.
- Repository static checks: `scripts/check.sh` (31 checks after this task).
- HIL: [HIL_CHECKLIST.md](HIL_CHECKLIST.md) **HIL-39** — one C3 flashed as node, commands from
  the S3 side; observe PING/PONG, channel, SCAN, DEAUTH, BEACON from a phone. Not run here.
- Emulator: the C3 node firmware is out of the S3 emulator images. AKN-0030 adds the
  `akn_node_link` fake seam to the radio test image and `test/emu/radio/v2-node-link.toml`
  (canned PONG/STATUS/SCAN chunks/DEAUTH_DONE/BEACON ACK), run locally PASS; integration
  evidence only, HIL-39 remains open.

---

## 7. Main-side Node Link and Node app (AKN-0030, ADR-0077)

- **Pure core `components/akn_node_link/node_link.c/h`** (no ESP-IDF header, host-tested):
  node table (<=8; node_id, MAC, last seen, PONG uptime, STATUS uptime/channel/tx ok/err/last
  error, optional RSSI), outbound frame queue, seq allocation, reply matching with 1 s
  timeout and 2 retries (scan 4 s attempt / 5 s window; deauth no retry), late/duplicate
  rejection, discovery (broadcast PING, 2-5 s window), STATUS, SCAN chunk assembly (<=32 APs,
  missing/duplicate/overlap/total mismatch errors), DEAUTH 100-3000 ms / 20-500 ms with
  `DEAUTH_DONE` counters and timeout, BEACON_START/STOP (1 SSID, 20-1000 ms, 5-60 s; node
  60 s auto-stop reported), ERROR -> `akn_err_t`/string, `stop()` from any state.
- **Port `components/akn_node_link/port/node_link_port.c`**: the only `esp_now_*` caller in
  the main firmware and the only Node Link `esp_wifi_*` caller (`init/deinit/set_storage/
  set_mode/start/stop/set_channel`), lazy open, unassociated `WIFI_MODE_STA`, RAM storage,
  no connect/config, broadcast + unicast peers <=20, RX queue, send <=250 B, symmetric close.
  `scripts/check_radio_policy.py` allowlists these calls in that port only and pins
  `WIFI_MODE_STA`.
- **App `apps/app_node` (`Node: Link`, Network 4th, 33 apps)**: lab-only + "ESP-NOW is
  unencrypted" warning -> open (single radio: node link owns Wi-Fi) -> Discover nodes (3 s) ->
  node list (id + MAC + uptime) -> Ping / Status / Scan APs / Deauth (broadcast or BSSID+
  client editor, channel, duration preset, confirm summary, "waiting for node...",
  DEAUTH_DONE) / Beacon spam (channel, SSID, interval, duration, confirm with "node will
  auto-stop at 60 s", running elapsed, Stop). Logs contain numbers/state labels only.
- **Security:** ESP-NOW remains plain/unencrypted with no session; lab channel and owned
  devices only. Single radio on the S3; the C3 keeps running its own bounded command after
  the app exits and logs "node keeps running; radio released".


---

## 8. Passive PMKID / handshake capture on the C3 node (AKN-0032, ADR-0079)

Protocol v2 gains four messages (types 17..20, wire version 2, same `AKN2` frame/CRC):
`PMKID_START` (channel 1..14, duration 5..60 s; passive, no deauth/trigger TX), `PMKID_RESULT`
(ordered fragments of a hashcat 22000 line: `chunk_idx`/`chunk_total`/`total_len`/kind
`pmkid|hs`/SSID/BSSID/line bytes, ≤ 16 chunks), `PMKID_STOP` (empty) and `PMKID_DONE`
(rx/eapol frame counters, pmkid/hs finding counts, tx/rx errors, stop reason). Details are in
[docs/node-protocol.md](node-protocol.md).

**Node side.** `node_radio.c` remains the only `esp_wifi_*` caller; it adds a bounded
promiscuous RX queue (management+data+control filter, 8 frames × 600 B) that is enabled only
for a capture and disabled symmetrically on stop/expiry (nothing is transmitted by the
capture path). `node_pmkid.c` handles `PMKID_START`: it prepares promiscuous RX on the
control channel, the command handler sends `ACK(PMKID_START, NONE)`, the next 5 ms tick tunes
to the capture channel and starts the duration timer. Received 802.11 data frames go through
the existing pure `eapol_core` (M1 PMKID KDE, M1–M4 handshake pairing, WPA3/protected frames
skipped) and beacons/probe responses teach a bounded BSSID→SSID table; each new finding is
formatted with the pure `wpa22000` writer (`WPA*01*`/`WPA*02*`) and sent as `PMKID_RESULT`
fragments. Findings are capped at 16, deduplicated by PMKID/MIC, and handshake pairing uses
four bounded (AP,STA) slots. On `PMKID_STOP` or duration expiry the node stops promiscuous RX,
sends `PMKID_DONE` on the capture channel, then restores its control channel. PMKID capture
counts as busy for every other node command (single radio) and everything else counts as busy
for `PMKID_START`. `scripts/check_node_policy.py` now also pins the promiscuous calls/filter
masks to `node_radio.c`, pins EAPOL/22000 calls to `node_pmkid.c`, forbids 802.11 TX there and
requires the pure `eapol_core.c`/`wpa22000.c` sources in the node CMake; the node compiles the
pure Wi-Fi cores from the repository unchanged.

**Main side.** `components/akn_node_link`: `PMKID_START` ACK → `PMKID_RUNNING`, strict ordered
chunk assembly (index 0 first, same header/length/kind, no gaps/overlaps, ≤ 16-line length and
≤ 16 findings), `PMKID_DONE` counters and reasons (`completed`/`stopped`/`error`/`aborted`),
user `PMKID_STOP` (new seq; DONE or `NOT_RUNNING` auto-stop), duration+margin timeout, late
reply handling and stop-from-any-state. The Node app `PMKID capture` flow: command menu →
setup (channel 1..14, default the strongest AP from the last Scan APs or 6; duration
5/10/30/60 s; `passive capture`, `no deauth from node`) → confirm dialog (`authorised lab
only`, `passive capture - no deauth from node`, `exit: node keeps running`) → running screen
(channel/duration, elapsed, found pmkid/hs counts, `BACK stops`) → result screen (pmkid/hs,
rx/eapol, stop reason and tx/rx error counters; findings list with kind, SSID, BSSID) →
`Save .22000` writes `captures/node_pmkid_NNNN.22000` through the storage API (atomic write
then byte-exact read-back validation) and shows the path with the note `cracking is a PC task
(hashcat -m 22000)`. Because ESP-NOW uses the node's channel, the app switches its Node Link
port to the capture channel after the START ACK and restores channel 1 after `PMKID_DONE`.
Logs carry numbers/state only, never SSID/BSSID/key material.

**Two-radio scenario (S3 evil twin AP + C3 passive PMKID capture).** The C3 has its own 2.4
GHz radio, so it can capture while the S3 is doing something else — but the two boards are
not linked over the air unless the S3 Node app is open. The supported owned-lab recipe is:

1. **Option A (app-driven, simplest):** On the S3 open **Node: Link** → Node 1 → **PMKID
   capture**, pick the target AP's channel (use **Scan APs** first to fill the default
   channel) and duration, confirm. Generate association/4-way traffic on the target from an
   owned client (or an owned test flow) while the C3 passively captures. Stop or let the
   duration expire; review the findings (`pmkid`/`hs`), **Save .22000**, copy the file off
   (Storage → USB export) and run `hashcat -m 22000 captures/node_pmkid_NNNN.22000
   <wordlist>` on a PC. This is the HIL-39 recipe.
2. **Option B (dual-radio lab exercise, two owned radios):** On the S3 open **WiFi: Evil
   Twin** on the target channel (created with its SSID to attract an owned test client and
   observe the association/EAPOL exchange); the S3's Wi-Fi radio is dedicated to the AP.
   With the **second owned C3 board** (or the same C3 after the Node app has started the
   capture) the C3 runs the passive promiscuous capture on the same channel and relays
   findings over ESP-NOW. Note the honest limit: a PMKID/4-way capture needs actual EAPOL
   traffic on the channel; the C3 is passive (no deauth/trigger in AKN-0032), so Option B
   depends on the owned client attempting the handshake on its own or on a triggered evil-twin
   capture path (planned follow-up). If the S3 is running Evil Twin it is NOT in the Node
   app, so the capture must already be armed (the C3 keeps running a started capture to its
   duration even after the S3 leaves the Node app, logging `node keeps running; radio
   released`, exactly like a 60 s beacon); the S3 can then launch Evil Twin on the same
   channel and the C3 finishes passively and restores its control channel. Honest limit:
   ESP-NOW results are emitted while the node is on the capture channel, so an S3 busy in
   another app does not receive them (the node retains up to 16 findings internally but does
   not re-send them after `PMKID_DONE`). The supported V2.3 scope is therefore passive
   capture seeded and collected from the Node app (Option A); a fully orchestrated "S3 evil
   twin triggers, C3 captures" flow is a future step (it would need a deauth/trigger message,
   explicitly out of AKN-0032).

**Limits / security.** Passive only: no deauth, no association, no trigger frame from
`node_pmkid.c` (policy-enforced). Capture requires real WPA2/2-EAPOL traffic on the selected
channel; WPA3/SAE, PMF-protected and encrypted frames are skipped; SSID is learned from
beacons/probe responses (0 if unseen); ≤16 findings per run, ≤60 s, ≤32-byte SSID, lines
≤1400 bytes. Cracking is a PC task (`hashcat -m 22000`), never on the device. ESP-NOW remains
plain/unencrypted — owned lab devices only.

---

## 9. Optional C3 RC522 (NFC read) and IR capture/transmit (AKN-0036, ADR-0084)

Protocol **v3** adds five message types (21..25) and keeps every v1/v2 type byte-identical:
`NFC_REQ` (`timeout_s` 1..5 s) / `NFC_RESULT` (ordered chunks of one tag record: `found`,
UID length + UID, ATQA u16, SAK, card type code), `IR_CAPTURE_REQ` (`duration_s` 2..10 s) /
`IR_CAPTURE_RESULT` (protocol code 0 RAW or 1..7 NEC/NECX/RC5/RC6/SIRC12/15/20, repeat/toggle
flags, address/command bit widths + values, bounded raw pulse count ≤256, printable summary
line), and `IR_SEND_REQ` (protocol, toggle flag, address/command, repeats 1..3) answered by
`ACK`/`ERROR`. Full layouts and bounds are in [docs/node-protocol.md](node-protocol.md).

**Node side.** `node_nfc.c` is the only SPI/GPIO caller and reuses the pure `rc522.c` +
`nfc_ident.c` cores from `components/akn_nfc` unchanged; `node_ir.c` is the only RMT caller
and reuses the pure `ir_codec`/protocol codecs/`ir_symbols`/`ir_tx_guard` from
`components/akn_ir` unchanged. SPI2 (4 MHz) and RMT (1 MHz, 64-symbol blocks) are opened
lazily on the first command — **no boot init and no GPIO set at boot**; the RC522 field is
switched off after every read and the RMT RX channel disabled after every capture. Pin numbers
live only in `node_pins.h` (HARDWARE §4.1). `node_cmd.c` validates bounds, answers
`ERROR(INVALID_ARG)`/`ERROR(RADIO)` and reports **`ERROR(BUSY)`** while any other node
operation is active. **Concurrency decision:** NFC/IR do not share the 2.4 GHz radio, but the
command loop is single-threaded and a blocking NFC read (≤5 s) or IR capture (≤10 s) would
starve the deauth/beacon/BLE/PKMD tick timers and ESP-NOW RX; v3 therefore serialises NFC/IR
with radio commands (BUSY on conflict) rather than running them concurrently.
`scripts/check_node_policy.py` pins SPI/GPIO to `node_nfc.c`, RMT to `node_ir.c`, requires the
pure NFC/IR sources in the node CMake and keeps radio/NimBLE calls out of both files.

**Main side.** `components/akn_node_link` adds `NFC` (strict ordered chunk assembly, ≤1
record, 5 s + margin window, no-tag as `DONE_OK` with `found=0`, duplicate/out-of-order/header
mismatch/record errors), `IR_CAPTURE` (bounded `IR_CAPTURE_RESULT` decode) and `IR_SEND` (ACK
verification, BUSY/ERROR mapping) states. The **Node: Link** command menu gains **NFC read**
(result: UID, ATQA/SAK, card type, or `no tag`/timeout), **IR capture** (result: protocol +
address/command, bit widths, flags, raw count; `no signal` when empty) and **IR send**
(setup for repeats 1..3 over the last captured decodable code, confirmation dialog with
`authorised lab only` and `own devices only`, ACK result). The UID and IR address/command are
shown on screen only; console logs carry counts/type/protocol/repeats, never the UID or code.

**Honest limits.** (1) **RC522 is read-only identification** — UID/ATQA/SAK/type only; the
RC522 cannot emulate cards, and card emulation/NDEF/MIFARE tools stay on the S3 main board.
(2) **IR capture/transmit is decoder- and hardware-dependent**: only the existing codecs
(NEC/NECX/RC5/RC6/SIRC12/15/20) decode, other remotes show RAW with a bounded pulse count;
receiver sensitivity, LED drive current/resistor choice (100–330 Ω base + 100–330 Ω LED
series with BC337-40) and usable range depend on the real parts and must be calibrated on the
bench; no IR protocol database beyond the existing codecs. (3) **C3 pin budget** is tight:
seven clean pins are used (4,5,6,7,3 + 1,0), GPIO10 remains free; GPIO2/8/9 are
strapping/boot, 18/19 USB, 20/21 UART0 and 11..17 absent — do not rewire without updating
`node_pins.h`, HARDWARE §4.1 and the node build. (4) **No concurrent NFC/IR + radio** (BUSY,
see above). (5) **HIL-39 NFC/IR steps are written and not run** — host/emulator evidence is
not physical verification; no new hardware was purchased (spare owned RC522/IR parts only).
