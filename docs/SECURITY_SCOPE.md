# AKN ONE — Security Scope & Attack Boundaries

This document defines what AKN ONE will and will not do as an attack-oriented cyberdeck. It is
binding on feature design, not a disclaimer. Every attack tool must fit within these
boundaries; anything outside them is rejected regardless of technical merit.

## 1. Product Thesis

AKN ONE is an **attack-focused cybersecurity testing device**. Unlike defense/education tools
that only detect or simulate threats, AKN ONE actively performs authorised attacks against
targets the operator owns or has explicit permission to test. It maximizes use of the existing
hardware inventory in V1 and adds capability only in later versions.

## 2. Authorized Use Contexts

Designed for owned hardware, authorised penetration testing (explicit written permission), CTF
environments, isolated lab test rigs and controlled educational attack labs. Identifiers are
shown on the device screen and written to the operator's own storage; console logs carry counts.

## 3. Attack Categories & Scope

### 3.1 Wi-Fi Attacks (In-Scope)
- Survey and security audit (AP scan, channel/RSSI history, RSN/WPS/cipher/PMF inspection;
  findings are observations of advertised IEs — "open", "WEP", "PMF absent", "WPS enabled" — and
  never exploit claims, ADR-0056)
- Targeted/broadcast deauthentication and disassociation (AKN-0006, ADR-0057): selected from
  the survey AP list (AP, AP+client) or as a channel-wide broadcast; deauth/disassoc mode,
  reason code, interval (50 ms–5 s) and bounded duration (≤60 s). The UI requires an explicit
  confirmation naming the target BSSID/client MAC (or broadcast channel) and parameters, shows
  frames sent / elapsed / remaining / channel / active mode, warns that WPA3/802.11w PMF
  prevents deauth (and suggests a unicast AP+client target for phones rather than broadcast),
  shows `TX ok`/`err` port counters and a one-time failure warning, and stops immediately on
  BACK/OK or app exit, closing the radio (no hidden background run). The attack port opens an
  unassociated station interface (`WIFI_MODE_STA`, never connects or writes station config)
  because `esp_wifi_80211_tx` requires STA/AP/APSTA mode (AKN-0025, ADR-0069).
- Beacon spam and probe request flood (AKN-0007, ADR-0058): fixed preset SSID list, generated
  random SSID/BSSID, wildcard probe requests or fixed-SSID probe list; single channel or
  hopping preset (1/6/11 or 1–13); rate 10 ms–1 s and bounded duration ≤60 s enforced in the
  pure controller. The UI requires explicit confirmation naming mode, channel, rate and
  duration, labels the tool "frame-level spam — not continuous RF jamming" (§3.5), shows the
  active mode, current channel/hop and sent/elapsed/remaining counters, and stops immediately
  on BACK/OK or app exit, closing the radio (no hidden background run).
- Evil twin + captive portal (AKN-0008, ADR-0059): softAP on the survey/manual SSID, channel
  1–14, open or WPA2-PSK (8–63 printable chars), serving two built-in portal templates
  (`Wi-Fi login`, `router update`) over `esp_http_server` and a captive UDP/53 DNS responder
  bound to the AP address 192.168.4.1 that answers A queries with that address and other
  types NOERROR-empty. The UI requires explicit confirmation naming SSID/channel/security/
  template, states that captures are saved to storage, and warns that the same radio cannot
  run the evil twin AP and deauth/monitor together. Only explicit portal form submissions
  (≤2048-byte bodies, bounded fields) are saved as `captures/portal_NNNN.txt` with timestamp,
  client address and field names/values; there is no HTTPS interception, no transparent
  credential capture and no auto-run. The running screen shows clients/captures/save errors
  and stops on BACK/OK or app exit, closing tick, AP, HTTP and DNS with no background run.
- PMKID / EAPOL 4-way handshake capture and trigger (AKN-0009, ADR-0060): passive receive on
  the selected survey AP/channel or a short bounded trigger deauth (wrapper over the AKN-0006
  controller: reason 7, interval 100–1000 ms, duration 0.5–3 s, same PMF warning and immediate
  stop), capturing EAPOL-Key M1–M4 from full 802.11 data frames and PMKID KDEs
  (`0xDD 0x14 00 0F AC 04`) within M1; WPA3/SAE and encrypted/protected data frames are
  skipped. Captures are exported as `captures/<ssid>_<bssid4>_<pmkid|hs>_NNNN.22000`
  (hashcat mode 22000) and matching `.pcap` files (existing `pcap_writer`,
  `LINKTYPE_IEEE802_11`), both read back and validated; the UI requires explicit confirmation
  naming the target SSID/BSSID/channel/mode, states that offline cracking is a PC task and
  that the same radio cannot run capture/trigger and AP mode together, shows the captured
  type (PMKID vs handshake) and export path, and closes the radio/tick on stop or app exit.
  No on-device cracking and no WPA3 SAE capture.
- **V2 helper-node passive PMKID capture (AKN-0032, ADR-0079):** the ESP32-C3 helper node
  captures PMKID/handshake lines **passively only** — no deauth, association or trigger frame
  is sent by `node_pmkid.c` (`scripts/check_node_policy.py` forbids all 802.11 TX calls there);
  the promiscuous RX path (`node_radio.c`, management+data+control filter, bounded queue) is
  enabled only for a confirmed `PMKID_START` (channel 1–14, duration 5–60 s, `authorised lab
  only`, `passive capture - no deauth from node`, `exit: node keeps running`) and is disabled
  symmetrically on `PMKID_STOP`, duration expiry or error. Received EAPOL-Key frames go through
  the existing pure `eapol_core`/`wpa22000` cores (WPA3/SAE and protected frames skipped),
  with at most 16 stored findings and four handshake peer slots; findings are relayed as
  fragmented `PMKID_RESULT` frames on the capture channel. On the S3 the Node app assembles
  fragments strictly in order (≤16 findings), shows counts and the result list, saves
  `captures/node_pmkid_NNNN.22000` through the storage API with atomic write + read-back
  validation, and states `cracking is a PC task (hashcat -m 22000)`. Logs carry numbers/state
  only — never SSID, BSSID or key material. PMKID capture is mutually exclusive with every
  other node command (`ERROR(BUSY)`). There is no on-device cracking; the device never uses
  captured material. The "S3 evil twin + C3 capture" two-radio scenario is documented in
  `docs/V2_PLAN.md` §8 (an S3 busy in another app cannot receive ESP-NOW results; results are
  delivered only while the Node app is open on the capture channel).
- V1.1 probe/beacon variants (AKN-0024, ADR-0073): within the AKN-0007 policy (same
  10 ms–1 s rate, ≤60 s duration, channel/hop limits, explicit confirmation and immediate
  stop) the Beacon/Probe app adds hidden-SSID beacons (SSID IE length 0), full 32-byte and
  UTF-8 SSID beacons, an RSN-IE look beacon (WPA2-PSK-CCMP or WPA3-SAE AKM IE only, no key
  material or crypto; labelled `RSN IE look only` / `open/no encryption`) and mixed probe
  requests (SSID list + wildcard, extended-rates IE). Frame builders emit IEs only; no
  association or handshake state is faked.
- V1.1 WPS PIN core (AKN-0027, ADR-0075): pure host-only WSC vendor IE/TLV codec, M1–M8
  classification/validation, M1/M2 skeleton builders, PIN checksum and split-PIN
  lockout/backoff scanner; **no crypto** (no DH/AES/HMAC/Pixie Dust), **no EAPOL-Key
  framing**, **no radio/on-air code and no UI** are shipped by AKN-0027. AKN-0028 (ADR-0081)
  delivers the on-air **engine + ESP-IDF port** (`wps_crypto`, `wps_dh`, `wps_air_core`,
  `wps_air_sm`, `port/wps_air_port.c`): unassociated `WIFI_MODE_STA`, auth/assoc +
  EAPOL-WSC M1–M8 exchange, ≤5 s per PIN attempt, 3 TX retries per step, ≥100 ms raw-TX
  spacing, immediate stop closing the radio, and backoff/lockout policy (default 3 failures,
  30 s × lockout, max 3 lockouts, AP lockout latch). AKN-0034 (ADR-0082) adds the
  `WiFi: WPS PIN` app: owned-AP/lab warning (`authorised lab only`, `3 wrong PINs can lock
  WPS`, `PIN/PSK are not logged`), explicit target selection (survey WPS AP or manual
  BSSID/channel), split-PIN or single-PIN (checksum-validated) mode, confirmation naming
  the target/bounds, live stage/attempt/split progress/lockout countdown, immediate `BACK`
  stop, and distinct `DONE`/`LOCKED`/`NACK`/`TIMEOUT`/`EXHAUSTED`/`STOPPED` result screens.
  PIN/SSID/PSK appear only on the `DONE` screen and never in console logs. No app or boot
  path starts WPS without the operator's explicit confirmation; the survey only observes
  advertised WPS presence/state. Pixie Dust offline crypto and persistence of cracked PINs
  stay out of scope.
- **WPS result file contains plain-text secrets:** `DONE` → Save is a separate explicit
  confirmation (`Save WPS result?`) and writes `captures/wps_result_NNNN.txt` with
  `PIN`, `SSID` and `PSK` in plain text for an authorised test record. The dialog states the
  file is plain text and for authorised tests only; the operator must keep the file private
  and delete it after the lab test (HIL-38). The record is never uploaded or logged.
- WPS PIN brute force is **not** part of V1/V1.1 AKN-0024; the operator-facing path is the
  AKN-0034 app over the AKN-0028 engine/port, bounded and stoppable (ADR-0074/0081/0082).
- Channel congestion via 802.11 frame flood only (not true RF jamming; see §3.5)
WPA3/802.11w PMF prevents deauth; the UI states this. Offline cracking runs on a PC. No 5 GHz.

### 3.2 Network Attacks (In-Scope, station mode)
- V1: ping sweep, ARP table, TCP port scan, DNS lookup, HTTP client, TLS certificate
  inspection, subnet calculator on local authorised networks
- AKN-0016 (ADR-0065) core: station mode only (`WIFI_MODE_STA`), one operator-configured
  SSID/password confirmed by a dialog naming the SSID; the UI states the single-radio limit
  (`single radio: STA only - Wi-Fi attack apps cannot run at the same time`). All tools are
  bounded and stoppable: ping sweep at most a `/24` (254 hosts, 200 ms/host, 45 s cap),
  TCP connect scan at most 1024 ports (300 ms/port, 60 s cap), DNS A/AAAA/PTR over UDP/53
  with a 3 s timeout, ARP table snapshot from lwIP (no ARP spoofing/poisoning), subnet
  calculator pure. Closing the app or disconnecting returns the radio to idle; SSID,
  password, IP/MAC addresses, DNS names and results are never written to console logs
  (screen and user storage only, `captures/net_NNNN.txt`, `docs/net-format.md`). The port
  is the only `esp_wifi`/`esp_netif`/lwIP/mbedTLS caller for the toolkit
  (`check_radio_policy.py`, which also confines mbedTLS/PSA client calls to that port);
  receive transports stay receive-only and `WIFI_MODE_NULL`; the attack Wi-Fi TX port runs
  an unassociated `WIFI_MODE_STA` interface (`WIFI_MODE_AP` for the evil-twin port, ADR-0069)
  and both modes are pinned by the radio policy check.
  AKN-0017 (ADR-0066) adds bounded HTTP GET/HEAD and TLS certificate inspection only for
  authorised endpoints: explicit confirmation (`authorised endpoints only`), 5 s connect/read
  and 3 s DNS timeouts, 512-byte preview with honest long/binary/chunked marks and a stop
  path; TLS inspection uses SNI with verification disabled in inspection posture, never reads
  or writes a trust store and never installs a certificate, and the screen reports `verify:
  not verified (inspection)`; no web vulnerability scanning or exploit payloads.
- V1.1 (raw L2 over 802.11): ARP spoofing/poisoning (AKN-0022, ADR-0071) and DNS
  spoofing + bounded DHCP starvation (AKN-0023, ADR-0072).
- AKN-0022 raw-L2 ARP spoofing/poisoning (`Net: ARP Spoof`, `components/akn_net_attack`,
  `docs/net-attack-format.md`): authorised lab network / owned AP and devices only,
  started only from the app after a lab warning screen, explicit victim/gateway IP+MAC and
  attacker MAC setup, a channel pick and a confirmation dialog naming targets, mode,
  interval and duration with `authorised lab network only`. The pure cores build/parse
  802.11 data frames + LLC/SNAP (ARP EtherType `0x0806` only) and 28-octet ARP
  requests/replies; the controller sends ARP replies only to the explicit victim/gateway
  pair at 0.5–5 s intervals for ≤60 s, optionally forwards victim→gateway data frames in a
  simple bounded loop (never from the attacker MAC), shows counters and an honest
  `POISON ONLY: traffic disrupted` label when forwarding is off, and on stop, duration end
  or app exit sends restore frames with the real victim/gateway mappings (3 repeats each)
  and reports `restore: ok`/`err`. No stealth mode, no autorun, no background run, no
  persistent state, no packet capture/storage, no IPv6 NDP and no automatic target
  discovery. The port opens an unassociated `WIFI_MODE_STA` interface, uses
  `esp_wifi_80211_tx` and promiscuous RX only inside `components/akn_net_attack/port`
  (radio policy pinned), and closes the radio on stop/exit. Console logs carry counts,
  channel and state labels, never an IP or MAC address. Real APs may drop frames from an
  unassociated transmitter; HIL-33 verifies on-air behavior and cache restoration.
- AKN-0023 DNS spoofing + DHCP starvation (`Net: DNS/DHCP`, `components/akn_net_attack`,
  `docs/net-attack-format.md`): one app with two lab tools, each behind an
  `authorised lab network only` warning, channel picker, explicit setup and confirmation
  dialog. **DNS Spoof (MITM)** runs over the ARP poison/forward position: explicit
  victim/gateway IP+MAC and attacker MAC, a bounded rule list of up to 8 exact
  domain→IPv4 A records (no wildcards/suffixes, case-insensitive, TTL 60), duration
  ≤60 s, answers only matching victim UDP/53 A queries with a spoofed response from the
  gateway MAC (same transaction ID, QR/AA set, RD copied, RA=0, RCODE=0, original question
  section), forwards unmatched traffic through the bounded ARP forward path, and restores
  the real ARP mappings on stop/duration/exit. **DHCP Starve** sends a bounded broadcast
  802.11 DHCPDISCOVER flood (ToDS=0, IP 0.0.0.0→255.255.255.255, UDP 68→67) with a fresh
  locally-administered MAC per frame (32-entry no-repeat ring) at 5–50 packets/s in
  200 ms bursts for ≤60 s; stop ends traffic immediately and the UI/format docs state
  honestly that the DHCP pool may stay full briefly after stop. No rogue DHCP server, no
  lease assignment, no DNSSEC bypass/validation, no stealth mode, no autorun or background
  run, no persistent state, no packet capture/storage, no IPv6 NDP. Console logs carry
  counts, channel and state labels only — never an IP, MAC or domain. The same audited
  `port/net_attack_port.c` is the only radio caller; HIL-34/35 verify the victim DNS answer
  and pool/recovery behavior.

- Web UI (AKN-0037 core, AKN-0038 pages; ADR-0085/0086): a **local lab interface only** —
  the S3's own WPA2-PSK softAP (`AKN-ONE`, 8-character unambiguous passphrase generated on
  first open, stored in NVS, shown unmasked on the device screen, never logged) on
  `192.168.4.1/24` with TCP/80 HTTP/1.1. No HTTPS/TLS, no STA join, no WAN exposure, no
  cloud or telemetry, no uploads. The same passphrase is the single web login password (no
  default or hard-coded credential). Fixed routes only: `GET /` (dashboard after login),
  `GET /login`, `POST /login`, `POST /logout` (session + session CSRF), `GET /files`,
  `GET /file?name=…`, `GET /api/status`, `GET /app.js`; request bounds 8 KB total, 16
  headers, 1 KB body with 400/413/431 responses; decoded NUL bytes are rejected. Session
  cookie `aknweb` is `HttpOnly; SameSite=Strict`; every POST requires a CSRF token (403 on
  mismatch); 5 consecutive wrong passwords lock login for 60 s (`429` + `Retry-After`).
  Every response carries `Cache-Control: no-store`, `X-Content-Type-Options: nosniff`,
  `X-Frame-Options: DENY` and `Content-Security-Policy: default-src 'none'; style-src
  'unsafe-inline'; script-src 'self'; connect-src 'self'` (one same-origin script
  `/app.js`, no inline JS, no external origins; ADR-0086). Pages are English and state
  `authorised lab only — local network`; passwords, cookies, tokens, request bodies and
  file contents are never logged. **Read-only:** the Web UI starts no radio action — no
  scan/survey trigger and no deauth/beacon/evil-twin TX; the survey card reads the newest
  saved `logs/wifi_NNNN.txt` and says `No survey data — run WiFi: Survey on the device`
  otherwise; file listing/download is limited to whitelisted `captures/` records
  (`portal_*.txt`, `wps_result_*.txt`, `*.22000`) and `logs/` records (`wifi_*.txt`,
  `uart_*.log`), validated path-free names (≤32 chars `[A-Za-z0-9._-]`, no `/`, `..`,
  leading dot, `.tmp`, NUL, spaces or unicode), served only as `application/octet-stream`
  attachments (never HTML) with a **256 KB** bound (413 over it, 404 missing/invalid, 503
  no storage), and logs are never served as HTML. Nothing starts at boot; the app opens the
  AP only after the operator accepts the lab warning and BACK/app exit closes the server,
  sockets and softAP. Single radio: while open the Web UI owns the S3 Wi-Fi radio (evil
  twin, deauth/beacon/PMKID/WPS, raw-L2 and STA/Node ports cannot run concurrently; BLE is
  unaffected); use the C3 node for TX work and run `WiFi: Survey` before opening the Web UI
  to populate the survey card.

### 3.3 Bluetooth/BLE Attacks (In-Scope)
- BLE scanner, advertisement inspection and RSSI proximity
- BLE advertising spam, UUID/device-name spoofing, iBeacon/Eddystone broadcast
- BLE GATT explorer (connect, enumerate services/characteristics on owned devices)
- V1.1 BLE connection flood (AKN-0024, ADR-0073): lightweight connection attempts against
  one explicitly owned device selected from the scanner list, confirmed with the target
  address/type and bounds (`owned device only`); interval 500–3000 ms, connect timeout
  1000–5000 ms, duration ≤60 s, max attempts 60, 8 starts/60 s window, 1 s restart gap.
  Each attempt connects and is terminated immediately; BACK/exit cancels the active
  connection. The single BLE radio is owned by the flood while running — passive scan and
  advertising are refused, and the scan is stopped before the first attempt and resumed
  after stop. Logs carry counts/state only, never the device address.
- **V2 helper-node BLE second radio (AKN-0031, ADR-0078):** the ESP32-C3 node runs NimBLE
  with **observer + broadcaster only** (central and peripheral disabled; `ble_gap_connect*`,
  connection/security calls and GATT are forbidden by `scripts/check_node_policy.py`). Remote
  scanning is **passive only** (`passive = 1`, 1–5 s, ≤24 devices, duplicate addresses merged,
  raw AD returned in chunks and parsed on the main side with the existing `ble_adv` parser);
  remote advertising is **non-connectable and non-discoverable** (`conn_mode=non`,
  `disc_mode=non`), reuses the audited pure `adv_build`/`adv_policy`/`ble_spam_ctrl` builders
  (neutral name-spoof examples; no real brand names), channels all/37/38/39, interval
  100–1000 ms, duration 5–60 s with the node **auto-stop at 60 s**, start only after the main
  app's explicit confirmation (`authorised lab only`, `node will auto-stop at 60 s`), and stops
  on `BLE_ADV_STOP`. The node's single 2.4 GHz radio is shared by Wi-Fi and BLE: Wi-Fi commands
  and BLE commands never run at the same time and the conflicting request is answered with
  `ERROR(BUSY)`. The command channel is still plain ESP-NOW (no session/authentication — lab
  channel, owned devices only). Console logs carry counts/state only, never BLE addresses or
  names.
- BLE in-connection sniffing/eavesdropping is **not supported** in V1.
- BLE advertising TX (AKN-0010, ADR-0053) is non-connectable and non-discoverable only, explicitly
  started from its app (never at boot), bounded by fixed interval (100 ms–10.24 s), duration (≤60 s),
  burst (≤32 payloads), start-rate (≤8 runs/60 s) and cool-down (1 s) limits, and refused while the
  passive scanner owns the radio. Only the pure builders and the audited `akn_ble_attack` port may
  advertise; the scan transport stays passive.
- BLE Scanner/Spam (AKN-0011, ADR-0061) keeps scanning passive only and shows address, type,
  name, RSSI, last seen/seen count and parsed advertisement fields; spam starts only after an
  explicit confirmation naming mode, rate, burst and duration with `TX while scanning is not
  possible`, stops the passive scan before TX and resumes it after stop; BACK/OK or app exit
  stops TX. `name_spoof` uses neutral example names only, never real brand names.
- BLE GATT Explorer (AKN-0012, ADR-0062) connects only to a target the operator selected from
  the scanner list and confirmed with `connect to <addr>` (`owned/target device only`); the
  passive scan stops and is released before connecting, and resumes after disconnect. Services
  and characteristics are listed with UUIDs and decoded properties; a characteristic read is
  optional, separately confirmed, results are shown on screen and logged, and there is no
  write, notify-subscribe, pairing or hidden GATT call in the client port. Connection and
  discovery timeouts (10 s each) and BACK/app-exit disconnects are always available; device
  addresses, names and UUIDs are not written to console logs. `akn_ble_gatt/port` is the only
  place allowed to call `ble_gap_connect`/`ble_gap_terminate`/`ble_gap_disc*`/`ble_gattc_*`.

### 3.4 RFID/NFC Attacks (In-Scope, MFRC522 / ISO14443A)
- UID (and length) / ATQA / SAK identification and inferred tag-type detection (AKN-0014,
  ADR-0063): unknown/unsupported tags are labelled (`unknown`, `unsupported (ISO-DEP)`), never
  guessed; actions are offered only for the inferred type.
- Type 2 (NTAG/Ultralight) NDEF read/write with capacity reporting and explicit write error
  status (too big, read-only/protected, ACK/read-back verify failure, tag gone)
- MIFARE Classic known/default dictionary auth, block read/write and dump (AKN-0013/AKN-0014,
  ADR-0054/ADR-0063):
  Crypto1 is performed by the MFRC522 chip (`MFAuthent`, Key A/B, caller-supplied 6-byte key);
  the firmware implements no software Crypto1. Sector trailer writes are refused unless an
  explicit, separately confirmed arming step is taken, and every operation aborts on card
  removal or timeout. Dumps carry metadata (UID/ATQA/SAK/type, monotonic uptime timestamp,
  found keys, per-sector success/failure) and are read back through a strict parser and
  verified before being reported saved.
- Offline nested/hardnested key recovery runs on a PC from captured data, not on the ESP32;
  the UI states `Nested/hardnested: PC only`.
- **MFRC522 cannot emulate a card**; emulation is V2 (PN532/PN7160). No UID changing or
  spoofing is implemented; the RC522 driver only authenticates and reads/writes blocks. The
  UI states `No card emulation (MFRC522)` on the tag and MIFARE screens.
- **V2.4 helper-node RC522 read / IR capture-send (AKN-0036, ADR-0084):** the optional C3
  RC522 path is **read-only identification** (UID, ATQA, SAK, inferred type, no tag) and
  cannot emulate, write or change a card. The optional C3 IR path captures the owned remote's
  code with the existing codecs and replays it only after an explicit `Send IR code?`
  confirmation stating `authorised lab only` / `own devices only`, with 1–3 repeats through
  the existing pure tx gate (≤ 1 s signal, 30–60 kHz). **UID, ATQA/SAK and IR address/command
  are shown on the device screen only and are never written to console logs** (logs carry
  counts/type code/protocol name/repeats); the node side logs no UID/code either. NFC/IR
  commands are serialised with the radio commands (`ERROR(BUSY)`) on the lab-only,
  plain-ESP-NOW control channel.

### 3.5 RF Interference and "Jamming" (Bounded)
The ESP32-S3 is a Wi-Fi/BLE transceiver, not an SDR or spectrum analyser. It emits valid
802.11 frames via `esp_wifi_80211_tx`, so V1 provides **frame flood / channel congestion**
only, labelled as such and never called a jammer. Real continuous 2.4 GHz RF jamming with
SDR/PA hardware is V3 and subject to local RF regulation.

### 3.6 Infrared and Lab Toolkits (In-Scope)
IR learn/decode (NEC/NECX/RC5/RC6/SIRC/raw), replay of the operator's own captures/remotes,
`.ir` profile storage and management (list/save/rename/delete); replay stays behind the
fixed transmit gate (≤ 1 s signal, ≤ 3 repeats, 30–60 kHz, ≥ 1 s interval) and an explicit
confirmation that names the signal and `Own devices only`, with a stop path and logged/on
screen result; UART console, I2C scan, GPIO/PWM/frequency measurement, self-test, file
manager (internal flash, SD when fitted), log export, system monitor, SHA/Base64/HEX, settings.
AKN-0018 (ADR-0067) keeps all file operations on the active V1 storage directories, shows
`storage unavailable`/`storage exported over USB` instead of acting on a missing/exported
medium, confirms delete and double-confirms Factory reset (naming the deleted directories and
settings); log export stays local (`logs/export_NNNN.txt`); crypto tools are local utilities
only (MD5 is labelled legacy/not for security, random bytes come from the platform RNG), with
no file encryption/compression, key storage or network upload.

### 3.7 Platform, storage and V1 hardware limits (in-scope behaviour)

AKN ONE V1 runs on the existing breadboard inventory only (ESP32-S3-DevKitC-1 N16R8, GMT130
1.3" 240×240 ST7789, six keys, passive buzzer, heartbeat LED, MFRC522/RC522 set, 38 kHz IR
receiver + IR LED/BC337-40, ESP32-C3 Super Mini, HW-131 USB power board, CP2102 USB-UART).

- **Single radio, 2.4 GHz only:** one ESP32-S3 radio is shared by Wi-Fi and BLE; Wi-Fi monitor/
  promiscuous, AP and STA roles are mutually exclusive and BLE scan cannot run while advertising
  TX is active. The Web UI softAP follows the same rule (`Web UI owns the Wi-Fi radio while
  open`): no other Wi-Fi app/port runs concurrently; BLE is unaffected. The UI states the relevant limit on each tool (`single radio: STA only`,
  `single radio: no AP mode`, `single radio: AP only`, `TX while scanning is not possible`).
  There is no 5 GHz support. The V2 ESP32-C3 helper node likewise has **one 2.4 GHz radio**
  shared by Wi-Fi (ESP-NOW/802.11) and BLE (NimBLE observer/broadcaster): Wi-Fi commands
  (scan/deauth/beacon), BLE commands (BLE scan/BLE adv), passive PMKID capture and the
  optional NFC/IR commands are serialised and the conflicting request gets `ERROR(BUSY)`;
  BLE scan is passive, BLE adv is non-connectable with a 60 s auto-stop, PMKID capture is
  passive only (no deauth/trigger TX; cracking is a PC task), and NFC is read-only while IR
  replay is own-device-only with explicit confirmation and no logged UID/code.
- **No microSD card and no battery in V1:** storage is the internal-flash wear-levelled FAT
  `storage` partition with USB MSC export via the native USB port (armed only from the Storage
  app, never at boot); SD card is a future optional medium when a card is owned and is **not
  required** in V1. The board is USB powered (HW-131/DevKit USB); battery/charger/fuel gauge are
  V4 and **not required** in V1. HIL records the SD card item `BLOCKED` (no card).
- **No on-device cracking or key recovery:** PMKID/handshake export is for a PC (`hashcat -m
  22000`); MIFARE nested/hardnested recovery runs offline on a PC from captured data. The device
  never runs a cracking engine.
- **WPS on-air attack (AKN-0027/0028/0034):** the survey only observes advertised WPS
  presence/state (and RSN/WPA cipher/AKM/PMF/open/WEP as observations). AKN-0027
  (ADR-0075) delivers the pure host-tested WSC codec, PIN checksum and split-PIN
  lockout/backoff scanner; AKN-0028 (ADR-0081) adds the on-air engine + port
  (crypto/DH/frames/state machine/unassociated `WIFI_MODE_STA` port); AKN-0034 (ADR-0082)
  adds the `WiFi: WPS PIN` app (warning, explicit target/bounds confirmation, split or
  single PIN mode, live stage/progress/lockout countdown, `BACK` stop, honest result
  screens, and a separate-confirmed plain-text result file `captures/wps_result_NNNN.txt`
  that warns it contains PIN/SSID/PSK). Owned/authorised AP only, bounded/stop,
  backoff/lockout and no PIN/key logs are enforced; Pixie Dust is out of scope.
- **No raw-L2 network attacks in V1:** ARP spoofing/poisoning, DNS spoofing and DHCP starvation
  require raw 802.11 L2 and are V1.1; the Network Toolkit is bounded STA-only diagnostics
  (ping sweep, ARP table snapshot, TCP port scan, DNS A/AAAA/PTR, HTTP GET/HEAD, TLS inspection
  without trust changes, subnet calculator).
- **System/files/crypto:** file operations, log export, system monitor, hashes/Base64/HEX, RNG
  and double-confirmed factory reset stay local to the active V1 storage; there is no file
  encryption/compression/key storage/cloud upload or network exfiltration. MD5 is legacy-only.
- **Serial CLI (AKN-0039, ADR-0087):** a read-only, line-based text interface on the
  USB-Serial/JTAG port (`help/info/status/ls/cat/survey/selftest/version/uptime/echo` and
  `reboot confirm`). It starts at boot as a passive task, owns no radio and has **no
  scan/sniff/deauth/transmit/write/delete command**: no command starts Wi-Fi/BLE or changes
  storage, and the only state-changing action is an explicit `reboot confirm`
  (`esp_restart`). File access is limited to the same whitelisted `captures/`/`logs/`
  records as the Web UI (path-free validated names, shared `akn_records` whitelist),
  `cat` prints at most 4096 bytes and its output is never logged; console logs stay on
  UART0, not the CLI port. It never displays or reads passwords, NVS secrets, PINs or
  PSKs. Physical USB access by the operator is the access model; there is no CLI login.
  Radio/attack actions remain UI-only (explicit confirmation, target, duration limit,
  stop path) or in the V2 helper-node link.
- **Hardware lab:** 3.3 V logic only; only board-offered pins (38/39 lab on the kit; RC522 40/41
  never offered); CP2102 is 3.3 V TTL only and 5 V is refused; no module bus/ID EEPROMs on kit;
  self-test reads flash and never writes/erases it.

Operator-facing step-by-step flows, limits and unsupported notes are in
[V1_USER_GUIDE.md](V1_USER_GUIDE.md); the physical checklist is
[HIL_CHECKLIST.md](HIL_CHECKLIST.md).

---

## 4. Explicit Exclusions (Out-of-Scope)

The following are **not** features of AKN ONE, regardless of technical feasibility:

### 4.1 Covert/Stealth Attacks
No hidden background execution, no autorun or scheduled attacks; every attack requires
explicit UI confirmation, a duration limit and a stop path.

### 4.2 Remote Exploitation
No network-based remote code execution exploits; no CVE vulnerability scanner; focus is RF,
proximity and local network testing only. The V1.1 ARP spoofing/poisoning tool (AKN-0022,
§3.2) is local-lab L2 cache poisoning, not remote exploitation: it requires an explicitly
confirmed victim/gateway pair on an authorised lab network, has no stealth mode, no autorun
and no background execution, enforces a bounded interval and duration, restores the real
ARP mappings on stop/duration exit, and does not capture, store or exfiltrate traffic. The
V1.1 DNS spoofing tool (AKN-0023, §3.2) is the same local-lab MITM position answering only
explicitly configured A records for the confirmed victim/gateway pair with `authorised lab
network only` confirmation, bounded duration and ARP restore; DHCP starvation (AKN-0023)
is a bounded broadcast DHCPDISCOVER flood on an authorised lab network with rate/duration
limits, stop and no rogue DHCP server. Both have no stealth mode, no autorun, no background
execution, no DNSSEC bypass, no packet capture/storage/exfiltration, and are not remote
exploitation or general denial-of-service tools.

### 4.3 Cryptographic Breakthroughs
No real-time/online WPA/WPA2 cracking (offline hash export only; PMKID/handshake files are
for a PC with hashcat, never cracked on the device), no RSA/ECC factorization or brute force;
relies on protocol weaknesses, not crypto-breaking. WPA3/SAE is out of scope.

### 4.4 Cellular/GSM and Satellite/Long-Range RF
No IMSI catching / Stingray, SMS interception, cellular jamming, satellite interference or long-range RF beyond handheld range (~10 m Wi-Fi, ~1 m NFC).

### 4.5 Unsupported Hardware Capabilities
No MFRC522 card emulation or UID spoofing, no 5 GHz Wi-Fi, no BLE in-connection sniffing/
eavesdropping, no BLE connection flood against non-owned/multiple targets (V1.1 tool is one
explicit owned device, bounded as in §3.3), no true continuous 2.4 GHz RF jamming in V1
(802.11 frame flood / channel congestion only, labelled as such), no boot-time WPS path and
no WPS against non-owned/non-authorised APs (the AKN-0034 UI requires explicit owned-AP
confirmation, as in §3.1), no on-device WPA cracking or MIFARE
nested/hardnested recovery (PC only), no rogue
DHCP server, no DNSSEC bypass, and no IPv6 NDP; ARP spoofing and DNS/DHCP attacks are bounded
as in §3.2/§4.2,
no microSD card storage requirement (no card owned; internal FAT
storage), no battery operation (no battery in V1; USB powered), and no PN532, CC1101, nRF/SDR,
LF 125 kHz, module bus, USB flash host or 2.8" ILI9341 support on this kit. WPA3/802.11w PMF
blocks deauth and is not bypassed; WPA3/SAE is not captured.

### 4.6 Data and Privacy
Captures/card data stay on the operator's device/storage; no covert exfiltration, telemetry upload or third-party credential harvesting.

### 4.7 Mass Targeting and Third-Party Harm
No mass targeting, denial-of-service of third-party infrastructure or unattended attack runs.

### 4.8 USB HID / Scripted Input (Dormant in V1)
When enabled later, USB HID typing must: arm only from its app, require a per-run confirmation
naming script and target ("only on a computer you own"), stay visible, abort on any key, and
obey fixed length/time limits. It never runs at boot or without the operator present.

Storage export over USB MSC follows the same arming rule: the internal-flash storage partition
is exposed to a PC only when the operator chooses **USB export** in the Storage app, never at
boot, and only one USB volume (storage or the dormant `fwstage` staging volume) is exported at
a time (ADR-0051).

## 5. Hardware Constraints as Scope Boundaries
- **Single radio**: Wi-Fi capture/trigger (PMKID, ADR-0060) is not simultaneous with softAP mode,
  and evil-twin AP is not simultaneous with deauth/monitor; the UI states this.

- **ESP32-S3 radio**: 2.4 GHz Wi-Fi/BLE only; one radio (monitor, AP or STA; Wi-Fi/BLE shared).
- **Promiscuous RX, not true monitor**: full frames are captured up to the 2346-octet 802.11 maximum (AKN-0004, ADR-0052); larger captures are flagged truncated and never parsed. No 5 GHz and no raw RF sampling; not a true radiotap monitor.
- **No raw L2 in lwIP**: ARP/DNS/DHCP attacks use raw 802.11 frames (V1.1). ARP poisoning
  (AKN-0022 ADR-0071), DNS spoofing and bounded DHCP starvation (AKN-0023 ADR-0072) are
  implemented over the audited raw-L2 port with bounded confirmation/restore, no rogue DHCP
  server and no DNSSEC bypass.
- **MFRC522**: 13.56 MHz ISO14443A only, no emulation; RFID test-card types must be verified.
- **Storage**: V1 uses the 16 MB internal flash "storage" partition + USB MSC export; HW-203 is
  present but **no microSD card is owned yet**.
- **No battery/charger/fuel gauge** in V1; USB powered. No USB host adapter/USB flash in V1.
- **IR**: receiver module and LED are optional hardware (the app reports `IR receiver not
  detected` / `IR transmitter not detected` when absent); Flying Fish sensors are obstacle
  sensors, not IR remote receivers, and are never used as one. No SDR/PA, logic analyser/oscilloscope, module-bus connector, PN532/CC1101 or 5 GHz.

## 6. Legal & Regulatory Considerations

Operators must obtain authorization before testing systems they do not own, comply with local
RF regulations, understand that interference may be illegal even on owned property, and respect
privacy laws when capturing traffic or card data.

## 7. Version-Specific Scope Evolution

**V1 — Existing Hardware Edition:** the 12 priority features in [Baslangıc.md](../Baslangıc.md)
§4/§8 and [V1_PLAN.md](V1_PLAN.md); no feature requires new hardware.
**V1.1 — Same hardware, later:** ARP spoofing/poisoning over raw L2 (AKN-0022, delivered as
`Net: ARP Spoof`), DNS spoofing/DHCP starvation (AKN-0023, delivered as `Net: DNS/DHCP`),
BLE connection flood and probe/beacon variants (AKN-0024, delivered in `BLE: Scanner/Spam`
and `WiFi: Beacon/Probe`; ADR-0073). WPS PIN brute force was split out of AKN-0024
(ADR-0074): AKN-0027 delivers the pure host-verified PIN/WSC core with no crypto, radio or
UI (ADR-0075; `docs/wps-format.md`); AKN-0028 (ADR-0081) adds the host-verified on-air
engine + ESP-IDF port; AKN-0034 (ADR-0082) adds the `WiFi: WPS PIN` app, save-with-
confirmation result record and radio-image emulator scenario (HIL-38 not yet run).
**V2 — Second Radio with Existing Hardware:** starts without purchases (ADR-0076,
[V2_PLAN.md](V2_PLAN.md)): the two owned ESP32-C3 Super Mini boards carry the separate ESP-NOW
helper-node firmware (`node/`, AKN-0029) — bounded active scan (≤32 APs), bounded deauth
(≤3 s) and bounded beacon flood (auto-stop ≤60 s, ≤4 SSIDs) on request, in unassociated
`WIFI_MODE_STA`, never connecting, no IP stack, no TX at boot. AKN-0030 adds the S3-side Node
Link (`components/akn_node_link`, the only `esp_now_*` caller, unassociated `WIFI_MODE_STA`,
lazy open on explicit app action, symmetric close, nothing at boot) and the **Node: Link**
app (discovery, Ping, Status, Scan APs, Deauth, Beacon spam with explicit confirmation and
bounded durations; single radio: while the app is open the link owns the S3 Wi-Fi radio and
exit releases it while the node finishes its own bound). AKN-0036 (ADR-0084) adds protocol v3
optional C3 RC522 read-only NFC and IR capture/send with the same Node: Link confirmation
rules, busy serialisation and screen-only UID/code (never logged). ESP-NOW is plain/unencrypted with no
session, key or replay window: isolated lab channel and owned devices only; PMF blocks deauth
and is not bypassed; the node link shares the control channel with operations (channel
save/restore). Logs carry numbers/state labels, never SSID/MAC.
Purchase-required V2+ items remain out of the existing-hardware V2 scope: PN532/PN7160 card
emulation, CC1101 Sub-GHz, nRF/Ubertooth BLE sniffing, microSD card, LF 125 kHz/1-Wire, USB
HID maturity, battery (V4), SDR (V3).
**V3 — Advanced Hardware:** SDR/PA real jamming and spectrum analysis (regulation applies).
**V4 — Portable Product:** battery, charger, fuel gauge, custom PCB, enclosure.

## 8. Design Principles for Attack Tools

1. **Explicit initiation**: the operator consciously starts each attack through the UI.
2. **Target specification**: attacks require explicit target selection (SSID, MAC, UID, subnet).
3. **Duration control**: every attack has a timeout and a working stop path.
4. **Result feedback**: progress, counters and results are shown on screen.
5. **Capture storage**: captures are saved on device (internal flash, SD when fitted).
6. **No side effects**: never permanently alter a target unless that is the attack's purpose.
7. **Honest capability UI**: unsupported or absent hardware shows unavailable, never faked.
8. **Bounded transmit**: radio attacks such as Wi-Fi deauth/dissoc (ADR-0057) and
   beacon spam / probe flood (ADR-0058) open the radio only for the confirmed run, enforce
   fixed rate/duration/channel limits in the pure controller, label their active mode and
   limitations on screen (PMF; frame-level spam, not RF jamming), and close the radio on stop
   or app exit — never at boot and never continuing in the background. The evil twin and
   captive portal (ADR-0059) likewise start only after an explicit confirmation naming
   SSID/channel/security/template, refuse malformed/oversized form posts, and tear down the
   softAP, HTTP server and DNS responder together on stop, failure or app exit. PMKID /
   handshake capture (ADR-0060) is passive by default; its trigger mode wraps the AKN-0006
   deauth controller with a shorter 0.5–3 s duration limit, sends only after confirmation with
   the PMF warning, and stops the burst and closes the radio immediately on stop or app exit.
   BLE advertising spam (ADR-0061) likewise requires a confirmed run, uses neutral spoof
   names, stops the passive BLE scan before TX, shows sent/elapsed/remaining counters, and
   stops TX/tick and resumes the scan on stop or app exit — never at boot. The BLE GATT
   explorer (ADR-0062) connects only after selecting and confirming an explicit target,
   stops the scan while connected, enforces connect and discovery timeouts with immediate
   BACK/app-exit disconnect, performs reads only through a separate confirmation and logs
   results without device identifiers, and exposes no write or pairing path. The Network
   Toolkit core (ADR-0065) opens the station only for a confirmed operator network, enforces
   the fixed host/port/timeout/duration bounds and stop paths on every tool, names its
   single-radio STA-only limit on screen, returns the radio to idle on disconnect/app exit,
   and keeps SSID/password/IP/MAC/DNS-name/results off the console log. The HTTP/TLS tools
   added in AKN-0017/ADR-0066 require an explicit confirmed request naming the endpoint and
   `authorised endpoints only`, bound the request with connect/read/DNS timeouts and a stop
   path, never write or trust-install certificates, and label inspection-mode TLS honestly as
   `verify: not verified (inspection)`. ARP spoofing/poisoning (ADR-0071) likewise requires a
   lab warning and an explicit confirmation naming the victim/gateway IP+MAC, attacker MAC,
   mode, channel, interval and duration, enforces 0.5–5 s intervals and ≤60 s duration in
   the pure controller, shows honest mode labels (`POISON ONLY: traffic disrupted` or
   `forward`), restores the real mappings on stop/duration/exit (3 repeats each) with a
   visible `restore: ok`/`err` result, closes the radio on stop/exit, runs nothing at boot,
   has no stealth mode and keeps IP/MAC out of the console log.

## 9. Relationship to Other Documents

- [Baslangıc.md](../Baslangıc.md): V1 scope and inventory
- [PROJECT.md](../PROJECT.md): product definition and version model
- [ARCHITECTURE.md](../ARCHITECTURE.md): technical constraints
- [TASKS.md](../TASKS.md) / [ROADMAP.md](../ROADMAP.md): planned implementations and delivery

This document evolves with the product. Changes require an ADR in DECISIONS.md.
