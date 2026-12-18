# AKN ONE — V1 Implementation Plan

This plan covers the 12 priority-ordered V1 features in [Baslangıc.md](../Baslangıc.md) §4/§8
and the technical boundaries that shape them. V1 is the **Existing Hardware Edition**: only
the current inventory (Baslangıc.md §3) may be used, and no acceptance criterion may require
buying new hardware.

Task IDs refer to [TASKS.md](../TASKS.md); task status lives there.

---

## 1. V1 rules and non-negotiables

1. **Existing inventory only.** No feature may require a microSD card, battery, PN532,
   CC1101, nRF, SDR, USB host adapter, logic analyser, module bus or ILI9341 panel.
2. **Pure core + thin port.** All protocol builders, parsers, state machines and policies are
   host-testable C11 with no ESP-IDF headers. Ports own `esp_wifi_*`, BLE, RMT, SPI, lwIP,
   LittleFS/USB MSC.
3. **Honest capability UI.** Missing hardware is shown as unavailable and never faked.
   Unsupported capabilities are named in §9 and in SECURITY_SCOPE.
4. **Authorised use by design.** Every attack is started from the UI, names its target, has a
   duration limit and a stop path. No autorun, scheduling or hidden background operation.
5. **Single radio rule.** The ESP32-S3 has one 2.4 GHz radio shared by Wi-Fi and BLE. Wi-Fi
   mode is exclusive: monitor/promiscuous, AP or STA. BLE scan/TX cannot run concurrently
   with Wi-Fi activity.
6. **Evidence classes.** Each feature carries host tests for pure logic, emulator tests where
   a port seam exists, and a HIL checklist for real hardware. CI pass is not HIL proof.
7. **Locks are changed with ADRs.** Read-only CI locks (radio receive-only, LF read-only,
   HID policy) remain active until the task that adds an offensive path replaces the lock in
   the same ADR-approved change.

---

## 2. Architecture principles

### 2.1 Layering and component pattern

```
components/<feature>/
  include/<feature>.h          public API
  core/*.c                     pure logic, host tests alongside
  port/esp32_s3/*.c            ESP-IDF/hardware adapter
  app/ or apps/app_<name>/     UI flow and user interaction
```

- Apps talk to services/cores, never directly to radio or bus APIs.
- The board component is the only home of GPIO numbers.
- App registration stays explicit in `main/app_registry.c`.

### 2.2 Common attack flow

All offensive features use the same UI sequence:

`select target → configure bounded parameters → explicit confirmation → run with live status
→ stop (manual or timeout) → results / save → release radio/resources`.

A stopped or failed operation always restores the radio and storage state; the next feature
assumes a clean, idle radio.

### 2.3 Radio arbitration

- Introduce one shared Wi-Fi radio arbiter/state machine: `IDLE`, `MONITOR`, `AP`, `STA`,
  with owner tracking and last-owner release. BLE services request a radio token and yield
  before Wi-Fi starts (or are refused with a clear UI message).
- The single-radio consequences are documented per feature, not hidden: for example, evil
  twin cannot deauth at the same time; PMKID capture/trigger cannot host an AP simultaneously.
- A feature that would need two concurrent roles is deferred to V2 auxiliary ESP-NOW nodes.

### 2.4 Storage (V1)

- No microSD card is owned. V1 persistent storage is a 2 MB wear-levelled FAT **"storage"
  partition** in the ESP32-S3's 16 MB internal flash (`partitions.csv`), behind the existing
  storage service and medium interface (same directories/API: captures, logs, apps, config,
  scripts; ADR-0050, ADR-0051). FAT (not SPIFFS) so a PC can mount the same partition.
- USB MSC device mode exposes that storage partition to a PC as a removable drive when armed
  from the Storage app's **USB export** action; it is never active at boot. While exported the
  storage service is detached, app file calls are refused with a clear message (`Busy: exported
  over USB`), and Stop (or leaving the app) always releases the drive and remounts storage.
  Only the internal-flash volume is exported in V1; the `fwstage` volume is untouched and the
  two are never exported at once.
- When HW-203 + a microSD card are fitted later, the same storage abstraction mounts the SD
  card first; with no card answering it selects the internal-flash medium automatically. Apps
  and file formats do not change.
- Storage is deterministic and bounded: atomic writes, explicit close, free-space reporting,
  and refusal with a clear message when storage is absent.

### 2.5 Capture and export formats

- PCAP export uses a documented per-file header and packets with truthfully truncated/full
  capture lengths; PMKID/handshake export targets hashcat mode 22000 (`WPA*...`) lines.
- IR profiles use the documented `.ir` format; NFC dumps use a documented block/sector format
  with metadata (UID, ATQA, SAK, tag type, timestamp).
- All identifiers remain on device screen/storage; console logs carry counts and header fields.

### 2.6 Read-only lock migration

Existing CI scripts enforce receive-only radios and read-only NFC/LF. V1 tasks that add:
- Wi-Fi TX/deauth → AKN-0001 updates the radio policy with an ADR.
- BLE TX/advertising → AKN-0010 updates the radio policy with an ADR.
- RC522 block write/Crypto1 → AKN-0013 updates the NFC policy with an ADR.

No lock is deleted without a replacement check that still blocks out-of-scope primitives
(5 GHz, BLE eavesdropping, MFRC522 emulation, raw RF jamming).

---

## 3. Shared infrastructure

### 3.1 Wi-Fi attack foundation (AKN-0001)

Existing skeleton: pure `dot11_mgmt_build()` (deauth, disassoc, probe request/response,
assoc request/response) and a thin port (`esp_wifi_*` init, promiscuous mode, channel, TX via
`esp_wifi_80211_tx`). Complete with start/stop symmetry, reason-code coverage, policy hooks
and host byte vectors. Implemented (ADR-0057): pure `deauth_ctrl` (bounded interval/duration,
state machine, stop reasons, TX callback), port `open/close` symmetry with channel retune,
promiscuous toggle and TX counters, and bounded per-AP client MACs in the survey. Also
implemented (ADR-0058): `dot11_beacon_build`/`dot11_probe_build` and the pure `flood_ctrl`
beacon/probe controller.

### 3.2 Internal-flash storage + USB MSC (AKN-0002, AKN-0003)

Add a flash medium backend (wear-levelled FAT on a dedicated 2 MB `storage` partition carved
from the remaining 16 MB flash, keeping existing OTA and firmware-staging partitions intact;
ADR-0050, ADR-0051). The medium port tries SD first and falls back to flash when no card
answers; selection policy is host-tested and the internal backend is exercised on the
emulator. Expose the internal-flash partition to a PC through USB MSC device mode only while
armed from the Storage app: the storage task refuses export with open files or on SD, detaches
while exported, refuses app file calls with "Busy", and always releases and remounts on stop.
The SD medium remains selectable when hardware is present.

### 3.3 Full-frame promiscuous RX (AKN-0004)

Implemented (ADR-0052). The receive seam copies complete 802.11 frames up to 2346 octets
(the documented maximum MPDU length) with `len`, on-air `wire_len`, RSSI, channel, an
`esp_timer` timestamp and a `truncated` flag; a frame over the bound is flagged truncated
and never handed to `dot11_parse`. A pure `capture_core` keeps an 8-slot full-frame ring
inside the PSRAM-backed `wifi_svc_t` (20 KiB ring / 32 KiB service budget after AKN-0005 /
ADR-0056 for the AP detail and security table, compile-time checked); `history_core` keeps a
deterministic 1..14 channel-hop schedule (`AKN_WIFI_HOP_MS`
dwell, default 250 ms) and a 32-window per-channel RSSI/frame history in a bounded ring;
`pcap_writer` emits classic little-endian PCAP (global header + packet records,
`LINKTYPE_IEEE802_11 = 105`, truthful truncated lengths) from a sink or straight from the
ring. Service consumers visit the ring in place without copying through the UI task; the
PCAP file-export UI remains a feature task. It is still not a true radiotap monitor: no
5 GHz, no raw RF sampling.

### 3.4 BLE TX infrastructure (AKN-0010)

Pure legacy-advertising builders (Flags, 16/128-bit UUID lists, Local Name, Manufacturer
Data, Service Data, iBeacon, Eddystone-URL/UID) and a pure policy/arbiter core: fixed
limits (interval 100 ms–10.24 s, duration ≤60 s, burst ≤32, ≤8 starts/60 s, 1 s cool-down)
and explicit refusal of advertising while the passive scan owns the shared radio. A thin
NimBLE port starts/stops non-connectable, non-discoverable advertising lazily, never at
boot; the passive scanner stays receive-only and untouched. Implemented in
`components/akn_ble_attack/` (ADR-0053, `docs/ble-format.md`); FAKE port in the radio
emulator image. The spam app UI/presets and scanner view were delivered by AKN-0011
(ADR-0061).

### 3.5 RC522 Crypto1/MFAuthent driver (AKN-0013)

Implemented (ADR-0054). The RC522 driver keeps Type 2/NDEF + identify unchanged and adds
MFAuthent (0x0E, Key A/B with supplied 6-byte keys; Crypto1 runs in the MFRC522 hardware,
no software cipher), block READ (0x30) and two-phase WRITE (0xA0). Pure `mifare.c` holds
Mini/1K/4K geometry, access-bit logic, the default key dictionary, dictionary auth/dump
with card-removal/timeout abort and the `akn-mifare 1` dump format; sector trailer writes
are refused unless explicitly armed and double-confirmed. The NFC app's MIFARE tools
save dumps to `captures/mf_NNNN.mfd` and perform confirmed block writes; the AKN-0014
toolkit adds per-block reads, `akn-mifare 2` metadata with strict read-back verification and
the honest-screen notices `No card emulation (MFRC522)` / `Nested/hardnested: PC only`
(ADR-0063). The MFRC522 cannot emulate a card; that remains a V2 PN532/PN7160
capability. HIL with a real RC522 and verified cards is still required.

### 3.6 Raw L2 engine (V1.1, AKN-0022)

lwIP has no raw L2 TX/RX. ARP/DNS/DHCP attacks use pure raw-L2 codecs over 802.11 data
frames through the Wi-Fi TX port.

**Status (AKN-0022, HOST_VERIFIED, HIL not run).** `components/akn_net_attack` delivers the
pure 802.11 data-frame builder/parser (24-octet header with ToDS/FromDS, addr1/2/3, seq;
LLC/SNAP `AA AA 03 00 00 00` + EtherType; parsed QoS/HT/WDS offsets; ARP EtherType `0x0806`
only), the pure ARP request/reply codec (28 octets, Ethernet/IPv4), and the pure ARP
poisoning controller (victim/gateway/attacker pair, interval 0.5–5 s, duration ≤60 s,
poison rounds, restore of the real mappings 3 repeats each on stop/duration/exit, optional
bounded victim→gateway forwarding, counters and external `now_us` + TX callback). The
`port/net_attack_port.c` is the only esp_wifi caller (unassociated `WIFI_MODE_STA`, raw
`esp_wifi_80211_tx`, promiscuous RX queue, symmetric close; policy-pinned in
`check_radio_policy.py`). The `Net: ARP Spoof` app (`Network` category, id `arpspoof`)
implements the lab warning → channel → setup → confirmation → poison/forward run → stop →
restore result flow with `docs/net-attack-format.md`; no stealth, no autorun, no IP/MAC in
logs. A fake port seam + `test/emu/radio/v11-arp-spoof.toml` exist for the radio test image
(not executed here); physical poisoning/restoration is HIL-33.

**Status (AKN-0023, HOST_VERIFIED, HIL not run).** The same component adds pure `net_ip_udp.c`
(IPv4 header checksum + UDP zero/verify/computed pseudo-header checksum), `net_dns_spoof.c`
(uncompressed query parser with bounds, exact case-insensitive rules up to 8 domain→IPv4 A
records, response builder with same ID / QR=1 / AA=1 / RD copied / RA=0 / RCODE=0 / original
question / TTL 60, no answer on mismatch, and a wrapper controller over ARP poison/forward
that answers matching victim UDP/53 A queries from the gateway MAC while forwarding
everything else) and `net_dhcp_flood.c` (DHCPDISCOVER builder with broadcast flags, magic
cookie, options 53/55/optional 12/60/50, broadcast 802.11/IP/UDP frame, xorshift32
locally-administered MAC generator with a 32-entry no-repeat ring, bounded 5–50 pps /
100–1000 ms bursts / ≤60 s controller with external `now_us`, TX callback, stop and
counters). The single `Net: DNS/DHCP` app (`id = dnsdhcp`, title `Net: DNS/DHCP`, Network
category, priority after `arpspoof`) offers a tool menu with `DNS Spoof (MITM)` (warning →
channel → victim/gateway/attacker setup + rules editor + duration → confirmation → ARP
poison/forward/spoof run → stop → ARP restore result) and `DHCP Starve` (warning → channel →
rate/duration → confirmation → broadcast DHCPDISCOVER flood → stop), with honest labels `no
rogue DHCP server offered`, `pool may stay full after stop` and `wait or restart lab DHCP`.
Host tests: `test_net_dns_dhcp`, `test_ui_dnsdhcp`, `test_ui_narrow_dnsdhcp` (177/177 host at AKN-0024);
the radio fake seam stages a canned `example.test` DNS query and classifies ARP/DNS/DHCP TX;
`test/emu/radio/v11-dns-dhcp.toml` is written (not executed here). Physical DNS victim
answers and DHCP pool drain/recovery are HIL-34/35. Rogue DHCP, DNSSEC bypass, stealth and
IPv6 NDP remain out of scope.

### 3.7 UI integration (AKN-0020)

Shared confirmation dialogs (target + duration + warning), progress/stop screens, honest
unavailable states, consistent categories and result/save flows. All screens use the 240×240
width-driven layout rules; no hardcoded coordinates outside layout helpers.

**Status (AKN-0020).** Implemented and **HOST_VERIFIED**. Launcher categories use the
fixed order WiFi, Bluetooth, NFC/RFID, Infrared, Network, System, Tools, Developer;
test/example apps (App Test, Buzzer Test, Display Test, Hello, Input Test) sort last
under Developer. AKN-0026 later made this a two-level launcher (top category rows with
available counts and per-category app lists in priority order; §4.1). `app_catalog` unit
tests pin the order and unknown-category fallback;
the launcher render tests cover 320×240 and 240×240. Every V1 run screen exposes a
visible stop action and a post-stop result/summary; unavailable hardware (no
RC522/PN532, no IR, no card, no network) renders an explicit message without a crash
in host UI tests. Emulator scenarios were updated for the new launcher rows and smoke
scenarios launch every V1 app (`v1-smoke-core`, `storage/v1-smoke-nfc-subghz`,
`lf/v1-smoke-lf`); emulator run status is reported in TASKS AKN-0020 and docs/VALIDATION.md.
Physical checks remain **HIL_OPEN** and were not run.

---

## 4. Feature plans

### Feature 1 — Wi-Fi Survey & Security Analyzer (AKN-0004, AKN-0005)

**Goal.** Passive AP survey with channel/RSSI history and security-configuration audit.
**Hardware.** ESP32-S3 Wi-Fi (2.4 GHz), display.
**Existing code.** Receive-only Wi-Fi service, survey core, frame dissector, WiFi: Survey app.
**Build.** Extend survey with channel/RSSI history and full-frame fields; pure security-audit
core parsing RSN/WPA IEs (cipher suites, AKM, PMF/802.11w, WEP/open), WPS IE presence/enabled;
new V1 app view; save/read survey from V1 storage.
**Limits.** Receive-only; 2.4 GHz only; no active probing; PMF/WPS findings are observations,
not exploit claims.
**Deps.** AKN-0004.
**Tests.** HOST IE vectors and history math; EMU fake frames; HIL real AP survey.
**Acceptance.** AP list + details; channel/RSSI history; security findings shown accurately;
save/read works; identifier privacy rules hold.

**Status (AKN-0005, ADR-0056).** Implemented as a host-verified core + app extension: pure
`sec_audit.c` parses RSN/WPA/WPS elements and capability (cipher/AKM/PMF/WPS/open/WEP,
observation-only findings); `survey.c` keeps a bounded 32-entry AP table (SSID copy, channel,
band/PHY, RSSI, first/last capture timestamp, audit); the `WiFi: Survey` app (launcher category
`WiFi`) shows the AP list, AP detail screen, the history bar graph, keeps the BLE views and
saves/reads back the survey v2 file (`wifi_log.c` + `wifi_log_parse_line()`) to V1 storage with
no identifiers on the console. Host suites `test_sec_audit`, `test_wifi_log`, `test_wifi_survey`,
`test_ui_wifi` (240×240) and the radio test image's fake beacons cover it; HIL with real APs
remains unverified (§6.3).

### Feature 2 — Wi-Fi Deauth/Dissoc (AKN-0001, AKN-0006)

**Goal.** Targeted or broadcast deauthentication/disassociation with reason code, duration
limit and stop.
**Hardware.** ESP32-S3 Wi-Fi.
**Existing code.** `wifi_attack` builder/port; survey for target selection.
**Build.** Pure controller (target pair/broadcast, reason code, interval, burst, timeout),
port TX while in monitor/STA with promiscuous capture; app UI with target picker, parameters,
confirm, counters, stop.
**Limits.** WPA3/802.11w PMF prevents deauth (UI says so); single radio; not a jammer; valid
802.11 frames only.
**Deps.** AKN-0001, AKN-0004, AKN-0005.
**Tests.** HOST frame/state vectors; HIL on owned test network verifying disconnect and stop.
**Acceptance.** Correct frames; targeted/broadcast; explicit confirmation naming target;
bounded duration; immediate stop; counters/status; PMF warning.

**Status (AKN-0006, ADR-0057).** Implemented as a host-verified pure controller + port + app:
`components/akn_wifi_attack/deauth_ctrl.c` is the deterministic state machine
(IDLE→CONFIRMED→RUNNING→STOPPED, stop reasons done/user/error/timeout, bounded interval
50–5000 ms and duration 100–60000 ms) that builds deauth/disassoc frames through
`dot11_mgmt_build()` and hands them to a TX callback on caller-supplied ticks;
`port/wifi_attack_port.c` adds lazy open/close symmetry, channel tuning, promiscuous monitor
toggle and TX ok/error counters (the only `esp_wifi` caller, radio policy unchanged).
`survey.c` now remembers up to four unicast client MACs per AP for AP+client selection.
The new `app_wifi_attack` (id `deauth`, title `WiFi: Deauth`, category `WiFi`) selects a
survey AP, AP+client or channel-wide broadcast, chooses deauth/disassoc, reason, interval
and bounded duration, shows an explicit confirmation naming target BSSID/MAC and parameters
plus the WPA3/802.11w PMF warning, and displays sent/elapsed/remaining/channel/mode while
running; BACK/OK or app exit stops immediately (reason user) and closes the radio, with no
background tick after stop. Host suites `test_deauth_ctrl` and `test_ui_wifi_attack`
(240×240) cover state transitions, byte vectors, duration/user/error paths, broadcast on a
channel and identifier-free logs. HIL observing a real client disconnect on an owned test
network remains unverified (§6.3); emulator scenarios were migrated to the category layout
in AKN-0020 and the V1 smoke scenario launches the app, while no dedicated deauth scenario
is claimed (the radio test image has no fake attack-port substitution).

### Feature 3 — Beacon Spam / Probe Request Flood (AKN-0007)

**Goal.** Bounded beacon spam and probe-request flood with fixed/random SSID modes.
**Hardware.** ESP32-S3 Wi-Fi.
**Existing code.** `wifi_attack` builders; radio port.
**Build.** Pure beacon/probe builders and flood scheduler (rate, presets, SSID list,
random SSID); app UI with confirm/stop/counters.
**Limits.** Frame-level 802.11 traffic only; not continuous RF jamming; single radio.
**Deps.** AKN-0001, AKN-0004.
**Tests.** HOST IE/frame vectors and rate math; HIL observed frames on a second device.
**Acceptance.** Valid frames; fixed/random SSID; configurable bounded rate; visible duration
and stop; honest "frame flood, not jammer" wording.

**Delivered (AKN-0007, ADR-0058).** `components/akn_wifi_attack/flood_ctrl.c` is the pure
state machine (IDLE→CONFIRMED→RUNNING→STOPPED, stop reasons done/user/error/timeout) with
modes `BEACON_FIXED` (cycles a preset SSID list), `BEACON_RANDOM` (generated SSID of 4–16
chars from `a–z0–9` and a random locally administered BSSID), `PROBE_WILDCARD` and
`PROBE_LIST`; interval 10–1000 ms, duration 100–60000 ms, single channel 1–14 or a hopping
list with dwell 100–10000 ms, caller-supplied clock and TX/channel callbacks. The builders
`dot11_beacon_build()` (fixed parameters + SSID/rates/DS/channel IEs) and
`dot11_probe_build()` live in `dot11_mgmt.c`. The new `app_wifi_beacon` (id `beacon`, title
`WiFi: Beacon/Probe`, category `WiFi`) selects mode, preset SSID count (2/4/6), single
channel or hop presets (`1,6,11`, `1-13`, 500 ms dwell), rate and duration, confirms with
mode/channel/rate/duration and the honest `frame-level spam — not continuous RF jamming`
label, shows active mode/current channel+hop/SSID class/rate+duration/sent/elapsed/remaining/
`BACK stops now`, and stops on BACK/OK or app exit, closing the radio and cancelling the
10 ms tick (no background continuation). Preset SSID names are screen-only. Host suites
`test_dot11_mgmt`, `test_flood_ctrl` (bounds, state, rate math, hops, RNG, byte vectors)
and `test_ui_wifi_beacon` (240×240, all run/stop/done/error/exit paths, no SSID in logs)
cover the feature; HIL observation of frames on a second device remains unverified and the
radio emulator scenarios were not run.

**Delivered variants (AKN-0024, ADR-0073).** `dot11_mgmt.c` adds `dot11_ie_append`,
`dot11_beacon_build_hidden` (empty SSID IE), full 32-byte/UTF-8 SSID beacons, an RSN-IE look
beacon (WPA2-PSK-CCMP or WPA3-SAE AKM IE only, capability ESS|PRIVACY, no crypto) and
`dot11_probe_build_mixed` (SSID list + wildcard, supported/extended rates + DS IEs).
`flood_ctrl` adds `BEACON_RSN_LOOK`, `BEACON_HIDDEN`, `BEACON_UTF8`, `PROBE_MIX` under the
same rate/duration/channel-hop policy with `frame_index` cycling built-ins (`AKN-RSN`,
`AKN-TEST-Ü`, `AKN-📡`). `app_wifi_beacon` lists all 8 modes and labels the RSN look
`RSN IE look only` / `open/no encryption`; host byte vectors/mode tests and a new
`v11-beacon-variants.toml` scenario (written, not run; radio image compiles the real
component, no fake substitution) accompany it. HIL-37 remains the gate.

### Feature 4 — Evil Twin + Captive Portal (AKN-0008)

**Goal.** Rogue AP with HTTP portal and DNS redirect capturing submitted credentials on an
authorised network.
**Hardware.** ESP32-S3 Wi-Fi AP; V1 storage.
**Existing code.** Wi-Fi service/port; storage; UI dialogs.
**Build.** AP-mode port; HTTP server; DNS redirect core/port; pure portal template and
form-parsing core; capture store; app UI with SSID/channel/template selection, client list,
captures, stop.
**Limits.** Single radio: cannot deauth/monitor while hosting AP (documented in UI); no HTTPS
interception; credentials only from explicit portal submissions; no auto-run.
**Deps.** AKN-0001, AKN-0002, AKN-0005.
**Tests.** HOST template/form parsing; EMU AP/HTTP/DNS state with fake seams; HIL phone
association + portal submission on owned test network.
**Acceptance.** Rogue AP starts/stops cleanly; portal served; DNS redirect works; captures
shown and saved to V1 storage; single-radio limit stated.

**Delivered (AKN-0008, ADR-0059).** `components/akn_wifi_attack` holds the pure
`portal_core` (two embedded templates with POST `/submit` `username`/`password`, bounded
urlencoded form parsing, HTML escaping, capture-line formatting), `captive_dns_core` (uncompressed
question parser; A queries answered with the portal IP at TTL 0, other types NOERROR-empty)
and `portal_ctrl` state machine, plus the target-only `port/wifi_ap_port.c` that starts the
softAP (open or WPA2-PSK), `esp_http_server` portal and a lwIP UDP/53 responder bound to the
AP address, and tears all of them down symmetrically on close or failure. The new
`app_wifi_evil_twin` (id `eviltwin`, title `WiFi: Evil Twin`, category `WiFi`) lets the user
pick a survey or manually typed SSID, channel 1–14, open/WPA2 with a password editor and one
of the two templates; a confirmation naming SSID/channel/security/template states that
captures are saved to storage and that the same radio cannot run the evil twin AP and
deauth/monitor together. The running screen shows AP state/channel/security, SSID, portal
address `192.168.4.1`, connected clients, captures and saved count, a save-error line when
storage is busy/exported, and `BACK stops now`; BACK/OK or app exit stops the timer, AP, HTTP
and DNS with no background continuation. Submitted forms are written by `portal_store` as
`captures/portal_NNNN.txt` with timestamp, client IP and escaped field names/values through
the storage API. Radio-policy allowlist adds `esp_wifi_set_config` and
`esp_wifi_ap_get_sta_list` with unit tests. Host tests cover the pure cores, byte-level DNS
vectors, controller state and the real app on 240×240; real phone association and portal
submission on hardware remain the HIL gate.

### Feature 5 — PMKID / EAPOL 4-Way Capture + Trigger (AKN-0009)

**Goal.** Capture PMKID and EAPOL 4-way handshake, optionally trigger, export hashcat 22000
and pcap.
**Hardware.** ESP32-S3 Wi-Fi; V1 storage.
**Existing code.** full-frame RX (AKN-0004), deauth builder (AKN-0001), storage.
**Build.** Pure EAPOL/PMKID parser; hashcat-22000 and pcap writers; capture/trigger controller;
app UI with target selection, trigger toggle, captured list, export.
**Limits.** Offline cracking only on PC; trigger uses bounded deauth and obeys PMF limits;
single radio; capture operates while promiscuous, not with AP/STA.
**Deps.** AKN-0001, AKN-0002, AKN-0004, AKN-0005.
**Tests.** HOST parser/export vectors; HIL owned WPA2 network verifying hashcat/pcap parse.
**Acceptance.** PMKID and M1–M4 capture; valid hashcat 22000 + pcap files saved to storage;
trigger bounded/confirmed; UI shows type and export path.

**Delivered (AKN-0009, ADR-0060).** `components/akn_wifi` adds the pure `eapol_core` (data-frame
LLC/SNAP `AA AA 03 00 00 00 88 8E` + EAPOL-Key dissection, M1–M4 classification from
install/ack/secure/mic bits, replay counter, nonce, MIC, PMKID KDE extraction, AP/STA
addresses from ToDS/FromDS, QoS header handling, protected/non-EAPOL/WPA3-SAE frames skipped,
survey SSID lookup, and M1–M4 pairing with ANonce from M1/M3 and EAPOL/MIC from M2/M4) and
`wpa22000` (hashcat mode 22000 PMKID/EAPOL line writer and strict read-back validator).
`akn_wifi_attack` adds the pure `trigger_ctrl` wrapper over `deauth_ctrl` (short policy:
100–1000 ms interval, 0.5–3 s duration, reason 7, same confirmation language and immediate
stop) and the attack port now exposes a bounded promiscuous RX queue for trigger captures;
the receive service gains a pinned-channel mode used by passive capture. The new
`app_wifi_pmkid` (id `pmkid`, title `WiFi: PMKID/Handshake`, category `WiFi`) selects a
survey AP/channel, chooses Passive or trigger mode (1/2/3 s), confirms with SSID/BSSID/channel/
mode and the single-radio + PMF warnings, and shows frames/EAPOL counters, captured type
(PMKID vs handshake) and export path; `pmkid_store` writes
`captures/<ssid>_<bssid4>_<pmkid|hs>_NNNN.22000` and `.pcap` (existing `pcap_writer`) and
reads both back to validate before reporting success. Host suites `test_eapol_core`,
`test_wpa22000`, `test_trigger_ctrl` and `test_ui_wifi_pmkid` (240×240) cover the pure vectors,
state/policy, passive/trigger paths, storage busy, timeout/error/user stops, export read-back
and identifier-free logs. HIL on an owned WPA2 network (real PMKID/handshake capture, PC
hashcat reading the export and pcap parsing) remains the gate.

### Feature 6 — BLE Scanner + Advertising Spam (AKN-0010, AKN-0011)

**Goal.** Passive BLE scanner plus advertiser spam with adv/UUID/device spoofing and
iBeacon/Eddystone broadcast.
**Hardware.** ESP32-S3 BLE; shared radio.
**Existing code.** Passive BLE scan service and advert parser; BLE TX infra (AKN-0010).
**Build.** Spam preset/policy core; app UI with scanner list, mode/rate selection, confirm,
counters, stop.
**Limits.** Advertising only; no connection flood in V1; no BLE connection sniffing; stops
when Wi-Fi needs the radio.
**Deps.** AKN-0010.
**Tests.** HOST payload/policy vectors; EMU fake seam; HIL phone BLE scanner observation.
**Acceptance.** Scanner fields correct; spam modes work with bounded rate/duration; explicit
confirm/stop; honest single-radio behavior.

**Delivered (AKN-0010, AKN-0011, ADR-0061).** `ble_adv` parses flags, 16/128-bit UUID lists
and Service Data, exposes `ble_adv_parse_ad()` and detects iBeacon (`4C 00 02 15`) and
Eddystone-UID/URL/other (`AA FE` + frame type); the passive scan table keeps `last_seen_ms`,
`seen_count` and the latest raw AD (≤31 octets). New pure `ble_spam_ctrl` in
`akn_ble_attack` implements the five modes (`adv_flood`, `uuid_spam`, neutral-name
`name_spoof`, `ibeacon`, `eddystone`), defaults and two presets, builds payloads with
`adv_build`, applies the AKN-0010 limits through the scan↔adv arbiter, uses caller-supplied
time, counts sent/elapsed/remaining and exposes the TX callback; changed payloads consume
burst, while an unchanged iBeacon payload reuses the configuration. New `app_ble` (id `ble`,
title `BLE: Scanner/Spam`, category `Bluetooth`) shows the scanner list/detail, spam setup
(mode, preset, interval, duration, burst, start), explicit confirmation with
`TX while scanning is not possible`, a running screen with sent/elapsed/remaining and
`BACK stops now`, and a stopped screen; BACK/OK or app exit stops TX/tick, releases the
radio and resumes the passive scan; the app never starts at boot. Scan is stopped and
released before TX and TX is refused while scan owns the radio. Host suites
`test_ble_spam_ctrl` and `test_ui_ble` (240×240) plus extended `test_ble_adv`/`test_ble_svc`
cover payload/preset/policy/state, scanner fields, flow, scan stop/resume, stop reasons and
no-identifier logs. HIL observation with a phone BLE scanner remains the gate.

**Delivered connection flood (AKN-0024, ADR-0073).** Pure `conn_flood_ctrl.c/h` in
`akn_ble_attack` adds bounded lightweight connection attempts to one explicit owned device
(interval 500–3000 ms, timeout 1000–5000 ms, duration ≤60 s, max attempts 60, 8 starts/60 s,
1 s restart gap, arbiter ownership with no scan/adv concurrently, stop cancels the active
attempt, counters/labels). `akn_ble_gatt/port/ble_gatt_port.c` adds
`conn_attempt/conn_cancel/conn_status_copy` using only the existing NimBLE allowlist calls.
`app_ble` detail → `RIGHT: conn flood` → setup (`owned device only`, `scan stops during
flood`) → confirm → running/stopped screens; BACK/exit cancels and resumes scan; no address
in logs. Host `test_ble_conn_flood` + `test_ui_ble` flow; radio-image fake seam implements
the calls and `v11-ble-conn-flood.toml` was written (not executed). HIL-36 remains the gate.
WPS was split into AKN-0027 (PIN core) and AKN-0028 (on-air engine + port) (ADR-0074);
AKN-0028 was later re-scoped to engine + port only (ADR-0081), UI/HIL moved to AKN-0034.

**Delivered WPS PIN core (AKN-0027, ADR-0075).** Pure `wps_core.c/h` in `akn_wifi_attack`
provides the WSC vendor IE (`DD len 00 50 F2 04`), attribute TLV codec with constants,
bounded atomic encoder, bounds-checked parser (truncated rejection, unknown attributes kept
with id/len/offset, duplicate detection), safe field readers, M1..M8/M2D/ACK/NACK/MSG/Done
classification by Message Type with a required-attribute table, and M1/M2(D) skeleton builders
with Encrypted Settings/Public Key as opaque blobs. Pure `wps_pin.c/h` provides the PIN
checksum (3,1,3,1,3,1,3 weights; `12345670` valid, `12345671` invalid, `00000000` trivial flag),
8-digit validation, deterministic split-PIN candidates (FIRST 10,000, SECOND 1,000 after the
first half), and the lockout/backoff scanner (IDLE→ITERATE→BACKOFF→ITERATE/LOCKED plus
DONE/STOPPED/ERROR, external `now_us`, send callback, defaults 3 failures / 3 lockouts /
30 s × lockout parametric, AP lockout signal, stop from every state, separate resume/restart,
counters, no PIN/key logging). Host suites `test_wps_core` and `test_wps_pin` cover TLV/IE
vectors, M1/M2 builders, message validation, checksum vectors, all 11,000 candidates,
first→second half transition, backoff/30-60-90 s timing, LOCKED, stop/resume/restart and bad
inputs. **No crypto (DH/AES/HMAC/Pixie Dust), no EAPOL-Key framing, no radio/on-air port and
no UI** are part of AKN-0027. AKN-0028 (ADR-0081) adds the pure on-air engine (crypto, DH,
802.11/EAPOL/WSC frames, bounded state machine) and an unassociated `WIFI_MODE_STA` ESP-IDF
port, host-verified and bench-only, honouring the core's backoff/lockout policy. AKN-0034
(ADR-0082) adds the `WiFi: WPS PIN` app (warning, survey/manual target, split or single PIN
mode, explicit confirmation naming target/bounds, live stage/progress/lockout countdown,
immediate BACK stop, DONE/LOCKED/NACK/TIMEOUT/EXHAUSTED/STOPPED results, explicit-confirmed
plain-text `captures/wps_result_NNNN.txt`), the radio-image fake WPS port and the passing
`v2-wps-pin` emulator scenario; HIL-38 on an owned AP is not yet run. Format:
`docs/wps-format.md` (verify-marked values and open HIL items noted).

### Feature 7 — BLE GATT Explorer (AKN-0012)

**Goal.** Connect to an owned BLE device and discover GATT services/characteristics.
**Hardware.** ESP32-S3 BLE.
**Existing code.** BLE scan device list; BLE TX infra port pattern.
**Build.** GATT client port; pure UUID/property formatting core; app UI for device selection,
connect, discover, optional explicit read, disconnect.
**Limits.** Connect/discover only (no hidden writes); owned devices; connection timeout;
single radio (no scan spam concurrently).
**Deps.** AKN-0010.
**Tests.** HOST formatting/view tests; EMU fake GATT responses; HIL owned BLE peripheral.
**Acceptance.** Connect/discover/disconnect flows; services and characteristics listed with
properties; timeout/stop; errors shown.

**Delivered (AKN-0012, ADR-0062).** New L3 `components/akn_ble_gatt`: pure `gatt_core.c`
formats 16/32/128-bit UUIDs (`0xXXXX` short, full 128-bit dashed), decodes the 8 property
bits (`BROADCAST/READ/WRITE_NO_RSP/WRITE/NOTIFY/INDICATE/SIGNED_WRITE/EXTENDED`), keeps a
bounded 12-service/32-characteristic model, formats list/value lines and runs the
`IDLE→CONNECTING→DISCOVERING→READY→DISCONNECTED` state machine with 10 s connect and
discovery timeouts (wrap-safe), user cancel and remote/error disconnect. The NimBLE client
port in `port/` uses a lazily started host (`CONFIG_BT_NIMBLE_ROLE_CENTRAL=y`,
`CONFIG_BT_CTRL_BLE_MASTER=y`), connects with `ble_gap_connect`, discovers with
`ble_gattc_disc_all_svcs`/`ble_gattc_disc_all_chrs`, performs one explicit confirmed
`ble_gattc_read` (no writes, pairing, notify-subscribe or hidden GATT calls), and disconnects
with `ble_gap_conn_cancel`/`ble_gap_terminate`. The radio policy allows those calls only in
`akn_ble_gatt/port`; the shared arbiter gained `BLE_RADIO_CONNECT` so the passive scan stops
while connected and resumes after disconnect. The `app_ble` scanner detail opens
`GATT explore` with a `connect to <addr>` confirmation, service list, characteristic list
with properties, explicit read confirmation and result, timeout/disconnect messages, and no
device identifiers in logs. Host suites `test_ble_gatt` (UUID/properties/model/lines/state)
and extended `test_ble_adv_policy`/`test_ui_ble` (240×240 full flow, timeouts, cancel,
errors, log scan) pass; the radio emulator image substitutes `akn_ble_gatt` with a fake port
(fifth substitution) and ships `test/emu/radio/v10-ble-gatt.toml`. HIL against an owned BLE
peripheral remains the gate.

### Feature 8 — NFC/RFID ISO14443A Toolkit (AKN-0013, AKN-0014)

**Delivered (AKN-0014, ADR-0063).** The NFC toolkit is host-verified: tag view shows UID
with length, ATQA/SAK, inferred type (`nfc_tech_label()`, `unknown`/`unsupported (ISO-DEP)`
labelled not guessed), Type 2 NDEF capacity (`NDEF cap`), NDEF records and last-operation
`Status` (`too big`, `protected`, `verify failed`, `tag gone`); actions follow the type
(Type 2: NDEF read/write/dump; Classic: `MIFARE tools`; unknown/unsupported: none). Type 2
writer behaviour is covered for capacity boundary, read-only/malformed CC, WRITE status-NAK,
locked pages caught by read-back and tag removal. MIFARE Classic lists per-block `Read block`
and confirmed `Write block` (trailers double-confirmed), captures `akn-mifare 2` metadata
(UID, ATQA/SAK, tech, geometry, monotonic `date uptime`, found keys, per-sector `ok|fail`,
blocks) and verifies the saved file by strict incremental parse and field compare. Both the
tag view and MIFARE screen state `No card emulation (MFRC522)` and `Nested/hardnested: PC
only`. HIL with the real RC522 and the card types present (card types not yet known) remains
the gate.

**Goal.** Identify UID/ATQA/SAK; Type 2 NDEF read/write; MIFARE Classic dictionary auth,
block read/write and dump.
**Hardware.** MFRC522/RC522 on SPI2 (wired next step); V1 storage.
**Existing code.** NFC service, Type 2/NDEF core, RC522 transport; Crypto1 driver (AKN-0013).
**Build.** Pure dictionary auth flow, block/sector dump format and card-type inference;
app UI for identify/NDEF/Classic flows; save dump with metadata.
**Limits.** MFRC522 cannot emulate cards; nested/hardnested recovery is offline on PC; card
type coverage depends on verified test cards; no DESFire/LF.
**Deps.** AKN-0002, AKN-0013.
**Tests.** HOST identify/NDEF/dump vectors; HIL real RC522 and verified cards.
**Acceptance.** Correct UID/ATQA/SAK; Type 2 NDEF round-trip; dictionary auth + block R/W +
dump saved; emulation limitation clearly stated.

### Feature 9 — IR Learn/Replay + Profile Manager (AKN-0015)

**Delivered (AKN-0015, ADR-0064).** The IR app is host-verified: the learn view captures
NEC/NECX/RC5/RC6/SIRC and raw signals (`unknown (raw)`), shows protocol, address/command,
carrier and duration count, and opens a detail view with Protocol/Address/Command/Carrier/
Durations and the selectable mark/space raw timing list (scrollable at 240×240). `Learn`
starts or cancels listening; a 15 s timeout cleans RX up and a capture resets the deadline.
Replay keeps the pure transmit gate and explicit confirmation (`Own devices only`), adds a
`Stop TX` path (`akn_ir_transmit_stop()`, `TX_STOPPED` within 20 ms) and shows the result
in the `TX status` row and log. The profile manager lists valid `.ir` files (disabled
`(invalid)` ones), saves-as with a named modal editor, renames and deletes with
confirmation, validates base names (`[A-Za-z0-9._-]`, 1–29, no leading `.`), refuses
case-insensitive conflicts and reports storage BUSY/exported over USB clearly. Receiver and
transmitter are optional per direction: the app opens and shows `IR receiver not detected`
/ `IR transmitter not detected` (plus `IR HW optional` and `Flying Fish not IR RX`); Flying
Fish obstacle sensors are never treated as IR receivers. HIL with the real 38 kHz receiver
module and IR LED/BC337-40 driver remains the gate and was not run.

**Goal.** Decode NEC/NECX/RC5/RC6/SIRC/raw, replay own captures, manage `.ir` profiles.
**Hardware.** IR receiver module (GPIO 48) and IR LED via BC337-40 (GPIO 47), added next
step; V1 storage.
**Existing code.** IR service/codecs/RMT port, IR app, `.ir` format docs.
**Build.** Profile manager (list/save/rename/delete `.ir`), protocol coverage completion,
learn→decode→label→replay UI, own-device guard and confirmation.
**Limits.** Receiver/transmitter are optional hardware; Flying Fish obstacle sensors are not
IR remote receivers; replay only the operator's own devices/signals.
**Deps.** AKN-0002.
**Tests.** HOST codec/profile round-trip; HIL real receiver module + IR LED.
**Acceptance.** Learn/decode all listed protocols + raw; replay works with confirmation/stop;
profiles persist and round-trip; absence UI is honest.

### Feature 10 — Network Toolkit (STA) (AKN-0016, AKN-0017)

**Delivered core (AKN-0016, ADR-0065).** `akn_net_toolkit` provides pure IPv4 subnet math,
bounded sweep/port-scan plans, a DNS A/AAAA/PTR codec, STA connection and operation state
machines, formatting and the `akn-net 1` report; `port/net_toolkit_port.c` is the only
ESP-IDF/lwIP caller (station only, lazy open, radio idle on close). The `Net: Toolkit` app
connects to an operator SSID/password after explicit confirmation naming the SSID and the
single-radio STA-only limit, shows state/errors/IP, offers ping sweep (≤ /24, 254 hosts,
45 s cap), ARP table view, TCP port scan (≤ 1024 ports, 300 ms connect timeout, 60 s cap),
DNS A/AAAA/PTR (3 s) and a subnet calculator, and saves `captures/net_NNNN.txt` in the
documented format (`docs/net-format.md`). Operations have counters and a stop path; leaving
the app or disconnecting returns the radio to idle. Host tests cover the cores and the UI
(including 240×240); the radio emulator image has a fake station/socket seam.

**Delivered remainder (AKN-0017, ADR-0066).** The same component and port add a pure bounded
HTTP core (URL/host:port parsing, GET/HEAD request building with `Host`, `User-Agent:
AKN-ONE/1` and `Connection: close`, response status/header parsing, Content-Length and simple
chunked decoding with the honest `chunked (preview only)` bound, 512-byte preview, binary and
long-body markers, error classification) and a pure TLS metadata formatter (subject CN/O/OU,
issuer, validity with expired/not-yet-valid/clock-unknown state, SAN DNS, RSA/EC key type and
bits, header summary and chain summary). `port/net_toolkit_port.c` serves plain HTTP over TCP
and HTTPS through an mbedTLS client with SNI and verification disabled in inspection posture
(no CA chain, no trust-store write; the screen states `verify: not verified (inspection)`),
uses the existing DNS codec, bounds connect/read at 5 s and DNS at 3 s, and cancels in 100 ms
I/O slices. The app adds `HTTP GET/HEAD` and `TLS inspect` tools with `authorised endpoints
only` confirmations, stop paths, error labels and scrollable results; the console log stays
free of hosts, URLs, headers, bodies, subjects and SANs. Host tests cover vectors, truncation/
chunked/binary/fuzz-style bounds, formatting, UI and 240×240 screens; the radio emulator fake
seam answers canned HTTP/TLS results and the `v10-net-http-tls` scenario passes. HIL on an
owned lab AP/subnet and local HTTP/HTTPS endpoint remains the physical gate and was not run.

**Goal.** Station-mode connect plus ping sweep, ARP table, TCP port scan, DNS lookup, HTTP
client, TLS certificate inspection and subnet calculator.
**Hardware.** ESP32-S3 Wi-Fi (STA); display.
**Existing code.** lwIP/STA initialization patterns from existing Wi-Fi transport; V1 storage.
**Build.** Pure subnet/port/ping state and HTTP/TLS formatting cores; lwIP socket/STA port;
app UI for network config, tools, bounded scans and results; optional save.
**Limits.** STA only (no attack/monitor simultaneously); bounded host/port ranges and
timeouts; no exploit/CVE scanning; TLS inspection does not change trust stores.
**Deps.** AKN-0002, AKN-0016/0017.
**Tests.** HOST math/parser vectors; EMU fake socket seam; HIL owned lab subnet and endpoint.
**Acceptance.** Connect/disconnect works; all tools return accurate bounded results with
timeouts/stop; single-radio limit stated; subnet calculator correct.

### Feature 11 — System / Files / Crypto (AKN-0018)

**Goal.** File manager (internal flash + SD when fitted), log export, system monitor,
SHA/Base64/HEX utilities and settings.
**Hardware.** ESP32-S3 flash (16 MB), USB MSC; HW-203 SD when card fitted.
**Existing code.** storage/settings/diag/log components, Storage/Settings/Diagnostics apps.
**Build.** Pure file-manager/crypto cores; apps for files, log export, system monitor,
crypto utilities; storage-aware unavailable states.
**Delivered (AKN-0018, ADR-0067).** `storage_files_core` + Storage app Browse files
(directories, sorted sizes, free space, 4 KB text viewer with scrolling/binary notice,
rename editor, confirmed delete, honest unavailable/exported states) and Export log to
`logs/export_NNNN.txt`; Diagnostics System/Tasks pages with CPU load/idle, RAM/PSRAM/flash,
uptime, tasks, log ring, firmware version, 1 s refresh and limits rows; Crypto app with
pure SHA-256/SHA-512/MD5-legacy/Base64/HEX-ASCII cores and platform RNG; Settings Storage/
Log-ring info rows and double-confirmed Factory reset.
**Limits.** No card owned in V1; file operations are on active V1 storage (the five fixed
storage directories; the FAT root is not enumerated by the V1 storage API); no compression
or encryption; MD5 is shown as legacy only.
**Deps.** AKN-0002, AKN-0003.
**Tests.** HOST hash/encoding/path vectors; EMU storage/image and system flows.
**Acceptance.** Browse/view/delete/space on active storage; log export and monitor work;
SHA-256/512, Base64, HEX/ASCII correct; settings persist.

### Feature 12 — Hardware Lab & Diagnostics (AKN-0019)

**Goal.** UART console, I2C scan, GPIO/PWM/frequency measurement and self-test on the kit.
**Hardware.** Lab UART 38/39 (CP2102), I2C 1/2, offered lab pins, buzzer/LED/buttons.
**Existing code.** lab/diag/selftest services and GPIO/I2C/SPI/UART/Self-Test apps.
**Build.** Complete kit board-lab integration: pin classification for the kit, CP2102 UART
flow, frequency/duty measurement and self-test report on V1 storage; honest unavailable
states for absent module slots (landed, ADR-0055: `lab_uart_level_mv` refusal, no kit module
EEPROM refusals, RC522 not treated as a PN532, only 38/39 offered to GPIO/PWM/measure,
absent-vs-exported storage distinguished on export).
**Limits.** 3.3 V logic only; no module connector on kit; no oscilloscope-level features;
source-level pins only in board component.
**Deps.** none (storage optional for report).
**Tests.** HOST pin/view logic (kit maps in `test_board`, `test_board_pins`, `test_lab_i2c`,
`test_lab_pins`, `test_lab_uart_svc`, `test_ui_gpio`, `test_ui_uart`, `test_ui_selftest`);
EMU; HIL CP2102 loopback, I2C device, GPIO/PWM/frequency, self-test — checklist in
`docs/VALIDATION.md` §3.10a (not yet run).
**Acceptance.** UART/I2C/GPIO/PWM/frequency/selftest work on the kit; refusal and safe hi-Z
release behaviour holds.

### 4.1 V1 user flows, limits and unsupported notes

Operator-facing step-by-step menu paths are in **[V1_USER_GUIDE.md](V1_USER_GUIDE.md)**.
Summary of the flow, limits and honest boundaries for every V1 feature (the launcher is
two-level: select a category, OK, then the app; menu paths read category → app, e.g.
WiFi → WiFi: Deauth, with the categories in order WiFi → Bluetooth → NFC/RFID → Infrared →
Network → System → Tools → Developer):

| # | Feature / app path | User flow | Limits | Unsupported in V1 |
| --- | --- | --- | --- | --- |
| 1 | Wi-Fi Survey — WiFi → WiFi: Survey | Passive scan starts → APs/detail (RSN/WPS/cipher/PMF) → History → BLE Devices → Save to card → BACK stops radios | Receive-only; 2.4 GHz; 32-entry AP table; findings are observations of advertised IEs | WPS attack, active probing, 5 GHz, PMF/PMKID bypass, true radiotap monitor |
| 2 | Deauth/Dissoc — WiFi → WiFi: Deauth | Target (AP/AP+client/broadcast) → configure mode/reason/interval/duration → confirm naming target + PMF warning → run counters → BACK/OK stop → summary | Interval 50 ms–5 s; duration ≤60 s; ≤4 tracked client MACs per AP; stops/radio close immediate | PMF/WPA3 deauth (PMF blocks it), 5 GHz, continuous RF jamming, background run |
| 3 | Beacon/Probe — WiFi → WiFi: Beacon/Probe | Choose mode (beacon fixed/random, probe wildcard/list; V1.1: Beacon RSN look/hidden/UTF8, Probe mix), SSIDs, channel/hop, rate, duration → confirm → run/stop summary | Rate 10 ms–1 s; duration ≤60 s; fixed presets or generated neutral SSIDs; V1.1 variants cycle fixed lab SSIDs; RSN look is IE only (`open/no encryption`); channel 1–14 or hop 1/6/11 or 1–13 | Continuous RF jamming/SDR (frame-level spam only), 5 GHz, real brand-name spoofing (generated names are neutral/lab presets), real WPA2/WPA3 crypto in variant frames, hidden background flood |
| 4 | Evil Twin — WiFi → WiFi: Evil Twin | SSID/channel/security/password/template → confirm (storage + single-radio warnings) → phone joins, DNS A→192.168.4.1, portal POST → captures/portal_NNNN.txt → BACK stops AP/HTTP/DNS | Open or WPA2-PSK (8–63 printable); channel 1–14; two built-in templates; POST body/fields bounded (≤2048 bytes) | HTTPS interception, transparent credential capture, simultaneous AP + deauth/monitor, 5 GHz, auto-run |
| 5 | PMKID/Handshake — WiFi → WiFi: PMKID/Handshake | Survey first → target/channel/mode (passive or trigger) → confirm (PMF/no-AP/PC-cracking warnings) → capture → export `.22000` + `.pcap` read back → PC hashcat -m 22000 / pcap verify | Passive pinned-channel EAPOL/PMKID parse; trigger reason 7, 100–1000 ms, 0.5–3 s; no AP mode; WPA3/SAE/protected skipped; stop immediate | On-device cracking, WPA3/SAE capture, concurrent AP, 5 GHz, nested/hardnested on device (PC only), PMF bypass |
| 6 | BLE Scanner/Spam — Bluetooth → BLE: Scanner/Spam | Passive scanner list/detail → last row Advertising spam → mode/preset/interval/duration/burst → confirm (`TX while scanning is not possible`) → run counters → stop and scan resumes; V1.1: detail → RIGHT conn flood → interval/timeout/duration/attempts → confirm (`owned device only`) → run/stop, scan resumes | Interval 100 ms–10.24 s; duration ≤60 s; burst ≤32; start-rate ≤8/60 s; 1 s cool-down; neutral names only; V1.1 conn flood: 1 owned target, interval 500–3000 ms, timeout 1000–5000 ms, duration ≤60 s, ≤60 attempts, 8 starts/60 s, 1 s cool-down | BLE in-connection sniffing/eavesdropping, conn flood against multiple/non-owned targets, scan + TX/connect simultaneously, real brand names |
| 7 | BLE GATT Explorer — Bluetooth → BLE: Scanner/Spam → device → OK: GATT explore | Select device → confirm `connect to <addr>` (`owned/target device only`) → services → characteristics (UUID+properties) → confirmed single READ → BACK disconnect → scan resumes | Scan stops while connected; connect/discovery 10 s timeouts; read only; identifiers kept off console logs | Writes, notify/indicate subscribe, pairing/bonding, BLE sniffing, hidden GATT calls |
| 8 | NFC/RFID — NFC/RFID → NFC | Hold tag → UID/ATQA/SAK/inferred type → Type 2 NDEF write/dump or MIFARE tools (dictionary dump `mf_NNNN.mfd`, block read/write, double-confirmed trailer arm) → unknown card gets no actions | RC522 ISO14443A only; hardware Crypto1/MFAuthent; abort on removal/timeout; dump read-back verified; RC522 only for MIFARE | Card emulation, UID changing/spoofing, on-device nested/hardnested (PC only), LF 125 kHz, DESFire, PN532 |
| 9 | IR Learn/Replay — Infrared → IR | Learn/Stop learn → capture detail (protocol/address/command/carrier/raw timing list) → Save/Save as `.ir` → Send (Own devices only, gate) / Stop TX; Browse saved send/rename/delete | 15 s idle learn timeout; TX gate ≤1 s, ≤3 repeats, 30–60 kHz, ≥1 s interval; profile names 1–29 chars; RX/TX optional per direction | Unknown-protocol inference without reference, Flying Fish obstacle sensors as IR RX, background TX, non-owned remotes |
| 10 | Network Toolkit — Network → Net: Toolkit | Confirm STA SSID (single-radio STA-only warning) → ping sweep, ARP table, port scan, DNS, HTTP GET/HEAD, TLS inspect, subnet calc → Save results `captures/net_NNNN.txt` → Disconnect | STA only; ping ≤/24 (254 hosts, 45 s); ports 1–1024 (300 ms, 60 s); DNS 3 s; HTTP/TLS 5 s connect/read, 512 B preview; identifiers off logs | Concurrent Wi-Fi attack/monitor/AP, 5 GHz, ARP/DNS/DHCP attacks (V1.1), HTTP POST, TLS trust changes/cert install, web vuln scanning, UDP scan |
| 11 | System/Files/Crypto — System → Storage/Diagnostics/Settings; Tools → Crypto | Browse files/view/rename/delete, Export log, USB export (native USB, armed only from app), Diagnostics System/Tasks 1 s monitor, Crypto hashes/Base64/HEX/RNG, Settings + double-confirmed Factory reset | Internal FAT storage (5 directories, 4 KB preview); USB export detaches storage and refuses app file calls; MD5 legacy; local-only crypto; settings commit on exit | SD card (no card owned; HIL blocked), file compression/encryption/key storage/cloud upload, battery/power management, hash suites beyond listed |
| 12 | Hardware Lab — Tools → GPIO/I2C/SPI/UART; System → Self-Test/Diagnostics/Modules | Offered pins only (38/39 kit); pin read/drive/pulse/PWM/measure with confirmation + hi-Z release; I2C scan/read/dump/confirmed write; bounded SPI probe; CP2102 3.3 V TTL UART monitor/send/loopback/auto-baud/log; self-test report | 3.3 V logic only (5 V refused `pins not offered, 3.3 V only`); 40/41 owned by RC522 and never offered; kit has no module connector/EEPROMs; self-test reads flash never writes/erases | Module bus/ID EEPROMs, 5 V TTL adapters, raw pins outside board map, CC1101 Sub-GHz, LF 125 kHz, oscilloscope-level features |

---

## 5. Ordering and dependencies

1. **Foundation first:** AKN-0001 (Wi-Fi TX), AKN-0002/0003 (storage + USB MSC), AKN-0004
   (full-frame RX), AKN-0010 (BLE TX), AKN-0013 (RC522), AKN-0019 (lab completion).
2. **Wi-Fi chain:** survey → deauth → beacon/probe → evil twin → PMKID (features 1–5).
   Survey depends on full-frame/history; deauth depends on survey targets; PMKID reuses
   deauth trigger and full-frame RX.
3. **BLE chain:** TX infra → scanner/spam → GATT explorer (features 6–7).
4. **Card/IR:** RC522 driver → ISO14443A toolkit; IR profiles depend on storage.
5. **Network:** core sockets/tools → HTTP/TLS (feature 10), independent of attack radio roles
   but sharing the single-radio arbiter.
6. **System/Files/Lab:** storage → files/crypto/system; lab completion independent.
7. **Integration:** UI/launcher acceptance pass, then docs/HIL review.
8. **V1.1:** raw L2 engine → ARP/DNS/DHCP; AKN-0024 BLE connection flood + probe/beacon
   variants after V1 radio/policies settle; WPS split into AKN-0027 (PIN core, delivered as
   host-verified pure core, ADR-0075) → AKN-0028 (on-air engine + port, host-verified
   bench-only, ADR-0081) → AKN-0034 (WPS UI app + emulator PASS, ADR-0082; HIL-38 not
   run; `docs/wps-format.md`).

---

## 6. Test strategy

### 6.1 Host tests (required for pure logic)
- Byte-level vectors for 802.11 frames, EAPOL/PMKID, BLE advertisements, ARP/DNS/DHCP,
  IR codecs and NDEF/Crypto1.
- State machines for bounded attacks, policy limits, radio arbitration, storage path rules,
  formatting/math (subnet, rates, hashes/encodings).
- No ESP-IDF headers in cores; run with `scripts/test_host.sh`.

### 6.2 Emulator tests
- Run paths with fake port seams (storage image, fake radio/USB/socket/GATT).
- Verify app navigation, confirmation/stop flows, storage persistence, error/unavailable UI.
- Wokwi remains optional (ADR-0017); esp-emulator models ILI9341 only, so the kit image is
  build-verified and not a substitute for kit HIL.

### 6.3 HIL (real breadboard kit)
- Wi-Fi/BLE: second device/phone observes frames/advertisements; owned test AP/client for
  deauth, PMKID and evil twin portal.
- RC522: verified cards, auth/read/write/dump.
- IR: real receiver module model + IR LED driver.
- Lab (AKN-0019 checklist in `docs/VALIDATION.md` §3.10a, not yet run): CP2102 at 3.3 V TTL
  on 38/39 (monitor, send, loopback, auto-baud; 5 V adapter refused); a real I2C device and
  an empty bus on 1/2; GPIO/PWM output and frequency/duty measurement on 38/39 with a
  multimeter/generator and hi-Z release; self-test automated + operator-attested checks and
  report export/read-back on the internal FAT V1 storage (no SD card fitted), clear refusal
  while exported or with no storage.
- Display/input/buzzer/LED: panel orientation/colours and controls on the real board.
- SD card gate is blocked until a card is owned; report as `BLOCKED`, never faked.
- No battery in V1.

Status labels per feature: `PLANNED`, `IMPLEMENTED`, `HOST_VERIFIED`, `SIM_VERIFIED`,
`HIL_VERIFIED`, `BLOCKED`.

---

## 7. Risks and mitigations

| Risk | Impact | Mitigation |
| --- | --- | --- |
| ESP32-S3 promiscuous RX truncation / memory pressure | Capture/parser incompleteness or RAM exhaustion | Full-frame buffer with documented cap and truncation flags; PSRAM/chunked paths; host tests for limits |
| Single radio (Wi-Fi/BLE, monitor/AP/STA exclusive) | Features cannot run simultaneously | Central radio arbiter; UI states limits; V2 ESP-NOW helper nodes for dual-radio scenarios |
| No raw L2 in lwIP | ARP/DNS/DHCP poisoning blocked | V1.1 raw 802.11 L2 engine delivered for ARP (AKN-0022), DNS spoof and bounded DHCP starvation (AKN-0023): pure cores + audited TX/RX port |
| MFRC522 read-only driver / Crypto1 complexity | NFC feature delay or incorrect auth | Dedicated host vectors and incremental driver task; hardware cannot emulate cards (documented) |
| No microSD card in inventory | File/capture capacity limited | Internal flash storage partition + USB MSC export; SD abstraction ready for later card |
| BLE/radio API behavior in ESP-IDF v6.1 | TX timing/error differences | Thin port with fake seam in emulator; HIL with phone scanner; bounded retries/errors |
| IR receiver model / pin conflict | IR learn unreliable | Verify actual receiver module on HIL; IR RX GPIO 48 vs DevKit RGB LED caveat documented |
| RF/regulatory and misuse | Legal/reputational risk | SECURITY_SCOPE boundaries, explicit confirmations, duration limits, no real jamming claim |
| Storage USB MSC interference with running apps | Corruption/data loss | Detach/quiesce storage while exported; atomic writes; refusal paths |
| Firmware image/flash space with added storage partition | Build/flash overflow | Fixed partition budget validation at build; host/emulator partition checks |

---

## 8. Success metrics (realistic)

V1 is successful when, with **existing hardware**:
1. All 12 features meet their acceptance criteria in TASKS.md and are reachable from the UI.
2. Host test suites for every pure core pass with spec-derived vectors; `scripts/test_host.sh`
   green.
3. Emulator scenarios pass where a port seam exists (`scripts/test_emu.sh`); `idf.py build`
   and `scripts/fmt.sh --check` clean.
4. HIL checklist on the breadboard kit passes for the owned hardware: display/input/buzzer/LED,
   IR receiver module + LED, RC522 with verified cards, CP2102 lab UART, Wi-Fi/BLE survey observation
   and owned-target attack tests. SD card item is recorded `BLOCKED` (no card) without
   blocking V1.
5. Storage works end-to-end on internal flash and exports files to a PC over USB MSC.
6. No feature advertises an unsupported capability (MFRC522 emulation, BLE sniffing, real
   jamming, 5 GHz, online cracking); unavailable hardware shows a clear message.
7. Every attack has confirmation, target naming, duration limit, stop path and result feedback.

---

## 9. Explicitly unsupported in V1

- MFRC522 card emulation / UID spoofing (V2 PN532/PN7160); RC522 can only authenticate/read/write
- BLE in-connection sniffing or eavesdropping (V2 nRF/Ubertooth); BLE connection flood in V1.1 is
  limited to one explicit owned device over the BLE app (AKN-0024)
- Real continuous 2.4 GHz RF jamming (802.11 frame flood / channel congestion only, never called
  a jammer; V3 SDR/PA)
- 5 GHz Wi-Fi; true radiotap monitor (promiscuous RX up to 2346 octets, truncated frames flagged)
- WPA3/802.11w PMF bypass (PMF blocks deauth; no SAE capture)
- WPS PIN brute force / on-air WPS attack outside an explicit owned/authorised lab run:
  AKN-0027 delivers the pure host-tested WSC/PIN/lockout core; AKN-0028 adds the on-air
  engine + port; AKN-0034 adds the `WiFi: WPS PIN` app with warning, explicit target/bounds
  confirmation, bounded attempts and immediate stop (PASS in the radio emulator scenario;
  HIL-38 not run). Pixie Dust offline crypto is excluded; V1 survey only observes
  advertised WPS state; see `docs/wps-format.md`
- Raw-L2 network attacks: ARP spoofing/poisoning (V1.1 AKN-0022) and DNS spoofing + bounded
  DHCP starvation (V1.1 AKN-0023) are delivered within SECURITY_SCOPE §3.2/§4.2 limits
  (authorised lab, explicit confirmation, no stealth, no autorun, ≤60 s duration, ARP restore
  on stop/exit, DNS exact A rules only, no rogue DHCP server, no DNSSEC bypass); IPv6 NDP is
  out of scope
- On-device WPA cracking (offline hash export only for PC hashcat -m 22000) and on-device MIFARE
  nested/hardnested key recovery (PC only, from captured data)
- Single radio cannot run two Wi-Fi roles (AP/monitor/STA) or BLE scan + TX simultaneously
- GSM/IMSI capture or cellular interference
- microSD storage (no card owned; internal FAT storage + USB MSC in V1, SD card not required)
- Battery operation, charger, fuel gauge, custom PCB, enclosure (V4; USB powered in V1)
- USB host/flash-drive mode (V2)
- Module bus, PN532, CC1101, nRF, SDR, logic analyser, oscilloscope, 2.8" ILI9341
- HTTPS interception/transparent credential capture, HTTP POST/upload, TLS trust changes or
  certificate installation, file encryption/compression/cloud upload, web vulnerability scanning

---

**V2 (separate):** the next milestone — ESP32-C3 ESP-NOW helper nodes with existing spare parts only — is planned in [V2_PLAN.md](V2_PLAN.md); V1 scope above is unchanged.
