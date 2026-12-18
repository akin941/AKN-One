# TASKS — AKN ONE V1 implementation backlog

**How to use this file.** Work top to bottom. Take exactly one task, satisfy every
acceptance criterion, stop, and let it be reviewed. Do **not** batch tasks. Do **not**
implement anything a later task owns — an unused abstraction created early is a defect.

Every task is sized for one focused session. If it turns out larger, stop and split it.

**Legend.** `Status`: PLANNED / IN PROGRESS / IMPLEMENTED / HOST_VERIFIED / SIM_VERIFIED /
HIL_VERIFIED / BLOCKED. `Deps` = tasks that must complete first. `AC` = acceptance criteria.
Definition of done also requires [PROJECT.md §8](PROJECT.md). V1 uses the existing hardware
inventory only ([Baslangıc.md](Baslangıc.md) §3).

---

## V1 foundation

### AKN-0001 — Wi-Fi attack infrastructure (existing skeleton)

**Status.** HOST_VERIFIED — spec-correct 24-octet frame builder (deauth/disassoc/probe), radio port with esp_wifi_80211_tx + monitor/channel, host byte vectors green, radio policy check (ADR-0049, `scripts/check_radio_policy.py`) green; HIL on the real radio belongs to AKN-0006.
**Goal.** Provide the shared Wi-Fi attack foundation: pure 802.11 management-frame construction and a thin ESP32-S3 radio port for monitor/promiscuous receive and frame transmission.
**Files.** existing `wifi_attack` component: `core` frame builder (`dot11_mgmt.c`, public header), `port/wifi_attack_port.c`; host test `test_dot11_mgmt.c`; ADR-0049; `scripts/check_radio_policy.py` (replaces `check_radio_rx.py`).
**Deps.** none.
**AC.**
1. Pure builder builds valid deauth, disassoc, probe request/response frames with correct MAC addresses, frame control, reason/status code and IEs; host byte-level vectors pass.
2. Monitor/promiscuous enter/exit and channel set are exposed through a bounded radio API with start/stop symmetry and no radio activity before start.
3. `esp_wifi_80211_tx()` sends exactly the built bytes; errors map to project error codes; TX refuses closed/invalid state.
4. Radio lock (`check_radio_rx.py`) is replaced by the ADR-approved TX-capable policy in the same change; SSID/PMK/EAPOL data are never stored in frame builders.
5. Layer check green; no GPIO or pin constants in the component.
**Tests.** HOST (frame vectors) · EMU (no radio, port compile only) · HIL (later tasks observe frames).
**Out of scope.** Specific attack apps; full-frame capture buffer (AKN-0004).

### AKN-0002 — Internal-flash storage backend

**Status.** HOST_VERIFIED — 2 MB `storage` partition, flash backend, pure SD-first/flash-fallback selection (ADR-0050). The filesystem was changed from SPIFFS to wear-levelled FAT by AKN-0003 (ADR-0051) so the same partition can be USB-exported; build + 136/136 host tests + 30/30 check green at AKN-0002. Emulator storage-image run and on-hardware check remain.
**Goal.** Make V1 persistent storage work without a microSD card: a dedicated LittleFS/SPIFFS "storage" partition in the 16 MB internal flash behind the existing storage abstraction.
**Files.** existing storage service and storage-medium interface; new internal-flash medium backend; partition table; Kconfig; host/emulator tests.
**Deps.** none.
**AC.**
1. A dedicated "storage" partition is defined in the 16 MB flash table alongside the existing OTA/fwstage layout, with no overlap and build-time size validation.
2. Existing storage API (states, atomic file write, append, list, remove, directories for captures/logs/apps/config/scripts) works unchanged on the flash backend.
3. Medium selection is automatic at init: internal flash when no SD card answers; HW-203 SD remains the same abstraction for when a card is fitted.
4. Power-loss/format/error paths are handled without crash; free-space reporting reflects the flash partition.
5. Emulator test image exercises mount/write/read/list/delete; host test covers core path/name rules.
**Tests.** HOST (path/name/format rules) · EMU (storage image) · HIL (none required without card).
**Out of scope.** USB MSC export (AKN-0003); SD hardware bring-up.

### AKN-0003 — USB MSC storage export mode

**Status.** HOST_VERIFIED — internal-flash `storage` partition migrated to wear-levelled FAT, `akn_usb_msc` generalized to export `fwstage` or `storage` (one volume at a time), storage service EXPORTED state with pure refusal check (`storage_core_export_check`), BUSY refusal for app file calls while exported, Storage app USB export/Stop row and stop-on-leave, ARMED policy in `check_hid_policy.py`, USB emulator image fake MSC substitution (ADR-0051). Verified: firmware + kit build, 136/136 host test binaries, 30/30 checks; usb/fwupdate/storage emulator images built and image contracts checked. NOT run: emulator scenario run (`test_emu.py`, fake host) and HIL PC enumeration.
**Goal.** Expose the device's V1 storage as a USB mass-storage drive on a PC using the existing USB MSC device path, so captured files can be copied off the device.
**Files.** existing USB MSC device component; storage service integration; file/System UI action; host/emulator tests; ADR if policy/partition ownership changes.
**Deps.** AKN-0002.
**AC.**
1. Operator arms export explicitly from the UI; USB stack starts only while armed, never at boot and never unrequested.
2. PC sees one removable drive containing the storage partition; files written by apps are readable and writable by the PC.
3. Storage service is detached or quiesced safely while exported, and re-attached on stop; concurrent app writes are refused/queued with a clear message.
4. Existing firmware-update staging volume path (dormant in V1) is not broken or reused for user storage.
5. Export stop is always available and leaves storage mounted; host/emulator tests cover state machine and refusal paths.
**Tests.** HOST (responsibility/state logic) · EMU (USB test image with fake host) · HIL (enumerate on PC).
**Out of scope.** USB host/flash-drive mode (V2).

### AKN-0004 — Full-frame promiscuous RX buffer and channel/RSSI history

**Status.** HOST_VERIFIED — full-frame RX up to 2346 octets (`AKN_WIFI_FRAME_MAX`) with `wire_len`/`truncated`/`esp_timer` timestamp, truncated captures flagged and never parsed; pure `capture_core` 8-slot record ring (20 KiB budget), `history_core` deterministic 1..14 channel hop + 32-window RSSI/frame history, `pcap_writer` (LINKTYPE_IEEE802_11=105, truthful incl/orig lengths) and service `akn_wifi_capture_visit` zero-copy consumer path; service hops channels with `AKN_WIFI_HOP_MS`; no TX added, radio policy green (ADR-0052). Verified: firmware + kit builds, radio emulator image build, 139/139 host tests, 30/30 checks, and all 6 radio emulator scenarios (fake transport, 154-byte full frames; int_min 224728/224736 >= 200000). NOT run: HIL real-radio capture; PCAP file-export UI (out of scope).
**Goal.** Replace the 128-byte-truncated promiscuous receive assumption with a full-frame capture buffer and a channel/RSSI/acquisition history shared by Wi-Fi features.
**Files.** existing Wi-Fi service/transport and receive dissector; new pure capture/history/PCAP cores (`capture_core.c`, `history_core.c`, `pcap_writer.c`); transport callback changes; host tests (`test_capture_core.c`, `test_history_core.c`, `test_pcap_writer.c`, `test_wifi_svc.c`); emulator fake transport update; ADR-0052.
**Deps.** AKN-0001.
**AC.**
1. Promiscuous RX copies complete 802.11 frames up to the documented maximum frame length, not truncated at 128 bytes; truncated input is flagged, never silently parsed.
2. Channel scanning/hopping and per-channel RSSI/frame-count history are maintained in a bounded ring with deterministic timestamps.
3. Capture path can feed the existing frame parser and a PCAP export writer without copying through the UI task; memory use stays within the documented budget.
4. No transmit path is added by this task; radio state start/stop remains explicit and symmetric.
5. Host tests validate capture record layout, truncation flags and history math; emulator uses fake frames.
**Tests.** HOST · EMU (fake transport).
**Out of scope.** Attack actions, pcap file export UI (feature tasks).

### AKN-0010 — BLE TX / advertising infrastructure

**Status.** HOST_VERIFIED — new L3 `components/akn_ble_attack`: pure `adv_build` (Flags, 16/128-bit UUID lists, Local Name, Manufacturer Data, Service Data, iBeacon, Eddystone-URL/UID; 31-octet bound) and pure `adv_policy` (fixed interval/duration/burst/start-rate limits + single-radio scan-vs-adv arbiter), NimBLE non-connectable advertising port in `port/` (lazy, never at boot, symmetric stop), radio policy `TX_CALLS`/`ble_hs_` update and ADR-0049 amendment, sdkconfig broadcaster + controller-adv enable, ADR-0053; radio emulator image fourth substitution (`akn_ble_attack` fake port seam, ADR-0032/0033 amended). Verified: firmware + kit + radio emulator builds, host tests (builders byte vectors + policy/arbiter), `scripts/check.sh`; NOT run: HIL/phone observation (on-air gate belongs to AKN-0011), emulator scenario run (no new scenario file).
**Goal.** Add a thin BLE transmit/advertising port and pure advertisement builders so BLE spam/spoofing features can transmit valid advertisements while keeping existing scan-only behavior intact.
**Files.** existing BLE service/transport; new pure advertising builder; BLE TX port; policy/limit core; host tests; emulator tests; update radio lock in ADR.
**Deps.** none.
**AC.**
1. Pure builders produce valid advertising payloads: flags, service UUID list, local name, manufacturer data, iBeacon and Eddystone frame layouts; host byte vectors pass.
2. Port starts/stops non-connectable advertising at a caller-specified interval through the BLE stack; start/stop is symmetric and never starts at boot.
3. Rate/duration limits are enforced by a pure policy core; callers cannot exceed configured limits.
4. Radio receive-only lock is updated in the same ADR-approved change; scanning remains passive and unaffected.
5. Emulator compiles the port with a fake seam; host tests cover builders and policy.
**Tests.** HOST · EMU.
**Out of scope.** Spam app UI/presets (AKN-0011); connection flood (V1.1).

### AKN-0013 — RC522 Crypto1/MFAuthent offensive driver

**Status.** HOST_VERIFIED — RC522 driver gained MFAuthent (0x0E, Key A/B, 6-byte key, separate `rc522_auth_result_t`), Crypto1-off, 16-byte block READ (0x30) and two-phase WRITE (0xA0); pure `mifare.c` owns Mini/1K/4K geometry, sector/block mapping, access-bit decode and permission tables, the default key dictionary, dictionary auth/dump flow with card-removal/timeout abort, trailer-write gating (`trailer_armed`, refused by default) and the `akn-mifare 1` dump text (`captures/mf_NNNN.mfd`); service API and NFC app MIFARE tools (dictionary dump with storage save, confirmed block write, double-confirmed ARM trailer write, honest "No emulation (RC522)" row). Crypto1 is performed by the MFRC522 hardware, not software. Fake MFRC522 models Classic MFAuthent/READ/WRITE; new host suite `test_mifare.c` covers codec vectors, geometry, access bits, dictionary/fake-card flows, timeouts/removal and register/SPI transaction boundaries; existing tests adjusted only for the Classic view's new row. Type 2 NDEF/identify unchanged; no card emulation/UID spoofing; ADR-0054. NOT run: HIL on a real RC522 and verified cards.
**Goal.** Replace the deliberately read-only RC522 behaviour with a driver supporting MIFARE Classic authentication and block read/write, plus hooks for dictionary auth and dump flows.
**Files.** existing NFC service/RC522 pure core and transport; new Crypto1/auth and block R/W functions; host tests with known vectors; ADR for the read-only policy change.
**Deps.** none.
**AC.**
1. Driver authenticates ISO14443A MIFARE Classic sectors with supplied 6-byte keys (Crypto1/MFAuthent sequence) and reports auth success/failure distinctly.
2. Block read/write works for documented data blocks; sector trailer writes are gated and refused unless explicitly armed and confirmed.
3. Operations have timeouts and abort cleanly on card removal; no card emulation or UID spoofing is added (hardware cannot).
4. Pure Crypto1/PRNG/parity logic is host-tested against known vectors; hardware SPI transaction boundaries are covered by port tests.
5. Type 2 NDEF read/write path and existing tag-identify behaviour remain working; `check_lf_ro.py`-style locks are not weakened outside the approved ADR.
**Tests.** HOST · HIL (real RC522 and verified cards).
**Out of scope.** Card emulation (V2 PN532/PN7160); nested/hardnested on-device recovery.

### AKN-0019 — Hardware Lab & Diagnostics completion

**Status.** HOST_VERIFIED — kit acceptance wiring (ADR-0055): `lab_uart_level_mv` board fact
validated (`akn_board_validate` + shared `akn_lab_uart_pins_ok()`), 5 V refused before any pin
is held/driver opened and shown as `pins not offered, 3.3 V only`; kit map has no module ID
EEPROMs (0x50/0x51 ordinary I2C) and its RC522 is on SPI (`akn_board_nfc_on_i2c()` false → 0x24
not refused); empty I2C 1/2 scan reports cleanly; only 38/39 offered as GPIO/PWM/measure pins
(40/41/42 refused as RC522-owned/unwired), confirmation + hi-Z release unchanged; self-test
export distinguishes absent storage (`AKN_ERR_STATE`, `No storage`) from USB-exported storage
(`AKN_ERR_BUSY`, `Storage exported`) on V1 FAT storage, flash-readonly rule preserved; host
suites extended for kit pin classification/I2C/UART/GPIO and export UI; firmware + kit builds,
142/142 host tests and 30/30 checks green; `check_pins.py` green; kit HIL checklist recorded
(not run) in `docs/VALIDATION.md` §3.10a. NOT run: kit HIL (CP2102 loopback/auto-baud, real I2C
device, bench measurement, report export on internal FAT). ADR-0055.
**Goal.** Bring the existing lab/diagnostics components to V1 acceptance on the breadboard kit: UART console, I2C scan, GPIO/PWM/frequency measurement and self-test, with honest pin availability.
**Files.** existing lab/diagnostic/board components and apps (GPIO, I2C, SPI, UART, Self-Test); board classification/kit fixups; host tests; HIL checklist.
**Deps.** none (AKN-0002 optional for report export).
**AC.**
1. UART console (monitor/send/loopback/auto-baud) works on lab UART 38/39 with CP2102 at 3.3 V TTL and refuses unsupported pin/level use.
2. I2C scan/report works on pins 1/2 when a device is present and reports an empty bus cleanly when not.
3. GPIO/PWM output and frequency/duty measurement work on offered lab pins with confirmation and safe release to hi-Z.
4. Self-test runs automated checks and operator-attested checks on the kit; report export works using V1 storage when available.
5. No GPIO numbers outside board source; host tests cover pin classification and view logic.
**Tests.** HOST · EMU · HIL (CP2102, I2C device, bench measurement).
**Out of scope.** New lab hardware or oscilloscope-level features.

---

## V1 Wi-Fi features

### AKN-0005 — Wi-Fi Survey & Security Analyzer

**Status.** HOST_VERIFIED — feature 1 delivered (ADR-0056): pure `sec_audit` core parses RSN/WPA/WPS elements and capability (cipher suites, AKM, PMF MFPC/MFPR, open/WEP flags, WPS presence/enabled/locked/configured, malformed/truncation flags) with observation-only findings; `dot11_frame` exposes the IE section/capability; `survey` keeps a bounded 32-entry AP table (SSID copy, channel, 2.4 GHz band, PHY, RSSI, first/last capture timestamp, audit). `wifi_log` v2 writes/reads back per-AP/security lines and the save worker compares the parsed survey field for field plus hash; the existing `app_wifi` (category `WiFi`, BLE views kept) adds the custom AP list, full AP detail screen, History channel/RSSI bar graph and keeps the save action; identifiers stay screen/storage-only and never enter console logs. Verified: firmware + kit + radio emulator-image builds, 144/144 host tests (`test_sec_audit`, `test_wifi_log` round-trip, `test_wifi_survey`, `test_ui_wifi` 240×240, `test_akncard` v2) and 30/30 `scripts/check.sh`. NOT run: radio emulator scenarios (pinned esp-emu not cached here; fake beacons/TOMLs updated) and HIL with real APs.
**Files.** existing Wi-Fi survey/dissector cores and service; new security-audit pure core (RSN IE, WPS IE, AKM/cipher/PMF); new V1 app; host tests; emulator tests; save to V1 storage.
**Deps.** AKN-0004.
**AC.**
1. AP list shows SSID, BSSID, channel, RSSI, PHY/band and first/last seen; channel/RSSI history graph is available from the capture history.
2. Security audit parses RSN/WPA IEs and reports cipher suites, AKM, PMF (802.11w) capability/required, WEP/open flags and WPS presence/enabled state.
3. Findings use careful wording ("WPS enabled", "PMF absent", "open") and never claim a vulnerability that was not observed.
4. Survey can be saved to V1 storage and read back; identifiers stay on screen/storage, not console logs.
5. Host tests validate IE parsing on spec-derived vectors; emulator uses fake frames.
**Tests.** HOST · EMU · HIL (real APs).
**Out of scope.** Active probing or authentication.

### AKN-0006 — Wi-Fi Deauth/Dissoc attack

**Status.** HOST_VERIFIED — feature 2 delivered (ADR-0057): pure `deauth_ctrl` core (target BSSID + client/ broadcast, channel, reason code, bounded interval/duration, caller-supplied time/TX callback; IDLE→CONFIRMED→RUNNING→STOPPED with done/user/error/timeout stop reasons and frames-sent/elapsed/remaining counters); `akn_wifi_attack` port adds lazy `open(channel)`/`close()`, channel retune, symmetric promiscuous monitor toggle, TX ok/error counters and safe close; `survey` remembers a bounded 4-client MAC list per AP for target selection; new `app_wifi_attack` (id `deauth`, title `WiFi: Deauth`, category `WiFi`) selects AP/AP+client or channel broadcast, mode/reason/interval/duration, confirms with BSSID/MAC + parameters + WPA3/802.11w PMF warning, shows sent/elapsed/remaining/channel/mode and stops on BACK/OK/app exit (radio closed, no background tick). Verified: firmware + kit builds, 146/146 host tests (`test_deauth_ctrl` state/byte vectors, `test_wifi_survey` clients, `test_ui_wifi_attack` 240×240 incl. stop/error/duration/exit and no-identifier logs), `scripts/check.sh`; NOT run: HIL client disconnect on an owned network, radio emulator scenarios/TOML launcher-row updates (new app adds a launcher row).
**Goal.** Deliver feature 2: targeted/broadcast deauth and disassociation against authorised APs/clients, with reason code, duration limit and stop.
**Files.** `wifi_attack` pure deauth/dissoc controller loop; frame builder extensions if needed; new app UI; host tests; HIL checklist.
**Deps.** AKN-0001, AKN-0004, AKN-0005 (target selection).
**AC.**
1. User selects a target from the survey (AP/client pair) or broadcast on a channel, and chooses reason code, interval and bounded duration.
2. Explicit confirmation names target BSSID/MAC and duration before TX starts; BACK/stop stops immediately and returns the radio to a safe state.
3. Counters show frames sent, interval, elapsed/remaining time and stop reason; no hidden background continuation.
4. UI warns that WPA3/802.11w PMF prevents deauth and labels the active mode honestly.
5. Pure controller/state tests and frame byte vectors pass; HIL observes client disconnection on an owned test network.
**Tests.** HOST · HIL.
**Out of scope.** PMF bypass; WPS attacks (V1.1).

### AKN-0007 — Beacon Spam / Probe Request Flood

**Status.** HOST_VERIFIED — feature 3 delivered (ADR-0058): pure builders `dot11_beacon_build` (24-byte header + 12-byte fixed parameters: LE64 timestamp, LE16 beacon interval, LE16 capability + SSID/supported-rates/DS-channel IEs) and `dot11_probe_build` (wildcard or raw SSID, explicit channel) in `akn_wifi_attack`; pure `flood_ctrl` core (modes BEACON_FIXED list / BEACON_RANDOM generated SSID + random local BSSID / PROBE_WILDCARD / PROBE_LIST; interval 10–1000 ms, duration 100–60000 ms, channel 1–14 single or hopping list with dwell 100–10000 ms; caller-supplied `now_us`, TX and channel callbacks; IDLE→CONFIRMED→RUNNING→STOPPED with done/user/error/timeout, frames-sent/elapsed/remaining/counter state; xorshift32 SSID generator over fixed 36-char alphabet length 4–16); new `app_wifi_beacon` (id `beacon`, title `WiFi: Beacon/Probe`, category `WiFi`) selects mode, bounded preset SSID count, single channel or hop presets (`1,6,11`, `1-13`), rate and duration, confirms with mode/channel/rate/duration and the honest `frame-level spam — not continuous RF jamming` wording, shows active mode/current channel+hop/SSID class/rate+duration/sent/elapsed/remaining/`BACK stops now`, stops on BACK/OK or app exit closing the radio and cancelling the 10 ms tick (no background run); preset SSID names are screen-only and never logged; no new radio calls or policy allowances. Verified: firmware + kit builds, 148/148 host tests (extended `test_dot11_mgmt` beacon/probe byte vectors and invalid args, new `test_flood_ctrl` config/state/rate/duration/timeout/hop/random/list/probe/error tests, new `test_ui_wifi_beacon` 240×240 incl. vectors, hops, stop/done/error/exit, honest label and no-SSID logs), `scripts/check.sh`; explicit launcher-row references in 7 emulator TOMLs updated (Settings 28, Storage 29, Modules 27); NOT run: HIL observed frames on a second device, radio emulator scenarios (remaining UP-walk TOMLs were already stale from AKN-0006).
**Goal.** Deliver feature 3: configurable beacon spam and probe request flood with bounded rate, duration and stop.
**Files.** `wifi_attack` pure builders for beacon and probe-request frames; flood controller core; app UI; host tests; HIL checklist.
**Deps.** AKN-0001, AKN-0004.
**AC.**
1. Builders generate valid beacon frames (fixed parameters + SSID/IE) and probe requests (wildcard or SSID list) with host byte vectors.
2. App supports fixed SSID list, random/generated SSID mode and probe flood mode with configurable rate/burst interval and bounded duration.
3. Explicit confirmation and stop path; counters show frames sent and elapsed time; radio channel selection is visible.
4. UI states this is frame-level spam, not continuous RF jamming.
5. Host tests cover builders, SSID limits and rate math; HIL observes frames on a second device.
**Tests.** HOST · HIL.
**Out of scope.** True RF jamming; deauth (AKN-0006).

### AKN-0008 — Evil Twin + Captive Portal

**Status.** HOST_VERIFIED — feature 4 delivered (ADR-0059): pure `portal_core` (two embedded templates `Wi-Fi login` / `router update` with POST `/submit` `username`/`password` fields, bounded urlencoded form parsing into ≤8 named fields, HTML escaping, capture-line formatting with `\`/`"`/`\xNN` value escapes) and `captive_dns_core` (uncompressed question parser, A queries answered with the portal IP 192.168.4.1 at TTL 0, other types NOERROR-empty, RD copied, trailing bytes tolerated) and `portal_ctrl` (IDLE→AP_STARTING→AP_UP→STOPPED, config validation SSID 1–32/channel 1–14/open or WPA2 PSK 8–63 printable/template, client and capture counters, user/error stop, caller-supplied clock) in `akn_wifi_attack`; target-only port `port/wifi_ap_port.c` (softAP with open or WPA2, `esp_http_server` wildcard GET portal + POST `/submit` with 1–2048 body bound and client IP from `getpeername`, lwIP UDP/53 socket bound to the AP address; symmetric close and partial-failure teardown; never starts at boot) with `esp_wifi_set_config`/`esp_wifi_ap_get_sta_list` added to the radio-policy allowlist and unit-tested; SPSC capture queue and worker in `portal_store` writing `captures/portal_NNNN.txt` through the storage API with honest timestamp/client/field lines and explicit Busy/I/O errors; new `app_wifi_evil_twin` (id `eviltwin`, title `WiFi: Evil Twin`, category `WiFi`) selects survey SSID or manual SSID (bounded alphabet editor), channel 1–14, open/WPA2 with password editor, template; confirmation names SSID/channel/security/template plus `captures are saved to storage` and the single-radio warning `same radio cannot run evil twin AP and deauth/monitor together`; running screen shows AP state/channel/security/SSID/portal `192.168.4.1`/clients/captures saved/save error/`BACK stops now`; BACK/OK or app exit stops tick, AP, HTTP and DNS with no background run. Verified: firmware + kit builds (espressif/idf:v6.1 Docker), 152/152 host tests (new `test_portal_core`, `test_captive_dns_core`, `test_portal_ctrl`, `test_ui_wifi_evil_twin` 240×240 incl. editors, confirm line-fit, captures/naming/error paths, WPA2, stop and running-exit, no-secret logs), `scripts/check.sh` 30/30 (incl. radio policy unit tests); explicit launcher-row references in 5 emulator TOMLs shifted (Settings 29, Storage 30); NOT run: HIL real phone association + portal POST verification (and emulator scenarios, which have no AP/HTTP/DNS fake substitution).
**Goal.** Deliver feature 4: rogue AP with HTTP captive portal and DNS redirect to capture submitted credentials on authorised networks.
**Files.** `wifi_attack` AP-mode port, HTTP server, DNS redirect core/port; portal template core; capture store; app UI; host tests; emulator tests; HIL checklist.
**Deps.** AKN-0001, AKN-0002, AKN-0005 (SSID/channel selection).
**AC.**
1. User selects SSID/channel/security mode, chooses a built-in or user-stored portal template, confirms and starts the AP; stop tears down AP/HTTP/DNS cleanly.
2. HTTP server serves the portal and records form submissions with timestamp and client address into V1 storage; DNS redirect sends client queries to the device portal address.
3. UI displays connected clients and captures; captures are readable from the file manager.
4. UI/documentation states the single-radio limit: the same radio cannot run evil twin AP and deauth/monitor simultaneously.
5. Pure template/form-parsing tests pass; emulator covers AP/http/dns state without radio; HIL verifies association and portal submission from a phone on an owned network.
**Tests.** HOST · EMU · HIL.
**Out of scope.** HTTPS interception, simultaneous multi-radio operations, stealth/auto-run.

### AKN-0009 — PMKID / EAPOL 4-way capture, trigger and export

**Status.** HOST_VERIFIED — feature 5 delivered (ADR-0060): pure `eapol_core` in `akn_wifi` (802.11 data-frame LLC/SNAP `AA AA 03 00 00 00 88 8E` + EAPOL-Key dissection, M1–M4 classification from install/ack/secure/mic bits, replay counter/nonce/MIC, PMKID KDE `0xDD 0x14 00 0F AC 04`, ToDS/FromDS AP/STA mapping, QoS header handling, WPA3/SAE/protected/non-EAPOL frames skipped, survey SSID lookup, M1–M4 pairing with message pairs 00/01/02/03) and pure `wpa22000` writer + strict read-back validator (`WPA*01*PMKID*AP*STA*ESSID***` / `WPA*02*MIC*AP*STA*ESSID*ANONCE*EAPOL*PAIR`, lowercase hex); `akn_wifi_attack` adds pure `trigger_ctrl` wrapping the AKN-0006 deauth controller with a short policy (interval 100–1000 ms, duration 0.5–3 s, reason 7, same confirmation/PMF wording and immediate stop) and the attack port gains a bounded 4-frame promiscuous RX queue; `wifi_svc` gains pinned-channel capture. New `app_wifi_pmkid` (id `pmkid`, title `WiFi: PMKID/Handshake`, category `WiFi`) selects a survey AP/channel, Passive or 1/2/3 s trigger mode, confirms with SSID/BSSID/channel/mode plus the single-radio and `WPA3/802.11w PMF blocks deauth` lines, captures passively via pinned `akn_wifi_capture_visit` or via trigger + port RX, and shows frames/EAPOL counters, captured type (PMKID vs handshake), export path (`captures/<ssid>_<bssid4>_<pmkid|hs>_NNNN.{22000,pcap}`) and the `cracking is a PC task` note; `pmkid_store` writes through the existing `pcap_writer` + storage API and reads both files back to validate before success (Busy/State/read-back errors shown, no partial files, no identifiers in logs); BACK/OK or app exit stops the burst/radio/tick with no background run. Verified: firmware + kit builds (espressif/idf:v6.1 Docker), 156/156 host tests (new `test_eapol_core`, `test_wpa22000`, `test_trigger_ctrl`, `test_ui_wifi_pmkid` 240×240 incl. passive PMKID export, M1+M2 handshake pair, broadcast/timeout, open failure, storage busy, exit and no-identifier logs), `scripts/check.sh` 30/30 (radio policy/layers green; no new radio calls); explicit launcher-row references in emulator TOMLs shifted (Settings 30, Storage 31, Modules 28); NOT run: HIL on an owned WPA2 network (real PMKID/handshake capture, PC hashcat reading the export and pcap parsing) and emulator scenarios (no fake attack-port RX substitution).
**Goal.** Deliver feature 5: capture PMKID and EAPOL 4-way handshake frames, optionally trigger a handshake, and export hashcat 22000 and pcap files.
**Files.** `wifi_attack` pure EAPOL/PMKID parser + hashcat-22000/pcap writers; capture/trigger controller; storage integration; app UI; host tests; HIL checklist.
**Deps.** AKN-0001, AKN-0002, AKN-0004, AKN-0005.
**AC.**
1. Parser extracts PMKID from EAPOL-Key M1 and 4-way handshake messages (M1–M4) from full frames, with host vectors for both.
2. Trigger mode sends bounded deauth frames to an authorised client/AP to elicit a handshake, with wrapper of AKN-0006 policy and stop.
3. Export writes valid hashcat mode 22000 lines and pcap files to V1 storage; exported file is read back and validated.
4. UI shows captured SSID/BSSID/type (PMKID vs handshake) and export path; offline cracking is explicitly a PC task.
5. Single-radio use is documented (capture/trigger are not simultaneous with AP mode).
**Tests.** HOST (parser/export vectors) · HIL (owned WPA2 network; verify hashcat reads export and pcap parses).
**Out of scope.** On-device cracking; WPA3 SAE.

---

## V1 BLE features

### AKN-0011 — BLE Scanner + Advertising Spam

**Status.** HOST_VERIFIED — feature 6 delivered (ADR-0061): `ble_adv` parses flags, 16/128-bit UUID lists and Service Data, exposes `ble_adv_parse_ad()` and detects iBeacon (`4C 00 02 15`) and Eddystone-UID/URL/other (`AA FE` + frame type) through `ble_beacon_t`/`ble_beacon_str()`; `ble_svc_on_report_at()` extends the passive scan table with `last_seen_ms`, `seen_count` and the latest raw AD (≤31 octets). New pure `ble_spam_ctrl` in `akn_ble_attack` provides the five modes (`adv_flood` random Flags/UUID16/UUID128/neutral name/manufacturer mix, `uuid_spam` 16/128-bit lists, `name_spoof` neutral/example names only — no real brand names, `ibeacon` UUID/major/minor/TX and `eddystone` URL/UID), defaults plus two presets, payloads built with `adv_build`, AKN-0010 policy limits (interval 100–10240 ms, duration ≤60 s, burst ≤32, start rate, 1 s cool-down) applied through the scan↔adv arbiter, caller-supplied `now_us`, IDLE→CONFIRMED→RUNNING→STOPPED state machine with done/user/error/burst stop reasons, sent/elapsed/remaining counters and a TX callback; changed payloads consume burst via `ble_radio_adv_renew_payload()` while an unchanged payload reuses the configuration. New `app_ble` (id `ble`, title `BLE: Scanner/Spam`, category `Bluetooth`) shows the passive scanner list (address, type, name, RSSI, last seen, seen count), a detail screen for parsed AD fields (flags, UUID16/UUID128, manufacturer/service data, iBeacon/Eddystone), an advertising-spam setup (mode, preset, interval, duration, burst, start), a confirmation naming mode/rate/burst/duration and `TX while scanning is not possible`, a running screen (mode, rate/burst, sent, elapsed/remaining tenths, `scan off: TX owns radio`, `BACK stops now`) and a stopped screen; BACK/OK or app exit stops TX and the tick, closes the advertising port and resumes the passive scan on return; never starts at boot. Scan and TX are mutually exclusive: the app stops the scan and releases scan ownership before a confirmed start, TX is refused while the scan owns the radio, and the scan resumes after stop/error/done. Logs carry counts, modes and error labels only — no device names, addresses or payload bytes. Verified: firmware + kit builds (espressif/idf:v6.1 Docker), 158/158 host tests (extended `test_ble_adv`/`test_ble_svc`, new `test_ble_spam_ctrl` payload/preset/policy/state vectors, new `test_ui_ble` 240×240 with fake scan/attack/tick ports covering scanner/detail, setup/confirm, running counters, stop/done/error/exit, scan stop/resume and no-identifier logs), `scripts/check.sh` 30/30 (radio policy/layers green; no new radio calls); explicit registry/launcher references in emulator TOMLs updated best-effort; NOT run: HIL observation of advertisements with a phone BLE scanner and emulator scenarios.
**Goal.** Deliver feature 6: scanner view plus advertising spam with adv/UUID/device spoofing and iBeacon/Eddystone broadcasting.
**Files.** existing BLE scan core/service; new spam controller/presets in pure core; app UI; host tests; emulator tests; HIL checklist.
**Deps.** AKN-0010.
**AC.**
1. Scanner shows address, address type, name, RSSI, last seen and parsed advertisement fields; passive scan only.
2. Spam modes: advertisement flood, UUID spam, device-name spoof, iBeacon and Eddystone broadcast; parameters/rates bounded and visible.
3. Explicit confirmation and stop; counters show advertisements sent and elapsed time; radio scan is stopped while TX is active.
4. Host tests validate payload vectors, preset generation and rate policy; HIL observes advertisements with a phone BLE scanner.
**Tests.** HOST · EMU (fake seam) · HIL.
**Out of scope.** Connection flood (V1.1); sniffing/eavesdropping (V2).

### AKN-0012 — BLE GATT Explorer

**Status.** HOST_VERIFIED — new L3 `components/akn_ble_gatt`: pure `gatt_core.c` (16/32/128-bit UUID text formatting, property bit-mask decode, bounded service/characteristic model, list/value formatting, `IDLE→CONNECTING→DISCOVERING→READY→DISCONNECTED` state machine with wrap-safe connect/discovery timeouts, user cancel and remote/error disconnect) + NimBLE GATT client port in `port/ble_gatt_port.c` (lazy host, `ble_gap_connect`/`ble_gap_terminate`/`ble_gap_conn_cancel`, `ble_gattc_disc_all_svcs`/`ble_gattc_disc_all_chrs`, explicit `ble_gattc_read`, no writes/pairing/notify-subscribe; `sdkconfig.defaults` adds `CONFIG_BT_NIMBLE_ROLE_CENTRAL=y` and `CONFIG_BT_CTRL_BLE_MASTER=y`); radio policy extended so `ble_gap_connect`/`ble_gap_terminate`/`ble_gap_disc*`/`ble_gattc_*` are allowed only under `akn_ble_gatt/port` (receive transports unchanged; shared arbiter gains `BLE_RADIO_CONNECT`, scan stops while connected); `app_ble` gains the GATT Explorer flow from the scanned-device detail (explicit `connect to <addr>` confirm, service/characteristic lists with properties, explicit read confirm + logged result, BACK/timeout disconnect, scan resume, no device identity in logs); host `test_ble_gatt` + extended `test_ble_adv_policy`/`test_ui_ble` (240×240); radio emulator image fifth substitution `akn_ble_gatt` fake port seam (ADR-0062) with scenario `test/emu/radio/v10-ble-gatt.toml`; ADR-0062 + docs. Verified: host tests, firmware + kit + radio emulator builds, `scripts/check.sh`. NOT run: HIL against an owned BLE peripheral (real connect/service discovery) and the new emulator scenario.
**Goal.** Deliver feature 7: connect to an owned BLE device and enumerate its GATT services and characteristics.
**Files.** BLE GATT client port; pure service/characteristic formatting core; app UI; host tests; emulator tests with fake GATT; HIL checklist.
**Deps.** AKN-0010.
**AC.**
1. User selects a scanned device, connects, discovers services and characteristics (UUIDs and properties) and disconnects cleanly on BACK/timeout.
2. Only owned/target devices: explicit target selection and confirmation; connection timeout and disconnect are always available.
3. UI lists services/characteristics with properties; read of a characteristic is optional, explicit and logged with result (no hidden writes).
4. Host tests cover UUID/format/view logic; emulator uses fake GATT responses; HIL verifies against an owned BLE peripheral.
**Tests.** HOST · EMU · HIL.
**Out of scope.** Writes/exploitation, pairing attacks, concurrent scanning.

---

## V1 NFC/RFID and IR features

### AKN-0014 — NFC/RFID ISO14443A Toolkit app

**Status.** HOST_VERIFIED — TAG view identifies UID (with length), ATQA, SAK and inferred type with `nfc_tech_label()` / `nfc_tech_tools()` (`MIFARE Classic 1K/4K/Mini`, `NTAG213/215/216`, `Ultralight`, generic `Type 2`, `unknown`/`unsupported (ISO-DEP)` never guessed); type-based actions (Type 2: NDEF records, `Write URI`, `Save dump`; Classic: `MIFARE tools`). Type 2 NDEF shows the CC-derived capacity (`NDEF cap`), reports too-big/protected/verify/tag-gone outcomes in the `Status` row, and host tests cover capacity boundary, read-only/malformed CC refusals, WRITE status-NAK/ACK failure, locked pages caught by read-back and card vanish (existing writer core was sufficient; no protocol change). MIFARE Classic flow: 13-key documented dictionary, sector auth, per-block `Read block <n>` / `Write block <n>` with trailer double-confirm, full dump as `captures/mf_NNNN.mfd` in `akn-mifare 2` format with UID/ATQA/SAK/tech/geometry/`date uptime <s>s`/found keys/per-sector `ok|fail`/blocks; strict incremental `mifare_dump_parse()` and worker read-back/compare verify (`mifare saved <name> read back match`); app + tag views state `No card emulation (MFRC522)` and `Nested/hardnested: PC only`. Host suites extended: `test_nfc_ident` (labels/tools/1K/4K/NTAG/unknown), `test_nfc_writer` (ACK refusal), `test_mifare` (dump metadata, parser round-trip chunked, malformed rejection), `test_ui_nfc` and `test_ui_narrow_nfc` (240×240 flow, status/capacity/notes/block read); firmware + kit builds and `scripts/check.sh`. NOT run: HIL with a real RC522 and verified card types (card types present are not yet known); no card emulation/UID spoofing/DESFire/LF; ADR-0063.
**Goal.** Deliver feature 8: identify UID/ATQA/SAK, read/write Type 2 NDEF, and perform MIFARE Classic dictionary auth + block read/write + dump.
**Files.** existing NFC service/Type 2 cores; RC522 driver from AKN-0013; new dictionary/auth/dump core; new app UI; storage save; host tests; HIL checklist.
**Deps.** AKN-0002, AKN-0013.
**AC.**
1. Tag view identifies UID, ATQA, SAK and inferred tag type; unsupported/unknown tags are labelled, not guessed.
2. Type 2 (NTAG/Ultralight) NDEF read/write handles valid NDEF messages and reports capacity/errors.
3. MIFARE Classic flow authenticates using a bundled known/default key dictionary (small, documented), reads/writes selected blocks and writes a full dump to V1 storage with metadata.
4. UI clearly states card emulation is not supported on MFRC522 and that nested/hardnested recovery is a PC/offline task.
5. Host tests cover identify/NDEF/block/dump pure cores; HIL verifies with the real RC522 and card types present (type documented).
**Tests.** HOST · HIL.
**Out of scope.** Card emulation, UID spoofing, LF 125 kHz, DESFire.

### AKN-0015 — IR Learn/Replay + profile manager

**Status.** HOST_VERIFIED — Learn view captures RMT RX frames decoded by the existing NEC/NECX/RC5/RC6/SIRC decoders (raw shown as `unknown (raw)`), lists protocol/address/command, carrier and duration count, and OK on a capture opens a detail view with Protocol/Address/Command/Carrier/Durations and the selectable mark/space raw timing list (scrollable on 240×240); `Learn` starts/cancels listening, a target 200 ms tick times out an idle session after 15 s and cleans RX (`irapp: learn timeout`), capture resets the deadline. Replay keeps the gate and confirmation (`Own devices only`), adds a worker-owned stop path (`akn_ir_transmit_stop()` aborts RMT within 20 ms; `AKN_IR_EVT_TX_STOPPED`, `Stop TX` row, `irapp: send stopped`) and shows `TX status` (idle/sending/sent/stopped/failed/busy/no transmitter) on screen plus logs. Profile manager: `ir_profile.c/h` validates 1–29-char `[A-Za-z0-9._-]` bases (no leading `.`) and case-insensitive conflicts; app lists/saves-as/renames/deletes `captures/<base>.ir` via public `akn_storage_rename()`, modal name editor, delete confirmation, invalid-name reasons, and clear `storage busy: exported over USB` status/log on EXPORTED/BUSY. Hardware is optional per direction: `akn_ir_rx_available()`/`akn_ir_tx_available()`, independent RMT init (detection is channel-level: board pin wired / RMT up; a passive receiver/LED cannot be electrically sensed), module_bridge confirms TX/RX separately, app (caps_required 0) shows `IR receiver not detected` / `IR transmitter not detected` plus `IR HW optional` and `Flying Fish not IR RX` (Flying Fish never used as a receiver). Host tests: `test_ir_profile` (name rules + `.ir` round-trip NEC/NECX/RC5/RC6/SIRC/NEC repeat/raw), `test_ui_ir` (learn/detail/raw/timeout/cancel, absent hardware both/partial, browse/send/cancel/busy/guard/stop, save-as/rename/delete/conflicts/invalid names/exported/BUSY), `test_ui_narrow_ir` (240×240 rows + scrollable raw detail); 160/160 host tests, production + kit builds and `scripts/check.sh`. NOT run: HIL with the real 38 kHz receiver module and IR LED/BC337-40 (learn/save/replay against the operator's own remote); optical IR/carrier not claimed; emulator v03 scenarios updated for the new screens were not re-run; ADR-0064.
**Goal.** Deliver feature 9: learn/decode/replay IR protocols (NEC/NECX/RC5/RC6/SIRC/raw) and manage `.ir` profiles in V1 storage.
**Files.** existing IR service/codecs/RMT port; profile manager core `.ir` format; app UI updates; host tests; HIL checklist (IR receiver/TX wired).
**Deps.** AKN-0002.
**AC.**
1. Learn mode captures and decodes NEC/NECX/RC5/RC6/SIRC and raw timings, showing protocol, address/command and raw timing view.
2. Replay sends saved signals through IR TX with explicit selection/confirmation (own devices only) and a stop path; TX guard rules remain enforced.
3. Profile manager lists, saves, renames and deletes `.ir` files in V1 storage; file format is documented and round-trips.
4. UI states receiver/transmitter hardware is optional and reports unavailable when absent.
5. Host tests cover codecs/profile round-trip; HIL verifies with the real receiver module and an IR LED driver.
**Tests.** HOST · HIL (IR RX/TX module).
**Out of scope.** Unknown-protocol inference without reference; Flying Fish obstacle sensors as IR receivers.

---

## V1 Network, System, Lab features

### AKN-0016 — Network Toolkit core (STA)

**Status.** HOST_VERIFIED — new `akn_net_toolkit` component (L3): pure, host-tested IPv4 subnet math and `/24`-bounded sweep plan, port-range plan/results, DNS A/AAAA/PTR query/response codec, STA connection state machine with reason-code mapping, operation state machine with external `now_us` and send/reply callbacks, result formatting and the `akn-net 1` report; `port/net_toolkit_port.c` is the only esp_wifi/esp_netif/lwIP caller (STA only: `WIFI_MODE_STA`, lazy open on the confirmed connect, idle on close; `esp_ping` ICMP echo, lwIP `etharp_get_entry` ARP snapshot, non-blocking TCP connect probe, own UDP/53 DNS codec using the DHCP-learned server; no HTTP/TLS). App `Net: Toolkit` (`nettool`, category Network): SSID/password editors (sample defaults, editable), explicit confirmation naming the SSID with `single radio: STA only - Wi-Fi attack apps cannot run at the same time`, connecting/connected IP/wrong password/no AP/timeout/disconnect states, ping sweep (subnet select, 254-host /24 bound, 45 s cap, live-host list, stop), ARP table view (IP/MAC pairs), TCP port scan (target + range up to 1024 ports, 300 ms connect timeout, 60 s cap, open-port list with service hints, stop), DNS lookup A/AAAA/PTR (3 s timeout), subnet calculator (address + mask/prefix -> network/broadcast/range/host count), and `Save results` writing `captures/net_NNNN.txt` in the documented `akn-net 1` format (`docs/net-format.md`); disconnect/exit closes the radio, identifiers/SSID/password/IP/MAC are never logged. Host tests: `test_net_toolkit` (subnet/sweep/port/DNS/format/conn/op/report), `test_ui_net_toolkit` and `test_ui_narrow_net_toolkit` (240x240); 163/163 host tests. `scripts/check_radio_policy.py` adds the station/`esp_netif`/`esp_ping` call set for `akn_net_toolkit/port` only (mode must be `WIFI_MODE_STA`; pure net toolkit cores carry no ESP-IDF/lwIP header or radio call; receive transports/`WIFI_MODE_NULL` and attack ports unchanged) with unit tests; `scripts/check_layers.py` classifies the component L3 with unit tests. Radio emulator image adds a sixth substitution `akn_net_toolkit` (fake station/socket seam, `check_emu_image` contract + tests updated; the image builds). Production and kit Docker builds and `scripts/check.sh` pass. NOT run: HIL on the operator's owned lab AP/subnet (connect, ping sweep, ARP, port scan, DNS against real hosts); no emulator scenario was executed for this image. ADR-0065.
**Goal.** Deliver feature 10 core: station-mode connect and network discovery tools — ping sweep, ARP table, TCP port scan, DNS lookup and subnet calculator.
**Files.** new `net_toolkit` component (pure ping/scan/subnet/DNS core + lwIP STA port); app UI; host tests; emulator tests with fake socket layer; HIL checklist.
**Deps.** AKN-0002 (for result storage) — radio arbitration via AKN-0001 policy.
**AC.**
1. UI connects to an operator-configured network (SSID/password) with explicit confirmation; connection state/errors are visible and disconnect restores radio idle.
2. Ping sweep discovers live hosts on the chosen subnet; ARP table view lists MAC/IP pairs observed; TCP port scan scans a bounded port range with timeout/stop.
3. DNS lookup resolves A/AAAA/PTR with explicit timeout; subnet calculator handles CIDR/mask/host-range math purely.
4. Operations are bounded (host count, port range, duration) and have a stop path; single-radio limit (STA only, no Wi-Fi attack simultaneously) is stated in UI.
5. Host tests cover packet/math/format cores and timeout state; emulator runs app with fake sockets; HIL on an owned lab subnet.
**Tests.** HOST · EMU · HIL.
**Out of scope.** ARP/DNS/DHCP attacks (V1.1); UDP scan unless bounded.

### AKN-0017 — Network Toolkit HTTP client + TLS certificate inspection

**Status.** HOST_VERIFIED — feature 10 remainder delivered on the existing L3 `akn_net_toolkit` component: pure host-tested `net_http.c` (URL/bare-host parsing, bounded GET/HEAD request builder with Host, `User-Agent: AKN-ONE/1`, `Accept: */*` and `Connection: close`; response status/header parser with Content-Length, simple chunked decoding and the honest `chunked (preview only)` limit, a 512-byte body preview, binary/long-body flags and DNS/connect/timeout/TLS/HTTP-malformed/stopped/no-connection/I/O error classification) and `net_tls_fmt.c` (subject CN/O/OU, issuer, validity date strings with expired/not-yet-valid/clock-unknown state, SAN DNS names, RSA/EC key type and bits, header summary, chain lines and summary — no trust changes). `port/net_toolkit_port.c` adds plain HTTP over TCP and HTTPS over an mbedTLS client (SNI, `MBEDTLS_SSL_VERIFY_NONE` inspection posture, no CA chain or trust-store write; the UI reports `verify: not verified (inspection)`), resolving hostnames with the existing DNS codec, bounded by 5 s connect/read and 3 s DNS timeouts, polling cancellation in 100 ms I/O slices; the peer certificate is kept for inspection via `CONFIG_MBEDTLS_SSL_KEEP_PEER_CERTIFICATE=y`. App `Net: Toolkit` adds `HTTP GET/HEAD` (URL/host editor, GET/HEAD toggle, confirmation with `authorised endpoints only`, status/headers/size-limited preview/binary-or-long marking, Stop, clear failure labels) and `TLS inspect` (host:port editor, confirmation, subject/issuer/validity/expiry/SAN/key/chain summary, `verify: not verified (inspection)`, Stop, DNS/timeout/TLS error labels); the 10-row tools list scrolls on 240 px panels, the single-radio STA-only note stays on the connect/tools screens, and BACK/app exit closes the station/connections. Console logs carry counts/types/state labels only (no host, URL, header, body, subject or SAN). Host tests: new `test_net_http_tls` (vector, truncation, chunked/preview/binary, fuzz-style bounds and TLS formatting), extended `test_ui_net_toolkit` and `test_ui_narrow_net_toolkit` (240x240 HTTP/TLS setup/dialog/result screens and stop/error paths); 164/164 host tests. `scripts/check_radio_policy.py` now also confines mbedTLS/PSA client calls to `akn_net_toolkit/port` and refuses `mbedtls/`/`psa/` headers in the pure cores, with unit tests. The radio emulator fake seam adds canned HTTP/TLS functions and a `v10-net-http-tls` scenario which was executed and passes (integration only: no sockets/TLS model). Production, kit and radio-emulator Docker builds and `scripts/check.sh` pass. NOT run: HIL against the operator's owned local HTTP/HTTPS endpoint (real DNS, TCP, TLS handshake and certificate parsing on device); no real endpoint was contacted. ADR-0066.
**Goal.** Deliver feature 10 remainder: HTTP client and TLS certificate inspector for authorised endpoints.
**Files.** `net_toolkit` pure HTTP/TLS metadata formatting core (`net_http.c`, `net_tls_fmt.c`); lwIP/mbedTLS port; app UI; host tests; emulator fake seam + scenario; HIL checklist.
**Deps.** AKN-0016.
**AC.**
1. HTTP client sends bounded GET/HEAD to an operator-entered URL/host and shows status code, headers and size-limited body preview.
2. TLS inspector connects to a chosen host:port and displays certificate subject, issuer, validity dates and chain summary without writing trust changes.
3. Requests have timeouts and stop; failures (DNS, timeout, TLS error) are shown clearly, no hangs in UI task.
4. Host tests cover response/parsing/format logic with vectors; emulator uses fake transport; HIL against an owned local endpoint.
**Tests.** HOST · EMU · HIL.
**Out of scope.** Web vulnerability scanning, exploit payloads, certificate installation.

### AKN-0018 — System / Files / Crypto

**Status.** HOST_VERIFIED — feature 11 delivered on the existing storage/settings/diagnostics/log components and apps plus new pure cores. File manager: `storage_files_core.{h,c}` (case-insensitive entry sort, storage name rule, size/space formatting, 4 KB text-preview rules with binary detection/wrapping/truncation and 96-line cap, export naming/parsing, honest state wording) and `storage_files.{h,c}` in the Storage app (Browse files across the five storage directories — captures, logs, apps, config, scripts — with free-space status, sorted list with sizes, View text with line/page scroll, binary notice, rename editor with validation/conflict rejection, confirmed delete, and honest `storage unavailable`/`storage exported over USB` rows); Export log writes `logs/export_NNNN.txt` atomically from the log ring tail with header `akn-log-export 1` and `(no log lines)` when empty, numbering from the highest existing export. System monitor: `akn_diag` snapshot extended with CPU load/idle (FreeRTOS run-time stats, `CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS`, pure `diag_cpu_load_pct`), RAM/heap/PSRAM, flash total and running-app used/slot (the running slot comes from `akn_fwupdate_running_slot`, the sanctioned `akn_diag → akn_fwupdate` same-layer edge, and the image length is parsed from its header), task count, log-ring lines/bytes/capacity (`akn_log_ring_info`), and firmware version; `sysmon_view.{h,c}` formats System and Tasks pages with on-screen 1 s refresh/limits rows and `app_diagnostics` switches pages with LEFT/RIGHT and redraws only changed rows on each sample. Crypto: new `apps/app_crypto` with pure `crypto_core` (SHA-256/SHA-512 per FIPS 180-4, MD5 per RFC 1321 labelled `MD5 (legacy)`, Base64 per RFC 4648, HEX/ASCII, vectors host-tested), `crypto_views` (tool table, default inputs, wrapped result lines), platform RNG port over `esp_fill_random`, and menu/editor/result UI; registered last under new category `Tools` so existing launcher rows do not move. Settings: existing controls unchanged, read-only Storage medium/space and Log ring rows, and double-confirmed Factory reset (first dialog names the five directories and settings; second `Confirm erase?`; worker removes files, UI restores settings defaults, honest exported/unavailable outcomes). Host tests: `test_storage_files_core`, `test_crypto_core`, `test_sysmon_view`, extended `test_diag_core`, rewritten `test_ui_diagnostics` + `test_ui_narrow_diagnostics`, rewritten `test_ui_settings` + updated `test_ui_narrow_settings`, extended `test_ui_storage` + `test_ui_narrow_storage`, new `test_ui_crypto` + `test_ui_narrow_crypto`; 169/169 host tests. Production and kit Docker builds and `scripts/check.sh` (30/30) pass. New emulator scenario TOMLs (`storage/v02-file-manager`, `v01-system-crypto`) are written but not run; HIL on the physical kit was not run. ADR-0067.
**Goal.** Deliver feature 11: file manager (V1 internal flash + SD when fitted), log export, system monitor, SHA/Base64/HEX utilities and settings.
**Files.** existing storage/settings/diag/log components; new file-manager and crypto utility pure cores; new/updated apps; host tests; emulator tests.
**Deps.** AKN-0002, AKN-0003.
**AC.**
1. File manager lists directories on active storage (internal flash or SD), shows size/space, views text files, confirms delete and reports unavailable when storage is absent.
2. Log export and system monitor (CPU/RAM/PSRAM/flash/uptime/tasks/logs/version) work on device; limits and refresh behavior are shown.
3. Crypto tools compute SHA-256/SHA-512, Base64 encode/decode and HEX/ASCII conversion correctly on vectors; random bytes use platform RNG.
4. Settings cover existing controls plus storage/network/developer options that V1 actually supports; factory reset is confirmed.
5. Host tests cover file paths, hash/encoding and view models; emulator exercises file and system flows.
**Tests.** HOST · EMU.
**Out of scope.** Compression/encryption of files; cloud sync.

---

## V1 integration and release

### AKN-0020 — UI integration, launcher categories and V1 acceptance pass

**Status.** HOST_VERIFIED (HIL not run; emulator scenarios written/updated, not executed here) — launcher categories fixed in order WiFi, Bluetooth, NFC/RFID, Infrared, Network, System, Tools, Developer with test/example apps last under Developer (Modules/Settings/Storage moved to System so Developer is last); `app_catalog` unit tests pin fixed order, unknown-category fallback and title sorting; launcher render goldens updated at 320×240 (`test_ui_apps`, `test_ui_narrow`) and all app screens covered at 240×240 by the existing host UI suites. Flow audit: every run screen exposes a visible stop affordance and post-stop result/summary; IR Learn now shows `Stop learn` while listening; no RC522/PN532, IR, card or network failure paths crash and their UI tests assert clear messages. Emulator TOMLs migrated to the new 37-row category layout (launcher row expectations and key walks; 0 stale `menu: sel` rows remain), hardware-log fixture refreshed (`scripts/testdata/emu-v0-boot-and-menu.log`), and V1 smoke scenarios added: `test/emu/v1-smoke-core.toml` (production, 26 enabled apps), `test/emu/storage/v1-smoke-nfc-subghz.toml` (NFC + Sub-GHz with fake-module pokes) and `test/emu/lf/v1-smoke-lf.toml`. Docs status labels updated (no V0.x "complete" claims; HOST_VERIFIED/EMU_VERIFIED/HIL_OPEN language) in README, VALIDATION, ARCHITECTURE, V1_PLAN, measurements, legacy bring-up checklists and ADR-0068. Verified: host tests 169/169, `scripts/check.sh` 30/30, firmware + kit Docker builds. NOT run: emulator scenario execution (no pinned esp-emu cached here; scenario TOMLs updated/written and harness-validated only) and physical HIL checklist (panel/buttons/buzzer/RC522/IR/SD-card/radio on-air/USB) — HIL_OPEN. ADR-0068.
**Goal.** Integrate all V1 apps into a consistent launcher/UI, verify all 12 features have real UI flows and honest unavailable/limits text, and run the V1 acceptance pass.
**Files.** app registry/launcher screens/category order; per-app confirmations/status/progress/stop wiring; host render tests; emulator scenarios.
**Deps.** AKN-0005 … AKN-0019.
**AC.**
1. All V1 apps appear in the launcher under clear categories; test/example apps are grouped separately; existing baseline apps still launch.
2. Every attack flow follows scan/select/configure/confirm/run/stop/results; stop is always reachable and visible.
3. Unavailable hardware (no RC522, no IR module, no SD card, no network) shows a clear message and never crashes.
4. Host render tests cover 240×240 layouts; emulator smoke scenarios launch every V1 app.
5. No V0.x "complete" claims remain in UI/docs; every feature has an accurate status label.
**Tests.** HOST · EMU · HIL checklist.
**Out of scope.** New attack functionality.

### AKN-0021 — V1 documentation and HIL checklist review

**Status.** HOST_VERIFIED (HIL not run; HIL checklist delivered) — V1 user guide created (`docs/V1_USER_GUIDE.md`: per-feature step-by-step menu paths, limits and unsupported capabilities for all 12 features plus navigation/storage/format tables; PMF, single radio, no card emulation, no BLE sniff, no RF jamming, no 5 GHz, nested recovery/cracking on PC, no WPS attack, no SD/battery in V1 stated consistently). HARDWARE.md matches the owner inventory exactly (ESP32-S3-DevKitC-1, GMT130 ST7789, 6 keys, buzzer, heartbeat LED, RC522/MFRC522 set, 38 kHz IR receiver + IR LED/BC337-40, ESP32-C3 Super Mini, HW-131 USB power, CP2102; no SD card/no battery/no CC1101/no PN532) with kit pin map/wiring notes (RC522 SPI2 CS 40/RST 41 3.3 V, IR TX 47 / RX 48, ST7789, CP2102 3.3 V, native USB export) and honest internal-FAT/no-SD/no-battery lines. New `docs/HIL_CHECKLIST.md` covers the full field order (kit build, esptool venv erase_flash + `write_flash @flash_args`, first boot, buttons, display, buzzer/LED, Wi-Fi survey/deauth/beacon-probe/evil-twin portal captures/PMKID-hashcat+tcpdump verification, BLE scanner-spam-GATT, RC522 Type 2 + Classic dictionary/dump and unknown-card no-action, IR learn/send, Net Toolkit STA tools, USB export on native USB, factory reset, CP2102 lab) with expected result, blank Pass/Fail/Blocked boxes and Notes columns, explicit IR receiver model field, buzzer/RC522/CP2102, SD card `BLOCKED` (no card) and no battery in V1, and a top-level "HIL NOT RUN" warning. `docs/VALIDATION.md` §3.17 adds the 20-task HOST_VERIFIED / EMU (written/remapped, not run here) / HIL_OPEN matrix and aligns counts (169/169 host, 30/30 check, 29 apps, 40 components). README/PROJECT/ROADMAP/HANDOFF/V1_PLAN/SECURITY_SCOPE/DEVELOPMENT updated for consistent flows, limits, unsupported lists, links and stale-count/name cleanup; docs/DEVELOPMENT.md `WOKWI.md` relative link fixed. In-app scope text audited across apps (PMF warning, frame-level spam, single radio, no card emulation/PC-only, IR optional/Flying Fish, verify not verified, storage/absent hardware messages) — no functional code change was needed; only the remaining legacy fixture SSID in host/emulator test data was renamed to `LabAP`. Doc links and legacy-name / stale `V0.x complete` / old app-count checks reviewed. No ADR required (documentation/checklist only). NOT run: physical HIL, emulator scenario execution in this environment. ADR: none (no new decision).
**Deps.** AKN-0020.
**AC.**
1. Every V1 feature has a user flow description, limits and unsupported-capability notes.
2. Hardware requirements match the owner inventory; no required part is absent from the kit.
3. HIL checklist lists IR receiver model, buzzer, RC522, SD card (blocked, no card), CP2102 and notes no battery in V1.
4. Security and regulatory notes are present; doc links resolve.
**Tests.** DOC review.
**Out of scope.** Marketing/video material.

---

## V1 fixes

### AKN-0025 — Wi-Fi raw TX fix: attack port WIFI_MODE_STA + TX diagnostics

**Status.** HOST_VERIFIED (HIL not run: field deauth retest pending) — `components/akn_wifi_attack/port/wifi_attack_port.c` now opens `WIFI_MODE_STA` as an unassociated station interface (no `esp_wifi_connect`, no station config, `WIFI_STORAGE_RAM`) because `esp_wifi_80211_tx` requires STA/AP/APSTA mode and `WIFI_MODE_NULL` returned `ESP_ERR_WIFI_MODE`/`ESP_ERR_WIFI_IF` (root cause of field deauth failure; also affected beacon/probe flood and PMKID trigger). Receive transport stays `WIFI_MODE_NULL`, evil-twin port stays `WIFI_MODE_AP`, net toolkit port stays `WIFI_MODE_STA`; `scripts/check_radio_policy.py` now pins `wifi_attack_port.c` to `WIFI_MODE_STA` only and `wifi_ap_port.c` to `WIFI_MODE_AP` only with unit tests (`test_check_radio_policy.py`). Deauth/beacon/PMKID-trigger UIs show `akn_err_str` radio open/start error alerts (`radio error: <reason>`), `TX ok: N  err: M` port counters from `akn_wifi_attack_port_stats`, and a one-time `TX failing: <reason>` / `(radio mode/policy)` warning; deauth run screen keeps the PMF warning and adds `for phones pick AP + client,` / `not broadcast`; host UI tests updated (`test_ui_wifi_attack`, `test_ui_wifi_beacon`, `test_ui_wifi_pmkid` incl. trigger TX failure). PMKID capture promiscuous RX verified unchanged on the STA interface. Docs updated: ADR-0069, ADR-0049/0057 amendments, ARCHITECTURE, SECURITY_SCOPE §3.1/§3.2, HIL-09 retest note. Verified: host tests, firmware + kit builds, `scripts/check.sh`. NOT run: physical field retest of deauth/beacon/PMKID trigger; HIL must also check PMF/WPA3 and prefer unicast client targets. ADR-0069.
**Goal.** Restore real over-the-air 802.11 TX on the ESP32-S3 attack port and make TX failures visible.
**Files.** `components/akn_wifi_attack/port/wifi_attack_port.c`, `include/akn_wifi_attack_port.h`, `scripts/check_radio_policy.py`, `scripts/test_check_radio_policy.py`, `apps/app_wifi_attack/app_wifi_attack.c`, `apps/app_wifi_beacon/app_wifi_beacon.c`, `apps/app_wifi_pmkid/app_wifi_pmkid.c`, host UI fake `test/host/port/ui_port_wifi_attack.c`, UI tests, `DECISIONS.md`, `ARCHITECTURE.md`, `docs/SECURITY_SCOPE.md`, `docs/HIL_CHECKLIST.md`.
**Deps.** AKN-0006, AKN-0007, AKN-0009, AKN-0001.
**AC.**
1. `esp_wifi_set_mode(WIFI_MODE_STA)` on the attack TX port with no association/connect/config; radio policy pins attack TX port STA, AP port AP, transport NULL.
2. Radio open/start errors show the `akn_err_str` reason on screen; run screens show `TX ok`/`err` and a one-time TX failure warning; deauth shows PMF warning and unicast hint.
3. Host tests and repository checks pass; field HIL deauth retest is explicitly pending.
**Tests.** HOST · HIL.
**Out of scope.** New attack features.

---

### AKN-0026 — Two-level launcher and priority ordering

**Status.** HOST_VERIFIED (HIL not run) — launcher is now a two-level plain list without
visual redesign: top `AKN ONE` category rows in fixed order WiFi → Bluetooth → NFC/RFID →
Infrared → Network → System → Tools → Developer with available-app counts (`WiFi (5)`),
empty categories hidden, unavailable apps dimmed; OK pushes the category app list (title =
category) ordered by the fixed id priority table (WiFi: deauth, beacon, eviltwin, pmkid,
wifi; System: storage, settings, diagnostics, modules, hid, fwupdate, selftest, about;
Tools: crypto, subghz, uart, i2c, spi, gpio; Developer alphabetical; unknown ids after known
alphabetically). BACK returns to categories with the category selected, app exit returns to
the list with the app selected (`ui_menu_select`), last category kept in RAM, boot row 0;
`WiFi/BLE` renamed `WiFi: Survey` (id `wifi` unchanged). Tests: `test_app_catalog` (14 tests)
for order/priority/naming/empty-category hiding; new `test_ui_narrow_launcher` (8 top rows,
WiFi order, Bluetooth, BACK/app-exit selection, all category lists at 240×240); updated
`test_ui_launcher`, `test_ui_apps`, `test_ui_narrow`, `test_ui_app_caps` goldens. Emulator:
all `test/emu/**/*.toml` navigation/sel expectations remapped to two-level flow (e.g.
`WiFi → (category) → WiFi: Deauth`); hw-log fixture + `test_check_hw_log.py` updated; **not
executed in this environment**. Docs updated (V1_USER_GUIDE, README, ARCHITECTURE,
VALIDATION §3.18, HIL_CHECKLIST, V1_PLAN, DEVELOPMENT, TESTING, ADR-0070); host 170/170,
firmware + kit builds and `scripts/check.sh` 30/30. HIL not run. ADR-0070.
**Goal.** Put the frequently used category/apps first with fewer keystrokes while keeping
the existing plain list style.
**Files.** `components/akn_app/{app_catalog.c,app_internal.h,app_manager.c,include/akn_app.h}`,
`components/akn_ui/{include/ui_menu.h,ui_menu.c}`, `apps/app_wifi/app_wifi.c`, host tests,
`test/emu/**/*.toml`, `scripts/test_check_hw_log.py`, `scripts/testdata/emu-v0-boot-and-menu.log`,
docs, `DECISIONS.md`, `TASKS.md`.
**Deps.** AKN-0020.
**AC.**
1. Top level has 8 fixed category rows with available counts, empty categories hidden; OK
   opens the category app list in the priority table order; OK launches; BACK and app exit
   keep selections; last category remembered in RAM.
2. `WiFi/BLE` is renamed `WiFi: Survey`; catalog/narrow/render tests and emulator TOMLs are
   updated with no stale `menu: sel=` expectations.
3. Host tests, check and firmware/kit builds pass; emulator and HIL status stated honestly.
**Tests.** HOST · EMU (remapped, not run here) · HIL.
**Out of scope.** Tile/grid or visual redesign; extra keyboard shortcut.

---

## V1.1 extensions (same hardware, later)

### AKN-0022 — Raw L2 frame engine + ARP spoofing/poisoning

**Status.** HOST_VERIFIED (HIL not run) — `components/akn_net_attack` delivers the pure raw-L2 cores (`net_l2.c`: 24-octet 802.11 data-frame builder with FC ToDS/FromDS, addr1/2/3, seq + LLC/SNAP `AA AA 03 00 00 00` + EtherType and payload, bounds-checked parser with WDS address-4/QoS/HT offsets; `net_arp.c`: 28-octet Ethernet/IPv4 ARP request/reply codec and ARP extraction only for EtherType `0x0806`; `net_arp_ctrl_*`: deterministic poison/restore/forward state machine with external `now_us`, TX callback, victim/gateway/attacker validation, 0.5–5 s interval, ≤60 s duration, restore of the real mappings 3 repeats each on stop/duration/exit, bounded victim→gateway forward rewrite with loop guard, poison/restore/RX/forward/error counters) and the only esp_wifi caller `port/net_attack_port.c` (unassociated `WIFI_MODE_STA`, raw `esp_wifi_80211_tx`, promiscuous RX queue, symmetric close, never starts at boot). `scripts/check_radio_policy.py` adds the raw-L2 call set only for `components/akn_net_attack/port` and pins its mode to `WIFI_MODE_STA` with tests; `check_layers.py` classifies the component L3; receive transports and existing ports unchanged. New `Net: ARP Spoof` app (`apps/app_net_attack`, id `arpspoof`, Network category, priority after `nettool`): lab warning (`authorised lab network only`, no stealth/autorun) → channel picker (survey AP or manual 1–14) → victim/gateway IP+MAC + attacker MAC + mode (`poison only`/`forward`) + interval/duration setup with editor → confirmation summary → running counters/mode/channel/remaining time/`BACK stops and restores` and honest `POISON ONLY: traffic disrupted` label → stop → restore → `restore: ok`/`err` result; stop/duration/long-BACK all restore and close radio/tick; logs contain no IP/MAC. Host tests: `test_net_attack` (9 tests), `test_ui_arp_spoof`, `test_ui_narrow_arp_spoof` (240×240), updated launcher tests (`Network (2)`, 30 apps), radio policy and emulator-image contract tests. Emulator: new `test/emu/radio_image/components/akn_net_attack` fake seam (seventh radio substitution) + `test/emu/radio/v11-arp-spoof.toml` (written, not run here); existing TOML Network counts updated. Docs: `docs/net-attack-format.md`, ADR-0071, SECURITY_SCOPE §3.2/§4.2/§4.5/§5/§7/§8, README (30 apps/41 components), V1_PLAN §3.6, VALIDATION §3.19, ARCHITECTURE §10, HIL-33. Verified: host 173/173, firmware + kit builds, `scripts/check.sh` 30/30. NOT run: HIL-33 (real over-the-air poisoning, victim/gateway ARP table verification, forwarding and restore/network recovery) and the emulator scenario. ADR-0071.
**Goal.** Build raw 802.11 data-frame/LLC/ARP codec and TX port (lwIP lacks raw L2), then ARP poison/restore on an authorised local network.
**Files.** new pure raw-L2/ARP core; `net_attack` component port over 802.11 TX; app UI; host tests; HIL checklist; ADR + radio policy.
**Deps.** AKN-0001, AKN-0016.
**AC.**
1. Pure raw-L2 and ARP packet builders/parsers pass host vectors; TX port sends valid 802.11 data frames.
2. ARP poisoning targets explicit IP/MAC pairs, shows status, and restores victim caches on stop/exit.
3. Bounded duration, confirmation and stop; lab-network warning; no stealth/autorun.
**Tests.** HOST · HIL.
**Out of scope.** IPv6 NDP; automatic target discovery beyond ARP scan.

### AKN-0023 — DNS spoofing + DHCP starvation

**Status.** HOST_VERIFIED (HIL not run) — `components/akn_net_attack` adds pure host-tested `net_ip_udp.c` (IPv4 header checksum + UDP checksum 0/verify/compute with pseudo-header), `net_dns_spoof.c` (uncompressed query parser with ID/QNAME/QTYPE/QCLASS/question-end and bounds, exact case-insensitive rule list up to 8 domain→IPv4 entries, A-response builder with same ID/QR=1/AA=1/RD copied/RA=0/RCODE=0/original question/TTL 60, no answer on mismatch/non-A, and `net_dns_ctrl_*` wrapping the ARP poison/restore/forward controller so matching victim→gateway UDP/53 queries get a FromDS spoofed answer from the gateway MAC while everything else is forwarded, with queries/answers/errors counters) and `net_dhcp_flood.c` (BOOTP DHCPDISCOVER builder with op=1/htype=1/hlen=6/random xid/flags 0x8000/chaddr/magic cookie 63 82 53 63/options 53=1,55,optional 12/60/50/end and 300-octet padding, 802.11 broadcast ToDS=0 frame with LLC/SNAP+IPv4 0.0.0.0→255.255.255.255+UDP 68→67, xorshift32 locally-administered MAC generator with a 32-entry no-repeat ring, bounded controller 5–50 pps / 100–1000 ms bursts / ≤60 s duration / external now_us / TX callback / stop and counters). Added host tests `test_net_dns_dhcp` (checksum vectors, query/response vectors, rules, frame parse, controller spoof/forward/restore, DHCP fields, MAC uniqueness, rate/fractional plan, duration/timeout/stop/TX error) and `test_ui_dnsdhcp` + `test_ui_narrow_dnsdhcp` (240×240). New app `Net: DNS/DHCP` (`apps/app_net_dnsdhcp`, id `dnsdhcp`, Network category, priority after `arpspoof`): tool menu `DNS Spoof (MITM)` / `DHCP Starve`, separate lab warnings, channel picker, DNS victim/gateway/attacker setup + rules text editor (`domain=ipv4;...`) + duration, DHCP rate/duration setup, explicit confirmations (`authorised lab network only`), DNS running/result counters + `BACK stops and restores` with ARP restore frames, DHCP running/result counters + `BACK stops` + honest `pool may stay full after stop` / `wait or restart lab DHCP`; logs contain no IP/MAC/domain. Widened launcher tests (`Network (3)`, 31 apps), updated `Network (3)` in emulator TOMLs, radio fake port seam stages a canned `example.test` DNS query and classifies ARP/DNS/DHCP TX; new `test/emu/radio/v11-dns-dhcp.toml` (written, not run here). Docs: `net-attack-format.md`, README, V1_PLAN, V1_USER_GUIDE, SECURITY_SCOPE §3.2/§4.2/§4.5, VALIDATION, ARCHITECTURE §10, HIL-34/35, ADR-0072. Verified: host 176/176, firmware + kit builds, `scripts/check.sh` 30/30. NOT run: HIL-34 (victim DNS answer to spoof IP) / HIL-35 (router DHCP pool drain and recovery) and the emulator scenario. ADR-0072.
**Goal.** Add DNS spoofing over the raw-L2 MITM position and bounded DHCP starvation on a lab network.
**Files.** `net_attack` pure DNS/DHCP packet cores; raw-L2 port; app UI; host tests; HIL checklist.
**Deps.** AKN-0022.
**AC.**
1. DNS parser/builder matches query IDs and returns configured A records; host vectors pass.
2. DHCP discover flood uses randomized MACs at a bounded rate; stop ends traffic and network recovers.
3. Both features require explicit target/network confirmation and bounded duration; results shown on screen.
**Tests.** HOST · HIL.
**Out of scope.** Rogue DHCP server, DNSSEC bypass.

### AKN-0024 — BLE connection flood + probe/beacon variants

**Status.** HOST_VERIFIED (HIL not run) — WPS moved to AKN-0027/AKN-0028 (ADR-0074). `components/akn_ble_attack` adds pure `conn_flood_ctrl.c/h`: one explicit owned target address/type (0–3), interval 500–3000 ms, connect timeout 1000–5000 ms, duration 1–60 s, max attempts 60, state machine IDLE→CONFIRMED→RUNNING→STOPPED (done/user/timeout/error), external `now_us`, attempt result callback, counters (attempts/connected/errors/elapsed/remaining), arbiter ownership (no passive scan/adv during attempts), 8 starts per 60 s window, 1 s restart gap, 1 s timeout grace, cancel of the active connection on stop and `scan_begin/scan_end` helpers. `components/akn_ble_gatt` adds `akn_ble_gatt_port_conn_attempt/cancel/status_copy` in the existing NimBLE port (`ble_gap_connect/terminate/conn_cancel` already in the GATT allowlist; no new radio calls or allowlist change); it is mutually exclusive with the GATT connect and terminates a successful lightweight link immediately. `apps/app_ble` detail screen adds `RIGHT: conn flood` → setup (target from scanner device, interval/timeout/duration/attempts, footer `owned device only`, `scan stops during flood`) → confirmation → running screen (counters, elapsed/remaining, `BACK stops now`) → stopped; BACK/exit cancels the connection and resumes scan; logs contain no device address. `akn_wifi_attack` adds `dot11_ie_append` plus pure builders for hidden beacon (SSID IE length 0), full 32-byte/UTF-8 SSIDs, RSN-IE look beacon (WPA2-PSK-CCMP or WPA3-SAE AKM look; IE only, open/no encryption) and mixed probe request (SSID list + wildcard, supported/extended rates and DS IEs); `flood_ctrl` adds `BEACON_RSN_LOOK`, `BEACON_HIDDEN`, `BEACON_UTF8`, `PROBE_MIX` within the existing rate/duration/channel-hop policy; `apps/app_wifi_beacon` lists all 8 modes with honest confirm labels (`RSN IE look only`/`open/no encryption`). Host tests: `test_ble_conn_flood` (5 tests), added `dot11_mgmt`/`flood_ctrl` vectors, `test_ui_ble` conn-flood setup/run/stop/done/exit, `test_ui_wifi_beacon` variant labels/run. Radio-image fake GATT seam implements the conn-attempt calls; new `test/emu/radio/v11-ble-conn-flood.toml` and `test/emu/radio/v11-beacon-variants.toml` written (not run here; the radio image has no `akn_wifi_attack` fake substitution, so the real component runs). Docs: `ble-format.md`, `wifi-format.md`, SECURITY_SCOPE §3.1/§3.3, V1_PLAN, V1_USER_GUIDE, VALIDATION, README, ARCHITECTURE §10, HIL-36/37, ADR-0073/0074. Verified: host 177/177, firmware + kit + emu-radio builds, `scripts/check.sh` 30/30. NOT run: HIL-36/37 (real BLE peer and phone-visible beacon variants) and the emulator scenarios. ADR-0073, ADR-0074.
**Goal.** Add remaining V1.1 radio-lite extensions: bounded BLE connection flood to one owned device and extra probe/beacon patterns within the AKN-0007 policy (WPS split out, §AKN-0027/0028).
**Files.** `ble_attack` connection-flood core; `ble_gatt` conn-attempt port; `wifi_attack` variant builders/presets; app UIs; host tests; HIL checklist; ADRs.
**Deps.** AKN-0005, AKN-0006, AKN-0011, AKN-0016.
**AC.**
1. BLE connection flood attempts bounded connections to an explicit owned device with rate limit and stop; no passive scan during attempts; BACK/exit cancels the active connection and leaves the radio clean.
2. Probe/beacon variant presets (hidden SSID, full 32-byte and UTF-8 SSIDs, RSN-IE look WPA2/WPA3, mixed probe list/wildcard) run within the same duration/stop policy as AKN-0007; the RSN look is labelled as IE only, no encryption.
3. Host tests cover both pure cores and both apps; logs contain no device address/SSID.
**Tests.** HOST · HIL.
**Out of scope.** Pixie Dust crypto; BLE sniffing; WPS (AKN-0027/AKN-0028).

### AKN-0027 — WPS PIN core (WSC/EAPOL-WSC codec, PIN checksum, split PIN iterator, lockout backoff)

**Status.** HOST_VERIFIED (HIL not run; no on-air port/UI) — split out of AKN-0024 (ADR-0074, ADR-0075). `components/akn_wifi_attack` adds pure `wps_core.c/h`: WSC vendor IE (`DD len 00 50 F2 04 payload`), WSC attribute TLV (big-endian type 2 B + len 2 B + value) constants for all listed attribute IDs (verify-marked ones documented), bounded all-or-nothing encoder, parser with truncated-TLV rejection, unknown-attribute preservation (id/len/offset), duplicate-ID detection and safe u8/u16-BE/blob/nonce/MAC/UUID/encrypted-settings/public-key readers; M1..M8 + M2D/ACK/NACK/MSG/Done classification/validation by Message Type with a required-attribute table, plus M1/M2(D) skeleton builders. `wps_pin.c/h`: PIN checksum (weights 3,1,3,1,3,1,3; `12345670` valid, `12345671` invalid, `00000000` valid with `trivial` flag), 8-digit string validation, deterministic split-PIN candidates (FIRST 10,000 with digits 5..7 = 000; SECOND 1,000 after first half confirmed), scanner state machine IDLE→ITERATE→BACKOFF→ITERATE/LOCKED plus DONE/STOPPED/ERROR, external `now_us`, send callback (failed/half-found/found/error), defaults 3 failures/3 lockouts/30 s × lockout parametric within bounds, AP lockout latch, stop from every state, separate resume/restart, attempted/sent/backoff/lockout/elapsed counters; no key material logged. Host tests `test_wps_core` (6 tests) and `test_wps_pin` (7 tests) cover TLV round-trip/truncation/duplicate/limits, IE framing, M1/M2/M2D byte vectors, M1..M8 classification/rejects, checksum vectors, all 11,000 candidate checksums, first-10 ordering, first→second half transition, exhaustion, backoff 30/60/90 s timing, LOCKED, AP lockout, stop/resume/restart and bad inputs. EAPOL-Key framing, DH/AES/HMAC crypto, Pixie Dust and on-air port/UI remain out of scope (AKN-0028). Docs: `docs/wps-format.md` (with "doğrulanması gereken" notes for verify-marked IDs/message values and M3–M8 sets), SECURITY_SCOPE §3.1/§4.5, V1_PLAN V1.1, README, ADR-0075. Verified: host 179/179, firmware + kit builds, `scripts/check.sh` 30/30. NOT run: HIL (no on-air code; AKN-0028 HIL-gated), emulator.
**Goal.** Build the pure host-testable WPS PIN brute-force core: WSC/EAPOL-WSC M1–M8 message codec, PIN checksum validation, split PIN-space iterator and lockout backoff.
**Files.** `wifi_attack` pure WPS/WSC core; host test suite and byte vectors; ADR if the codec layout deviates.
**Deps.** AKN-0005, AKN-0006.
**AC.**
1. WSC/EAPOL-WSC codec builds and parses M1–M8 messages (WSC IE attributes, EAPOL-Key framing) with bounds checks and host byte vectors.
2. PIN checksum validation and split PIN iterator (first-half/last-digit split) cover the bounded candidate space deterministically; host tests pass.
3. Lockout/backoff state machine handles AP lockout signals and time-based backoff with external `now_us`; stop/reset leaves a clean state; no key material in logs.
**Tests.** HOST.
**Out of scope.** On-air WPS port/driver (AKN-0028); Pixie Dust offline crypto; persistence of cracked PINs.

### AKN-0028 — WPS on-air engine (pure crypto/DH/framing/state machine) + ESP-IDF port

**Status.** HOST_VERIFIED (HIL not run; **engine + port only, no UI** — split by ADR-0081). `components/akn_wifi_attack` adds pure, ESP-IDF-free cores: `wps_crypto.c/h` (clean FIPS 180-4 SHA-256, RFC 2104 HMAC-SHA256, FIPS 197 AES-128 + CBC, WSC KDF, `AuthKey`/`KeyWrapKey`/`EMSK` via `DHKey = SHA-256(shared)`, `KDK = HMAC(DHKey, N1||MAC_E||N2)`, split-PIN PSK1/2, E-Hash/R-Hash, Authenticator/Key Wrap Auth first-8, Encrypted Settings encrypt with WPS `0x80 0x00…` padding and decrypt accepting WPS or PKCS#5 padding), `wps_dh.c/h` (RFC 3526 §2 1536-bit group 5, g=2, fixed-width 48-limb Montgomery modexp, 192-octet zero-padded public keys, private x in `[2,p-2]` with ≥1024 bits from the RNG callback, peer key validation), `wps_air_core.c/h` + `wps_air_sm.c` (802.11 open-system auth request/response parse, assoc request with SSID + rates 1/2/5.5/11 + 6/9/12/18/24/36/48/54 + WSC Request Type IE and assoc response parse, non-QoS data frames with LLC/SNAP 888e ToDS=1/FromDS=0 TX and FromDS=1 RX; EAPOL-Start, EAP-Response/Identity, EAP-Response Expanded 00:37:2A Simple Config 0x00000001 + opcode, EAP-Request parse, EAP-Failure/Success parse; WSC M1/M3/M5/M7 builders, M2/M4/M6/M8 + ACK/NACK/Done parsers, Encrypted Settings KWA verification, Credential parse/build; bounded attempt state machine IDLE→AUTH→ASSOC→EAPOL_START→IDENTITY→M1_SENT→M3_SENT→M5_SENT→M7_SENT→DONE/FAILED/STOPPED with 3 TX retries/step, 600 ms retry spacing, 5 s per-PIN-attempt deadline, stop from every state, counters, success-only PIN/SSID/PSK report, and `wps_air_scan_feedback()` mapping into the AKN-0027 scanner). `port/wps_air_port.c` + `include/akn_wps_air_port.h`: lazy unassociated `WIFI_MODE_STA` radio (RAM storage, no connect/config), promiscuous MGMT+DATA RX queue, raw TX via `esp_wifi_80211_tx` with ≥100 ms spacing, `esp_fill_random`/`esp_timer`, drives `wps_scan_t` (3 failures/30 s×lockout/max 3 lockouts, AP lockout latch) and returns lockout status; stop/close and natural terminal states disable promiscuous, stop and deinitialise the radio; nothing at boot; no PIN/SSID/PSK/key logging. Corrected AKN-0027 attribute IDs against the WSC reference (Enrollee Nonce 0x101A, Registrar Nonce 0x1039) and the M3–M8 required-attribute table. Host tests: `test_wps_crypto` (5 tests incl. FIPS/NIST/RFC KAT + Python-reference KDF/keys/PSK/E-Hash/Auth/KWA vectors), `test_wps_dh` (3 tests incl. RFC 3526 vectors + mutual shared secret + invalid scalars + keygen), `test_wps_air_core` (5 tests: frames/EAP/WSC/M2–M8/credential/rejects), `test_wps_air_sm` (8 tests: full M1–M8 fake-registrar exchange, split-PIN HALF_FOUND/wrong PIN, second-half wrong, NACK/AP-locked/EAP-Failure, timeout/retries/deadline/TX failure, stop/bad inputs, malformed frames, feedback + wps_pin backoff/second-phase integration); radio policy allowlists `wps_air_port.c` (`WIFI_MODE_STA` pin, pure WPS core free of every `esp_*` call) + 37 policy tests. Docs: `docs/wps-format.md` on-air section, SECURITY_SCOPE, ARCHITECTURE, README (bench-only until UI), HIL-38 steps, VALIDATION §3.27, ADR-0081. Verified: host 187/187, `scripts/check.sh` 31/31, prod + kit builds clean; emulator production 30/30 (unchanged UI). NOT run: HIL-38. UI, emulator scenario, HIL-38 and result storage are AKN-0034.
**Goal.** Deliver the pure WPS on-air engine (crypto, DH, frames, bounded state machine) and its ESP-IDF radio port on top of AKN-0027, with host byte/KAT vectors and policy checks.
**Files.** `components/akn_wifi_attack/{wps_crypto.c,wps_dh.c,wps_air_core.c,wps_air_sm.c,include/wps_crypto.h,include/wps_dh.h,include/wps_air_core.h,include/akn_wps_air_port.h,port/wps_air_port.c,CMakeLists.txt}`, `wps_core.{c,h}` corrections, `scripts/check_radio_policy.py`, `scripts/test_check_radio_policy.py`, `test/host/{test_wps_crypto.c,test_wps_dh.c,test_wps_air_core.c,test_wps_air_sm.c,test_wps_core.c,CMakeLists.txt}`, docs, ADR-0081.
**Deps.** AKN-0022, AKN-0027.
**AC.**
1. Pure ESP-IDF-free engine: SHA-256/HMAC/AES-128-CBC KATs, DH group 5 mutual shared secret, KDF/keys/PSK/E-Hash/Authenticator/Key Wrap Auth/Encrypted Settings/Credential, 802.11 auth/assoc/non-QoS data + EAPOL/EAP + WSC M1–M8 round-trips and malformed/truncated rejection; host tests pass.
2. Bounded attempt state machine with external `now_us`/TX/RNG callbacks: 3 TX retries per step, ≤5 s per PIN attempt, stop from any state, success-only PIN/SSID/PSK report, NACK/EAP-Failure/timeout/AP-locked outcomes fed back into `wps_pin` failure counters/backoff/lockout; host tests pass.
3. Port is the only WPS `esp_wifi_*` caller, unassociated `WIFI_MODE_STA`, RAM storage, no connect/config, raw TX with ≥100 ms spacing, promiscuous RX filter, ≥100 ms wait, stops and cleans the radio, nothing at boot, logs state/counts only; radio policy + unit tests enforce it; firmware builds warning-free.
4. Docs/ADR updated with corrected WSC IDs and open on-air verification notes.
**Tests.** HOST.
**Out of scope.** UI app, emulator scenario and HIL-38 execution (AKN-0034); Pixie Dust offline crypto; WPS registrar/AP mode; persistence of cracked PINs; attacks against APs not explicitly authorized by the operator.

---

## V2

V2 starts without purchases: only the owned spare parts are used (ESP32-C3 Super Mini ×2,
HW-131 USB power, CP2102 USB-UART, spare RC522/IR if later put on a C3). See
`docs/V2_PLAN.md`, `docs/node-protocol.md`, ADR-0076. Purchase-required items (PN532/PN7160,
CC1101, microSD card, battery, SDR) are out of V2 existing-hardware scope.

### AKN-0029 — V2 plan + ESP-NOW helper-node protocol v1 + ESP32-C3 node firmware & build

**Status.** HOST_VERIFIED + node build verified (HIL not run) — V2 plan written (`docs/V2_PLAN.md`, ROADMAP §V2) from existing inventory only: the two ESP32-C3 Super Mini boards become ESP-NOW helper nodes (second radio: scan/deauth/beacon while the S3 keeps its own role; C3 BLE second radio and optional RC522/IR are later phases), HW-131 is power only and CP2102 is 3.3 V TTL flashing/logging; purchases are listed separately and excluded. Pure protocol `components/akn_node_proto/{node_proto.c, include/node_proto.h}` (no ESP-IDF headers, layer L1 pure in `check_layers.py`): ESP-NOW frame ≤ 250 octets with magic `AKN2`, version 1, type, flags, node_id, seq, length, payload ≤ 235 and CRC16-CCITT last; 12 messages PING/PONG, STATUS_REQ/STATUS (uptime, channel, last_error, tx_ok, tx_err — no temp/RSSI), SCAN_REQ/SCAN_RESULT (chunks ≤ 6 APs AND payload ≤ 235, max 32 APs; record bssid/channel/rssi/ssid_len/ssid/flags), DEAUTH_REQ (unicast bssid, client or broadcast flag, channel 1..14, non-zero reason, duration 100–3000 ms, interval 20–500 ms)/DEAUTH_DONE (sent/tx_ok/tx_err/reason), BEACON_START (channel, interval 20–1000 ms, 1..4 SSIDs ≤ 32 B)/BEACON_STOP/ACK, ERROR; strict bounds, unknown type `AKN_ERR_NOT_SUPPORTED`, bad length/magic/version `AKN_ERR_INVALID_ARG`, CRC mismatch `AKN_ERR_IO`. Host test `test/host/test_node_proto.c` (8 tests): CRC vector `"123456789"=0x29B1`, frame bytes, all round-trips, chunk limits (6 short SSIDs fit, 6×32-byte refused, 5×32-byte fit), deauth/beacon bounds, corruption matrix, max-payload 250-octet frame. Separate ESP-IDF project `node/` (target `esp32c3`, NimBLE off, single app large partition): `node/CMakeLists.txt` (EXTRA_COMPONENT_DIRS with pure repo sources; `FATAL_ERROR` unless `IDF_TARGET=esp32c3`), `node/components/akn_node/{node_main.c, node_radio.c, node_espnow.c, node_cmd.c, include/*.h}`: `node_radio.c` is the only `esp_wifi_*` caller (unassociated `WIFI_MODE_STA` + `esp_wifi_start`, channel change, `esp_wifi_80211_tx` deauth/beacon via pure `dot11_mgmt`, active scan ≤ 32 AP/3 s, TX ok/err counters; never connects; no TX at boot); `node_espnow.c` is the only `esp_now_*` caller (broadcast peer on current channel, recv callback → 8-entry queue, send ≤ 250 B); `node_cmd.c` handles all commands (PING→PONG, STATUS_REQ→STATUS, SCAN_REQ→greedy chunks, DEAUTH_REQ→bounded timer→DEAUTH_DONE, BEACON_START/STOP→ACK with 60 s auto-stop, errors→ERROR, busy→`NODE_ERR_BUSY`, channel save/restore around operations; corrupt frames dropped silently). `scripts/build_node.sh` (docker `espressif/idf:<.idf-version>` in `/p/node`, `idf.py -DIDF_TARGET=esp32c3 build`; optional `--local`/`--clean`) produces `node/build/akn-node.bin` + `flash_args`. `scripts/check_node_policy.py` + `scripts/test_check_node_policy.py` (14 tests) + `scripts/check.sh` check 31: `esp_wifi_*` only in `node_radio.c` (`WIFI_MODE_STA` only, no `esp_wifi_connect`), `esp_now_*` only in `node_espnow.c`, no IP stack, `akn_node_proto` pure, esp32c3 guard. Security note: ESP-NOW is plain/no session — lab network, owned devices only (documented in `docs/node-protocol.md`, V2_PLAN, header). Docs: `docs/V2_PLAN.md`, `docs/node-protocol.md`, ROADMAP §V2, README V2 section + node usage, ARCHITECTURE node target note + layer table, HARDWARE C3 Super Mini wiring/CP2102/HW-131 notes, HIL-39 (written, not run), VALIDATION §3.22, V1_PLAN link to V2_PLAN, ADR-0076. No `esp_now`/Node Link in the AKN main firmware (that is AKN-0030). Verified: host 180/180, node firmware build (esp32c3) green (`node/build/akn-node.bin`), firmware + kit builds, `scripts/check.sh` 31/31. NOT run: HIL-39 (needs a main-side command path / AKN-0030), emulator (node is outside the S3 emulator images). ADR-0076.
**Goal.** Start V2 with existing inventory only: write the V2 plan, the pure ESP-NOW helper-node protocol v1 with host tests, a separate ESP32-C3 node firmware that performs bounded scan/deauth/beacon commands, and its build/policy tooling.
**Files.** `docs/V2_PLAN.md`, `docs/node-protocol.md`, `components/akn_node_proto/`, `node/`, `node/sdkconfig.defaults`, `scripts/build_node.sh`, `scripts/check_node_policy.py`, `scripts/test_check_node_policy.py`, `test/host/test_node_proto.c`, `test/host/CMakeLists.txt`, `scripts/check.sh`, `scripts/check_layers.py`, docs updates, ADR-0076.
**Deps.** AKN-0022 (shares pure `dot11_mgmt` builders), ADR-0069 (unassociated-STA TX precondition).
**AC.**
1. Protocol frame ≤ 250 B with magic/version/type/flags/node_id/seq/length/CRC16; all 12 messages encode/decode with strict bounds; unknown type/CRC/truncation rejected; host tests cover round-trip, corruption and boundaries.
2. Node firmware (separate `node/` project, ESP32-C3) builds to `node/build/akn-node.bin` via `scripts/build_node.sh`; radio is unassociated STA, never connects, no TX at boot; PING/STATUS/SCAN/DEAUTH/BEACON commands are bounded and restore the control channel.
3. Node radio policy script + unit tests + check.sh (31 checks); `akn_node_proto` classified pure; main firmware untouched (no `esp_now`).
4. V2 plan states what existing hardware makes possible and what needs purchases, with honest limits (shared channel/PHY, plain ESP-NOW, PMF, regulation); HIL-39 written.
**Tests.** HOST · BUILD (node esp32c3) · HIL (written, not run).
**Out of scope.** AKN main-side Node Link port and Node app (AKN-0030); C3 BLE second radio; RC522/IR on C3; purchased modules (PN532/PN7160, CC1101, microSD, battery, SDR); encrypted/authenticated ESP-NOW session.

### AKN-0030 — AKN main-side Node Link port + "Node" app (ESP-NOW discovery/ping/commands/status)

**Status.** HOST_VERIFIED (HIL not run: needs two C3 boards + S3 over real ESP-NOW for HIL-39) — `components/akn_node_link` (pure `node_link.c` node table ≤8, tx queue/seq/retry 0–2, late/duplicate reply rejection, discovery broadcast PING window 2–5 s default 3 s, STATUS, SCAN chunk assembly ≤32 APs/5 s with missing/overlap/total mismatch errors, DEAUTH 100–3000 ms/20–500 ms with DEAUTH_DONE counters and timeout, BEACON_START/STOP with 1 SSID/20–1000 ms/5–60 s, node 60 s auto-stop info, ERROR → akn_err/string, stop from any state), port `port/node_link_port.c` the only `esp_now_*` caller (unassociated `WIFI_MODE_STA`, RAM storage, no connect, broadcast peer + unicast node MAC peers ≤20, RX queue, send ≤250 B, symmetric close, nothing at boot), apps/app_node (`Node: Link`, Network 4th, 32 apps total): lab-only + unencrypted warning → Discover nodes → node list → Ping/Status/Scan APs/Deauth (broadcast or BSSID+client editor, channel, duration, confirm, "waiting for node...", DEAUTH_DONE) / Beacon spam (channel, SSID, interval, duration, confirm, "node will auto-stop at 60 s", Stop); exit closes port and logs "node keeps running; radio released" when a node command is active; logs numbers/state only (no SSID/MAC). Radio policy `NODE_LINK_CALLS` + `WIFI_MODE_STA` pin + pure-core check + tests; layer L3; emulator fake seam `akn_node_link` + `test/emu/radio/v2-node-link.toml`; ADR-0077; docs updated. Verified: host 183/183 (180 existing + node_link core + UI + narrow UI), firmware + kit + emu-radio builds green, `scripts/check.sh` 31/31, emulator v2-node-link PASS. NOT run: HIL-39 on real hardware.
**Goal.** Add the main-side ESP-NOW port and the **Node** app so the S3 can discover, ping and command an ESP32-C3 helper node using `components/akn_node_proto`: discovery/ping, status, channel, scan results assembled across chunks, bounded deauth request/done, beacon start/stop, honest error/limit reporting; radio-policy allowlist for `esp_now_*` in the new port only; host/UI/emulator tests.
**Files.** New Node Link port component (the only `esp_now_*` caller; `esp_wifi_*` sharing rules with existing ports), `scripts/check_radio_policy.py` allowlist update, `apps/app_node`, main wiring, host/UI/emu tests, HIL-39 run.
**Deps.** AKN-0029, AKN-0016/ADR-0065 (STA port coexistence), ADR-0076.
**AC.**
1. Node Link port uses ESP-NOW only for the node protocol (broadcast/unicast as planned), shares the Wi-Fi radio with the existing STA/attack ports safely (channel policy documented), and is the only `esp_now_*` caller (radio policy updated with ADR).
2. Node app: discovery/ping, status (uptime/channel/tx counters/last error), channel select, scan request + chunk assembly, deauth request with explicit confirm/duration show and DEAUTH_DONE result, beacon start/stop with auto-stop notice; logs contain no SSID/MAC beyond what the UI shows.
3. Host tests for the main-side protocol client/state machines + UI tests (240×240 + narrow) + emulator scenario where a seam exists; HIL-39 executed or explicitly recorded.
**Tests.** HOST · UI · EMU · HIL.
**Out of scope.** Session/key security for ESP-NOW; C3 BLE radio; purchased modules.

---

### AKN-0031 — C3 BLE second radio (protocol v2) + Node: Link BLE scan and BLE adv spam

**Status.** HOST_VERIFIED + node build verified (HIL not run; emulator scenario written) — `components/akn_node_proto` v2: magic `AKN2`/frame/CRC unchanged, Wi-Fi types 1..12 stay wire version 1, new BLE types 13..16 carry version 2 (`BLE_SCAN_REQ` duration 1–5 s; `BLE_SCAN_RESULT` chunks `chunk_idx`/`chunk_total` 1..24, `count` ≤6, records addr 6 B, addr_type 0..3, rssi i8, adv_len ≤31, raw AD bytes; ≤24 devices, greedy ≤6 records & payload ≤235; `BLE_ADV_START` channel 0/37/38/39, mode 1..5 FLOOD/UUID_SPAM/NAME_SPOOF/IBEACON/EDDYSTONE, interval 100–1000 ms, duration 5–60 s; `BLE_ADV_STOP` empty; ACK/ERROR); `type_min_version()` decoder accepts 1..2, refuses v1+BLE type and versions 0/3, unknown type `NOT_SUPPORTED` before CRC; strict exact-length/bounds; `test_node_proto.c` 12 tests (new BLE round-trips/bounds + version compatibility). Node: `node/sdkconfig.defaults` NimBLE `CONFIG_BT_ENABLED=y`, observer+broadcaster on, central+peripheral off; `node/components/akn_node/node_ble.c/h` the only NimBLE caller (lazy host init on command, passive `ble_gap_disc` `passive=1` 1–5 s ≤24 devices deduped, non-connectable/non-discoverable adv reusing pure `adv_build`/`adv_policy`/`ble_spam_ctrl` 100–1000 ms ≤60 s auto-stop, stop on command; central/connect/GATT forbidden); `node_cmd.c` handles all BLE messages (greedy chunks, empty scan chunk, `ble_err_code`, `node_ble_init`/`node_ble_adv_tick`, `node_cmd_busy`), single-radio rule: Wi-Fi commands (SCAN/DEAUTH/BEACON) and BLE commands (scan/adv/adv stop) never run together and the conflicting request returns `ERROR(BUSY)`; `scripts/check_node_policy.py` pins BLE calls to `node_ble.c`, forbids connect/security/GATT and central/peripheral modes, requires passive scan + non-connectable adv start/stop and sdkconfig role keys; `test_check_node_policy.py` 19 tests. Main link (`components/akn_node_link`): BLE scan (6 s hard window, no retries, chunk mask assembly, duplicate/mismatch/overflow errors, ≤24 devices, `NODE_LINK_STATE_BLE_SCAN`), BLE adv start/validate/stop (ACK → `BLE_ADV_ACTIVE`, 60 s local deadline, requested-duration `BLE_ADV_STOP` with `DURATION`, user `USER`, `NOT_RUNNING` → `AUTO_STOP`, `ERROR(BUSY)` → `AKN_ERR_BUSY`, late replies counted); `test_node_link.c` 10 tests. `apps/app_node` (`Node: Link`): command menu adds **BLE scan** (running "passive 3 s window 6 s", list name/address/RSSI ≤4 visible rows, detail with type/rssi/len, flags, name, UUID16/UUID128/mfg/svc16, beacon class via existing `ble_adv` parser) and **BLE adv spam** (Mode/Channel/Interval/Duration/Start setup, confirm dialog "authorised lab only", "node will auto-stop at 60 s", "exit: node keeps running", running screen mode/channel/int/dur, elapsed, `OK/BACK: stop`, `Stopping adv...`/`waiting for ACK`, results `stopped: user/duration`, `auto-stop at 60 s`, busy/aborted/error; logs numbers/state only, no BLE address or name); host UI fake port answers two BLE_SCAN_RESULT chunks + BLE_ADV ACK/ERROR BUSY/NOT_RUNNING; `test_ui_node.c` 9 tests, `test_ui_narrow_node.c` 2 tests (240×240 full-screen checks). Emulator fake seam (`test/emu/radio_image/components/akn_node_link/node_link_port_fake.c`) answers BLE scan chunks + adv ACK; new `test/emu/radio/v2-node-link-ble.toml` (not executed here if esp-emu absent). Docs: `docs/node-protocol.md` (v2 table/formats/limits/busy), `docs/V2_PLAN.md` V2.2, README, V1_USER_GUIDE §17, HIL-39 BLE steps, SECURITY_SCOPE BLE observer/broadcaster limits, VALIDATION §3.24, ARCHITECTURE, ADR-0078. Verified: host 183/183 ctest (new Unity cases in existing suites: node_proto 12, node_link 10, ui_node 9, narrow 2), `scripts/check.sh` 31/31, node build (esp32c3) green, AKN prod+kit builds green. NOT run: HIL-39 (C3 board + phone BLE scanner + S3).

**Goal.** Make the ESP32-C3 node's BLE radio a second remote capability over the existing ESP-NOW protocol and expose BLE scan/adv spam in the main-side Node: Link app without breaking v1 Wi-Fi compatibility.

**Deps.** AKN-0029, AKN-0030, ADR-0076/0077.

**Out of scope.** BLE central/peripheral/GATT on the node; BLE connection/sniffing; new ports or session security; purchases.

---

### AKN-0032 — C3 passive PMKID/handshake capture (protocol v2) + Node: Link "PMKID capture" tool

**Status.** HOST_VERIFIED + node build verified + emulator scenario PASS (HIL not run) — `components/akn_node_proto` v2 adds types 17..20 (`PMKID_START` channel 1..14 / duration 5..60 s, passive; `PMKID_RESULT` ordered fragments `chunk_idx`/`chunk_total` 1..16, `total_len` 1..1400, kind 1 PMKID / 2 HS, `ssid_len` 0..32 + SSID, `bssid` 6, line bytes ≤191 at 32-byte SSID, payload ≤235; `PMKID_STOP` empty; `PMKID_DONE` 19 octets rx/eapol frames, pmkid/hs counts ≤16, tx/rx errors, stop reason 0..3) with same `AKN2` frame/CRC, version 2 min version, strict bounds; `test_node_proto.c` 15 Unity tests (3 new). Node: `node_radio.c` gains the bounded promiscuous RX queue (MGMT+DATA+CTRL filter, 8×600 B, symmetric start/stop, dropped counter) — still the only `esp_wifi_*` caller; `node_pmkid.c/h` passive capture using the unchanged pure `eapol_core`/`wpa22000` (+ `survey`/`dot11_frame`/`sec_audit`) compiled from the repository in `node/components/akn_node/CMakeLists.txt`: control-channel ACK then next-tick tune, beacon/probe SSID learning, M1 PMKID KDE, 4 handshake peer slots, ≤16 deduped findings (≤1400 B line), chunked `PMKID_RESULT`, `PMKID_DONE` on stop/duration before control-channel restore, no 802.11 TX; `node_cmd.c` START/STOP + PMKID in `node_cmd_busy()` and every busy check; `scripts/check_node_policy.py` pins promiscuous calls/filters to `node_radio.c`, EAPOL/22000 calls to `node_pmkid.c`, forbids TX there, requires pure EAPOL/22000 sources in node CMake; `test_check_node_policy.py` 25 tests (6 new). Main link `components/akn_node_link`: `node_link_validate_pmkid`, `node_link_pmkid_start/stop`, states `PMKID_START/RUNNING/STOP`, ordered fragment assembly (idx 0 first, matching header, no gaps/overlaps, exact total length, ≤16 findings), `PMKID_DONE` counters/reasons, `NOT_RUNNING` auto-stop, `ERROR(BUSY)` mapping, duration+3 s timeout, local abort; `test_node_link.c` 12 tests (2 new). App `apps/app_node` (`Node: Link`): 8th command `PMKID capture` — setup (Channel 1..14 default strongest AP from last Scan APs or 6, Duration 5/10/30/60 s, `passive capture`/`no deauth from node`), confirm (`authorised lab only`, `passive capture - no deauth from node`, `exit: node keeps running`), running screen (ch/dur, elapsed, live found pmkid/hs, `rx - eapol - (done)`, `BACK stops`, stop `Stopping capture...`/`waiting for DONE`), channel handoff to capture channel after START ACK and back to 1 after DONE, result screen (pmkid/hs, rx/eapol, stop reason + tx/rx errors, findings `PMKID`/`HS` + SSID + BSSID list, UP/DOWN scroll), `Save .22000` via `node_pmkid_save.c/h` (storage API atomic write + byte-exact read-back, `captures/node_pmkid_NNNN.22000`, next free index scanned) and saved screen (path, findings count, `cracking is a PC task`, `hashcat -m 22000`); `app_node` adds `akn_storage`; host UI fake PMKID replies + BUSY/NOT_RUNNING/auto-complete flags; `test_ui_node.c` 11 tests (2 new), `test_ui_narrow_node.c` 3 tests (1 new); logs numbers/state only. Emulator fake seam (`test/emu/radio_image/components/akn_node_link/node_link_port_fake.c`) answers PMKID_START/STOP with chunked results + DONE; new `test/emu/radio/v2-node-pmkid.toml` PASS. Docs: `docs/node-protocol.md` (types/payloads/bounds/channel handoff/busy/errors), `docs/V2_PLAN.md` V2.3 + §8 two-radio S3 evil twin + C3 passive capture recipe/limits, `docs/V1_USER_GUIDE.md` §17 PMKID steps, `docs/HIL_CHECKLIST.md` HIL-39 PMKID + hashcat verification, `docs/SECURITY_SCOPE.md` passive/no-TX/PC-cracking, `docs/VALIDATION.md` §3.25, `ARCHITECTURE.md`, `README.md`, ADR-0079. Verified: host 183/183 ctest (cases increased), `scripts/check.sh` 31/31, AKN prod + kit builds green, emu-radio build green, node build (esp32c3) green, emulator `emu-v2-node-pmkid` PASS. NOT run: HIL-39 (owned C3 + S3 + owned WPA2 AP/client + PC `hashcat -m 22000`).
**Goal.** Add passive PMKID/4-way handshake capture to the ESP32-C3 helper node over protocol v2 (fragmented 22000 lines, counters, busy rule, no deauth/trigger TX) and a confirmed `PMKID capture` tool with `.22000` save in the main-side Node: Link app, including the documented S3 evil-twin + C3 capture two-radio recipe.
**Files.** `components/akn_node_proto/{include/node_proto.h,node_proto.c}`, `node/components/akn_node/{node_radio.c,node_pmkid.c,node_pmkid.h,node_cmd.c,CMakeLists.txt}` (pure `eapol_core`/`wpa22000` added by repo path), `components/akn_node_link/{include/node_link.h,node_link.c}`, `apps/app_node/{app_node.c,node_pmkid_save.c,node_pmkid_save.h,CMakeLists.txt}`, `scripts/check_node_policy.py`, `scripts/test_check_node_policy.py`, `test/host/{test_node_proto.c,test_node_link.c,test_ui_node.c,test_ui_narrow_node.c,CMakeLists.txt}`, `test/host/port/ui_port_node_link.{c,h}`, `test/emu/radio_image/components/akn_node_link/node_link_port_fake.c`, `test/emu/radio/v2-node-pmkid.toml`, docs, ADR-0079.
**Deps.** AKN-0029, AKN-0030, AKN-0031, AKN-0009 (pure `eapol_core`/`wpa22000`), ADR-0060/0076/0077/0078.
**AC.**
1. Protocol v2 types 17..20 with strict bounds, fragmented result header/line bytes, `PMKID_DONE` counters, version/CRC rules unchanged; host round-trip/fragment/corruption/bounds tests.
2. Node promiscuous RX only during PMKID command (symmetric close) in `node_radio.c`; passive capture in `node_pmkid.c` using pure EAPOL/22000 cores, ≤16 findings, busy with every other command, no 802.11 TX; node policy/tests; node firmware builds.
3. Main link: PMKID start/stop, ordered fragment assembly with missing/overlapping/mismatch errors, ≤16 findings, DONE counters, error/timeout; host tests.
4. Node: Link app: warning/confirm, channel (survey or manual 1..14)/duration 5..60 s, running screen with status/elapsed/found pmkid+hs/rx+eapol (done counters)/`BACK stops`, result list (kind/SSID/BSSID), `Save .22000` to `captures/node_pmkid_NNNN.22000` with read-back validation, `/path` + `cracking is a PC task (hashcat -m 22000)` note, no SSID/BSSID/key in logs; UI tests 240×240 + narrow; host tests.
5. Emulator fake seam PMKID replies + `v2-node-pmkid.toml` (run PASS or recorded honestly).
6. Docs (node-protocol, V2_PLAN V2.3 + dual-radio recipe, user guide, HIL-39, security, validation, architecture, README), ADR-0079; regression green (no existing Wi-Fi/BLE message broken).
**Tests.** HOST · UI · NARROW · NODE BUILD · EMU (PASS) · HIL (written, not run).
**Out of scope.** Deauth/trigger from the node (passive capture only); on-device cracking; orchestrated "S3 evil twin triggers, C3 captures and returns results" auto-flow (recipe in docs/V2_PLAN.md §8).

---

### AKN-0033 — Emulator suite repair after V1/V2 (ADR-0080)

**Status.** EMU_VERIFIED (production) + HOST_VERIFIED — production emulator **30/30 PASS** (`Emulator scenarios: 30 passed, 0 failed`), host 183/183, check 31/31, prod + kit builds green. Other image packages (radio/storage/lf/usb/fwupdate): scenarios touched where they were read, not re-run in this pass.
**Goal.** Bring the Tier 3 emulator suite back to truth after V1/V2 growth, distinguishing real firmware regressions from harness gaps and stale scenarios.
**Root causes found.** (1) boot internal heap 115 180 B < 200 000 B floor — real regression: large zero-init statics of V1/V2 apps in internal `.bss` (fixed by `EXT_RAM_BSS_ATTR`, PSRAM; floor unchanged); (2) `btController` task watchdog hang — harness never passed `--elf` to esp-emu, so the emulated BLE controller had no backend; (3) esp-emu `[INFO …]` host diagnostics parsed as firmware output; (4) IR RMT `flush timeout` driver log was in the forbidden bare word; (5) two real defects exposed: `akn_storage` notify before task handle, 2.3 KB receive frames on the UI task stack (raw-L2/DNS/DHCP apps → PSRAM statics); (6) stale baselines (registry n=32, two-level launcher rows, selftest RAM block, BLE flood list refresh, DNS fake response counting).
**Files.** `sdkconfig.defaults`, `scripts/test_emu.py`, `scripts/test_emu_harness.py`, apps/components statics (`app_net_toolkit`, `app_node`, `app_ir`, `app_net_attack`, `app_net_dnsdhcp`, `akn_storage`, `akn_nfc`, `akn_subghz`, …), `test/emu/**` TOMLs, `test/emu/radio_image/**` fake seam, docs (VALIDATION, TESTING, DEVELOPMENT), ADR-0080.
**AC.** 1) production scenarios pass (30/30); 2) host/check/build green; 3) real defects fixed in code, harness gaps fixed in harness, stale expectations updated with honest reasons; 4) ADR-0080 + VALIDATION record root causes and the exact pass count.
**Tests.** EMU (production 30/30 PASS) · HOST 183/183 · CHECK 31/31 · BUILD prod/kit.

---

### AKN-0034 — WPS UI app (`WiFi: WPS PIN`) + emulator scenario + HIL-38 run (IMPLEMENTED; HIL-38 not run)

**Status.** HOST_VERIFIED (UI + narrow UI) + emulator radio-image scenario **PASS**; HIL-38 **not run (HIL_OPEN)** — needs an owned AP with WPS PIN enabled. Delivered over the AKN-0028 engine/port (ADR-0082).
**Goal (delivered).** `apps/app_wps` (`id = "wps"`, title `WPS: PIN`, WiFi category last row after WiFi: Survey): warning screen (`WPS PIN test`, `authorised lab only`, `3 wrong PINs can lock WPS`, `owned AP only; 5 s/attempt`, `PIN/PSK are not logged`, `split or single PIN mode`), target selection from survey APs with a WPS vendor IE (channel 1–14) plus manual BSSID/channel (`No WPS APs - run Survey first` when none; BSSID 17-char editor, channel 1–14), mode selection (`Split PIN scan` 10,000+1,000 with masked `first half found` on phase 2; or `Single PIN` 8-digit checksum-validated editor), confirmation `Start WPS PIN?` naming SSID/channel/BSSID/mode bounds and `owned/authorised AP only`, running screen (SSID/BSSID/mode, live auth/assoc/EAP/M1–M8 stage, attempts, split `first n/10000` / `second m/1000`, `fails f/3`, `lockouts l/3`, masked PIN, `retry after X s`, `BACK stops now`, `PIN/PSK not logged`), immediate BACK stop closing the radio, and result screens `DONE` (PIN/SSID/PSK only here, `OK: Save  BACK: target`), `LOCKED: router WPS locked`/`LOCKED: max lockouts`, `NACK`, `TIMEOUT`, `EXHAUSTED`, `STOPPED`, `ERROR`, with retry countdown where applicable. Save is a **separate confirmation** (`Save WPS result?` stating `captures/wps_result_NNNN.txt`, `PIN/SSID/PSK in plain text`, `authorised test only`, `keep this file private`), atomic write + read-back (`akn-wps-result 1`, index 0001–9999, non-printables sanitized). `WPS port unavailable` alert when the port cannot open. Console logs carry state/count/mode/channel only; no PIN/PSK/SSID/BSSID (host + emulator assertions).
**Port/API additions (backward-compatible, ADR-0082).** `akn_wps_air_port_start_single(cfg, pin)` for single-PIN mode; status adds live `stage`, `last_outcome`/`last_reason`, `candidate_index`, `first_half`, `consecutive_failures`, `lockout_count`, `retry_after_ms`; symbol renames to avoid ESP-IDF `wpa_supplicant` link collisions (`wps_pin_checksum` → `akn_wps_pin_checksum`; `wps_kdf`/`wps_derive_keys`/`wps_derive_psk` → `akn_wps_*`). Pure AKN-0027/0028 engine semantics unchanged.
**Emulator seam.** Radio image ninth substitution `akn_wifi_attack`: builds production pure WPS cores and existing `wifi_attack_port.c`/`wifi_ap_port.c`, substitutes only `wps_air_port.c` with `test/emu/radio_image/components/akn_wifi_attack/wps_air_port_fake.c` driven by pokable `emu_wps_scene` (`RADIO_POKE_VARS`), with `emu-wps:` counters/channel-only logs. `check_emu_image.py` cap 9 + unit tests updated. `test/emu/radio/v2-wps-pin.toml` covers warning → empty survey → manual target ch7 → split run → DONE → save confirm → saved → second run BACK stop → STOPPED → exit, forbidding PIN/PSK/SSID/BSSID/task_wdt/fault/Guru in the serial log. Existing production/radio TOMLs updated for the sixth WiFi row (`WPS: PIN`) and `n=33` registry baseline.
**Files.** `apps/app_wps/{app_wps.c,wps_store.c,wps_store.h,wps_tick.c,wps_tick.h,CMakeLists.txt,linker.lf}`, `components/akn_wifi_attack/include/akn_wps_air_port.h`, `components/akn_wifi_attack/port/wps_air_port.c`, WPS core symbol renames, `main/app_registry.{c,h}`, `components/akn_app/app_catalog.c`, `test/host/{test_ui_wps.c,test_ui_narrow_wps.c,CMakeLists.txt,test_ui_narrow_launcher.c,port/ui_port_wps_air.c,port/ui_port_wps_air.h}`, `test/emu/radio_image/{CMakeLists.txt,components/akn_wifi_attack/{CMakeLists.txt,wps_air_port_fake.c}}`, `scripts/{check_emu_image.py,test_check_emu_image.py,test_emu.py,test_emu_harness.py}`, `test/emu/radio/v2-wps-pin.toml`, `test/emu/**/*.toml` navigation/baseline updates, docs + ADR-0082.
**Verification.** Host `ctest` **189/189** (includes `akn_ui_wps_tests` 11 cases and `akn_ui_narrow_wps_tests` 3 cases at 240×240); `scripts/check.sh` **31/31** (421 script unit tests); production, kit and emu-radio builds clean (0 warnings); emulator radio `v2-wps-pin` PASS (66 s), modified radio scenarios `v10-radio-scan/detail/errors/lifecycle/capture/nocard` 6/6 PASS, `v2-node-*` PASS; production emulator 30/30 PASS (scenarios run in chunks because of the 10-min background command limit; all 30 passed). `scripts/fmt.sh --check` not verifiable on this host (no clang-format; container formatter version differs — pre-existing issue), files follow 4-space/100-column style. Logs checked free of PIN/PSK/SSID/BSSID by tests and scenario forbid list.
**HIL-38 (OPEN).** Updated in `docs/HIL_CHECKLIST.md`: own AP with WPS PIN enabled, observe 3-error/lockout warning and timing, NACK + retry countdown, split run/`first half found`, immediate BACK stop/radio release, DONE PIN/SSID/PSK matching AP PSK, save dialog plain-text warning + exported file, console log capture free of secrets, delete result file after test. **Not run** — no physical AP/hardware in this environment.
**Out of scope.** Pixie Dust offline crypto, persistence of cracked PINs beyond the explicit result file, WPS registrar/AP mode, WPA3/SAE-only APs.

### AKN-0035 — Emulator image packages repair (radio/storage/lf/usb/fwupdate) (IMPLEMENTED)

**Status.** EMU_VERIFIED + HOST_VERIFIED — production **30/30**, storage **41/41**, radio **16/16**, lf **8/8**, usb **8/8**, fwupdate **2/2**, soak **13/13**, power **3/3** (all on rebuilt images); host **189/189**, check **31/31**, production/kit/emu builds clean (0 warnings). One real firmware regression fixed (WPS port internal statics to PSRAM); all other failures were test-only seed capacity or stale scenario/timing baselines (ADR-0083).
**Goal.** Re-run and bring to truth the remaining esp-emu image packages (`--emu-radio`, `--emu-storage`, `--emu-lf`, `--emu-usb`, `--emu-fwupdate`): fix harness gaps/stale scenarios, add any missing fake seams, and record exact pass counts per package in VALIDATION with honest not-run items.
**Root causes found.** (1) **Real regression:** AKN-0034's zero-init WPS port statics (`s_rx_stage` 1 026 B, `s_air` 2 712 B in `port/wps_air_port.c`) pushed the fwupdate check point to `int_min=197 160 B` (< 200 000 B floor); moved to PSRAM with `EXT_RAM_BSS_ATTR` (ADR-0083), restoring 200 524 B apply / 200 580 B refused and production 212 952 B boot / `int_min` 212 800 B. (2) **fwupdate seed capacity:** the app image grew to 2 067 504 B, so three full copies no longer fit the unchanged 4 MB `fwstage`; `stage.py` now seeds one `good.bin`, and `usb_msc_fake.c` derives `badhash.bin` (last-byte flip) and `other.bin` (project-field patch) in place. (3) **Stale USB-HID baseline:** seed is 4 lines / 23 keys / 460 ms / 46 reports / 450 ms / `0xb8a088d0` (old 25-key/`0xeb8e85c5` values were stale); updated `v12-hid-run`, `v12-hid-refused`, `soak/v12-soak`, measurements. (4) **Stale soak navigation/timing:** `v03-soak` still used the pre-AKN-0015 IR menu (rewritten to the profile-manager flow); `v10-soak` ignored the sixth WiFi row (`WPS: PIN`); `v04-soak` expected 7-page NFC writes / one dump / old post-NFC navigation; `v05-soak` had an overlapping OK hold and DOWN press; `v07-soak`'s self-test walk started at 6.8 s while checks now finish ~7.5 s (shifted post-run-all schedule, pokes and `end_ms` by +2900 ms so the walk starts at 9.7 s as in passing `v07-selftest`); with the module poll's 1 s phase, the slot-0 withdrawal was detected after the old alert-close key, so the slot-0 poke moved 100 ms earlier (34100 ms, after pin 40 is armed) and the close-alert/leave-GPIO/I2C keys moved +500 ms, leaving SPI and the next poke unchanged; pass 2 keeps its +61690 ms key / +61450 ms poke offsets plus an extra +2900 ms on its walk/body keys (indices 161-306), pokes 19-34 and `end_ms` (138660 ms) so run-all at 67190 to walk at 74290 keeps the same ~7.1 s check gap; the UART text-scene pokes moved after monitor open (62020 / 126610 ms) so the monitor's clear-on-open no longer drains the first scene byte (1299 B / 0x8dbfe7b7 vs 1300 B / 0x26ff6cd1). No harness (`scripts/test_emu.py`/shards) change was needed.
**Files.** `components/akn_wifi_attack/port/wps_air_port.c`, `test/emu/fwupdate_image/{stage.py,components/akn_usb_msc/usb_msc_fake.c}`, `test/emu/usb/{v12-hid-run.toml,v12-hid-refused.toml}`, `test/emu/soak/{v03-soak.toml,v04-soak.toml,v05-soak.toml,v07-soak.toml,v10-soak.toml,v12-soak.toml}`, `docs/{VALIDATION.md,DEVELOPMENT.md,measurements.md}`, `DECISIONS.md` (ADR-0083).
**Deps.** AKN-0033, AKN-0034.
**AC.** 1) Each image package reports its exact scenario pass/fail count (or an honest documented gap); 2) real firmware defects exposed are fixed in code, stale baselines updated with reasons; 3) host/check/build/production emulator stay green.
**Verification.** Host Docker `scripts/test_host.sh`: `100% tests passed, 0 tests failed out of 189` (56.31 s). `scripts/check.sh`: `31/31` passed (421 script unit tests). Builds with `scripts/build.sh --docker` / `--kit` / `--emu-radio` / `--emu-lf` / `--emu-usb` / `--emu-storage` / `--emu-fwupdate`: complete, 0 warnings (`-Werror`). Emulator: production 30/30 (15+15 chunks), radio 16/16, storage 41/41 (13+14+14 shards), lf 8/8 (4+4), usb 8/8 (run 50 s, refused 116 s, suspend 47 s, unplug 50 s, boot 20 s, abort 49 s, nocard 31 s, power-hold 350 s), fwupdate 2/2 (refused 87 s, apply 97 s), soak 13/13 (v01 492 s, v02 438 s, v03 450 s, v04 407 s, v05 366 s, v06 393 s, v07 1159 s, v10 301 s, v10-exit 272 s, v11-lf 173 s, v12-hid 369 s, v13-power 1716 s, v15-fw 379 s), power 3/3 (dim 267 s, idle 457 s, setting 671 s). `scripts/fmt.sh --check` not verifiable on this host (no clang-format; container version differs — pre-existing), files follow 4-space/100-column style. `check_emu_image.py --image X` reports only the documented pre-existing `SPIFFS_OBJ_NAME_LEN` sdkconfig difference (root 64 vs fresh image defaults 32; VALIDATION §3.16/§3.28), no new component/partition drift. No host test can assert ESP-IDF section placement; the regression guard is the `v15-fw-*`/`v0-boot` `int_min >= 200 000` gate. No HIL in scope; no hardware was used.
**Tests.** EMU (all packages + soak/power PASS) · HOST 189/189 · CHECK 31/31 · BUILD prod/kit/emu-*.
**Out of scope.** New emulator features or RF fidelity; new image packages; HIL.

### AKN-0036 — C3 node optional RC522/IR backup peripherals (V2.4) (IMPLEMENTED)

**Status.** HOST_VERIFIED + NODE BUILD + EMU scenario — host **189/189**, check **31/31**, node build **0 warnings**, production/kit/emu-radio builds **0 warnings**, radio emulator `v2-node-nfc-ir` PASS + `v2-node-link`/`v2-node-pmkid`/`v2-node-link-ble` PASS, production emulator **30/30**. NFC/IR **HIL-39 steps written, not run** (no physical C3/RC522/IR in this environment). Spare owned RC522/IR parts only; no purchase.
**Goal.** Extend the ESP32-C3 helper-node firmware/protocol (v3) with optional backup NFC (RC522) read and IR capture/transmit commands using only the spare owned modules, bounded and single-radio/busy-aware with the existing Wi-Fi/BLE commands.
**Implementation.** Protocol v3 (`NODE_PROTO_VERSION=0x03`, types 21..25, v1/v2 types byte-identical; strict bounds and CRC): `NFC_REQ` 1..5 s, `NFC_RESULT` ordered chunks of one record (`found`, UID ≤10, ATQA, SAK, type 0..9), `IR_CAPTURE_REQ` 2..10 s, `IR_CAPTURE_RESULT` (protocol 0..7, flags, addr/cmd bits+values, raw count ≤256, line ≤64 ASCII), `IR_SEND_REQ` (protocol 1..7, toggle, addr/cmd, repeats 1..3), `ACK`/`ERROR`. Node: `node_nfc.c` (only SPI/GPIO; pure `rc522.c`+`nfc_ident.c`, lazy SPI2 4 MHz, field off after read, read-only), `node_ir.c` (only RMT; pure `akn_ir` codec/symbols/tx guard, lazy RX/TX, capture/decode or RAW, 1..3-frame send), `include/node_pins.h` (RC522 SCK4/MOSI6/MISO5/CS7/RST3; IR RX1/TX0; GPIO10 free), `node_cmd.c` busy/error mapping, no boot init. Concurrency decision: NFC/IR serialised with radio commands (`ERROR(BUSY)`) because the single command loop would starve radio ticks (node-protocol §3/§5, V2_PLAN §9). Policy pins SPI/GPIO to `node_nfc.c`, RMT to `node_ir.c`, pure sources/`node_pins.h`, radio/NimBLE rules unchanged. Main: `node_link.c` NFC/IR states (strict chunk assembly ≤1 record, no-tag DONE_OK, capture decode, send ACK/BUSY/ERROR, no retries); Node: Link menu (11 rows) adds **NFC read**, **IR capture**, **IR send** (repeats 1..3, confirmation `authorised lab only`/`own devices only`); UID and IR address/command screen-only, never logged. Emulator fake seam + `v2-node-nfc-ir.toml`; `v2-node-pmkid.toml` navigation updated. Wiring HARDWARE §4.1; honest limits V2_PLAN §9 (RC522 read-only/no emulation, IR range/calibration, tight C3 pin budget, no concurrent NFC/IR+radio); ADR-0084.
**Files.** `node/components/akn_node/{node_nfc.c,node_ir.c,node_cmd.c,CMakeLists.txt,include/node_nfc.h,include/node_ir.h,include/node_pins.h}`, `node/sdkconfig.defaults`, `components/akn_node_proto/{include/node_proto.h,node_proto.c}`, `components/akn_node_link/{include/node_link.h,node_link.c}`, `apps/app_node/app_node.c`, `scripts/check_node_policy.py`, `scripts/test_check_node_policy.py`, `test/host/{test_node_proto.c,test_node_link.c,test_ui_node.c,test_ui_narrow_node.c,port/ui_port_node_link.c,port/ui_port_node_link.h}`, `test/emu/radio_image/components/akn_node_link/node_link_port_fake.c`, `test/emu/radio/{v2-node-nfc-ir.toml,v2-node-pmkid.toml}`, `HARDWARE.md`, `ARCHITECTURE.md`, `README.md`, `docs/{node-protocol.md,V2_PLAN.md,SECURITY_SCOPE.md,HIL_CHECKLIST.md,VALIDATION.md}`, `DECISIONS.md` (ADR-0084).
**Deps.** AKN-0029, AKN-0030, AKN-0031, AKN-0032; spare RC522/IR wiring listed in V2_PLAN / HARDWARE §4.1.
**AC.** 1) Protocol stays backward compatible; new commands strictly bounded (counts, durations, payload sizes) with `ERROR(BUSY)` against conflicting radio commands. 2) Node policy pins new drivers to dedicated files; node build and host tests green; honest limit/purchase notes in V2_PLAN. — **Met** (see `docs/VALIDATION.md` §3.30).
**Verification.** Host Docker `scripts/test_host.sh`: `100% tests passed, 0 tests failed out of 189` (54.19 s); `scripts/check.sh`: `31/31` (429 script unit tests); `scripts/build_node.sh --docker` 0 warnings; `scripts/build.sh --docker` / `--kit` / `--emu-radio` 0 warnings; `test_emu.sh --image radio` new `v2-node-nfc-ir` PASS + `v2-node-link`, `v2-node-pmkid`, `v2-node-link-ble` PASS; production emulator 30/30 (6 batches). `scripts/fmt.sh --check` not verifiable on this host (no clang-format; pre-existing). HIL-39 NFC/IR steps written, **not run**.
**Tests.** HOST 189/189 · CHECK 31/31 · NODE BUILD 0 warnings · BUILD prod/kit/emu-radio 0 warnings · EMU radio scenario PASS · EMU prod 30/30 · HIL (written, not run).
**Out of scope.** Purchased modules (PN532/PN7160, CC1101, microSD, battery, SDR); card emulation; IR learning databases beyond existing codecs.

---

## Notes

- Task IDs use the `AKN-XXXX` prefix; legacy/dormant history is in `docs/archive/`.
- Each task follows the pure core + thin port pattern (ARCHITECTURE.md §2).
- Host tests are required for all pure logic; emulator tests for integration where a seam exists; HIL for real hardware.
- Update DECISIONS.md with ADRs for architectural deviations and for any change to read-only locks.
- V1 uses existing inventory only; absent hardware must be reported as unavailable, never faked.
- Conventions: C11, 4-space indent, `snake_case`, 100-column soft limit.
