# AKN ONE

AKN ONE is a battery-less, handheld, modular, **attack-oriented cybersecurity testing device**
(cyberdeck). Firmware: **AKN OS**. It targets authorised Wi-Fi, BLE, RFID/NFC, IR, local
network and hardware-lab testing on the operator's own or explicitly permitted systems.

- Repository: https://github.com/akin941/AKN-One
- Stack: ESP-IDF v6.1 (pinned), C11, FreeRTOS, CMake; board: ESP32-S3 N16R8 kit with 1.3" ST7789 240×240 TFT

> **Status: V1 delivered as HOST_VERIFIED; physical HIL is open.** Reusable infrastructure and
> the V1 apps exist: 43 reusable components and 34 apps (UI, display, input, event bus, storage, settings, log,
> diagnostics, lab, board, IR, NFC Type 2, Wi-Fi survey, BLE scan, Wi-Fi deauth, etc.), plus the `wifi_attack`
> and `ble_attack` attack components (AKN-0001, AKN-0010). V1 infrastructure now includes
> internal-flash storage with USB MSC export (AKN-0002/0003), the full-frame promiscuous RX
> buffer with channel/RSSI history and PCAP writer core (AKN-0004, ADR-0052), BLE advertising
> TX builders + bounded policy/arbiter + NimBLE non-connectable port (AKN-0010, ADR-0053),
> the TX-capable radio policy (ADR-0049), the RC522 MIFARE Classic MFAuthent/dictionary
> dump and gated block-write driver with MIFARE app tools (AKN-0013, ADR-0054; Crypto1 in
> the chip, no card emulation) and the complete NFC/RFID ISO14443A toolkit (AKN-0014,
> ADR-0063: inferred type/actions, NDEF capacity + write errors, Classic block read/write,
> verifiable metadata dump with strict parser, honesty notices); the IR learn/replay and
> `.ir` profile manager (AKN-0015, ADR-0064: protocol + raw timing view, learn timeout,
> confirmed gated replay with stop path, named save/rename/delete, honest absent-hardware
> rows); the Network Toolkit (AKN-0016, ADR-0065: STA connect with confirmation and
> visible errors, bounded ping sweep / ARP / TCP port scan / DNS A-AAAA-PTR, subnet
> calculator, `akn-net 1` result save; AKN-0017, ADR-0066: bounded HTTP GET/HEAD with
> status/headers/size-limited preview and TLS certificate inspection with subject/issuer/
> validity/SAN/key/chain and an honest `verify: not verified (inspection)` label, no trust
> changes); the System/Files/Crypto feature (AKN-0018, ADR-0067: Storage file manager
> with text viewer/rename/delete and `logs/export_NNNN.txt` log export, Diagnostics
> system/tasks monitor with CPU/RAM/PSRAM/flash/uptime/log-ring/version and limits,
> Crypto app for SHA-256/SHA-512/MD5-legacy/Base64/HEX/ASCII and platform-RNG bytes,
> and Settings Storage/Log-ring info plus double-confirmed Factory reset).
> V1 Wi-Fi survey (AKN-0005), deauth/dissoc (AKN-0006), beacon spam / probe request flood
> (AKN-0007), the evil twin + captive portal (AKN-0008, ADR-0059) and PMKID / EAPOL 4-way
> capture with trigger and hashcat 22000 / pcap export (AKN-0009, ADR-0060), BLE scanner /
> advertising spam (AKN-0011, ADR-0061) and the BLE GATT explorer (AKN-0012, ADR-0062) are
> delivered as host-verified apps; the V1.1 raw-L2 engine and ARP
> spoofing/poisoning with restore (`Net: ARP Spoof`, AKN-0022, ADR-0071) plus DNS
> spoofing over that position and bounded DHCP starvation (`Net: DNS/DHCP`, AKN-0023,
> ADR-0072; `docs/net-attack-format.md`) plus the V1.1 BLE connection flood and probe/beacon
> variants (AKN-0024, ADR-0073; `BLE: Scanner/Spam` device detail `RIGHT: conn flood` and
> `WiFi: Beacon/Probe` RSN-look/hidden/UTF8/probe-mix modes) are also delivered as
> host-verified cores/UI. The V1.1 WPS PIN core (AKN-0027, ADR-0075: pure WSC IE/TLV codec,
> PIN checksum, split-PIN iterator and lockout/backoff scanner; `docs/wps-format.md`) is
> host-verified; AKN-0028 (ADR-0081) adds the pure on-air engine (crypto/DH/frames/state
> machine) + unassociated `WIFI_MODE_STA` ESP-IDF port; AKN-0034 (ADR-0082) adds the
> **`WiFi: WPS PIN`** app (owned/authorised AP only: lab warning, survey/manual target,
> split-PIN or single-PIN mode, explicit confirmation naming target/bounds, live
> stage/attempt/split progress/lockout countdown, immediate BACK stop, honest
> DONE/LOCKED/NACK/TIMEOUT/EXHAUSTED/STOPPED results, separate-confirmed plain-text
> `captures/wps_result_NNNN.txt`, no PIN/PSK/SSID/BSSID in logs), the radio-image fake WPS
> port and the `v2-wps-pin` emulator scenario (PASS). HIL-38 on an owned AP is not yet run
> (HIL_OPEN).
> AKN-0037/0038 (ADR-0085/0086) add the **Web UI**: `components/akn_webui` (pure HTTP/1.1
> core + bounded server loop + WPA2-PSK softAP/lwIP TCP port, 192.168.4.1:80, NVS 8-char
> passphrase, single-password login with CSRF and 5-fail/60 s lockout, security headers,
> read-only dashboard + saved-survey card + `/files` + whitelisted `/file` download +
> `/api/status` live refresh + sign-out; CSP `script-src 'self'; connect-src 'self'`) and
> the **`Web: UI`** app (Network 5th, 34 apps total; lab warning, unmasked password on
> screen, clients/last request, BACK stop). No browser-initiated radio/TX actions; HIL-40
> written, not run.
> AKN-0039 (ADR-0087) adds the **Serial CLI** on the USB-Serial/JTAG port: a read-only,
> line-based text interface for operators and automation (`help`, `info`, `status`, `ls`,
> `cat`, `survey`, `selftest`, `version`, `uptime`, `echo`, `reboot confirm`). It starts at
> boot as a passive low-priority task, keeps console logs on UART0, shares the Web UI's
> record whitelist and survey parser through pure `components/akn_records`, prints at most
> 4 KB per `cat`, never writes/deletes, never starts Wi-Fi/BLE or transmits, and is
> documented in [docs/cli.md](docs/cli.md); HIL-41 written, not run.
> **V2 started without purchases (AKN-0029, ADR-0076; AKN-0030, ADR-0077; AKN-0031,
> ADR-0078; AKN-0032, ADR-0079; AKN-0036, ADR-0084):** the owned ESP32-C3 Super Mini boards are ESP-NOW helper nodes (second 2.4 GHz
> radio); the pure node protocol (v3 adds optional NFC/IR messages, old Wi-Fi/BLE/PMKID frames stay backward-compatible),
> the separate ESP32-C3 node firmware (`node/`, builds to `node/build/akn-node.bin`, NimBLE
> observer+broadcaster only), its build script and policy check are delivered and
> build-verified. The AKN main-side Node Link port (`components/akn_node_link`, the only
> `esp_now_*` caller, unassociated `WIFI_MODE_STA`, single radio, nothing at boot) and the
> **Node: Link** app (`apps/app_node`, Network 5th, 34 apps total: discovery, Ping, Status,
> Scan APs, Deauth, Beacon spam, **BLE scan**, **BLE adv spam**, **PMKID capture** — passive
> 802.11 RX with no deauth/trigger from the node, ordered 22000 fragment assembly and
> `captures/node_pmkid_NNNN.22000` save, plus optional **NFC read**, **IR capture** and
> **IR send** on the C3 spare RC522/IR parts) are host-verified; the emulator radio image
> builds and the `v2-node-pmkid` / `v2-node-nfc-ir` scenarios pass. HIL-39 (two C3 boards + S3
> over real ESP-NOW + C3 BLE + optional RC522/IR + PC hashcat) is not run. See [docs/V2_PLAN.md](docs/V2_PLAN.md) and [docs/node-protocol.md](docs/node-protocol.md).
> Earlier history is legacy/dormant (archive: `docs/archive/`). Documentation is updated for the
> new V1 scope; the authoritative inventory is [HARDWARE.md](HARDWARE.md) (quotes
> [Baslangıc.md](Baslangıc.md) §3 and the board source).
>
> **Verification labels:** `HOST_VERIFIED` = host tests pass (repository checks
> 31/31); `EMU` = emulator scenarios; run status is recorded in [docs/VALIDATION.md](docs/VALIDATION.md) (e.g. §3.25 `emu-v2-node-pmkid` PASS);
> `HIL_OPEN` = physical hardware check not yet run. V1 apps are host-verified and emulator
> scenarios are provided; **no physical HIL check has been run** — execute
> [docs/HIL_CHECKLIST.md](docs/HIL_CHECKLIST.md) on the kit (see
> [docs/VALIDATION.md](docs/VALIDATION.md) §3.17). Feature flows, limits and unsupported
> capabilities are in [docs/V1_USER_GUIDE.md](docs/V1_USER_GUIDE.md).

## Hardware inventory (single source: Baslangıc.md §3)

| Item | Qty | Notes |
| --- | --- | --- |
| ESP32-S3 N16R8 (16 MB flash, 8 MB PSRAM) | 1 + 1 spare | Main board on breadboard; second unit spare |
| GMT130-V1.0 1.3" 240×240 ST7789 SPI TFT | 1 | SPI3, no CS (tied low), SPI mode 3 |
| 4-way + OK + BACK buttons | 6 | UP/DOWN/LEFT/RIGHT/OK/BACK, wired now |
| Passive buzzer, heartbeat LED | 1 each | Wired now |
| External-antenna ESP32-U | 1 | Auxiliary node; V2 ESP-NOW helper candidate |
| ESP32-C3 Super Mini | 2 | V2 ESP-NOW helper nodes: `node/` firmware (AKN-0029, ADR-0076) builds for C3; one node used at a time, the other spare |
| MFRC522 / RC522 RFID reader | 1 | SPI2, wired next step; MFAuthent/block R/W driver ready (no emulation) |
| RFID test cards / keyfobs | – | Card type to be verified |
| HW-203 SPI SD-card module | 1 | SPI2 CS 8; **no microSD card yet** |
| IR remote receiver module; IR LED/transmitter | 1 each | IR RX 48 / IR TX 47, BC337-40 driver; added next step |
| Flying Fish IR obstacle sensor | 2 | Obstacle sensor, **not** an IR remote receiver |
| CP2102 USB-TTL; digital multimeter | 1 each | Lab UART 38/39; bench measurement |
| LM2596, HW-131 (power only, not storage), BC337-40, resistors, capacitors | – | Power and bench spares |
| Breadboard, jumpers, perfboards | – | Prototype assembly |

**On the breadboard / owned for V1:** ESP32-S3-DevKitC-1 N16R8, GMT130 1.3" 240×240 ST7789
display, six buttons (UP/DOWN/LEFT/RIGHT/OK/BACK), passive buzzer, heartbeat LED,
MFRC522/RC522 set with RFID test cards, 38 kHz IR receiver module + IR LED/BC337-40 driver,
ESP32-C3 Super Mini, HW-131 USB power board and CP2102 USB-UART. RC522 wiring: SPI2
CS 40/RST 41, 3.3 V; IR TX 47 / RX 48; ST7789 on SPI3; CP2102 on lab UART 38/39, 3.3 V TTL
only ([HARDWARE.md](HARDWARE.md)).

**Storage, power and absent parts:** **there is no microSD card and no battery in V1.** Storage
uses the internal-flash FAT `storage` partition (SD card is optional, blocked in HIL until a card
is owned); the board is USB powered (HW-131/DevKit USB; battery is V4); **neither SD card nor
battery is required for V1**. Not owned / not a V1 acceptance criterion: microSD card,
battery/charger/fuel gauge, PN532/PN7160, nRF24, CC1101, SX1276, SDR dongle, USB OTG
adapter/USB flash, logic analyser/oscilloscope, module-bus connector, 2.8" ILI9341 display.

## Build and test

```bash
scripts/build.sh --docker          # pinned ESP-IDF v6.1 (recommended)
scripts/build.sh --docker --kit    # breadboard kit image -> build/kit/
idf.py --target esp32s3 build      # local ESP-IDF build
scripts/fmt.sh --check && scripts/test_host.sh && scripts/test_emu.sh
scripts/build_node.sh --docker     # separate ESP32-C3 helper-node firmware -> node/build/akn-node.bin
```

Node firmware flash (from `node/build`; replace the port with your board's):

```bash
esptool.py --chip esp32c3 -p /dev/ttyUSB0 -b 460800 write_flash @flash_args
```
Flashing and kit details: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Applications

### Apps (34 in the launcher)

The launcher groups apps under fixed categories in this order: **WiFi, Bluetooth,
NFC/RFID, Infrared, Network, System, Tools, Developer**. Test/example apps (App Test,
Buzzer Test, Display Test, Hello, Input Test) are grouped last under **Developer**.

The launcher is two-level (AKN-0026, ADR-0070): the top-level **AKN ONE** list shows
those categories in that fixed order with the number of available apps (`WiFi (6)`,
`System (8)`), hiding a category whose apps are all unavailable. OK opens the selected
category's app list in priority order (WiFi: Deauth, Beacon/Probe, Evil Twin,
PMKID/Handshake, WiFi: Survey, WPS: PIN; Network: Net: Toolkit, Net: ARP Spoof, Net: DNS/DHCP,
Web: UI, Node: Link; System: Storage,
Settings, Diagnostics, Modules, HID Keyboard, Update firmware, Self-Test, About; Tools:
Crypto, Sub-GHz, UART, I2C, SPI, GPIO; Developer alphabetical); OK launches, BACK returns with the category and app
selection kept, and unavailable apps are dimmed.

| App | Actual function |
| --- | --- |
| About | Firmware, IDF, chip, flash, board, heap and uptime |
| Diagnostics | System monitor refreshed every second (feature 11, AKN-0018): System page (CPU load/idle from FreeRTOS run-time stats, RAM/heap/PSRAM/flash app size, uptime, task count, log ring lines/bytes, firmware version, FPS/overruns/events/UI counters, on-screen limits and 1 s refresh) and Tasks page (task table with stack high-water marks); LEFT/RIGHT pages, changed rows redraw only |
| Self-Test | Automated RAM/flash/settings/storage/module/event checks + attested checks and report export |
| Input Test | Live key state, last action and press counters |
| Display Test | Colour bars, gradient, grid, font samples and live FPS |
| Buzzer Test | Fixed tones and a short melody |
| App Test | Dialog, worker and fault-handling service test harness (Developer category) |
| Hello | Reference app showing uptime |
| HID Keyboard | USB HID typing of user-owned scripts on the card (dormant in V1) |
| Update firmware | USB-staged `firmware.bin` verify, apply and rollback (dormant in V1) |
| GPIO | Read/drive/pulse/PWM and frequency/duty measurement on offered lab pins |
| I2C | Address scan, register read/dump and confirmed write |
| SPI | One bounded SPI transaction on an uncontested module slot |
| UART | Lab UART monitor, send, loopback, auto-baud and logging |
| NFC | ISO14443A toolkit: tag view with UID/length, ATQA/SAK and inferred type (`unknown`/unsupported never guessed); Type 2 NDEF read/write with capacity and error status (`too big`, `protected`, `verify failed`), dump/save; MIFARE Classic 13-key dictionary auth, per-block read/write (trailers double-confirmed), metadata dump `mf_NNNN.mfd` read back and verified; states `No card emulation (MFRC522)` and `Nested/hardnested: PC only` (feature 8, AKN-0014) |
| IR | Learn/decode NEC/NECX/RC5/RC6/SIRC and raw (`unknown (raw)`), protocol/address/command and scrollable raw timing detail view; learn timeout/cancel; replay of saved profiles with confirmation, guard limits, `Stop TX` stop path and on-screen/logged result; `.ir` profile manager (list, save-as, rename, delete, name/conflict/exported errors); honest `IR receiver/transmitter not detected`, `IR HW optional` and `Flying Fish not IR RX` rows (feature 9, AKN-0015) |
| Sub-GHz | CC1101 RSSI, band scan, capture, decode and own-capture replay (dormant) |
| WiFi: Survey | Wi-Fi Survey & Security Analyzer: receive-only AP scan with SSID/BSSID/channel/RSSI/PHY/first-last seen, channel/RSSI history graph, RSN/WPA/WPS audit (cipher/AKM/PMF/WPS, open/WEP findings), passive BLE scan and survey save/read-back to V1 storage (feature 1, AKN-0005) |
| WiFi: Beacon/Probe | Beacon spam (fixed preset SSID list or generated random SSID/BSSID) and probe request flood (wildcard or preset SSID list) with single channel or hopping presets, bounded rate/duration, explicit confirmation, visible current channel and sent/elapsed/remaining counters, honest "frame-level spam — not continuous RF jamming" label, immediate stop and safe radio close (feature 3, AKN-0007); V1.1 variants (AKN-0024, ADR-0073): Beacon RSN look (WPA2-PSK-CCMP/WPA3-SAE RSN IE only, labelled `RSN IE look only` / `open/no encryption`), Beacon hidden (empty SSID IE), Beacon UTF8 (`AKN-TEST-Ü`, `AKN-📡`) and Probe mix (SSID list + wildcard, extended-rates IE) under the same rate/duration/hop limits |
| WiFi: Deauth | Deauth/disassoc against an authorised survey AP/client or channel broadcast: mode, reason code, interval and bounded duration, explicit confirmed target, sent/elapsed/remaining counters, PMF warning, immediate stop and safe radio close (feature 2, AKN-0006) |
| WiFi: Evil Twin | Rogue softAP with captive HTTP portal and DNS redirect to 192.168.4.1: survey or manual SSID, channel 1–14, open or WPA2-PSK, two built-in portal templates, explicit confirmation with single-radio warning, connected clients and captures counters, submitted forms saved as `captures/portal_NNNN.txt`, immediate stop and AP/HTTP/DNS close (feature 4, AKN-0008) |
| WiFi: PMKID/Handshake | PMKID / EAPOL 4-way capture with bounded trigger, explicit confirmation, duration/stop and hashcat 22000 / pcap export; console-safe reporting and read-back validation (feature 5, AKN-0009, ADR-0060) |
| WiFi: WPS PIN | WPS PIN test over the AKN-0028 on-air engine/port (AKN-0034, ADR-0082): owned/authorised lab warning (`authorised lab only`, `3 wrong PINs can lock WPS`, `PIN/PSK are not logged`), survey WPS target or manual BSSID/channel, split-PIN scan (10,000+1,000 with masked `first half found`) or checksum-validated single PIN, confirmation naming target/bounds, live stage (auth/assoc/EAP/M1–M8)/attempts/split progress/failures/lockouts/backoff countdown, immediate BACK stop closing the radio, DONE (PIN/SSID/PSK only here)/LOCKED/NACK/TIMEOUT/EXHAUSTED/STOPPED results, explicit-confirmed `captures/wps_result_NNNN.txt` plain-text record warning, `WPS port unavailable` fallback, no PIN/PSK/SSID/BSSID in console logs; radio-image fake port + `v2-wps-pin` emulator scenario PASS; HIL-38 not run |
| BLE: Scanner/Spam | Passive BLE scanner with parsed advertisement fields (flags, 16/128-bit UUIDs, manufacturer/service data, iBeacon/Eddystone detection); advertising spam modes adv flood, UUID spam, neutral-name spoof, iBeacon and Eddystone with presets, bounded interval/duration/burst, explicit confirmation (`TX while scanning is not possible`), sent/elapsed/remaining counters, immediate stop and scan resume (feature 6, AKN-0011); GATT explorer: confirmed connect to a selected device, service/characteristic discovery with UUID + properties, explicit read with logged result, timeouts and clean BACK disconnect (feature 7, AKN-0012); V1.1 connection flood (AKN-0024, ADR-0073): device detail → `RIGHT: conn flood` → one owned target with interval 500–3000 ms, timeout 1000–5000 ms, duration ≤60 s, max attempts 60, confirmation naming target/bounds (`owned device only`, `scan stops during flood`), running counters/remaining with `BACK stops now`, active-connection cancel on stop/exit and scan resume; no address in logs |
| RFID/1-Wire | Read-only 125 kHz tags and 1-Wire bus (dormant, no LF module) |
| Modules | Module-slot and ID-EEPROM inventory (no connector on the kit) |
| Storage | Card state, eject/mount, USB export to a PC and write test (internal flash; no microSD card yet); file manager (feature 11, AKN-0018): Browse files on the active storage across captures/logs/apps/config/scripts with free space, sorted sizes, text viewer (first 4 KB, line/page scroll, binary notice), rename editor with validation, confirmed delete and honest unavailable/exported states; Export log writes `logs/export_NNNN.txt` (`akn-log-export 1` header + log-ring tail, `(no log lines)` when empty) |
| Settings | Brightness, volume, key repeat, log level, screen-off and restore defaults; read-only Storage medium/space and Log ring rows; Factory reset behind two confirmations deletes files in all five storage directories and restores default settings (AKN-0018) |
| Crypto | Local crypto utilities (feature 11, AKN-0018): SHA-256, SHA-512, MD5 labelled `MD5 (legacy)`, Base64 encode/decode, HEX encode/decode with ASCII, and random bytes from the platform RNG (`esp_fill_random`); mask editor input and wrapped result lines; pure host-tested cores |
| Net: Toolkit | Station-mode network discovery (feature 10, AKN-0016/AKN-0017): SSID/password entry, explicit confirmation with the single-radio STA-only note, visible connect state/errors/IP, ping sweep (subnet, 254-host /24 bound, live list, stop), ARP table IP/MAC view, bounded TCP port scan (1–1024 ports, 300 ms, service hints, stop), DNS A/AAAA/PTR lookup, bounded HTTP GET/HEAD (URL/host, confirmation `authorised endpoints only`, status/headers/size-limited preview, binary/long-body marking, stop, 5 s connect/read timeouts), TLS certificate inspection (host:port, subject/issuer/validity/SAN/key/chain, verification off visibly labelled `verify: not verified (inspection)`, no trust changes, stop), subnet calculator (CIDR/mask), results saved as `captures/net_NNNN.txt` (`akn-net 1`, `docs/net-format.md`); disconnect/app exit returns the radio to idle |
| Net: ARP Spoof | Raw-L2 ARP spoofing/poisoning on an authorised lab network (V1.1, AKN-0022, ADR-0071): lab-authorisation warning, channel picker (survey AP or manual 1–14), victim/gateway IP+MAC and attacker MAC editors, poison-only (`POISON ONLY: traffic disrupted`) or `forward` mode (simple bounded victim→gateway rewrite with the attacker MAC), interval 0.5–5 s, duration 5–60 s, explicit confirmation naming targets/parameters and `authorised lab network only`, running counters (poison sent, RX, forwarded, remaining time, `BACK stops and restores`), 802.11 data + LLC/SNAP + ARP codecs and unassociated `WIFI_MODE_STA` raw TX/promiscuous RX port; stop/duration/exit sends restore frames with the real victim/gateway mappings (3 repeats each) and reports `restore: ok`/`err`; no stealth, no autorun, no IP/MAC in logs; formats in `docs/net-attack-format.md` |
| Web: UI | Local read-only Web UI on the device's own WPA2-PSK softAP (AKN-0037/0038, ADR-0085/0086): lab warning `authorised lab only` + `Web UI owns the Wi-Fi radio while open`; OK opens `AKN-ONE` on 192.168.4.1/24 (default DHCP server, TCP/80) with an 8-character unambiguous passphrase generated once and stored in NVS (shown large and unmasked on screen, never logged); `http://192.168.4.1` serves English login (`GET/POST /login`, same passphrase, session cookie `HttpOnly; SameSite=Strict`, CSRF, 5 wrong passwords → 60 s lockout with 429), read-only dashboard (`GET /`: firmware, commit, uptime, free heap, board, clients, node `—`, last request, storage, diagnostics summary when available, **Last survey** table from the newest saved `logs/wifi_NNNN.txt` or an honest no-data note, live refresh via `/app.js` + `GET /api/status` every 4 s with a `<noscript>` meta-refresh fallback), records page `GET /files` and whitelisted attachment download `GET /file?name=…` (octet-stream, 256 KB cap, 404 invalid/missing, 503 no storage, no path traversal/NUL/unicode, no HTML), `POST /logout`; bounded request/header/body limits (400/413/431), `no-store`/`nosniff`/`DENY`/CSP (`script-src 'self'; connect-src 'self'`); no radio/TX action from the browser; running screen shows SSID/password/URL/clients/last status (`BACK stops`), BACK closes server+softAP, app exit closes everything, safe `Web UI unavailable` screen without radio; single radio (evil twin/deauth/STA ports cannot run with it; BLE unaffected) |
| Node: Link | ESP-NOW helper node client (V2, AKN-0030, ADR-0077; BLE AKN-0031, ADR-0078): lab-only + unencrypted warning -> open (single radio: node link owns Wi-Fi) -> Discover nodes (broadcast PING, 3 s window, node list) -> Ping / Status (uptime/channel/tx ok/err/last error) / Scan APs (SSID/channel/RSSI/BSSID from chunks) / Deauth (broadcast or BSSID+client editor, channel, 100-3000 ms, confirm, "waiting for node...", DEAUTH_DONE counters) / Beacon spam (channel, 1 SSID, 20-1000 ms, 5-60 s, confirm with "node will auto-stop at 60 s", elapsed, Stop) / BLE scan (passive 3 s request, 6 s window, <=24 devices in chunks, list name/address/RSSI, detail via ble_adv parse: flags/name/UUID/manufacturer/service data/beacon)  / BLE adv spam (mode ADV flood/UUID spam/Name spoof/iBeacon/Eddystone, channel all/37/38/39, 100/250/500/1000 ms, 5/10/30/60 s, confirm with "authorised lab only" and "node will auto-stop at 60 s", running elapsed, Stop; busy/not-running reported) / PMKID capture (AKN-0032, ADR-0079: passive channel 1-14 + 5-60 s setup, confirm "authorised lab only", "passive capture - no deauth from node", running found pmkid/hs + elapsed + "BACK stops", result list kind/SSID/BSSID + rx/eapol/error counters, Save .22000 -> captures/node_pmkid_NNNN.22000 with read-back, "cracking is a PC task (hashcat -m 22000)"; no deauth/trigger TX from node, no SSID/BSSID/key in logs) / NFC read (AKN-0036, ADR-0084: optional C3 RC522, timeout 2 s, result UID/ATQA/SAK/type or `no tag`/timeout; UID shown on screen only) / IR capture (optional C3 RMT, 2 s, result protocol + address/command bits/flags/raw count, `no signal`; RAW for unknown) / IR send (last captured code, repeats 1-3, confirmation `authorised lab only` + `own devices only`, ACK/BUSY result; IR address/command never logged); leaving the app closes the port and logs "node keeps running; radio released" while a node command finishes its own bound; logs numbers/state only, no SSID/MAC/BLE address or name, no UID/IR code |
| Net: DNS/DHCP | Two lab tools in one app on the raw-L2 MITM position (V1.1, AKN-0023, ADR-0072; `Net: DNS/DHCP`): **DNS Spoof (MITM)** — lab warning, channel picker, victim/gateway IP+MAC and attacker MAC, domain→IPv4 rule list editor (1–8 exact case-insensitive rules, 60 s TTL), duration 5–60 s, explicit confirmation, ARP poison + forward run that answers matching victim UDP/53 A queries with a spoofed response from the gateway MAC and forwards unmatched traffic, counters (poison, RX, DNS answers/errors, forward, remaining time, `BACK stops and restores`), stop/duration/exit restores ARP mappings; **DHCP Starve** — lab warning, channel, rate 5–50 pps (200 ms bursts), duration 5–60 s, explicit confirmation, broadcast 802.11 DHCPDISCOVER flood with fresh locally-administered MACs from a 32-entry no-repeat ring, sent/unique-MAC/remaining counters, `BACK stops`; honest note that the DHCP pool may stay full briefly after stop; no rogue DHCP server, no stealth, no autorun, no IP/MAC/domain in logs; formats and limits in `docs/net-attack-format.md` |

### V1 feature delivery status (priority order)

All 12 V1 features have **HOST_VERIFIED** cores/UI wiring and emulator scenarios
(the scenario run status is in [docs/VALIDATION.md](docs/VALIDATION.md)); physical
checks remain **HIL_OPEN** and are listed in the HIL checklists.

| # | App / feature |
| --- | --- |
| 1 | Wi-Fi Survey & Security Analyzer (AP scan, channel/RSSI history, RSN/WPS/cipher/PMF audit) — delivered as the WiFi: Survey app's V1 analyzer (AKN-0005, ADR-0056) |
| 2 | Wi-Fi Deauth/Dissoc (targeted/broadcast, reason code, duration limit, stop) — delivered as the `WiFi: Deauth` app and pure controller/port (AKN-0006, ADR-0057) |
| 3 | Beacon Spam / Probe Request Flood — delivered as the `WiFi: Beacon/Probe` app with pure builders and controller (AKN-0007, ADR-0058) |
| 4 | Evil Twin + Captive Portal (AP + HTTP + DNS redirect; single-radio limit stated) — delivered as the `WiFi: Evil Twin` app with pure portal/DNS/controller cores and the AP/HTTP/DNS port (AKN-0008, ADR-0059) |
| 5 | PMKID / EAPOL 4-way capture + trigger + hashcat 22000 / pcap export — delivered as the `WiFi: PMKID/Handshake` app with pure EAPOL/PMKID parser, 22000 writer and bounded trigger wrapper (AKN-0009, ADR-0060) |
| 6 | BLE Scanner + Advertising Spam — delivered as the `BLE: Scanner/Spam` app with parsed scanner detail, pure spam controller and single-radio scan/TX hand-off (AKN-0011, ADR-0061) |
| 7 | BLE GATT Explorer — delivered inside the `BLE: Scanner/Spam` app with pure GATT formatting/model/state core and audited NimBLE client port (AKN-0012, ADR-0062) |
| 8 | NFC/RFID ISO14443A Toolkit (UID/ATQA/SAK + inferred type, Type 2 NDEF capacity/write/error, MIFARE Classic dictionary auth + block R/W + metadata dump with read-back verification; no emulation) — delivered inside the `NFC` app and `akn_nfc` core (AKN-0014, ADR-0063) |
| 9 | IR Learn/Replay + profile manager (NEC/NECX/RC5/RC6/SIRC/raw, `.ir` files) — delivered inside the `IR` app with pure `ir_profile` naming core, learn timeout/raw detail, confirmed gated replay with stop and the `.ir` profile manager (AKN-0015, ADR-0064) |
| 10 | Network Toolkit (STA): ping sweep, ARP table, TCP port scan, DNS, HTTP client, TLS inspection, subnet calculator — delivered as the `Net: Toolkit` app and `akn_net_toolkit` pure cores/STA+mbedTLS port (AKN-0016, ADR-0065; AKN-0017, ADR-0066) |
| 11 | System / Files / Crypto — delivered as the Storage file manager + log export, Diagnostics system/tasks monitor, new `Crypto` app (SHA-256/SHA-512/MD5 legacy/Base64/HEX/ASCII/random bytes) and Settings info + factory reset with pure `storage_files_core`, `sysmon_view`, `crypto_core`/`crypto_views` (AKN-0018, ADR-0067) |
| 12 | Hardware Lab & Diagnostics: UART console, I2C scan, GPIO/PWM/frequency measurement, self-test — delivered as the GPIO/I2C/SPI/UART, Self-Test, Diagnostics and Modules apps (AKN-0019, ADR-0055) |

## Feature guide

Full per-feature user flows (step-by-step launcher paths), limits and unsupported
capabilities are in **[docs/V1_USER_GUIDE.md](docs/V1_USER_GUIDE.md)**. In-app, each setup/run
screen repeats its scope line (for example `WPA3/802.11w PMF blocks deauth`,
`frame-level spam — not continuous RF jamming`, `single radio: STA only`, `No card emulation
(MFRC522)`, `Nested/hardnested: PC only`, `Own devices only`, `IR HW optional`,
`Flying Fish not IR RX`, `verify: not verified (inspection)`).

| Feature | Where | Key flow (details in the user guide) | Honestly unsupported in V1 |
| --- | --- | --- | --- |
| 1 Wi-Fi Survey | WiFi → WiFi: Survey | Passive scan → APs/detail, History, BLE Devices, Save to card | Active probing, 5 GHz, PMF bypass (WPS PIN test is the separate `WiFi: WPS PIN` app) |
| 2 Deauth/Dissoc | WiFi → WiFi: Deauth | Select target/client/broadcast → configure → confirm (PMF warning) → run/stop | PMF/WPA3 deauth, 5 GHz, jamming |
| 3 Beacon/Probe | WiFi → WiFi: Beacon/Probe | Choose mode/channel/rate/duration (V1.1 variants: RSN look/hidden/UTF8/probe mix) → confirm → run/stop | Continuous RF jamming, SDR, 5 GHz, real crypto in variant frames |
| 4 Evil Twin | WiFi → WiFi: Evil Twin | SSID/channel/security/template → confirm → phone portal POST → `captures/portal_NNNN.txt` | HTTPS interception, transparent capture, simultaneous AP + deauth/monitor |
| 5 PMKID/Handshake | WiFi → WiFi: PMKID/Handshake | Survey → target/mode → confirm → capture → `.22000` + `.pcap` → PC `hashcat -m 22000` | On-device cracking, WPA3/SAE, concurrent AP |
| 6 BLE Scanner/Spam | Bluetooth → BLE: Scanner/Spam | Passive scan/detail → spam setup/confirm → run/stop (scan resumes); V1.1: detail → RIGHT conn flood (owned target) → confirm → run/stop | BLE sniffing, multi/non-owned conn flood targets, scan + TX/connect together |
| 7 BLE GATT Explorer | Bluetooth → BLE: Scanner/Spam → device → OK | Confirm connect (`owned/target device only`) → services/chars → confirmed read → BACK disconnect | Writes, pairing, notify subscribe, sniffing |
| 8 NFC/RFID | NFC/RFID → NFC | Hold tag → identify → Type 2 NDEF write/dump or MIFARE dictionary/read/write/dump | Card emulation, UID spoofing, on-device nested/hardnested (PC only), LF/DESFire |
| 9 IR Learn/Replay | Infrared → IR | Learn/capture → detail → Save `.ir` → Send (Own devices only, gate) / Stop TX; Browse/rename/delete | Unknown-protocol inference, Flying Fish as IR RX, background TX |
| 10 Network Toolkit | Network → Net: Toolkit | Confirm STA SSID → ping/ARP/port/DNS/HTTP/TLS/subnet → Save → Disconnect | Concurrent Wi-Fi attack/AP, ARP/DNS/DHCP attacks, TLS trust changes, web exploits, 5 GHz |
| V1.1 ARP Spoof | Network → Net: ARP Spoof | Lab warning → channel → victim/gateway/attacker fields → mode/interval/duration → confirm → poison (forward optional) → BACK stop → restore | Stealth, autorun, IPv6 NDP, return-path forwarding, automatic target discovery beyond ARP scan |
| V1.1 DNS/DHCP | Network → Net: DNS/DHCP | Tool menu → DNS Spoof (warning → channel → targets → rules → duration → confirm → run → BACK stop/restore) or DHCP Starve (warning → channel → rate → duration → confirm → run → BACK stop) | Stealth, autorun, IPv6 NDP, rogue DHCP server, DNSSEC bypass, return-path forwarding |
| 11 System/Files/Crypto | System → Storage/Diagnostics/Settings; Tools → Crypto | File manager/export log, USB export, 1 s monitor, hashes/encodings/RNG, settings + double-confirmed factory reset | SD card (no card owned), file encryption/compression/cloud, battery |
| 12 Lab & Diagnostics | Tools → GPIO/I2C/SPI/UART; System → Self-Test/Diagnostics/Modules | Offered pins only, CP2102 3.3 V UART, I2C scan, bounded SPI probe, self-test report | Module bus/ID EEPROMs, 5 V TTL, CC1101, oscilloscope features |

**Physical verification:** follow **[docs/HIL_CHECKLIST.md](docs/HIL_CHECKLIST.md)** in order
(flash erase + `write_flash @flash_args`, first boot, buttons/display/buzzer/LED, Wi-Fi
survey/deauth/beacon/evil twin/PMKID, BLE scanner/spam/GATT/connection flood, beacon variants,
RC522, IR, Net Toolkit, storage/USB
export, system/crypto/settings/factory reset, CP2102 lab). HIL has **not** been run; SD card is
recorded `BLOCKED` (no card) and there is **no battery** in V1.

## V2 — second radio with existing hardware (in progress)

V2 uses **only owned parts** ([docs/V2_PLAN.md](docs/V2_PLAN.md)): two **ESP32-C3 Super Mini**
boards become ESP-NOW helper nodes — a second 2.4 GHz Wi-Fi radio that scans, sends bounded
deauth or beacon floods on request while the ESP32-S3 keeps its own role. HW-131 is power only
and the CP2102 is the 3.3 V TTL flash/log adapter ([HARDWARE.md](HARDWARE.md) §4.1).

- **AKN-0029 (done, HIL not run):** pure protocol `components/akn_node_proto`
  ([docs/node-protocol.md](docs/node-protocol.md)), separate ESP32-C3 firmware `node/`
  (unassociated `WIFI_MODE_STA`, never connects, no TX at boot; PING/PONG, STATUS,
  SCAN_REQ, bounded DEAUTH_REQ, BEACON_START/STOP), `scripts/build_node.sh`,
  `scripts/check_node_policy.py` (+ unit tests, check.sh 31 checks), ADR-0076, HIL-39 written.
- **AKN-0030 (done, HIL not run):** `components/akn_node_link` (pure node table/discovery/
  request-retry/scan chunk/deauth/beacon state machines + the only `esp_now_*` port:
  unassociated `WIFI_MODE_STA`, broadcast/unicast peers <=20, RX queue, symmetric close,
  nothing at boot; radio policy allowlist + `WIFI_MODE_STA` pin), **Node: Link** app
  (`apps/app_node`: discovery, Ping, Status, Scan APs, Deauth, Beacon spam, auto-stop notice,
  fire-and-forget exit message), host/UI/narrow tests, radio-emulator fake seam +
  `test/emu/radio/v2-node-link.toml`, ADR-0077. Host 189/189 (current tree), check.sh 31/31, prod/kit/
  emu-radio builds green, emulator scenario PASS; HIL-39 not run.
- **AKN-0034 (done, HIL-38 not run; emulator PASS):** `apps/app_wps` (`WiFi: WPS PIN`, WiFi
  category 6th row; 34 apps total): approved owned-AP warning → survey WPS target or manual
  BSSID/channel → split-PIN (10,000+1,000, masked `first half found`) or checksum-validated
  single PIN → `Start WPS PIN?` confirmation naming target/bounds → running screen (stage
  auth/assoc/EAP/M1–M8, attempts, split progress, failures/lockouts/backoff countdown,
  `BACK stops now`) → DONE (PIN/SSID/PSK only here)/LOCKED/NACK/TIMEOUT/EXHAUSTED/STOPPED →
  separate-confirmed plain-text `captures/wps_result_NNNN.txt` (`akn-wps-result 1`) with
  read-back; `WPS port unavailable` alert; no PIN/PSK/SSID/BSSID in logs. Port API additions
  (`start_single`, live stage/progress/retry fields) + WPS symbol rename to avoid ESP-IDF
  collisions; radio image ninth substitution `akn_wifi_attack` (fake `wps_air_port.c` driven
  by `emu_wps_scene`); `test/emu/radio/v2-wps-pin.toml` PASS; host `test_ui_wps` +
  `test_ui_narrow_wps`; ADR-0082. Host 189/189, check.sh 31/31, prod/kit/emu-radio builds
  clean. HIL-38 not run.
- **AKN-0032 (done, HIL not run; emulator PASS):** protocol v2 types 17..20 (`PMKID_START`
  channel 1-14 / duration 5-60 s passive; `PMKID_RESULT` ordered fragments: idx/total/
  total_len <=1400/kind pmkid|hs/SSID/BSSID/line bytes, <=16 chunks; `PMKID_STOP`;
  `PMKID_DONE` rx/eapol/pmkid/hs/tx/rx errors + stop reason), node promiscuous RX in
  `node_radio.c` (MGMT+DATA+CTRL filter, bounded queue, symmetric close) and passive
  `node_pmkid.c` using the pure `eapol_core`/`wpa22000` cores (no 802.11 TX; <=16 findings;
  WPA3/protected skipped; busy with every other command), policy pinning EAPOL/promiscuous
  calls and forbidding node TX, link ordered fragment assembly/stop/auto-stop/timeout,
  Node: Link "PMKID capture" setup/confirm/running/result/Save `.22000`
  (`node_pmkid_save.c`, atomic write + read-back), host/UI/narrow tests (node_proto 15,
  node_link 12, ui_node 11, narrow 3, policy 25), emulator fake replies +
  `test/emu/radio/v2-node-pmkid.toml` (PASS), ADR-0079. HIL-39 not run.
- **AKN-0031 (done, HIL not run):** protocol **version 2** (backward compatible: Wi-Fi types
  1..12 stay v1; BLE types 13..16 `BLE_SCAN_REQ`/`BLE_SCAN_RESULT`/`BLE_ADV_START`/`BLE_ADV_STOP`
  carry version 2; decoder accepts 1..2 and rejects a v1 frame with a BLE type),
  `node_ble.c` (the only NimBLE caller; lazy init, passive observer scan 1-5 s, non-connectable
  broadcaster adv spam reusing the pure `adv_build`/`ble_spam_ctrl`, 100-1000 ms, <=60 s
  auto-stop; central/peripheral off), single-radio rule: Wi-Fi commands and BLE commands never
  run together and the conflicting request gets `ERROR(BUSY)`, policy check (NimBLE calls only
  in `node_ble.c`, no connect/GATT, sdkconfig pinned) + tests, link core BLE scan chunk
  assembly (<=24 devices, 6 s window) and adv start/stop/auto-stop/busy, **Node: Link** app
  "BLE scan" (list/detail) and "BLE adv spam" (setup/confirm/running/Stop) with no identifiers
  in logs, host/UI/narrow tests, radio-emulator fake seam + `test/emu/radio/v2-node-link-ble.toml`,
  ADR-0078. HIL-39 not run.

Build/flash the node: `scripts/build_node.sh --docker` → `node/build/akn-node.bin` and
`node/build/flash_args`; flash with `esptool.py --chip esp32c3 -p <port> -b 460800 write_flash
@node/build/flash_args`. The node boots on control channel 1 with node id 1 and does nothing
until it receives a valid command.

**Honest limits:** the S3 has one Wi-Fi radio - while the Node app is open the Node link
owns it (no survey/attack/STA port concurrently); leaving the app releases it, and the C3
keeps running any already-started command to its own bound (deauth duration, beacon 60 s
auto-stop). ESP-NOW shares the node's 2.4 GHz Wi-Fi radio/channel (the node saves its
control channel, switches to the operation channel and restores it afterwards, so the S3 cannot
talk to it on another channel mid-operation); ESP-NOW here is **plain/unencrypted with no
session** — lab network and owned devices only (*"ESP-NOW şifresizdir; lab ağı, yabancı
cihazla çalıştırma"*); PMF (802.11w) blocks deauth and is not bypassed; deauth ≤ 3 s, beacon
auto-stop ≤ 60 s; scan ≤ 32 APs, ≤ 6 per chunk; BLE second radio shares the C3's single 2.4
GHz radio with Wi-Fi (Wi-Fi and BLE commands never run at the same time — the conflicting
request gets `ERROR(BUSY)`); BLE scan is passive only (<=24 devices, 1-5 s), BLE adv is
non-connectable/non-discoverable, 100-1000 ms, <=60 s auto-stop; passive PMKID capture is
<=60 s / <=16 findings, passive only (no deauth/trigger from node; WPA2 traffic needed;
cracking is a PC task `hashcat -m 22000`); there are only two C3 boards,
no SD card, no battery; purchases (PN532/PN7160, CC1101, microSD, battery, SDR) are out of V2
scope.

## Documents

| Document | Purpose |
| --- | --- |
| [Baslangıc.md](Baslangıc.md) | Project directive, V1 scope and physical inventory (authoritative) |
| [PROJECT.md](PROJECT.md) / [HARDWARE.md](HARDWARE.md) | Product definition, V1–V4 model, scope, users, constraints; inventory, kit pin map, later parts, absent hardware |
| [TASKS.md](TASKS.md) | AKN-0001… backlog, dependencies, acceptance criteria |
| [docs/V1_PLAN.md](docs/V1_PLAN.md) | V1 architecture, 12 feature plans, user flows, limits, tests, risks |
| [docs/V2_PLAN.md](docs/V2_PLAN.md) | V2 plan with existing hardware only: what the C3 ESP-NOW helper nodes make possible, purchase-required list, phases, risks, honest limits |
| [docs/node-protocol.md](docs/node-protocol.md) | ESP-NOW helper-node wire protocol v1/v2: frame, messages (Wi-Fi + BLE), limits, channel/single-radio model, security note (AKN-0029/0031, ADR-0076/0078) |
| [docs/V1_USER_GUIDE.md](docs/V1_USER_GUIDE.md) | Operator flows (menu paths), limits and unsupported capabilities for all 12 V1 features |
| [docs/HIL_CHECKLIST.md](docs/HIL_CHECKLIST.md) | Current physical HIL checklist for the real breadboard kit (not yet run; status boxes blank) |
| [ROADMAP.md](ROADMAP.md) | V1 → V1.1 → V2 → V3 → V4 roadmap and HIL gates |
| [HANDOFF.md](HANDOFF.md) | Implementation handoff, read order, sequence, checklists |
| [AGENTS.md](AGENTS.md) / [ARCHITECTURE.md](ARCHITECTURE.md) / [DECISIONS.md](DECISIONS.md) | Agent agreement; firmware layering and APIs; ADRs |
| [TESTING.md](TESTING.md) / [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) | Test strategy and build/simulation guide |
| [docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md) | Authorised-use policy, boundaries, unsupported capabilities |
| [docs/ble-format.md](docs/ble-format.md) | BLE advertising payload layouts (iBeacon, Eddystone), scanner parsed fields, spam modes/TX policy limits, GATT explorer UUID/property/state formats and connection flood limits/port seam (AKN-0010/0011/0012/0024, ADR-0053/0061/0062/0073) |
| [docs/wifi-format.md](docs/wifi-format.md) | Wi-Fi survey log format and beacon/probe variant IE layouts (hidden/32-byte/UTF-8 SSID, RSN-IE look, mixed probe) (AKN-0024, ADR-0073) |
| [docs/webui.md](docs/webui.md) | Web UI (AKN-0037/0038, ADR-0085/0086): pure HTTP/1.1 core + bounded server loop + WPA2-PSK softAP/lwIP port, route table (dashboard, saved-survey card, `/files`, whitelisted `/file`, `/api/status`, `/app.js`, logout), auth/CSRF/lockout, file security/256 KB cap, live refresh/CSP, single-radio rule, emulator note and ecosystem note |
| [docs/cli.md](docs/cli.md) | Serial CLI (AKN-0039, ADR-0087): USB-Serial/JTAG read-only line CLI, command table and output examples, whitelist/4096-byte `cat` cap, connection notes (USB-C port, UART0 logs), security/policy/architecture, emulator and ecosystem notes |
| [docs/wps-format.md](docs/wps-format.md) | WPS/WSC format: vendor IE/TLV attributes (with verify notes), M1–M8 classification, PIN checksum, split-PIN space and lockout/backoff policy (AKN-0027, ADR-0075); on-air engine (SHA-256/HMAC/AES, group-5 DH, 802.11/EAPOL-WSC frames, bounded state machine) + ESP-IDF port (AKN-0028, ADR-0081); `WiFi: WPS PIN` UI flow, result record `akn-wps-result 1` and fake-port emulator seam (AKN-0034, ADR-0082; HIL-38 not run) |

## Safety and scope

AKN ONE is for hardware and networks the operator owns, lab environments, CTF systems and
targets with explicit permission. Every attack is UI-initiated, names its target, has a
duration limit and can be stopped. See [docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md).
