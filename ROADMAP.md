# ROADMAP — AKN ONE

Delivery roadmap for the AKN OS firmware and hardware editions. V1 uses the existing
inventory only. Earlier milestone history is legacy/dormant (archive: `docs/archive/`).

Verification labels per feature: `PLANNED`, `IMPLEMENTED`, `HOST_VERIFIED`, `SIM_VERIFIED`,
`HIL_VERIFIED`, `BLOCKED`. CI success never substitutes for physical validation.

---

## V1 — Existing Hardware Edition

**Entry:** existing breadboard kit (ESP32-S3 DevKitC-1 N16R8, GMT130 1.3" ST7789, 6 keys,
passive buzzer, heartbeat LED, RC522, 38 kHz IR RX + IR LED/BC337-40, ESP32-C3 Super Mini,
HW-131 USB power, CP2102; **no microSD card, no battery**) and the 29 apps / 40 reusable
components in the tree.
**Rule:** no acceptance criterion may require buying new hardware; SD card and battery are not
required in V1.
**Status:** AKN-0001…0021 are `HOST_VERIFIED`; emulator scenarios are written/remapped but
were not executed in the current environment; **physical HIL is `HIL_OPEN`** — run
[docs/HIL_CHECKLIST.md](docs/HIL_CHECKLIST.md).

### V1 foundation tasks

| Task | Scope |
| --- | --- |
| AKN-0001 | Wi-Fi attack infrastructure (pure frame builder + radio/TX port) |
| AKN-0002 | Internal-flash wear-levelled FAT "storage" partition backend |
| AKN-0003 | USB MSC storage export mode (files visible as a drive on a PC) |
| AKN-0004 | Full-frame promiscuous RX buffer + channel/RSSI history |
| AKN-0010 | BLE TX / advertising infrastructure |
| AKN-0013 | RC522 Crypto1/MFAuthent offensive driver + block R/W |
| AKN-0019 | Hardware Lab & Diagnostics completion |
| AKN-0020 | UI integration, launcher categories, V1 acceptance pass |
| AKN-0021 | V1 documentation and HIL checklist review |

### V1 feature milestones (priority order)

| # | Feature | Hardware | Task(s) | Primary evidence |
| --- | --- | --- | --- | --- |
| 1 | Wi-Fi Survey & Security Analyzer | ESP32-S3 Wi-Fi | AKN-0004, 0005 | HOST + EMU + HIL |
| 2 | Wi-Fi Deauth/Dissoc | ESP32-S3 Wi-Fi | AKN-0006 | HOST + HIL |
| 3 | Beacon Spam / Probe Request Flood | ESP32-S3 Wi-Fi | AKN-0007 | HOST + HIL |
| 4 | Evil Twin + Captive Portal | ESP32-S3 Wi-Fi AP + HTTP/DNS | AKN-0008 | HOST + EMU + HIL |
| 5 | PMKID / EAPOL capture + trigger + export | ESP32-S3 Wi-Fi | AKN-0009 | HOST + HIL |
| 6 | BLE Scanner + Advertising Spam | ESP32-S3 BLE | AKN-0010, 0011 | HOST + EMU + HIL |
| 7 | BLE GATT Explorer | ESP32-S3 BLE | AKN-0012 | HOST + HIL |
| 8 | NFC/RFID ISO14443A Toolkit | MFRC522/RC522 | AKN-0013, 0014 | HOST + HIL |
| 9 | IR Learn/Replay + profiles | IR RX/TX module | AKN-0015 | HOST + HIL |
| 10 | Network Toolkit (STA) | ESP32-S3 Wi-Fi STA | AKN-0016, 0017 | HOST + EMU + HIL |
| 11 | System / Files / Crypto | Internal flash + USB MSC | AKN-0002, 0003, 0018 | HOST + EMU |
| 12 | Hardware Lab & Diagnostics | Lab pins, UART, I2C | AKN-0019 | HOST + HIL |

**V1 exit criteria**
1. All 12 features implemented, each with host tests for pure logic and honest unavailable
   states when hardware is absent.
2. `idf.py build` clean, formatting and layer checks green, host and emulator suites green.
3. Every attack follows SECURITY_SCOPE §8: explicit initiation, named target, duration limit,
   stop path, result feedback.
4. No feature claims unsupported capability (MFRC522 emulation, BLE sniffing, real jamming,
   5 GHz, online cracking).
5. Storage works on internal flash and exports over USB MSC; SD path is tested as far as the
   hardware allows (no card owned).
6. HIL gates below verified or explicitly recorded `BLOCKED` with evidence
   ([docs/HIL_CHECKLIST.md](docs/HIL_CHECKLIST.md); SD card `BLOCKED` — no card; no battery in V1).

---

## V1.1 — Same hardware, later

| Feature | Notes |
| --- | --- |
| Raw L2 engine | Pure 802.11 data-frame/LLC/ARP/DNS/DHCP codec + TX port (lwIP has no raw L2) |
| ARP spoofing/poisoning | Raw 802.11; restore on stop; lab network only |
| DNS spoofing | Requires ARP MITM position; explicit target and stop |
| DHCP starvation | Randomized fake MAC discover flood; bounded duration |
| WPS PIN brute force | Probe/beacon + WPS M1–M8; backoff; own AP only |
| BLE connection flood | Rate-limited connection attempts to owned device |
| Probe/beacon variants | Additional SSID/IE patterns |

Each V1.1 feature needs its own ADR and SECURITY_SCOPE review before code.

---

## V2 — Peripheral Expansion

- PN532 / PN7160 card emulation and ISO14443A/B tooling
- CC1101 Sub-GHz module (capture/decode/replay with duty limits)
- nRF / Ubertooth BLE connection sniffing
- microSD card via HW-203 (same storage abstraction switches to SD)
- LF 125 kHz / 1-Wire module
- USB HID BadUSB maturity
- ESP32-C3 / ESP32-U auxiliary nodes over ESP-now: second radio (simultaneous evil twin +
  deauth/PMKID), remote RSSI/jamming monitoring
- USB flash-drive host option (native USB host + VBUS + OTG adapter)

## V3 — Advanced Hardware

- SDR/PA for real continuous 2.4 GHz jamming and spectrum analysis (regulatory limits apply)
- Expanded RF measurement capability

## V4 — Portable Product

- Battery + charger + fuel gauge
- Custom PCB (pin map frozen from verified V1 hardware)
- Enclosure and field-ready mechanical design

---

## HIL gates (physical verification)

CI/build/host/emulator success is not physical proof. The following must be observed on the
real kit before claiming `HIL_VERIFIED`:

| Gate | What is verified |
| --- | --- |
| IR receiver model | Actual receiver part/38 kHz demodulation and decode on GPIO 48; Flying Fish sensors are not IR receivers |
| Buzzer | Audible output and volume levels on GPIO 17 |
| RC522 | SPI2 CS 40/RST 41, tag identify, Crypto1 auth, block R/W and dump on real cards of verified type |
| SD card | HW-203 CS 8 with a real microSD card (currently **no card owned**: blocked/deferred) |
| CP2102 | UART loopback/send/receive on lab UART 38/39 at 3.3 V TTL |
| Display / input / LED | GMT130 ST7789 orientation/colours, six keys, heartbeat LED on the real board |
| No battery | V1 is USB powered; battery gates are not applicable until V4 |

Additional radio HIL checks (Wi-Fi TX observed on a second device, BLE advert observed by a
phone, NFC field measured) are recorded per feature task.
