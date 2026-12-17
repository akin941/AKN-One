# PROJECT — AKN ONE

## 1. What we are building

AKN ONE is a battery-less, handheld, modular, **attack-oriented cybersecurity testing device**
(cyberdeck). One device, one UI, many offensive test tools: Wi-Fi survey and attacks, BLE
advertising/GATT testing, RFID/NFC ISO14443A tooling, IR learn/replay, local network testing,
hardware lab diagnostics and crypto/file utilities.

The value is the **platform**: a clean firmware architecture where a new attack tool is a
small, self-contained app on a pure core plus thin hardware port, and a hardware architecture
that uses the existing inventory first and expands only in later versions. It takes inspiration
from the Flipper Zero class of handheld tools but shares no firmware, protocol database or
hardware design with it. Firmware: **AKN OS**. Repository:
https://github.com/akin941/AKN-One.

## 2. Vision

A compact, reliable, field-usable offensive security platform for authorised testing. V1 must
be genuinely useful with the hardware on the bench today; later versions expand capability
without compromising the modular architecture or the honest boundary of what each radio can do.

## 3. Version model

| Version | Name | Scope |
| --- | --- | --- |
| **V1** | Existing Hardware Edition | Current inventory only. **No acceptance criterion may require buying new hardware.** 12 priority features (§4) plus V1.1 extensions where the same hardware allows. |
| **V2** | Peripheral Expansion | PN532/PN7160 card emulation, CC1101 Sub-GHz, nRF/sniffer, SD card, ESP32-C3/ESP32-U auxiliary nodes |
| **V3** | Advanced Hardware | SDR/PA for real jamming and spectrum analysis |
| **V4** | Portable Product | Battery + charger + fuel gauge, custom PCB, enclosure |

## 4. V1 scope (priority order, owner-approved)

1. **Wi-Fi Survey & Security Analyzer** — AP scan, channel/RSSI history, RSN/WPS/cipher/PMF audit
2. **Wi-Fi Deauth/Dissoc** — targeted/broadcast, reason code, duration limit, stop
3. **Beacon Spam / Probe Request Flood**
4. **Evil Twin + Captive Portal** — AP + HTTP + DNS redirect; single-radio limit stated honestly
5. **PMKID / EAPOL 4-way handshake capture + trigger** — hashcat 22000 / pcap export
6. **BLE Scanner + Advertising Spam** — adv/UUID/device spoofing, iBeacon/Eddystone broadcast
7. **BLE GATT Explorer** — connect, service/characteristic discovery
8. **NFC/RFID ISO14443A Toolkit** — UID/ATQA/SAK identify, Type 2 NDEF read/write, MIFARE Classic dictionary auth + block read/write + dump (no card emulation)
9. **IR Learn/Replay + profile manager** — NEC/NECX/RC5/RC6/SIRC/raw, `.ir` files
10. **Network Toolkit (STA)** — ping sweep, ARP table, TCP port scan, DNS lookup, HTTP client, TLS certificate inspection, subnet calculator
11. **System / Files / Crypto** — file manager (internal flash + SD when fitted), log export, system monitor, SHA/Base64/HEX, settings
12. **Hardware Lab & Diagnostics** — UART console, I2C scan, GPIO/PWM/frequency measurement, self-test

**V1.1 extensions (existing hardware, later):** ARP spoofing/poisoning, DNS spoofing, DHCP
starvation, BLE connection flood, WPS PIN brute force, probe/beacon variants.

**V2+ capabilities:** card emulation (PN532/PN7160), BLE connection sniffing (nRF/Ubertooth),
Sub-GHz (CC1101), LF 125 kHz/1-Wire, USB HID BadUSB maturity, SD card, ESP-NOW auxiliary
C3/ESP32-U nodes (second radio for simultaneous evil twin + deauth/PMKID, remote monitoring).

**Honestly unsupported:** MFRC522 card emulation; BLE in-connection sniffing/eavesdropping;
real continuous 2.4 GHz RF jamming (only 802.11 frame flood / channel congestion — never
call it a jammer); 5 GHz; GSM/IMSI; online WPA cracking (offline hash only).

**Technical limits shaping the design:** one radio (monitor or AP or STA; Wi-Fi/BLE shared);
no true radiotap monitor (promiscuous RX with full-frame capture up to 2346 octets and
truncation flags, ADR-0052; no 5 GHz and no raw RF sampling);
valid 802.11 frames via `esp_wifi_80211_tx`; lwIP lacks raw L2 (ARP/DNS/DHCP need raw 802.11);
WPA3/802.11w PMF blocks deauth and is not bypassed; the RC522 driver performs hardware Crypto1/
MFAuthent and block read/write/dump (no card emulation, no UID spoofing), and nested/hardnested
recovery is offline on a PC (`Nested/hardnested: PC only`). V1 storage is a dedicated
wear-levelled FAT "storage" partition in the 16 MB internal flash + USB MSC device mode for PC
access; no microSD card is owned (SD card is not required in V1; HW-203 + microSD would switch
the same abstraction), and there is no battery in V1 (USB powered; battery is V4). No WPS PIN
attack, no raw-L2 ARP/DNS/DHCP attacks, no on-device WPA cracking (PC hashcat only) in V1.
USB flash host needs GPIO19/20, 5 V VBUS and an OTG adapter (not owned: V2). See
[docs/V1_USER_GUIDE.md](docs/V1_USER_GUIDE.md) and [docs/HIL_CHECKLIST.md](docs/HIL_CHECKLIST.md).

## 5. Users and use cases

Primary users: security engineers, penetration testers, hardware researchers and students on
owned or explicitly authorised systems.

1. Audit surrounding access points → Wi-Fi Survey & Security Analyzer.
2. Test deauth against my own AP → Deauth/Dissoc.
3. Capture handshake/PMKID from my test network → PMKID/EAPOL capture.
4. Inspect/exercise BLE advertisements and GATT services on my devices → BLE Scanner/GATT Explorer.
5. Identify and dump NFC/MIFARE cards → NFC/RFID ISO14443A Toolkit.
6. Learn/label/replay my own remotes → IR Learn/Replay.
7. Inspect my subnet and a TLS endpoint → Network Toolkit.
8. Diagnose pins, buses and UART on my prototype → Hardware Lab & Diagnostics.

## 6. Constraints

- ESP-IDF v6.1 pinned; C11; CMake; FreeRTOS; modular components; host-side unit testing.
- Existing hardware only for V1; no mandatory purchase (no microSD card and no battery owned;
  neither is required in V1).
- Single 2.4 GHz radio shared between Wi-Fi and BLE; Wi-Fi mode is exclusive.
- 240×240 display, 6-key input, no touch; no battery in V1 (USB powered).
- No secrets in the repository. Attack features follow [docs/SECURITY_SCOPE.md](docs/SECURITY_SCOPE.md).

## 7. Development model

| Role | Owner |
| --- | --- |
| Architecture, planning, review | Claude Code |
| Implementation | OpenCode (primary coding agent) |
| Virtual validation | Host tests + esp-emulator (free, local + CI); Wokwi optional |
| Physical validation | Breadboard kit, then later PCB |
| PCB / enclosure | Later (V4) |

Working agreement: [AGENTS.md](AGENTS.md). Task backlog: [TASKS.md](TASKS.md).

## 8. Definition of done (per task)

1. `idf.py build` clean with warnings-as-errors; `scripts/fmt.sh --check` clean; layer checks pass.
2. Host tests green (`scripts/test_host.sh`) where pure logic exists; emulator scenarios green
   (`scripts/test_emu.sh`) where applicable.
3. Acceptance criteria in [TASKS.md](TASKS.md) demonstrably met with evidence; physical
   verification is not claimed from CI.
4. Documentation touched by the change is updated in the same commit.
