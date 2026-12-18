# AKN ONE — V1 HIL Checklist (real breadboard kit)

> **HIL HAS NOT BEEN RUN.** This checklist is a hand-off for the owner's physical kit. Every
> result box below is intentionally blank: no physical check is claimed by host tests, builds,
> emulator scenarios or documentation review. Fill in each row (`Pass` / `Fail` / `Blocked`)
> and the Notes column on the real breadboard, with the exact date, firmware commit and board
> revision. Mark a feature `HIL_VERIFIED` only after its rows pass; a failed or blocked row is
> recorded honestly, never skipped or pre-ticked.

Companion documents: [V1_USER_GUIDE.md](V1_USER_GUIDE.md) (menu paths, limits, unsupported
features), [HARDWARE.md](../HARDWARE.md) (pin map and wiring), [SECURITY_SCOPE.md](SECURITY_SCOPE.md)
(authorised use), [DEVELOPMENT.md](DEVELOPMENT.md) §3.3/§4 (build and flash), and
[VALIDATION.md](VALIDATION.md) §3.17 (evidence matrix). Formats: [wifi-format.md](wifi-format.md),
[nfc-format.md](nfc-format.md), [ir-format.md](ir-format.md), [net-format.md](net-format.md).

**Authorisation:** every radio, network, tag, phone and endpoint used below must be owned by
the operator or explicitly authorised for testing. Use only your own AP/hotspot, own phone,
own BLE peripheral, own cards and own lab subnet. Do not run transmit tests outdoors or
against third-party devices.

---

## 0. Hardware inventory, wiring and preconditions

### 0.1 Owner inventory used for V1 (single source: [HARDWARE.md](../HARDWARE.md) §1)

| Item | Qty | Role / note |
| --- | --- | --- |
| ESP32-S3-DevKitC-1 N16R8 | 1 | 16 MB flash, 8 MB PSRAM; main board on breadboard |
| GMT130 1.3" 240×240 ST7789 SPI TFT | 1 | SPI3, no CS (tied low), SPI mode 3 |
| 6 keys (UP/DOWN/LEFT/RIGHT/OK/BACK) | 6 | Active-low to GND, internal pull-ups |
| Passive buzzer | 1 | GPIO 17 via LEDC |
| Heartbeat LED | 1 | GPIO 18, 1 Hz blink |
| MFRC522 / RC522 set | 1 | SPI2; 13.56 MHz ISO14443A reader |
| RFID test cards / keyfobs | — | Card types must be verified during HIL (record type/UID) |
| IR receiver module (38 kHz demodulating) | 1 | **IR_RX GPIO 48**; record exact model/silkscreen in Notes — record the real part now: `________` |
| IR LED / transmitter + BC337-40 driver | 1 | **IR_TX GPIO 47** through BC337-40 and current-limiting resistor |
| ESP32-C3 Super Mini | 2 | Auxiliary boards; not required for V1 acceptance |
| HW-131 USB power board | 1 | USB power distribution only (not storage, not a battery) |
| CP2102 USB-UART | 1 | Lab UART adapter, **3.3 V TTL only** (LAB_UART 38/39) |
| Digital multimeter, LM2596, passives, breadboard/jumpers | — | Bench measurement/power/spares |
| **microSD card** | **NONE** | **Blocked: no card owned.** HW-203 module may exist, but V1 uses internal FAT storage; SD card is not required in V1 |
| **Battery / charger / fuel gauge** | **NONE** | **No battery in V1**; the device is USB powered and battery is not required in V1 |
| **CC1101** | **NONE** | Sub-GHz dormant; not a V1 feature |
| **PN532** | **NONE** | No PN532; the RC522 is the V1 NFC reader, and it cannot emulate cards |

**Explicitly not owned / not required:** microSD card, battery/charger/fuel gauge, CC1101,
PN532/PN7160, nRF24/SDR, USB OTG adapter/USB flash, logic analyser/oscilloscope, module-bus
connector/ID EEPROMs, 2.8" ILI9341. None may gate V1 acceptance. **SD card item is recorded
`BLOCKED` (no card) and does not block V1; battery is N/A in V1.**

### 0.2 Wiring and pin map (only source: `board_devkitc1_kit.c`, kit build `--kit`)

| Signal | GPIO | Wiring note |
| --- | --- | --- |
| SPI2 SCLK / MOSI / MISO | 12 / 11 / 13 | Shared SPI2 bus for RC522 and HW-203 SD module |
| RC522 CS (SDA/SS) | 40 | `NFC_CS`; **3.3 V only** |
| RC522 RST | 41 | `NFC_RST`; active-low, held high to run |
| SD module CS | 8 | HW-203 on SPI2; no card fitted (blocked) |
| TFT SPI3 SCLK / MOSI | 10 / 3 | Own SPI3 bus, no MISO |
| TFT CS / DC / RST / BL | -1 / 9 / 14 / 21 | CS tied low on GMT130; backlight PWM |
| Keys UP/DOWN/LEFT/RIGHT/OK/BACK | 4 / 5 / 6 / 7 / 15 / 16 | Switch to GND, active-low, internal pull-ups |
| BUZZER | 17 | Passive piezo via LEDC |
| LED_STATUS | 18 | Heartbeat LED, 1 Hz |
| IR_TX | 47 | RMT TX → BC337-40 base resistor → IR LED |
| IR_RX | 48 | RMT RX ← 38 kHz demodulating receiver output (3.3 V compatible) |
| LAB_UART_TX / RX | 38 / 39 | UART1 lab console; **3.3 V TTL only**, CP2102 TX↔RX cross-connect, 330 Ω series recommended |
| I2C SDA / SCL | 1 / 2 | Empty on the kit (no module EEPROMs); reserved for lab |
| Native USB D−/D+ | 19 / 20 | USB MSC export to PC and USB-Serial/JTAG console |
| UART0 console | 43 / 44 | Boot/console logs |

**Wiring rules:** 3.3 V logic only; GPIOs are not 5 V tolerant. Power off before changing
wires. Verify module silkscreen and supply polarity with a multimeter before powering. The
DevKitC-1 onboard RGB LED sits on GPIO 48 (v1.0) or 38 (v1.1), which collides cosmetically
with IR_RX/LAB_UART_TX — check the board revision and record it. Flying Fish obstacle sensors
are **not** IR remote receivers and must never be wired/used as IR_RX. The IR receiver model
must be recorded above (38 kHz demodulating remote receiver, active-low output); a bare
photodiode or obstacle sensor is not a substitute.

### 0.3 Tools and preconditions

- Host machine with the repository and Docker (`scripts/build.sh --docker --kit`) or local
  ESP-IDF v6.1. Host tests green before flashing: `scripts/test_host.sh` (177/177) and
  `scripts/check.sh` (30/30) — HIL does not replace them.
- Local esptool in a virtual environment (Docker cannot reach USB on macOS):
  ```bash
  python3 -m venv .venv-esptool
  .venv-esptool/bin/pip install esptool
  source .venv-esptool/bin/activate
  ```
- USB-C **data** cable to the ESP32-S3-DevKitC-1 USB port; find serial port
  (`/dev/cu.usbmodem*` or `/dev/cu.usbserial-*` on macOS, `/dev/ttyACM*`/`/dev/ttyUSB*` on
  Linux). Use the **native USB port** for Storage USB export; CP2102 is for the lab UART.
- A serial terminal at 115200 8N1 on UART0 for the boot/console log.
- Authorised test fixtures: own AP/hotspot and client, own phone with Wi-Fi/BLE, own BLE
  peripheral if available, own Type 2 (NTAG/Ultralight) and MIFARE Classic cards plus one
  unsupported/unknown card, own IR remote and own IR receiver device, own lab subnet and
  HTTP/HTTPS endpoint, PC with `hashcat`, `tcpdump`/Wireshark and a file manager.
- Record firmware version/commit and kit board revision (`About` app and serial banner).

---

## 1. Flash and first boot

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-01 | Build the kit image: `scripts/build.sh --docker --kit`; confirm `build/kit/flash_args` lists bootloader/partition table/ota_data/app at 0x0/0x8000/0x10000/0x20000. | Build completes with zero warnings and `build/kit/` contains `flash_args`, `bootloader/bootloader.bin`, `partition_table/partition-table.bin`, `ota_data_initial.bin`, `akn-one.bin`. | [ ] Pass [ ] Fail [ ] Blocked | Commit/date: |
| HIL-02 | From `build/kit` with esptool venv active: `python3 -m esptool --chip esp32s3 -p PORT erase_flash`. | `Chip is ESP32-S3`, flash size 16 MB detected, erase completes; no errors. | [ ] Pass [ ] Fail [ ] Blocked | PORT/board rev: |
| HIL-03 | Flash: `cd build/kit && python3 -m esptool --chip esp32s3 -p PORT -b 460800 write_flash @flash_args`. | Bootloader, partition table, OTA data and app write and verify (`Hash of data verified`); board resets. | [ ] Pass [ ] Fail [ ] Blocked | |
| HIL-04 | Open serial console 115200 8N1; observe first boot after erase. | Banner `boot: akn-one <version> idf=v6.1 ...`, chip `esp32s3`, board name `devkitc1-kit` (kit build), display init, storage mounts `flash-fat` (internal FAT; no SD card required), no panic/watchdog reset; UI launcher appears as the two-level list: top-level `AKN ONE` with category rows in order WiFi → Bluetooth → NFC/RFID → Infrared → Network → System → Tools → Developer (Developer last), each showing its available-app count (e.g. `WiFi (6)`), with empty categories hidden. OK opens the category's app list (title = category name), BACK returns with the category selected and app exit returns with the app selected. | [ ] Pass [ ] Fail [ ] Blocked | Paste banner lines / note boot time |

---

## 2. Core UI: buttons, display, buzzer, LED

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-05 | Launcher → **Developer** → **Input Test**; press each of UP, DOWN, LEFT, RIGHT, OK, BACK and hold/release; also navigate both launcher levels with UP/DOWN and OK/BACK (category labels/counts, category title, BACK keeps category selection, app exit keeps app selection). | Every key reports the correct key name/action on screen with no ghost presses or stuck state; debounce is stable; two-level navigation and selection memory behave as documented. | [ ] Pass [ ] Fail [ ] Blocked | Note any weak switch/bounce |
| HIL-06 | Launcher → **Developer** → **Display Test**; observe colour bars, gradient, grid, font samples and live FPS; also check orientation/colours on the launcher and a dialog. | GMT130 240×240 ST7789 shows correct orientation (no mirror/offset), RGB colours (no BGR swap), readable fonts, smooth bars; no tearing/garbage; FPS counter updates. Record any colour/gap defaults needing adjustment. | [ ] Pass [ ] Fail [ ] Blocked | Panel/board rev; colour order result |
| HIL-07 | Launcher → **Developer** → **Buzzer Test**; trigger fixed tones and the short melody. Set Settings → Volume to minimum/maximum and repeat a tone. Observe the heartbeat LED on GPIO 18. | Buzzer is audible at the set volume levels (passive piezo on GPIO 17, tones distinct, no continuous buzz); LED blinks at ~1 Hz steadily. | [ ] Pass [ ] Fail [ ] Blocked | Buzzer model/volume notes |

---

## 3. Wi-Fi survey and attack flows (own AP/hotspot only)

First configure the operator's own WPA2 AP/hotspot (record SSID/channel) and a client
(phone/laptop). Keep the test AP isolated from third-party networks.

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-08 | Launcher → **WiFi** → **WiFi: Survey** (the WiFi category lists Deauth, Beacon/Probe, Evil Twin, PMKID/Handshake, WiFi: Survey, WPS: PIN in that order; leaving the app returns to the list with WiFi: Survey selected); let the survey run over all channels; open **APs** → an AP and inspect AP detail; open **History**; open **Devices**; use **Save to card** → confirm. | Own AP and nearby APs appear with SSID/BSSID/channel/RSSI/PHY/first-last seen; detail shows cipher/AKM/PMF/WPS observations accurately (open/WEP/PMF absent/WPS enabled only as observations); History shows channel/RSSI bars; BLE devices list parses advertisements; survey save writes to `logs/` and reads back; console logs contain no SSID/BSSID/MAC identifiers. | [ ] Pass [ ] Fail [ ] Blocked | Own AP SSID/ch; saved file name |
| HIL-09 | From the same survey, Launcher → **WiFi** → **WiFi: Deauth**; select the owned AP (+ own client if present); set Mode Deauth, reason, interval, duration (e.g. 10 s); **Start attack** and confirm the dialog naming target/params/PMF warning; observe the owned client disconnect/reconnect; press **BACK** to stop early; repeat a second short run to timeout; then test a channel-broadcast entry. If there is no effect, check whether the AP is WPA3/PMF (PMF clients ignore deauth) and choose the unicast client target (AP + client) instead of broadcast. | Client on the owned AP is deauthenticated while running and reconnects after stop; counters and `TX ok/err` increment, elapsed/remaining update; BACK stops immediately and radio releases (no frames after stop); duration timeout stops automatically; summary shows sent/elapsed/reason; PMF warning and unicast hint visible; a WPA3/PMF AP is not deauthed and the warning explains why; a TX failure shows the reason on screen. | [ ] Pass [ ] Fail [ ] Blocked | Client/AP model, PMF state, target unicast vs broadcast, observed disconnect |
| HIL-10 | Launcher → **WiFi** → **WiFi: Beacon/Probe**; choose Beacon fixed (or random), a single channel (own channel), bounded rate/duration; confirm and start; observe with a second device (phone Wi-Fi scan / monitor adapter) that the SSIDs appear; stop with BACK; repeat with Probe wildcard/list briefly. | Visible beacon SSIDs appear on the second device only on the chosen channel, with expected count/rate; `frame-level spam — not continuous RF jamming` label always visible; channel/hop and sent/elapsed/remaining counters update; stop is immediate and frames cease entirely; no crash or watchdog. | [ ] Pass [ ] Fail [ ] Blocked | Observer device; observed SSIDs |
| HIL-11 | Launcher → **WiFi** → **WiFi: Evil Twin**; choose SSID (own test SSID), channel, open or WPA2 with an 8–63 char test password, template `Wi-Fi login`; confirm (check single-radio/storage warnings); connect own phone to the rogue AP; let the portal page load (DNS redirect to 192.168.4.1), submit the form; observe screen clients/captures; stop with BACK. | Phone associates with the rogue AP; captive portal page loads from 192.168.4.1 via DNS redirect; form submission increments captures, writes `captures/portal_NNNN.txt` on internal storage with timestamp, client address and field names/values, and displays save status/errors; malformed/oversized submissions do not crash; BACK tears down AP/HTTP/DNS and stops (phone disconnects; no portal response afterward); stop summary shown. | [ ] Pass [ ] Fail [ ] Blocked | Phone model; capture file name/content check |
| HIL-12 | Run the survey, then Launcher → **WiFi** → **WiFi: PMKID/Handshake**; select the owned WPA2 AP; try **Passive** (trigger association/handshake by reconnecting the own client) and/or **Trigger** (short 0.5–3 s); confirm; wait for capture; verify screen shows type/path and files in `captures/`. Export via **Storage → USB export** to PC; verify `hashcat -m 22000 <file>.22000 --show`/test parse and inspect `.pcap` with `tcpdump -r <file>.pcap -nn` or Wireshark (`LINKTYPE_IEEE802_11`, EAPOL frames present). Stop early with BACK and verify immediate stop. | Passive captures PMKID or M1–M4 handshake from the owned WPA2 AP (correct SSID/BSSID4/`pmkid` vs `hs` in the filename); trigger sends a bounded short deauth with PMF warning and stops immediately; `.22000` is accepted by hashcat mode 22000 and `.pcap` opens in tcpdump/Wireshark with matching EAPOL frames; files are read back/validated by the device; no AP mode runs concurrently; WPA3/SAE or protected frames are skipped safely. | [ ] Pass [ ] Fail [ ] Blocked | Record: hashcat version/command output; pcap frame count; capture filenames |

---

## 4. BLE scanner, spam and GATT explorer (owned devices)

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-13 | Launcher → **Bluetooth** → **BLE: Scanner/Spam**; let passive scan list the own phone/beacon/BLE peripheral; OK a device and inspect flags/UUID/manufacturer/service data/iBeacon/Eddystone fields; return and open the bottom **Advertising spam** row; select a mode (e.g. `ADV FLOOD` or `IBEACON`), bounded interval/duration/burst; confirm (check `TX while scanning is not possible`); observe with the own phone's BLE scanner; press BACK to stop early. | Scan lists devices with address/type/name/RSSI/seen counts and parsed advertisement fields without crashing when none are present; spam confirmation names mode/rate/burst/duration; advertising is observed by the phone only after confirmation (scan stops before TX); counters update; BACK stops TX immediately and passive scan resumes; no BLE sniffing is offered. | [ ] Pass [ ] Fail [ ] Blocked | Observer phone/app; observed advert |
| HIL-14 | From the BLE scanner, select an owned BLE GATT peripheral; OK → detail → `OK: GATT explore`; confirm `connect to <addr>` (`owned/target device only`); wait for services; OK characteristics; OK a characteristic with READ and confirm the read; read result shown/logged; BACK back to services; BACK to disconnect; confirm scanner resumes. | Connected only to the confirmed device; scan stops during connection; services and characteristics list UUIDs/decoded properties; one explicit read returns a value on screen/log when READ is present, and a non-readable characteristic refuses; connect/discovery timeouts show clear errors; BACK disconnects cleanly and scanner resumes; no writes/pairing/notify offered; device identifiers absent from console logs. | [ ] Pass [ ] Fail [ ] Blocked | Peripheral model/service UUIDs |
| HIL-36 | **Owned device only** (use your own BLE peripheral/phone that permits repeated connections; never third-party devices). Launcher → **Bluetooth** → **BLE: Scanner/Spam**; wait for the owned peripheral to appear, OK it → detail → `RIGHT: conn flood`; keep defaults or set interval 1000 ms, timeout 2000 ms, duration 10 s, max attempts 10 (check footer `owned device only` / `scan stops during flood`); OK Start and confirm the dialog naming the target address/type and bounds; observe the owned peripheral and the running screen (`attempts`/`connected`/`errors`, elapsed/remaining, `scan off: conn owns radio`); press **BACK** mid-run to stop; then run a short 2-attempt session to `done`; leave the app via long-BACK/exit during a run. | Attempts reach only the confirmed owned address; passive scan is stopped while the flood owns the radio and resumes after stop/done/exit; each attempt connects then terminates immediately; counters advance honestly (`connected`/`errors` match the seen results) and stop reason is shown; BACK stops at once and cancels any in-flight attempt (no further connection requests observed), long-BACK/app exit also cancels cleanly; controller/start-rate limits hold (rapid restarts refused until cooldown); console logs contain counts/state only — no device address. | [ ] Pass [ ] Fail [ ] Blocked | Owned peripheral model; observed attempts; stop reason |
| HIL-37 | Launcher → **WiFi** → **WiFi: Beacon/Probe**; select `Beacon RSN look` on your own channel with a bounded rate/duration; check the confirm dialog shows `RSN IE look only` / `open/no encryption`; start and observe on your own phone's Wi-Fi scan (look for `AKN-RSN` and how it is presented — an RSN IE without real security); stop with BACK. Repeat briefly with `Beacon hidden` (empty SSID), `Beacon UTF8` (`AKN-TEST-Ü` / `AKN-📡`) and `Probe mix` (SSID list + wildcard). | Phone shows the SSID/variant only on the chosen channel; the RSN-look beacon is visibly labelled as an IE-only look (no association/PSK claim, phone may prompt/fail to join — expected); hidden SSID appears as a hidden/blank entry; UTF-8 SSIDs render as expected bytes (phone-dependent); probe list/wildcard requests are observable in a monitor capture with the mixed SSID list + supported/extended-rates IEs and wildcard every `count+1` frames; stop is immediate, same rate/duration/hop limits as HIL-10, no crash/watchdog. | [ ] Pass [ ] Fail [ ] Blocked | Phone model; observed SSIDs; monitor capture of probe mix |
| HIL-38 | **WPS PIN app (`WiFi: WPS PIN`, AKN-0034 over AKN-0028 engine/port) — owned AP only.** Configure your **own** AP/router with WPS PIN enabled (and WPS PIN as the only WPS method; record model, firmware, WPS PIN and PSK). Keep it isolated from third-party networks. Launcher → **WiFi** → **WPS: PIN** (last row); read the warning (`authorised lab only`, `3 wrong PINs can lock WPS`, `PIN/PSK are not logged`) and continue; choose the owned AP in the survey target list (or manual BSSID/channel). First run **Single PIN** with the wrong-but-checksum-valid test PIN (e.g. `12345670`) to confirm the NACK result and observe the AP's 3-error/lockout warning; watch failures `f/3`, lockout count and `retry after X s` countdown (policy: 3 failures → 30 s × lockout, 60 s, 90 s, max 3 lockouts / AP lockout latch). Then run **Split PIN scan** against the owned AP (10,000 + 1,000 candidates) and let it find the AP's real PIN (or stop early with BACK); confirm the running screen shows auth/assoc/EAP/M1–M8 stage, attempts, `first n/10000`/`second m/1000`, `first half found` on entering phase 2 and `PIN ********`; verify `BACK stops now` stops at once and releases the radio. On **DONE** check PIN/SSID/PSK and that `OK: Save` opens the `Save WPS result?` dialog warning that `captures/wps_result_NNNN.txt` contains PIN/SSID/PSK in plain text; confirm, export via Storage → USB export and verify the record and the PSK against the owned AP. Capture the console log and confirm it contains no PIN, PSK, SSID or BSSID. Record attempt timings (≤5 s/attempt) and the AP's own lockout pattern. Delete the result file from storage after the test. Also test `WPS port unavailable` if the radio fails to open (optional). | Owned AP model + WPS PIN against which the AP lockout pattern/timing was observed: warning/lockout observation recorded; NACK result shows `NACK: router rejected PIN` + retry countdown; split scan reaches `first half found` and shows honest progress; stop is immediate and radio released; DONE shows PIN/SSID/PSK matching the AP's configured PSK; save dialog warns plain text and file reads back on PC; console log capture contains no PIN/PSK/SSID/BSSID/key material. AKN-0027 is pure host-only and needs no HIL row. | [ ] Pass [ ] Fail [ ] Blocked | Owned AP model/firmware + WPS PIN/PSK + observed AP lockout timing; result file name; console log capture check; AKN-0034 build |

---

## 5. NFC/RFID (MFRC522/RC522, 3.3 V, SPI2 CS 40/RST 41)

Use own cards. Record each card's silkscreen/type and UID. The RC522 cannot emulate a card;
unknown/unsupported tags must offer no action rows.

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-15 | With RC522 wired (SPI2 SCK/MOSI/MISO 12/11/13, CS 40, RST 41, 3.3 V), Launcher → **NFC/RFID** → **NFC**; observe without a card, then present an owned Type 2 card (NTAG/Ultralight). Open **Write URI**, choose a fixed payload, confirm; read back/verify the NDEF; use **Save dump**. | No-card view shows `No NFC module` or `Hold a tag near` without crash; card view shows correct UID length/hex, ATQA, SAK and inferred type (`NTAG213/215/216`/`Ultralight`/`Type 2`); NDEF capacity shown; write reports `write: ok` and a re-read verifies the payload; `too big`/`protected`/`verify failed`/`tag gone` states behave correctly where applicable; dump saves and verifies on internal storage. | [ ] Pass [ ] Fail [ ] Blocked | Card type/UID; write result |
| HIL-16 | Present an owned MIFARE Classic 1K (or 4K/Mini) card; open **MIFARE tools**; run **Dump sectors**; open a block **Read block n**; perform one confirmed **Write block n** (not a trailer) and verify; check trailer write requires the extra `ARM trailer write` confirmation (cancel it); save dump and confirm read-back verification. | Dictionary auth succeeds on known/default keys; dump is written to `captures/mf_NNNN.mfd` with metadata (UID/ATQA/SAK/type, timestamp, found keys, per-sector results), read back and verified; block read shows 16 bytes; confirmed write succeeds and reads back; trailer write is refused unless separately armed; pull-card mid-operation aborts cleanly without crash; screen shows `No card emulation (MFRC522)` and `Nested/hardnested: PC only`. | [ ] Pass [ ] Fail [ ] Blocked | Card type/UID; dump filename |
| HIL-17 | Present an unknown/unsupported card (e.g. ISO-DEP/bank card or non-ISO14443A tag); observe the NFC tag view; also test removing the card while the module is active. | Type is labelled `unknown` or `unsupported (ISO-DEP)`, never guessed; structured/text actions are disabled/absent (no action rows) so no accidental write; card removal shows lost/none state and retries safely without crash. | [ ] Pass [ ] Fail [ ] Blocked | Card type observed |

---

## 6. IR learn/replay (`IR_RX` 48, `IR_TX` 47 via BC337-40)

Record the actual receiver module model above in §0.1; Flying Fish obstacle sensors are not
IR receivers.

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-18 | With the 38 kHz receiver on GPIO 48 and IR LED driver on GPIO 47, Launcher → **Infrared** → **IR**; choose **Learn**; aim an owned remote and press a button; inspect the captured detail (protocol/address/command/carrier/durations and scrollable raw timings); press **Save last** or **Save as...** to name/capture `captures/<base>.ir`; test idle timeout (15 s) and **Stop learn**; also test with receiver disconnected/absent. | Learn captures and decodes NEC/NECX/RC5/RC6/SIRC (or `unknown (raw)` where applicable) with correct address/command/carrier; detail lists raw mark/space timings; timeout stops listening after ~15 s and cancels cleanly; profile saves to `.ir` with valid name; with receiver absent/storage busied the screen shows `IR receiver not detected` / `IR HW optional` / busy message and never crashes. | [ ] Pass [ ] Fail [ ] Blocked | Receiver model/silkscreen; remote protocol; `.ir` filename |
| HIL-19 | Open the saved capture/profile (or **Browse saved**); **Send** → confirm `Own devices only` and check guard limits; point the IR LED at the owned receiving device; observe action; press **Stop TX** during a send; try a second send inside 1 s; delete a test profile only after confirmation. | Own device responds to the replayed signal; TX status shows sending/sent; Stop TX aborts promptly; a send within 1 s is refused by the guard; Browse lists `.ir` files, invalid files show `(invalid)` and are never sent, Rename/Delete work with confirmation; transmitter-absent case shows `IR transmitter not detected`; `Flying Fish not IR RX` and `IR HW optional` rows remain visible; no background TX after stop/leave. | [ ] Pass [ ] Fail [ ] Blocked | Target device; guard/stop observation |

---

## 7. Network Toolkit (STA, owned lab subnet/endpoint)

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-20 | Launcher → **Network** → **Net: Toolkit**; enter own lab SSID/password, **Connect**, confirm the dialog with the single-radio STA-only warning; observe connection state/IP; return and open **Ping sweep**; set own subnet CIDR and **Start sweep**; open **ARP table**; stop a sweep early with BACK/OK. | Connects to the owned AP with correct IP and no Wi-Fi attack app concurrent; wrong password/no AP/timeout shows clear errors and recovers; ping sweep lists live hosts on the owned /24 with counters and stops immediately; ARP table shows observed IP/MAC pairs; logs contain no SSID/password/IP/MAC identifiers. | [ ] Pass [ ] Fail [ ] Blocked | Lab AP/subnet; live hosts observed |
| HIL-21 | In Net: Toolkit tools, run **Port scan** against an owned host with a small range containing a known open port; run **DNS lookup** A/AAAA/PTR against own DNS/host; run **Subnet calc** with a CIDR/mask; **Save results**; use **Disconnect** and leave the app. | Port scan finds the owned known-open TCP port within bounds (≤1024 ports, 300 ms, 60 s cap), shows service hint, stops with BACK; DNS returns correct A/AAAA/PTR or a clean timeout; subnet calculator gives correct network/broadcast/range/host count; Save writes `captures/net_NNNN.txt` (`akn-net 1`); Disconnect/app exit returns radio to idle. | [ ] Pass [ ] Fail [ ] Blocked | Host/open port; DNS answers |
| HIL-22 | Connect STA and run **HTTP GET/HEAD** against an owned local HTTP endpoint; inspect status/headers/size-limited preview, then a binary/long endpoint; run **TLS inspect** against an owned HTTPS endpoint (or local TLS test server); stop a request early with BACK. | HTTP confirmation states `authorised endpoints only`; GET/HEAD returns status code, headers and 512-byte preview with honest long/binary/chunked marks; timeouts/DNS/TLS failures show clear labels without UI hang; TLS inspect shows subject/issuer/validity/SAN/key/chain and `verify: not verified (inspection)`, never writes/installs trust; BACK stops cleanly; host/URL/header/body/subject/SAN absent from console logs. | [ ] Pass [ ] Fail [ ] Blocked | Own endpoint URLs; TLS cert details noted |
| HIL-33 | **Authorised lab only** (own AP, own test client and gateway; never third-party networks). Before starting, note the owned client's `arp -a` gateway entry and the gateway/Linux host ARP entry for the client. Launcher → **Network** → **Net: ARP Spoof**; accept the lab warning (`authorised lab network only`, no stealth/autorun); pick the owned AP's channel (or manual channel); enter the owned victim IP/MAC, gateway IP/MAC and a locally administered attacker MAC; choose interval 1 s and duration 30 s; test `poison only` first (confirm the dialog names the targets/params and `authorised lab network only`); while running check the victim's `arp -a` (or `ip neigh`) shows the gateway IP at the attacker MAC and the gateway's ARP table shows the victim IP at the attacker MAC; then repeat briefly in `forward` mode to see the victim→gateway traffic relayed (`RX`/`fwd` counters advance; simple loop, return path not forwarded); press **BACK** (or let the 30 s duration end, or leave the app) and verify the restore result screen (`restore: ok`/`err`) and that **both** ARP tables return to the real victim/gateway MACs after the restore frames and the lab traffic recovers; check console logs contain no IP/MAC addresses. | On-air raw 802.11 ARP replies are accepted by the owned AP/clients (note honestly if the AP drops frames from an unassociated STA or a host uses static ARP/DAI); victim and gateway caches show the attacker MAC while poisoned; `forward` shows `fwd` increments with the honest optional-loop label, `poison only` shows `POISON ONLY: traffic disrupted`; stop/duration/exit sends restore frames (3 repeats each), reports `restore: ok` (or `err` when radio TX fails), and both hosts' real ARP mappings are restored and the network recovers; radio closes, tick stops, no frames after stop; logs have counts/channel only. | [ ] Pass [ ] Fail [ ] Blocked | AP/client/OS; MACs observed; poison and restore `arp -a` before/after; forwarding result |
| HIL-34 | **Authorised lab only** (own AP, own victim client, own gateway/DNS; never third-party networks). Add a test domain to the lab plan (for example `dnsprobe.test`). Launcher → **Network** → **Net: DNS/DHCP** → **DNS Spoof (MITM)**; accept the `authorised lab network only` warning (no stealth, no DNSSEC bypass, no autorun); pick the owned AP's channel; enter the owned victim/gateway IP+MAC and attacker MAC; edit `Rules` to `dnsprobe.test=<owned lab IP, e.g. 192.168.1.50>` and duration 30 s; confirm the dialog names the targets/params and `authorised lab network only`; while running resolve `dnsprobe.test` on the victim (`nslookup`/`dig`/`getent`) and also resolve an unconfigured domain; check the running counters (`poison`, `RX`, `DNS ans`, `fwd`) and press **BACK** to stop; verify the ARP restore result and that the victim's DNS answers return to the real resolver. | The victim receives an A answer for `dnsprobe.test` pointing at the configured spoof IP with TTL 60, same transaction ID as its query, and the other domain resolves normally through the forwarded path; `DNS ans`/`RX`/`fwd` counters advance and `restore: ok` is shown on stop; the victim's ARP cache and DNS behavior recover after restore; radio closes, tick stops and no frames are sent after stop; console logs contain counts/channel/state only (no IP/MAC/domain). Record honestly if the victim/AP ignores unassociated frames or uses DNSSEC. | [ ] Pass [ ] Fail [ ] Blocked | Victim OS/resolver; spoof IP; resolver output before/while/after |
| HIL-35 | **Authorised lab only** (own router/DHCP server, own AP and test client). Before starting, note the router's DHCP interface pool size/lease table (use a small owned lab pool if possible, e.g. 10 addresses). Launcher → **Network** → **Net: DNS/DHCP** → **DHCP Starve**; accept the `authorised lab network only` warning (`no rogue DHCP server offered`); pick the owned AP's channel; set rate (e.g. 25/s) and duration 30 s; confirm; while running observe the router's DHCP pool/lease table or address assignment usage and the `sent`/`unique MACs` counters; press **BACK** to stop early; try a fresh DHCP client on the lab subnet, wait for the lease time or restart the lab DHCP service, and verify the pool and new leases recover. | Broadcast DHCPDISCOVER frames (random locally-administered MACs) reach the router; the router's pool/lease usage rises while running and `unique MACs` matches `sent` without repeats; **BACK stops** immediately, the radio closes, tick stops and no more frames are sent; the result screen states honestly `pool may stay full after stop` / `wait or restart lab DHCP`, and the lab pool recovers after lease expiry or DHCP restart (record actual recovery time/lease time); console logs contain counts only (no MAC/IP). | [ ] Pass [ ] Fail [ ] Blocked | Router model; pool size/lease time; lease usage while running and recovery time |

---

## 8. Storage, file manager, USB export, SD card status

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-23 | Launcher → **System** → **Storage**; confirm status (`Mounted` on internal FAT, no SD card needed); run `Write test (100 kB)`, `Browse files` (list five directories, view a text file, rename a test file, delete a confirmed test file), `Export log` → confirm `logs/export_NNNN.txt`. | Internal FAT storage mounts without a microSD card; write test passes; Browse lists captures/logs/apps/config/scripts with sizes/free space; text preview shows first 4 KB/binary notice; rename/delete obey validation and confirmation; Export log creates `logs/export_NNNN.txt` with `akn-log-export 1` header and log-ring tail. | [ ] Pass [ ] Fail [ ] Blocked | Storage space; export filename |
| HIL-24 | In **Storage**, select **USB export** (confirm if asked); connect the board via its **native USB port** (GPIO 19/20) to a PC; verify the drive appears and inspect files copied from captures/logs; test that file operations while exported show `Busy`/`storage busy: exported over USB`; press **Stop USB export** (or leave the app); reconnect/remount storage. | PC sees one removable FAT drive with the five directories and copied files intact; export is active only while armed (never at boot); app file actions refuse honestly while exported; Stop/leave releases the drive and remounts internal storage; no corruption. Record PC OS/drive letter/device. | [ ] Pass [ ] Fail [ ] Blocked | PC OS; drive name; sample copied file |
| HIL-25 | SD card gate: confirm no microSD card is present in HW-203; observe Storage status and boot log. | Status/log honestly reports no card / falls back to internal flash `flash-fat` and all V1 storage features work without SD. **Record `BLOCKED` (no card owned)**; hardware card-fit test is deferred, not a V1 failure and not faked. | [ ] Pass [ ] Fail [ ] Blocked | **Expected: Blocked — no microSD card owned** |

---

## 9. System, Crypto, Settings and Factory reset

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-26 | Launcher → **Tools** → **Crypto**; run SHA-256 and SHA-512 on a known input (compare with a PC), MD5 (legacy) known vector, Base64 encode/decode round-trip, HEX/ASCII conversions, and random bytes twice; check mask editor controls. | Results match the known vectors exactly; MD5 is labelled `MD5 (legacy)`; Base64/HEX round-trip; random bytes differ per run from the platform RNG; input wrapping/scroll works on 240×240; BACK cancels. | [ ] Pass [ ] Fail [ ] Blocked | Input/vectors used |
| HIL-27 | Launcher → **System** → **Diagnostics**; switch System/Tasks pages with LEFT/RIGHT; watch 1 s refresh; verify CPU/RAM/heap/PSRAM/flash/uptime/tasks/log-ring/version/FPS counters and limits rows. Also run **Self-Test** and export its report. | Diagnostics updates every second without flicker/freeze; values plausible and limits shown; Tasks lists stack high-water marks; Self-Test automated + attested checks complete and report writes `logs/report_NNNN.txt` with honest `No storage`/`Storage exported` refusals; no flash write/erase occurs in self-test. | [ ] Pass [ ] Fail [ ] Blocked | Uptime/heap snapshot; report name |
| HIL-28 | Launcher → **System** → **Settings**; change brightness, volume, key repeat, log level and screen-off (applies immediately); read Storage/Log-ring rows; leave and reboot; confirm persistence. | Settings apply immediately, commit to NVS on exit and survive reboot; Storage row shows internal Flash space; Log ring row shows lines; left/right/OK adjustments are clear. | [ ] Pass [ ] Fail [ ] Blocked | Values before/after reboot |
| HIL-29 | Create a few test files in captures/logs (e.g. via captures/log export), then **Settings → Factory reset**; cancel the first confirmation once, then accept both confirmations (`Confirm erase?`). Reboot and inspect storage/settings. | First dialog names the five directories and settings; cancelling changes nothing; double confirmation deletes files in `captures/`, `logs/`, `apps/`, `config/`, `scripts/` and restores default settings; storage remains mounted and usable; no crash/partial deletion; works honestly when exported/unavailable. | [ ] Pass [ ] Fail [ ] Blocked | Files before/after |

---

## 10. Hardware lab and CP2102 (3.3 V TTL)

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-30 | Wire **CP2102 USB-UART** at 3.3 V TTL to `LAB_UART_TX` 38 / `LAB_UART_RX` 39 (TX↔RX cross-connect, GND common, 330 Ω series recommended; never 5 V). Launcher → **Tools** → **UART**: open monitor, send data from PC and from device, run loopback test and auto-baud; try selecting a 5 V setting if offered; test logging. | Monitor displays received bytes (ASCII/HEX), send/loopback/auto-baud work at the chosen baud/format; 5 V TTL is refused with `pins not offered, 3.3 V only` before pins are driven; logging works or reports no card/busy honestly; pins release on exit. | [ ] Pass [ ] Fail [ ] Blocked | CP2102 model; baud/format tested |
| HIL-31 | Launcher → **Tools** → **I2C**: run Scan at both speeds; observe empty bus (SDA 1/SCL 2); open any device if present. Also open **SPI** and **Modules**. | Empty I2C scan completes cleanly with no devices (kit has no module EEPROMs); any device read/dump/write is confirmed and names address/register/bytes; SPI reports no module slot/probe cleanly; Modules shows no module connector/EEPROMs; no crash. | [ ] Pass [ ] Fail [ ] Blocked | Bus state notes |
| HIL-32 | Launcher → **Tools** → **GPIO**: list offered pins (only lab pins 38/39 on kit); read state, drive, pulse/PWM with a multimeter/LED, measure frequency/duty with a signal source or loopback; exit and verify hi-Z release; confirm RC522 pins 40/41 are not offered. | Only 38/39 are offered; read/drive/pulse/PWM outputs match the multimeter; frequency/duty measurement matches a known source; pins release to hi-Z on exit; contention/withdraw messages appear when applicable; 40/41 never offered. | [ ] Pass [ ] Fail [ ] Blocked | Multimeter readings |

---

## 10.1 V2 ESP32-C3 ESP-NOW helper node (AKN-0029, ADR-0076)

Lab channel only, with the owner's own AP and phone. ESP-NOW is plain/unencrypted; do not run
near third-party devices/networks. Wiring/power notes: HARDWARE.md §4.1. Node id default 1,
control channel 1. S3 side (AKN-0030): Launcher -> **Network** -> **Node: Link** (or a bench
ESP-NOW sender speaking `docs/node-protocol.md`).

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-39 | Flash one ESP32-C3 Super Mini with `node/build/akn-node.bin` (+ `flash_args`) via USB-C or CP2102 3.3 V TTL; power it from USB/HW-131 (3.3 V logic, common GND, never 5 V on 3.3 V pins). Open the serial log; confirm boot on control channel 1 and **no radio TX at boot**. **S3 side (AKN-0030):** flash the S3 with the current firmware, Launcher -> **Network** -> **Node: Link**, accept the lab-only + unencrypted warning (port opens on channel 1), **Discover nodes** (3 s) and select node 1. Run: **Ping** (PONG uptime); **Status** (uptime/channel/tx ok/err/last error); **Scan APs** and compare SSID/channel/RSSI/BSSID against a phone Wi-Fi scan (max 6 AP/chunk, total <= 32); **Deauth** to the owner's test AP/phone (broadcast or BSSID+client, e.g. 500 ms, 100 ms interval) and watch the phone, then read `DEAUTH_DONE` sent/tx_ok/tx_err/reason; **Beacon spam** on channel 6 with one test SSID (e.g. 100 ms, 30 s) and watch the phone list, verify `Beacon stopped: duration` (or `Beacon auto-stop at 60 s` with 60 s duration). **C3 BLE second radio (AKN-0031, ADR-0078):** in **Node: Link** choose **BLE scan** (default 3 s passive scan): the phone with a BLE advertisement (e.g. a beacon app or another phone) must appear in the list with name/address/RSSI; open it with OK and compare flags/name/UUID/manufacturer/service data/beacon class with a phone BLE scanner; confirm `BLE devs N chunks M` and no address/name appears in the serial log. Then **BLE adv spam** -> pick a mode/channel/interval/duration -> confirm dialog shows `authorised lab only` and `node will auto-stop at 60 s` -> OK; observe the node's advertisement on a phone BLE scanner (check mode/channel/interval; non-connectable, no GATT), press BACK/OK for `BLE adv stopped: user`, and separately check a 60 s run auto-stops. **Single radio (busy):** start BLE adv, then issue a Wi-Fi command from the app (e.g. Scan APs or Beacon spam) and confirm it returns a busy error (`ERROR(BUSY)`); start a Wi-Fi operation (beacon/deauth) and request BLE scan/adv and confirm `ERROR(BUSY)`; confirm no crash. **C3 passive PMKID capture (AKN-0032, ADR-0079):** in **Node: Link** choose **PMKID capture**, pick the channel of an owned WPA2 lab AP (run Scan APs first so the default channel is preselected), duration e.g. 10 s, confirm the dialog shows `authorised lab only` and `passive capture - no deauth from node`; with an owned client associating / re-associating (or an owned 4-way exchange on the bank), confirm the running screen shows `found pmkid N hs M`, `BACK stops`, then stop with BACK or let the duration expire. Check the result screen shows `found pmkid ... hs ...`, `rx ... eapol ...`, stop reason + `tx`/`rx` errors, and the findings list with `PMKID`/`HS`, SSID and BSSID; press OK to save `captures/node_pmkid_NNNN.22000` (screen shows `Saved .22000`, the path and `cracking is a PC task` / `hashcat -m 22000`). Confirm no deauth/trigger was sent by the node during the capture (no AP displacement attributable to the node; passive only), the node restores control channel 1 afterwards (next Status shows channel 1), logs contain no SSID/BSSID/key material, and a second capture increments `node_pmkid_NNNN`. Export the `.22000` via Storage → USB export to a PC and verify the captured line(s) with `hashcat -m 22000 captures/node_pmkid_NNNN.22000 <wordlist>` (or `hashcat --show` after cracking): the line must parse and the owned lab password must crack; PMKID/handshake availability depends on real EAPOL traffic and WPA2 (WPA3/SAE and PMF-protected/encrypted frames are skipped — record honestly if that AP yields no line). Also check the busy rule: start a PMKID capture and issue Scan/Deauth/Beacon/BLE commands from the app (or a bench ESP-NOW sender) and confirm `ERROR(BUSY)`; confirm WPA2 line validity with `hashcat -m 22000` is a PC task only. **Fire-and-forget:** start a 60 s beacon, long-BACK out of the app, confirm the log/screen message `node keeps running; radio released`, launch **WiFi: Evil Twin** (or another Wi-Fi app) on the S3 and confirm the S3 radio works while the phone still sees the node's beacon until the 60 s auto-stop. **Optional C3 backup peripherals (AKN-0036, ADR-0084; wire per HARDWARE §4.1, 3.3 V only):** wire the spare RC522 (SCK 4, MOSI 6, MISO 5, CS 7, RST 3, 3V3, common GND) and the IR receiver (RX 1) + IR LED/BC337-40 driver (TX 0), flash the rebuilt node image and confirm the boot log still shows no SPI/RMT/NFC/IR init and no radio TX before the first command. In **Node: Link** select node 1 and run **NFC read** with an owned test card/fob held to the RC522: the result screen must show the UID, ATQA/SAK and inferred type (compare with the V1 RC522 reader on the same owned card); remove the card and confirm `no tag` after the 2 s timeout; confirm the serial log has counts/type only and never the UID/ATQA/SAK. Run **IR capture** (2 s) with an owned remote pointed at the receiver: the result screen must show protocol + address/command + raw pulse count (try an owned NEC, RC5/RC6 or SIRC remote if available; RAW is honest for unknown codes); press **IR send**, choose 1–3 repeats, confirm the `authorised lab only` / `own devices only` dialog, and verify the owned device/IR receiver responds on each repeat; check the console log carries the protocol name/repeats only, never the address/command. **Busy rule:** start a Wi-Fi/BLE/PMKID operation and issue NFC read/IR capture/IR send from the app (or a bench ESP-NOW sender) and confirm `ERROR(BUSY)`; confirm RC522 read-only (no card emulation) and that a second IR send while the node reports busy is shown as a busy result. Invalid/busy requests can also be checked with a bench ESP-NOW sender (`docs/node-protocol.md`). | Node boots cleanly (NimBLE lazy: no BLE TX at boot), logs ready, transmits nothing before the first valid command; Node app discovers node 1 and Ping/Status match the protocol; Scan list matches the phone; DEAUTH_DONE reports sent/tx_ok/tx_err and the owned phone disconnects (PMF-capable clients may ignore deauth - record PMF result honestly); beacon SSID appears on the phone at the requested interval and stops at duration/BEACON_STOP or 60 s auto-stop; control channel is restored afterwards (next Status shows channel 1); BLE scan finds the test advertisement (passive, <=24 devices, chunked) and detail matches the phone scanner; BLE adv advertisement observed on the phone (mode/channel/interval, non-connectable), stops on user stop, requested duration or 60 s auto-stop; PMKID capture runs passively on the chosen channel (no deauth/trigger TX from the node), lists pmkid/hs findings with SSID/BSSID, saves `captures/node_pmkid_NNNN.22000` read back, restores channel 1, logs no SSID/BSSID/key material, and the saved line parses and cracks on a PC with `hashcat -m 22000`; Wi-Fi/BLE/PMKID conflict returns `ERROR(BUSY)` in both directions; fire-and-forget: app exit closes the S3 port, the S3 can run another Wi-Fi app, and the node keeps the beacon until 60 s auto-stop; invalid requests get ERROR, busy gets `NODE_ERR_BUSY`; NFC read returns the owned card's UID/ATQA/SAK/type (or `no tag` when removed), IR capture decodes the owned remote and IR send replays 1–3 repeats, NFC/IR busy with radio commands returns `ERROR(BUSY)`, and neither UID nor IR address/command appears in the console log; no crash/watchdog reset. | [ ] Pass [ ] Fail [ ] Blocked | Board/flash method; PMF result; phone Wi-Fi/BLE observations; BLE mode/channel/interval and busy checks; RC522/IR wiring + owned card/remote observations; fire-and-forget timing |

---

## 10.2 Web UI (AKN-0037, ADR-0085)

Own phone/laptop and the device's own softAP only, on the authorised lab bench. The Web UI
serves plain HTTP over its WPA2-PSK AP; do not expose it to third-party networks.

| ID | Check and steps | Expected result | Result | Notes |
| --- | --- | --- | --- | --- |
| HIL-40 | Flash the current S3 firmware; Launcher -> **Network** -> **Web: UI** (after Net: DNS/DHCP, before Node: Link). Accept the warning after reading `authorised lab only`, `Web UI owns the Wi-Fi radio while open` / `other Wi-Fi off`, `local network only`. On the running screen note the SSID `AKN-ONE`, the 8-character password in large unmasked text, and `http://192.168.4.1`; confirm `BACK stops`, `clients 0`, `last none`. On an owned phone/laptop join `AKN-ONE` with that WPA2-PSK password; open `http://192.168.4.1`: it redirects to `/login` showing `authorised lab only — local network` and one password field. Enter a wrong password 5 times: 1-4 show `Invalid password.` (401), the 5th locks login (429 / `Too many attempts. Try again later.`); retry during the lock and confirm refusal until 60 s pass. Enter the correct password: redirect to `/` dashboard with Firmware, Commit, Uptime, Free heap, Board and Node `—`; confirm no external scripts/assets; the device screen shows `clients 1` and last request status/age after a tick. Check the serial log: no password, cookie or CSRF token. Inspect `/` headers (browser devtools or curl from the same client) for `Cache-Control: no-store`, `X-Content-Type-Options: nosniff`, `X-Frame-Options: DENY` and `Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'`. Leave with BACK (server stops; phone loses `AKN-ONE`) and with app exit while running (port closes); reboot and confirm nothing starts at boot; reopen and confirm the same stored password is reused. Record the password only as `set/unchanged`, never in the notes. | Warning names lab-only + single-radio ownership; running screen shows SSID, unmasked 8-char password, `http://192.168.4.1`, clients and last request; phone/laptop associates with WPA2-PSK and receives the login page; wrong password x5 locks 60 s with 429/Retry-After and correct password works after expiry; dashboard shows firmware/commit/uptime/heap/board/node `—`; headers include no-store/nosniff/DENY/CSP; serial log has no password/cookie/token; BACK and app exit close AP/HTTP and release the radio; second open reuses the stored password; no boot-time AP. | [ ] Pass [ ] Fail [ ] Blocked | Phone/laptop OS/browser; password set/unchanged only; lock timing observation |

---

## 11. Close-out and sign-off

| Item | Status / note |
| --- | --- |
| Firmware commit / version | `________________` |
| Board revision / kit photo / wiring date | `________________` |
| IR receiver model (recorded in §0.1) | `________________` |
| Buzzer / RC522 / CP2102 / display models | `________________` |
| Radio tests used only owned AP/phone/endpoints | `[ ] Yes` |
| **HIL result** | `[ ] HIL_VERIFIED` only if all applicable rows pass; any failed/blocked row listed above |
| **Blocked rows** | SD card (no card owned, not V1 blocker); battery (not owned/no battery in V1, N/A) |
| **Overall warning** | No physical HIL check has been run as of the documentation hand-off; all boxes are blank until the owner executes this checklist. |

**Battery note:** V1 is USB powered. No battery, charger or fuel gauge is owned or required;
battery/power tests are V4 and must not gate V1. **SD card note:** no microSD card is owned;
HIL-25 is recorded `BLOCKED`, and internal-flash storage + USB export is the V1 path.
