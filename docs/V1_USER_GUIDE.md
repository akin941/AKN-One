# AKN ONE — V1 User Guide (flows, limits, unsupported capabilities)

Scope: the 12 V1 features delivered for the **Existing Hardware Edition** and the V1 support
apps. This guide is the operator-facing companion to
[SECURITY_SCOPE.md](SECURITY_SCOPE.md), [V1_PLAN.md](V1_PLAN.md) and
[TASKS.md](../TASKS.md). The physical checklist is [HIL_CHECKLIST.md](HIL_CHECKLIST.md).

> **Status.** Every V1 app is `HOST_VERIFIED` (current tree: host tests 189/189, repository
> checks 31/31, including the V2 Node Link core/app and the V1.1 WPS PIN UI; V1's own handoff evidence is
> [VALIDATION.md](VALIDATION.md) §3.17).
> Emulator scenarios were written/remapped but were **not executed in this environment**
> (`EMU` pending), and **no physical HIL check has been run** (`HIL_OPEN`). See
> [VALIDATION.md](VALIDATION.md) §3.17.

All testing is for hardware and networks the operator owns, lab environments, CTF systems or
targets with explicit written permission. Every attack is started from the UI, names its
target, has a duration limit and a visible stop path. See
[SECURITY_SCOPE.md](SECURITY_SCOPE.md) §2.

## 1. Navigation and the in-app scope text

The launcher is a two-level plain list for the 33 apps (AKN-0026, ADR-0070; the V1.1
`Net: ARP Spoof` and `Net: DNS/DHCP` apps are AKN-0022 and AKN-0023). The top level,
titled **AKN ONE**, lists the fixed categories in this order, each labelled with its count of
available apps:

**WiFi → Bluetooth → NFC/RFID → Infrared → Network → System → Tools → Developer**

A category with no available app is hidden, and unavailable apps are dimmed inside their
category. OK opens the selected category's app list (the title is the category name); OK on
an app launches it. BACK from the app list returns to the top categories with that category
selected; closing an app returns to its category list with that app selected. BACK on the
top list is the root no-op. The last used category is remembered in RAM; after boot row 0
(WiFi) is selected.

The order inside each category is fixed by use priority (unknown app ids follow known ones
alphabetically):

- **WiFi:** Deauth, Beacon/Probe, Evil Twin, PMKID/Handshake, Survey, WPS: PIN
- **Bluetooth:** BLE Scanner/Spam
- **NFC/RFID:** NFC, RFID/1-Wire
- **Infrared:** IR
- **Network:** Net Toolkit, Net: ARP Spoof, Net: DNS/DHCP, Node: Link
- **System:** Storage, Settings, Diagnostics, Modules, HID Keyboard, Update firmware, Self-Test, About
- **Tools:** Crypto, Sub-GHz, UART, I2C, SPI, GPIO
- **Developer:** App Test, Buzzer Test, Display Test, Hello, Input Test (alphabetical)

Menu paths below read **Launcher → category → app** (for example Launcher → **WiFi** →
**WiFi: Deauth** enters the WiFi category with OK and launches the app with a second OK).
Developer last holds the test/example apps. The installed hardware in V1 is the breadboard kit described in
[HARDWARE.md](../HARDWARE.md): ESP32-S3-DevKitC-1 N16R8, GMT130 1.3" 240×240 ST7789, six keys
(UP/DOWN/LEFT/RIGHT/OK/BACK), passive buzzer, heartbeat LED, MFRC522/RC522 set with test
cards, 38 kHz IR receiver module + IR LED/BC337-40 driver, ESP32-C3 Super Mini, HW-131 USB
power board and CP2102 USB-UART. **There is no microSD card and no battery in V1**; neither is
required.

Common controls:

| Key | Action |
| --- | --- |
| UP / DOWN | Move the selection, scroll a list, or change a value/character in an editor |
| LEFT / RIGHT | Change the selected value, switch pages, move an editor cursor or step a toggle |
| OK | Open/select, confirm a dialog, start an action, or terminate a running action where the screen states `OK/BACK stops` |
| BACK | Return to the previous screen, cancel a dialog, or stop a running action; on the app root it closes the app |
| Short OK / BACK on a results screen | Return to setup (labels such as `OK/BACK: setup`) |

Text editors (SSID, password, URL, host, IR profile name) use LEFT/RIGHT to move the cursor,
UP/DOWN to change the character, OK to add/delete and BACK to save (the exact hint lines are
shown on the editor screen). Setup screens repeat their scope limits on screen, and every
running screen shows the stop affordance and live counters.

Storage is the 2 MB wear-levelled FAT **internal-flash** `storage` partition with five fixed
directories (`captures/`, `logs/`, `apps/`, `config/`, `scripts/`). The Storage app can export
that partition to a PC over the **native USB port** as a removable drive. If the HW-203 module
and a microSD card are fitted later, the same abstraction prefers the SD card; with no card
answering it uses internal flash automatically.

## 2. Common V1 limits and unsupported capabilities

These apply across features and are stated on the relevant screens:

- **WPA3 / 802.11w PMF blocks deauth** (reason 7 or otherwise): the deauth app, PMKID trigger
  and UI warn `WPA3/802.11w PMF blocks deauth`. PMF is not bypassed.
- **Single radio (ESP32-S3).** 2.4 GHz Wi-Fi and BLE share one radio. Wi-Fi monitor/promiscuous,
  AP and STA are mutually exclusive; Wi-Fi attack apps cannot run together with the Network
  Toolkit's STA mode, evil twin AP, or PMKID capture AP-free role; BLE scan and advertising TX
  cannot run simultaneously (`TX while scanning is not possible`). No hidden background run.
- **No MFRC522 card emulation or UID spoofing.** The RC522 driver authenticates and reads/writes
  blocks only; screens show `No card emulation (MFRC522)`.
- **No BLE in-connection sniffing/eavesdropping.** V1.1 adds a bounded **BLE connection
  flood** from the device detail (`RIGHT: conn flood`, AKN-0024/ADR-0073) that targets only
  one explicit owned device (interval 500–3000 ms, timeout 1000–5000 ms, duration ≤60 s,
  max attempts 60) and cancels its active connection on stop/exit. BLE otherwise remains
  passive scanning, non-connectable advertising TX, and confirmed GATT connect/discover/read.
- **No continuous 2.4 GHz RF jamming.** Beacon/probe is valid 802.11 frame-level flood /
  channel congestion, labelled `frame-level spam — not continuous RF jamming`; there is no SDR,
  no raw RF and no PA.
- **No 5 GHz Wi-Fi.** 2.4 GHz only; no true radiotap monitor (full-frame promiscuous RX up to
  2346 octets, larger frames flagged truncated).
- **No on-device cracking.** PMKID/handshake files are for a PC (`hashcat -m 22000`); MIFARE
  nested/hardnested key recovery also runs offline on a PC (`Nested/hardnested: PC only`).
- **WPS attack is not part of V1/V1.1 AKN-0024/AKN-0027 and is not automatic.** The survey
  only reports advertised WPS presence/state as an observation. AKN-0027 (ADR-0075;
  `docs/wps-format.md`) delivers the pure host-tested WSC/PIN/lockout core; AKN-0028
  (ADR-0081) adds the on-air engine + port; AKN-0034 (ADR-0082) adds the `WiFi: WPS PIN`
  app for an owned/authorised AP only, with explicit warning, target selection and
  confirmation, split or single PIN mode, live stage/progress/lockout countdown, immediate
  BACK stop, honest result screens and a separately-confirmed plain-text result file
  `captures/wps_result_NNNN.txt` (warns: contains PIN/SSID/PSK). PIN/SSID/PSK are never
  logged. Pixie Dust offline crypto is out of scope.
- **No raw-L2 network attacks in V1.** ARP spoofing/poisoning, DNS spoofing and DHCP starvation
  need raw 802.11 L2 and are V1.1; V1.1 adds `Net: ARP Spoof` (AKN-0022, ADR-0071) and
  `Net: DNS/DHCP` (AKN-0023, ADR-0072; `docs/net-attack-format.md`) with lab warnings, explicit
  target confirmation, bounded duration, ARP restore on stop/exit and no rogue DHCP server or
  DNSSEC bypass. The V1 Network Toolkit only reads the ARP table and sends ordinary IP traffic.
- **No microSD card and no battery in V1.** SD storage is blocked (card absent; internal FAT
  storage is used); the device is USB powered, so battery/charger/fuel-gauge tests do not apply.
  Neither SD card nor battery gates V1.
- **No PN532, CC1101, nRF/SDR, LF 125 kHz, module bus, USB flash host or 2.8" ILI9341 support**
  on this kit. Dormant apps (Sub-GHz, RFID/1-Wire, HID Keyboard, Update firmware, Modules) show
  their unavailable state and are outside V1.
- **Attack scope:** targeted/broadcast deauth and beacon/probe are bounded and stoppable; no
  autorun, scheduling, invisible operation or third-party mass targeting.

## 3. Feature 1 — Wi-Fi Survey & Security Analyzer

**App / menu path:** Launcher → **WiFi** → **WiFi: Survey**. The app starts a passive Wi-Fi survey
and a passive BLE scan on entry. Home rows: `Wi-Fi`, `APs`, `Frames`, `BLE`, `Devices`,
`Save to card`, `History`.

1. Wait while the channel-hopping survey fills the AP table (status shows radio state/counters).
2. Select **APs** → OK. The numbered AP list shows SSID/BSSID/channel/RSSI. UP/DOWN moves,
   OK opens the **AP detail** screen: SSID, BSSID, channel, RSSI/PHY, first/last seen, RSN/WPA
   cipher/AKM, PMF state, WPS state/locked/configured and observation-only findings (open, WEP,
   `PMF absent`, `WPS enabled`). BACK returns to the list.
3. Select **History** → OK for the channel/RSSI bar graph and oldest/newest channel + dwell.
4. Select **BLE** / **Devices** → OK for the passive BLE device list and parsed advertisement
   detail (flags, 16/128-bit UUIDs, manufacturer/service data, iBeacon/Eddystone detection).
5. Select **Save to card** → OK, confirm **Save survey**; the v2 survey is written to
   `logs/` on active storage and read back for verification. BACK on the home menu stops both
   radios and leaves the app.

**Limits:** receive-only/passive; 2.4 GHz only; no active probing or client injection; findings
are observations of advertised IEs, not exploit claims; identifiers stay on screen/storage and
do not enter console logs. **Unsupported:** WPS attack, PMF/PMKID bypass, 5 GHz, monitor-mode
radiotap headers.

## 4. Feature 2 — Wi-Fi Deauth/Dissoc

**App / menu path:** Launcher → **WiFi** → **WiFi: Deauth**.

1. The **target screen** lists the survey APs plus a `Channel broadcast` entry. UP/DOWN selects;
   LEFT/RIGHT changes the channel on the broadcast entry; OK opens setup.
2. **Setup rows:** `Target`, `Client`, `Channel`, `Mode` (Deauth/Disassoc), `Reason`,
   `Interval`, `Duration`, `Start attack`. Use UP/DOWN to move and LEFT/RIGHT or OK to change.
   For a non-broadcast target, `Client` selects `Client broadcast` or one of the up-to-4 unicast
   client MACs seen in the survey; for broadcast, `Channel` is 1–14.
3. On **Start attack**, the confirmation dialog names the target BSSID/client MAC (or broadcast
   channel), mode, reason, interval and duration, and carries the
   `WPA3/802.11w PMF blocks deauth` warning. OK starts; BACK cancels.
4. **Running screen** shows mode, target, channel, frames sent, elapsed/remaining, and
   `BACK stops now`. BACK or OK stops immediately; the radio and timer close and the stop
   summary remains until OK/BACK returns to setup. Leaving the app during a run stops it.

**Limits:** interval 50 ms–5 s; bounded duration up to 60 s; explicit target confirmation;
immediate stop; valid 802.11 management frames only (`esp_wifi_80211_tx`); normal survey radio
yields before the attack opens. **Unsupported:** deauth against PMF/802.11w or WPA3; 5 GHz;
continuous RF jamming; unattended/background operation.

## 5. Feature 3 — Beacon Spam / Probe Request Flood

**App / menu path:** Launcher → **WiFi** → **WiFi: Beacon/Probe**.

1. **Setup rows:** `Mode` (`Beacon fixed`, `Beacon random`, `Probe wildcard`, `Probe list`,
   V1.1: `Beacon RSN look`, `Beacon hidden`, `Beacon UTF8`, `Probe mix`), `SSIDs` (preset list
   count), `Channel` (1–14, `hop 1,6,11`, `hop 1-13`), `Rate`, `Duration`, `Start flood`.
   LEFT/RIGHT changes values.
2. **Start flood** opens a confirmation naming mode, channel/hop, rate and duration. For
   `Beacon RSN look` the frame-level lines are replaced with the honest `RSN IE look only` /
   `open/no encryption` labels (the RSN IE advertises WPA2-PSK-CCMP or WPA3-SAE AKM look with
   no crypto). OK starts. The V1.1 variants cycle built-in lab SSIDs (`AKN-RSN`, `AKN-TEST-Ü`,
   `AKN-📡`); `Probe mix` mixes the configured SSID list with wildcard requests and adds the
   extended-rates IE.
3. The **running screen** shows the active mode, current channel/hop and sent/elapsed/remaining
   counters plus the always-visible honest line `frame-level spam — not continuous RF jamming`.
   BACK or OK stops immediately, closes the radio and shows the stop summary; leaving the app
   stops it too.

**Limits:** fixed preset SSID list or generated random SSID/BSSID; wildcard or fixed-SSID probe
list; V1.1 variants use the same rate 10 ms–1 s, duration ≤60 s and channel/hop limits; single
channel or hopping; single radio.
**Unsupported:** raw RF/continuous jamming, SDR, 5 GHz, hidden background flood, real-brand
name spoofing (generated names are neutral/lab presets), real encryption/handshake in variant
frames.

## 6. Feature 4 — Evil Twin + Captive Portal

**App / menu path:** Launcher → **WiFi** → **WiFi: Evil Twin**.

1. **Setup rows:** `SSID` (survey AP entry or manual SSID), `Channel` (1–14), `Security`
   (open or WPA2-PSK), `Password` (8–63 printable chars when WPA2), `Template`
   (`Wi-Fi login` or `router update`), `Start portal`.
2. **Start portal** opens a confirmation naming the SSID, channel, security and template; it
   states that captures are saved to storage and that the same radio cannot run the evil twin
   AP and deauth/monitor together. OK starts; BACK cancels.
3. The running screen shows connected clients, captures, save errors and
   `BACK stops now`. Connect a test phone to the rogue AP: the built-in DNS responder answers
   A queries with `192.168.4.1` (other types NOERROR-empty), the HTTP portal serves the chosen
   template, and a bounded POST `/submit` (≤2048-byte body/field limits) is written to
   `captures/portal_NNNN.txt` with timestamp, client address and field names/values.
4. BACK/OK stops; AP, HTTP server, DNS responder and tick close together and the stop summary
   remains; leaving the app also closes them.

**Limits:** open or WPA2-PSK; explicit portal form submissions only; captures on device
storage; single radio AP role; no background operation. **Unsupported:** HTTPS interception,
transparent credential capture, auto-run/clickjacking beyond the two templates, simultaneous
deauth/monitor/PMKID capture, 5 GHz.

## 7. Feature 5 — PMKID / EAPOL 4-Way Capture

**App / menu path:** Launcher → **WiFi** → **WiFi: PMKID/Handshake**.

1. Run the Wi-Fi survey first (the app alerts `No target AP` / `Run the survey first.` if none
   is known).
2. **Setup rows:** `Target` (survey AP), `Channel` (follows target, adjustable 1–14), `Mode`
   (`Passive` or `Trigger`), `Trigger` duration (when Trigger is selected), `Start capture`.
3. **Start capture** confirmation names the target SSID/BSSID/channel/mode and states
   `single radio: no AP mode`, the PMF warning for trigger mode and `cracking is a PC task`.
4. **Passive** listens on the pinned channel for EAPOL-Key M1–M4 and PMKID KDEs from full
   802.11 data frames. **Trigger** sends a short bounded deauth burst (reason 7, 100–1000 ms
   interval, 0.5–3 s duration) and then listens. WPA3/SAE, protected and non-EAPOL frames are
   skipped.
5. On capture the app writes and reads back/validates both
   `captures/<ssid>_<bssid4>_<pmkid|hs>_NNNN.22000` (hashcat mode 22000 `WPA*...` line) and
   the matching `captures/<ssid>_<bssid4>_<pmkid|hs>_NNNN.pcap` (`LINKTYPE_IEEE802_11`). The
   running screen shows capture type and path; BACK stops and shows the stop summary.

**PC verification (offline, outside the device):** copy the exported files via USB export and
run `hashcat -m 22000 <file>.22000` against a dictionary/wordlist on a PC, and verify the
`.pcap` in `tcpdump`/Wireshark (802.11 link type, EAPOL frames visible). **Limits:** capture is
on one channel/target; trigger is bounded and stoppable; no AP mode at the same time; no 5 GHz.
**Unsupported:** on-device cracking, hashcat execution on ESP32, WPA3/SAE capture,
nested/hardnested recovery on device (PC only), PMF bypass.

## 8. Feature 6 — BLE Scanner + Advertising Spam

**App / menu path:** Launcher → **Bluetooth** → **BLE: Scanner/Spam**. The passive scanner
starts on entry.

1. The scanner list shows devices (name, address/type, RSSI, last seen, seen count); UP/DOWN
   moves, OK opens the device detail (parsed advertisement fields: flags, UUIDs, service data,
   manufacturer data, iBeacon/Eddystone detection; plus V1.1 `RIGHT: conn flood`). BACK returns
   to the scanner.
2. Select the last row **Advertising spam** → OK to open setup. **Setup rows:** `Mode`
   (`ADV FLOOD`, `UUID SPAM`, `NAME SPOOF`, `IBEACON`, `EDDYSTONE`), `Preset`, `Interval`,
   `Duration`, `Burst`, `Start spam`. Reset/limits are shown in the values.
3. **Start spam** confirmation names mode, rate, burst and duration and states
   `TX while scanning is not possible`. OK stops the passive scan, starts bounded
   non-connectable advertising and shows sent/elapsed/remaining counters. BACK/OK stops TX and
   resumes the passive scan; leaving the app stops TX.
4. **V1.1 Connection flood** (owned device only): device detail → `RIGHT` opens setup with
   `Interval` (500/1000/2000/3000 ms), `Timeout` (1000/2000/3000/5000 ms), `Duration`
   (5/10/30/60 s), `Max attempts` (5/10/20/60) and `Start flood`; footer shows
   `owned device only` / `scan stops during flood`. Confirm names the target address/type and
   bounds; OK stops the scan, takes the radio and shows attempts/connected/errors,
   elapsed/remaining and `BACK stops now`. BACK stops now (cancels the active connection);
   the stopped screen shows the reason/counters; BACK/OK returns to the scanner and resumes
   the passive scan. Leaving the app also cancels the connection.

**Limits:** interval 100 ms–10.24 s, duration ≤60 s, burst ≤32 payloads, start-rate ≤8/60 s,
1 s cool-down; neutral example names only; passive scan resumes after stop. Connection flood:
one owned target, interval 500–3000 ms, timeout 1000–5000 ms, duration ≤60 s, max attempts 60,
8 starts/60 s, 1 s restart gap; no scan during attempts.
**Unsupported:** BLE in-connection sniffing/eavesdropping, connection flood against
non-owned/multiple targets, real brand name impersonation, hidden/background advertising,
simultaneous scan + TX/connection.

## 9. Feature 7 — BLE GATT Explorer

**App / menu path:** Launcher → **Bluetooth** → **BLE: Scanner/Spam** → select a device →
**OK** → device detail → **OK: GATT explore**.

1. On the detail screen, OK asks `connect to <addr>` for the selected device (`owned/target
   device only`). The passive scan stops and is released before the connection starts.
2. The connecting/discovering screens show progress; connect and discovery each time out after
   10 s. BACK cancels/disconnects at any point.
3. **Services** are listed with UUIDs; OK opens the service's **characteristics** (UUID +
   decoded properties); OK on a characteristic opens detail. If it has the READ property, a
   separate confirmation performs **one explicit read**, and the result is shown and logged.
   BACK walks back (chars → services), and BACK on services disconnects.
4. After disconnect the screen shows `GATT DISCONNECTED`; OK/BACK returns to the scanner, which
   resumes passive scanning.

**Limits:** connect/discover/read only; explicit target confirmation; no hidden GATT calls;
timeouts and clean BACK disconnect; device identifiers stay off the console log.
**Unsupported:** writes, notify/indicate subscribe, pairing/bonding, BLE sniffing, hidden
scanning while connected (connection flood is a separate device-detail tool, `RIGHT`, not
part of GATT explorer).

## 10. Feature 8 — NFC/RFID ISO14443A Toolkit

**App / menu path:** Launcher → **NFC/RFID** → **NFC**.

1. With no reader/module fitted or a card removed, the screen shows `No NFC module` (or
   `NFC module lost`, `retrying`) — it never crashes and retries safely.
2. Hold a card near the RC522: the tag view shows UID (with length), ATQA, SAK and the inferred
   type (`MIFARE Classic 1K/4K/Mini`, `NTAG213/215/216`, `Ultralight`, generic `Type 2`,
   `unknown` or `unsupported (ISO-DEP)`). Type-specific actions are offered only for the
   inferred type; an unknown/unsupported card gets **no action rows**.
3. **Type 2 NDEF:** the view shows NDEF capacity; **Write URI** offers fixed lab payloads,
   confirms naming the tag/content, and reports `write: ok`, `too big`, `protected`,
   `verify failed`, `tag gone` or `tag changed`; **Save dump** saves the tag dump after
   confirmation and read-back verification.
4. **MIFARE Classic tools:** **MIFARE tools** (RC522 only) opens **Dump sectors** (13-key
   documented dictionary auth, full dump saved to `captures/mf_NNNN.mfd` with UID/ATQA/SAK/type,
   timestamp, found keys and per-sector results, then read back and verified), per-block
   **Read block n** and **Write block n** rows (writes are confirmed naming UID/block/bytes;
   sector-trailer writes require an additional explicit `ARM trailer write` confirmation), and
   the permanent notices `No card emulation (MFRC522)` / `Nested/hardnested: PC only`.

**Limits:** ISO14443A (MFRC522), 13.56 MHz; Crypto1/MFAuthent is performed by the MFRC522
hardware; operations abort on card removal/timeout; dumps are verified before being reported
saved. **Unsupported:** card emulation, UID changing/spoofing, on-device nested/hardnested
recovery (offline PC from captured data), LF 125 kHz, DESFire, PN532 emulation.

## 11. Feature 9 — IR Learn/Replay + Profile Manager

**App / menu path:** Launcher → **Infrared** → **IR**.

Rows: `Learn` (changes to `Stop learn` while listening), `Save last`, `Save as...`,
`Browse saved`, recent captures with protocol/carrier/duration summary, and honest hardware
rows: `IR receiver not detected`, `IR transmitter not detected`, `IR HW optional`,
`Flying Fish not IR RX`.

1. **Learn** starts listening on the 38 kHz receiver (IR_RX 48). An idle session times out
   after 15 s; **Stop learn** cancels. Captures decode NEC/NECX/RC5/RC6/SIRC or `unknown (raw)`
   with protocol/address/command, carrier and duration count.
2. OK on a capture opens detail: `Protocol`, `Address`, `Command`, `Carrier`, `Durations`,
   the scrollable **Raw timings** mark/space list, and actions `Send`, `Save`, `Save as...`.
3. **Send** asks confirmation naming the signal and `Own devices only`; the fixed transmit gate
   allows ≤1 s signal, ≤3 repeats, 30–60 kHz and ≥1 s between sends. `TX status` shows
   idle/sending/sent/stopped/failed/busy/no transmitter; **Stop TX** aborts within 20 ms.
4. **Save last / Save as...** opens the profile name editor (1–29 chars `[A-Za-z0-9._-]`, no
   leading dot, conflict check). **Browse saved** lists `captures/<base>.ir` (documented
   [ir-format.md](ir-format.md)), lets you **Send** (same confirmation/gate), **Stop TX**,
   **Rename** or **Delete** (confirmed); invalid files are shown `(invalid)` and never sent.
   Export/busy storage shows `storage busy: exported over USB`.

**Limits:** receiver and transmitter are optional per direction; TX guard and confirmation are
always enforced; IR profile storage is local. **Unsupported:** unknown-protocol inference
without a reference decode, Flying Fish obstacle sensors as IR receivers, carrier/optical
claims beyond baseband, remote replay not owned by the operator, background TX.

## 12. Feature 10 — Network Toolkit (STA)

**App / menu path:** Launcher → **Network** → **Net: Toolkit**.

1. **Connect screen:** `SSID`, `Password`, `Connect`. OK on Connect opens a confirmation naming
   the SSID and stating
   `single radio: STA only - Wi-Fi attack apps cannot run at the same time`. OK opens the
   station; the screen shows connecting/connected state, IP and clear errors (wrong password,
   no AP, timeout, disconnect). BACK away while editing cancels.
2. **Tools** (scrollable list): `Status`, `Ping sweep`, `ARP table`, `Port scan`, `DNS lookup`,
   `HTTP GET/HEAD`, `TLS inspect`, `Subnet calc`, `Save results`, `Disconnect`. The STA-only
   note stays visible.
   - **Ping sweep:** `Subnet` (CIDR) and `Start sweep`; bounded to a `/24` (254 hosts), 45 s
     cap, live host list, BACK/OK stops now.
   - **ARP table:** snapshot of IP/MAC pairs from lwIP (scrollable; no poisoning/spoofing).
   - **Port scan:** `Target IP`, `Ports` range (1–1024 ports), `Start scan`; 300 ms connect
     timeout, 60 s cap, open-port list with service hints, BACK/OK stops.
   - **DNS lookup:** `Name`, `Type` (A/AAAA/PTR), `Lookup` over UDP/53 with 3 s timeout.
   - **HTTP GET/HEAD:** `URL / host`, `Method` (GET/HEAD), `Request`; confirmation states
     `authorised endpoints only`; 5 s connect/read timeouts, status/headers/size-limited
     512-byte preview, long/binary/chunked markings, BACK stops.
   - **TLS inspect:** `Host:port`, `Inspect`; confirmation, SNI handshake in inspection
     posture, shows subject/issuer/validity/SAN/key/chain and
     `verify: not verified (inspection)`; BACK stops.
   - **Subnet calc:** `Address` and `Mask`/prefix → network/broadcast/range/host count (pure
     local math).
   - **Save results:** confirmation writes `captures/net_NNNN.txt` in
     [net-format.md](net-format.md) `akn-net 1` format.
3. **Disconnect** (or leaving the app) closes the station and returns the radio to idle.

**Limits:** STA only; one operator network; fixed host/port/timeout/duration bounds; stop paths
on every tool; SSID/password/IP/MAC/DNS names/results never enter console logs.
**Unsupported:** concurrent Wi-Fi attack/monitor/AP, 5 GHz, DNS/DHCP attacks and IPv6 NDP
(ARP spoofing and DNS/DHCP are the separate V1.1 `Net: ARP Spoof` and `Net: DNS/DHCP` apps with their own limits), web
vulnerability scanning or exploit payloads, HTTP POST/body upload, TLS trust-store writes or
certificate installation, UDP port scanning beyond the bounded design.

### V1.1 — Net: ARP Spoof (raw L2, authorised lab only)

**App / menu path:** Launcher → **Network** → **Net: ARP Spoof** (second row after Net:
Toolkit). Flow: lab warning (`authorised lab network only`, no stealth, no autorun) → channel
picker (survey AP or manual 1–14) → setup (`Vict IP`, `Vict MAC`, `Gw IP`, `Gw MAC`,
`Atk MAC`, `Mode` poison-only/forward, `Interval` 0.5–5 s, `Duration` 5–60 s) → confirmation
naming targets/mode/parameters → running screen (mode, channel, poison sent/errors, RX,
forwarded, elapsed/remaining, `BACK stops and restores`) → stop → result (`restore: ok`/`err`,
counters). Stop, duration end and app exit send restore frames with the real victim/gateway
mappings (3 repeats each) and close the radio. `poison-only` (default) shows
`POISON ONLY: traffic disrupted`; `forward` rewrites victim→gateway data frames with the
attacker MAC in a simple bounded loop (return path not forwarded). Console logs never carry
IP or MAC addresses. Formats and bounds: [net-attack-format.md](net-attack-format.md).
**Unsupported:** stealth, autorun/background runs, IPv6 NDP, packet capture/storage,
automatic target discovery beyond the operator's ARP-table reading.
Physical cache-change/restore verification is HIL-33.

### V1.1 — Net: DNS/DHCP (raw L2, authorised lab only)

**App / menu path:** Launcher → **Network** → **Net: DNS/DHCP** (third row after Net:
Toolkit and Net: ARP Spoof). The tool menu offers `DNS Spoof (MITM)` and `DHCP Starve`;
each tool has its own `authorised lab network only` warning.

- **DNS Spoof (MITM):** warning → channel picker (survey AP or manual 1–14) → setup
  (`Vict IP`, `Vict MAC`, `Gw IP`, `Gw MAC`, `Atk MAC`, `Rules`, `Duration` 5–60 s) →
  explicit confirmation naming channel/rules/duration and victim/gateway targets →
  running screen (poison sent/errors, RX, DNS answers/errors, forwarded/errors,
  elapsed/remaining, `BACK stops and restores`) → result with `restore: ok`/`err` and
  counters. The `Rules` editor takes `domain=ipv4` entries separated by `;` (up to 8
  exact, case-insensitive rules, no wildcards/suffixes; default `example.test=192.168.1.50`).
  Matching victim UDP/53 A queries get a spoofed response from the gateway MAC (same ID,
  AA, RD copied, RA=0, TTL 60); unmatched or non-A traffic is forwarded through the
  bounded ARP forward path. Stop/duration/exit sends ARP restore frames.
- **DHCP Starve:** warning (`no rogue DHCP server offered`) → channel picker → setup
  (`Rate` 5/10/25/50 per second in 200 ms bursts, `Duration` 5–60 s) → explicit
  confirmation → running screen (sent/errors, unique MACs, elapsed/remaining,
  `BACK stops`) → stop → result. Frames are broadcast 802.11 DHCPDISCOVERs (0.0.0.0 →
  255.255.255.255, UDP 68 → 67) with a fresh locally-administered MAC each (32-entry
  no-repeat ring). Stop ends traffic immediately; the result notes honestly
  `pool may stay full after stop` and `wait or restart lab DHCP` because the lab DHCP
  server's lease pool can stay occupied briefly.

Console logs never carry IP, MAC or domain names. Formats and bounds:
[net-attack-format.md](net-attack-format.md).
**Unsupported:** stealth, autorun/background runs, IPv6 NDP, rogue DHCP server,
DNSSEC bypass, packet capture/storage, return-path forwarding. Physical DNS-answer and
DHCP-pool/recovery verification is HIL-34/35.

## 13. Feature 11 — System / Files / Crypto

Apps: **System** → **Storage**, **Diagnostics**, **Settings**; **Tools** → **Crypto**.

- **Storage** (`Storage`): shows state (`Mounted`, `No card`, `Card removed`, `Ejected - safe
  to remove`, `USB export - PC has disk`, `No card slot`). Actions: `Eject`/`Mount`, `Write
  test (100 kB)`, `USB export`/`Stop USB export`, `Browse files`, `Export log`.
  - **Browse files** lists the five storage directories with free space and sorted sizes;
    OK views text (first 4 KB preview, line/page scroll, binary notice), `Rename` validates
    the name and conflicts, `Delete` requires confirmation, and unavailable/exported storage is
    reported honestly.
  - **Export log** writes `logs/export_NNNN.txt` (`akn-log-export 1` header + log-ring tail,
    `(no log lines)` when empty) after confirmation.
  - **USB export** is armed only from this app (never at boot). While exported the storage is
    detached, app file calls show `storage busy: exported over USB` / `Busy`, and **Stop USB
    export** or leaving the app releases the drive and remounts storage. Use the **native USB
    port** (GPIO 19/20) for the PC drive, not the CP2102 UART.
- **Diagnostics** (`Diagnostics`): `System` and `Tasks` pages switched with LEFT/RIGHT and
  refreshed every second; System shows CPU load/idle, RAM/heap/PSRAM, flash app size, uptime,
  task count, log-ring lines/bytes, version and UI counters with on-screen limits; Tasks shows
  each task's stack high-water mark.
- **Crypto** (`Crypto`): local tool list (SHA-256, SHA-512, `MD5 (legacy)`, Base64
  encode/decode, HEX encode/decode + ASCII, random bytes from the platform RNG). Select a
  tool, edit the masked input (`L/R move U/D char`, hold OK delete), OK runs and shows wrapped
  result lines; BACK cancels. MD5 is labelled legacy and is not for security.
- **Settings** (`Settings`): brightness, volume, key repeat, log level and screen-off
  (LEFT/RIGHT or OK steps and applies at once), read-only Storage medium/space and Log-ring
  rows, `Restore defaults`, and `Factory reset` behind two confirmations (the first names the
  five directories and settings; the second is `Confirm erase?`). Factory reset deletes files
  in `captures/`, `logs/`, `apps/`, `config/`, `scripts/` and restores all settings. Changes
  commit to NVS on exit.

**Limits:** V1 storage is internal flash (no microSD card owned); all outputs stay on device;
file operations refuse a missing or USB-exported medium cleanly.
**Unsupported:** SD card (blocked: no card owned), file compression/encryption, key storage,
cloud/network upload, battery/power management, SHA-3/CRC or arbitrary crypto suites beyond the
listed tools.

## 14. Feature 12 — Hardware Lab & Diagnostics

Apps: **Tools** → **GPIO**, **I2C**, **SPI**, **UART**; **System** → **Self-Test**,
**Diagnostics**, **Modules**.

- **GPIO** (`GPIO`): only pins offered by the board map are listed (kit: lab pins 38/39; RC522
  pins 40/41 are never offered). Select a pin for read/drive/pulse/PWM output or frequency/duty
  measurement; pin actions confirm and always release to hi-Z on exit/withdraw. Any contention
  is alerted.
- **I2C** (`I2C`): `Scan`, `Speed`, then device rows (`Read`, `Dump`, `Write`); the kit bus
  (SDA 1 / SCL 2) has no module EEPROM, so an empty scan is normal. Writes require a
  confirmation naming address/register/bytes (`Own hardware only`).
- **SPI** (`SPI`): `Slot 0` / `Slot 1`; one bounded transaction on an uncontested module slot,
  confirmed (`Own hardware only`). The kit has no module connector, so `No probe`/no-module
  states are expected.
- **UART** (`UART`): monitor, send, loopback, auto-baud and logging on the lab UART pins 38/39
  (3.3 V TTL only). A 5 V setting is refused (`pins not offered, 3.3 V only`). Use CP2102 with
  TX↔RX cross-connect and 3.3 V TTL (series 330 Ω recommended); never connect 5 V.
- **Self-Test** (`Self-Test`): runs automated checks (RAM/flash/settings/storage/module/event
  and attested checks) and exports a report to `logs/report_NNNN.txt`; missing storage shows
  `No storage`, exported storage `Storage exported`.
- **Modules** (`Modules`): module-slot/ID-EEPROM inventory; the kit has no connector/EEPROMs,
  so it shows the absent state.
- **Diagnostics** (`Diagnostics`): see feature 11.

**Limits:** 3.3 V logic only (not 5 V tolerant); only offered pins reachable; kit lab UART is
declared 3.3 V; no module bus on the kit; no oscilloscope-level features; self-test reads flash
and never writes/erases it. **Unsupported:** module bus/ID EEPROMs, 5 V TTL adapters, raw pin
access outside the board map, Sub-GHz (CC1101 absent), LF 125 kHz, over-the-air lab tools.

## 15. Capture files and formats

| Output | Path | Format |
| --- | --- | --- |
| Wi-Fi/BLE survey | `logs/` (survey v2) | [wifi-format.md](wifi-format.md) |
| Evil-twin portal submission | `captures/portal_NNNN.txt` | [wifi-format.md](wifi-format.md) |
| PMKID / handshake hash | `captures/<ssid>_<bssid4>_<pmkid\|hs>_NNNN.22000` | hashcat mode 22000 (`WPA*...`) |
| Matching 802.11 capture | `captures/<ssid>_<bssid4>_<pmkid\|hs>_NNNN.pcap` | `LINKTYPE_IEEE802_11` |
| MIFARE Classic dump | `captures/mf_NNNN.mfd` | [nfc-format.md](nfc-format.md) (`akn-mifare 2`) |
| IR profiles | `captures/<base>.ir` | [ir-format.md](ir-format.md) |
| Network result report | `captures/net_NNNN.txt` | [net-format.md](net-format.md) (`akn-net 1`) |
| WPS result (only on DONE + Save confirm) | `captures/wps_result_NNNN.txt` | [wps-format.md](wps-format.md) (`akn-wps-result 1`; **contains PIN/SSID/PSK in plain text — keep private, delete after test**) |
| Log export | `logs/export_NNNN.txt` | `akn-log-export 1` + log-ring tail |
| Self-test report | `logs/report_NNNN.txt` | self-test report |

Use **Storage → USB export** on the native USB port to copy files to a PC. Always confirm the
exports on the PC during HIL ([HIL_CHECKLIST.md](HIL_CHECKLIST.md)).

## 16. Verification and physical bring-up

- Host tests: **189/189** (`scripts/test_host.sh`; in this environment cmake is unavailable on
  the host, so the suite was built/run in the pinned IDF container with gcc and the pre-existing
  gcc-only sign-conversion/format-truncation warning suppressions; see [VALIDATION.md](VALIDATION.md) §3.28).
- Repository checks: **31/31** (`scripts/check.sh`). `scripts/fmt.sh --check` could not be
  verified in this environment (host has no clang-format; the container formatter version
  differs from the repo baseline and reports pre-existing files); files follow 4-space/100-col style.
- Apps in the registry/launcher: **33**; reusable components: **42**.
- Launcher tests: `test_app_catalog` (category order, within-category priority, naming,
  empty-category hiding) and `test_ui_narrow_launcher` (8 top rows, WiFi six-row order,
  Bluetooth list, BACK/app-exit selection preservation at 240×240).
- Firmware and kit builds: clean, zero warnings (production `build/akn-one.elf`, kit
  `build/kit/akn-one.elf`, radio emulator `build/emu-radio/akn-one-emu-radio.elf`); see
  [VALIDATION.md](VALIDATION.md) §3.28.
- Emulator: production suite 30/30 PASS and radio `v2-wps-pin` PASS (fake WPS port);
  integration evidence only, radio-only gates remain HIL.
- HIL-38 (WiFi: WPS PIN on an owned AP) is **not run** (`HIL_OPEN`).
- Physical: **HIL_OPEN** — follow [HIL_CHECKLIST.md](HIL_CHECKLIST.md) on the real kit. No
  physical check is claimed by host tests, builds or documentation review.


## 17. V1.1 — WiFi: WPS PIN (owned/authorised AP only)

**App / menu path:** Launcher → **WiFi** → **WPS: PIN** (last row, after WiFi: Survey;
AKN-0034, ADR-0082). The app uses the AKN-0028 on-air engine/port and the AKN-0027 PIN
scanner/lockout policy; format in [wps-format.md](wps-format.md).

1. **Warning screen** — `WPS PIN test`, `authorised lab only`, `3 wrong PINs can lock WPS`,
   `owned AP only; 5 s/attempt`, `PIN/PSK are not logged`, `split or single PIN mode`.
   OK continues; BACK exits.
2. **Target** — survey APs that advertise a WPS vendor IE (channel 1–14), plus a
   `Manual BSSID/channel` row. If none are known the screen says
   `No WPS APs - run Survey first`; manual entry edits the BSSID (17 hex/colon chars) and
   channel 1–14.
3. **Mode** — `Split PIN scan` (all 10,000 first-half + 1,000 second-half candidates, as
   the AKN-0027 scanner) or `Single PIN` (8-digit editor checked with the WPS checksum; an
   invalid checksum is rejected on screen). `Start` opens the confirmation `Start WPS PIN?`
   naming SSID, channel, BSSID, mode bounds (`split 10000+1000 3f/30s` or
   `single ******** 3f/30s`) and `owned/authorised AP only`.
4. **Running** — SSID/BSSID/mode, live stage (`auth`, `assoc`, `EAPOL start`, `EAP ID`,
   `M1/M2` … `M8 done`), attempts, split progress `first n/10000` / `second m/1000` (or
   `single PIN ********`), failures `f/3`, lockouts `l/3`, `first half found` when phase 2
   starts, masked PIN, `retry after X s` during backoff/lockout, `BACK stops now` and
   `PIN/PSK not logged`. BACK stops immediately and closes the radio. If the radio port
   cannot be opened the app shows `WPS port unavailable` and returns to setup.
5. **Result** — `DONE: WPS PIN found` (PIN, wrapped SSID/PSK, auth/encr, attempts; only this
   result shows PIN/SSID/PSK), `LOCKED: router WPS locked` / `LOCKED: max lockouts`,
   `NACK: router rejected PIN`, `TIMEOUT: no response`, `EXHAUSTED: no PIN found`,
   `STOPPED: user stopped`, or `ERROR: <reason>`, with `retry after X s` where applicable.
   On DONE: `OK: Save  BACK: target`; BACK returns to target selection.
6. **Save** — `Save WPS result?` states `captures/wps_result_NNNN.txt`,
   `PIN/SSID/PSK in plain text`, `authorised test only`, `keep this file private`. On
   confirm the file is written atomically, read back and the saved path shown; errors are
   shown on screen. Export it via Storage → USB export and delete it after the authorised
   test.

**Limits:** owned/authorised AP only; 2.4 GHz channel 1–14; 5 s per PIN attempt; 3 failures
→ 30 s × lockout (60 s, 90 s) with max 3 lockouts and the AP lockout latch; single radio
(no concurrent survey/deauth/AP/STA); no background run. Logs contain state/counters/mode/
channel only — never PIN, PSK, SSID or BSSID. **Unsupported:** Pixie Dust offline crypto,
on-device cracking/brute force beyond the bounded split/single scanner, WPS registrar/AP
mode, WPA3/SAE-only APs, persistence of PINs on device (the saved test record is the only
file). HIL-38 covers the owned AP on-air run and is not yet executed (HIL_OPEN).

## 18. V2 — Node: Link (ESP-NOW helper node)

**App / menu path:** Launcher -> **Network** -> **Node: Link** (fourth row, after Net: DNS/DHCP;
AKN-0030, ADR-0077). The app talks to a separate ESP32-C3 helper node (firmware `node/`,
AKN-0029) over unencrypted ESP-NOW on its control channel (default channel 1, node id 1).

**Flow:** warning (`authorised lab only`, `ESP-NOW is unencrypted`, `Single radio: node link
owns the Wi-Fi radio while open`) -> OK opens the link -> **Discover nodes** (broadcast PING,
3 s collection window; found nodes listed as node id + MAC + uptime) -> select a node ->
command menu:

- **Ping** — PONG with node uptime.
- **Status** — uptime, channel, TX ok/err counters and last error.
- **Scan APs** — SCAN_RESULT chunks assembled (<=32 APs, 5 s window); list shows SSID,
  channel, RSSI and BSSID; UP/DOWN scrolls.
- **Deauth** — target `broadcast` or `client` (BSSID and, for client mode, client MAC hex
  editors), channel 1-14, duration 100/500/1000/2000/3000 ms (100 ms interval), explicit
  confirmation summary -> running screen `waiting for node...` -> result from `DEAUTH_DONE`
  (`sent`, `tx_ok`, `tx_err`, reason) or an honest timeout/cancel (`node may still run`).
  PMF-capable clients ignore deauth; PMF is not bypassed.
- **Beacon spam** — channel, one SSID (editor, 1-32), interval 20/100/500/1000 ms, duration
  5/10/30/60 s -> confirmation stating `node will auto-stop at 60 s` -> running screen
  (channel/interval/duration, elapsed, `OK/BACK: stop`) -> result `Beacon stopped: user/
  duration` or `Beacon auto-stop at 60 s`. The node always stops itself at 60 s.
- **BLE scan** (AKN-0031) — requests a 1..5 s (default 3 s) **passive** BLE scan from the
  node; the main side waits up to a 6 s window and assembles `BLE_SCAN_RESULT` chunks (max
  24 devices). The list shows each device's name, address and RSSI (`OK detail  BACK menu`);
  DOWN/UP scrolls. OK opens the detail screen with address, address type, RSSI, AD length,
  flags, name and any UUID16/UUID128/manufacturer/service-data and beacon class parsed by the
  existing `ble_adv` parser. With no devices the list shows `No BLE devices`.
- **BLE adv spam** (AKN-0031) — setup rows: Mode (`ADV flood`, `UUID spam`, `Name spoof`,
  `iBeacon`, `Eddystone`), Channel (`all`, `37`, `38`, `39`), Interval (100/250/500/1000 ms),
  Duration (5/10/30/60 s), `Start BLE adv`. LEFT/RIGHT changes a row, OK on Start opens a
  confirmation dialog stating `mode ... ch ... int ... ms dur ... s`, `authorised lab only`,
  `node will auto-stop at 60 s` and `exit: node keeps running` (the node runs non-connectable
  advertisements; the app only confirms OK). After confirm the running screen shows mode/
  channel/interval/duration, elapsed seconds, `auto-stop at 60 s` and `OK/BACK: stop`; press
  BACK/OK to send `BLE_ADV_STOP` (`Stopping adv...` -> `waiting for ACK`). Results:
  `BLE adv stopped: user` (manual stop), `BLE adv stopped: duration` (requested duration
  elapsed), `BLE adv auto-stop at 60 s` (node already stopped — including the 60 s limit — or
  the link's local 60 s limit), or an error such as `BLE adv busy` when the node's Wi-Fi
  operation owns the radio. Leaving the app on the running screen keeps the node advertising
  until its requested duration or the 60 s auto-stop.
- **PMKID capture** (AKN-0032, passive) — command menu row `PMKID capture`. Setup rows:
  Channel (1-14; the default is the strongest AP from the last Scan APs, or 6), Duration
  (5/10/30/60 s), `Start capture`; the setup screen states `passive capture` / `no deauth from
  node`. OK on Start opens a confirmation dialog (`ch ... dur ... s`, `authorised lab only`,
  `passive capture - no deauth from node`, `exit: node keeps running`). After OK the node
  acknowledges on its control channel, then the app switches the link to the capture channel;
  the running screen shows channel/duration, elapsed seconds, live `found pmkid N hs M`,
  `rx - eapol - (done)`, `BACK stops`, and `exit: node keeps running`. Press BACK/OK to send
  `PMKID_STOP` (`Stopping capture...` -> `waiting for DONE`); the node also stops itself at the
  requested duration. The result screen shows `found pmkid ... hs ...`, `rx ... eapol ...`,
  the stop reason with `tx`/`rx` error counters, and the findings list (`PMKID`/`HS`, SSID,
  BSSID; UP/DOWN scrolls). Press OK to write `captures/node_pmkid_NNNN.22000` through the
  storage API (atomic write + read-back check) and show the saved path with the note
  `cracking is a PC task (hashcat -m 22000)`. The capture is passive (no deauth/association
  sent by the node); it needs real WPA2 4-way/PMKID traffic on the channel (WPA3/SAE,
  protected frames are skipped), keeps at most 16 findings per run, and the node learns the
  SSID from beacons/probe responses (SSID shows as `(hidden)` if never seen). SSID, BSSID and
  key material never appear in console logs.

**Single radio and fire-and-forget:** while the Node app is open the Node link owns the
ESP32-S3 Wi-Fi radio, so no Wi-Fi survey/attack/STA app can run at the same time. On the
ESP32-C3 node, Wi-Fi commands (Scan/Deauth/Beacon) and BLE commands (BLE scan/BLE adv) also
never run together: the C3 has one 2.4 GHz radio shared by Wi-Fi and BLE, so a request that
conflicts with the active operation is answered with `ERROR(BUSY)` (shown on screen as e.g.
`BLE scan busy` / `BLE adv busy`; a Wi-Fi command requested while BLE adv is active gets the
same busy error). Pressing
BACK/OK on the running screen stops a beacon (`BEACON_STOP`), sends `PMKID_STOP` for a
PMKID capture, or aborts the local deauth wait. PMKID capture also counts as busy on the C3:
no other node command runs until it stops or expires. Leaving the app (long BACK) closes the
port and shows/logs `exit: node keeps running; radio released`: the S3 radio is free immediately (e.g. for the Evil Twin app) while the C3 keeps
sending the bounded deauth or beacon until its own duration/60 s auto-stop. The node's future
commands need the app reopened (the link is not kept open in the background).

**Limits / security:** ESP-NOW is plain/unencrypted with no session, key or replay window —
isolated lab channel and owned devices only (*"ESP-NOW şifresizdir; lab ağı, yabancı
cihazla çalıştırma"*). Console logs carry numbers and state labels only, never SSIDs, MACs or
BLE device names/addresses. BLE scan is passive only, BLE adv is non-connectable and PMKID capture is passive only (no
deauth/trigger from the node; cracking is a PC task with `hashcat -m 22000`). HIL-39 covers
the real two-board + BLE + PMKID run (observe the node's advertisement/scan with a phone and
verify a captured owned-WPA2 line with hashcat on a PC); it has not been run in this
environment (HIL_OPEN).
