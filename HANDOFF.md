# AKN ONE — V1 Implementation Handoff

**To:** Implementation agent
**From:** Planning / architecture
**Date:** December 17, 2026
**Status:** V1 delivered as HOST_VERIFIED; physical HIL open (run docs/HIL_CHECKLIST.md)

## 1. What is being delivered

AKN ONE is an attack-oriented cyberdeck built on an ESP32-S3 N16R8 breadboard kit
(1.3" ST7789 240×240 TFT, six keys, buzzer, heartbeat LED). V1 delivers the 12
priority-ordered features in [Baslangıc.md](Baslangıc.md) §4/§8 and
[docs/V1_PLAN.md](docs/V1_PLAN.md), using **only the existing hardware**.

The tree has reusable infrastructure (40 components, 29 apps) and the V1 `wifi_attack`
components (`dot11_mgmt.c`, `port/wifi_attack_port.c` and the V1 apps). Legacy/dormant work is
archived under `docs/archive/`; dormant components outside V1 (Sub-GHz, LF, HID, module bus,
fwupdate, power) stay untouched. Repository: https://github.com/akin941/AKN-One.
Stack: ESP-IDF v6.1, C11, FreeRTOS, CMake.

## 2. Read order

1. **AGENTS.md** — working agreement, non-negotiables, per-task checklist
2. **Baslangıc.md** — directive, V1 scope and physical inventory (§3)
3. **PROJECT.md** — product definition, V1–V4 model, definition of done
4. **ARCHITECTURE.md** — normative layering, pure core + thin port, APIs
5. **TASKS.md** — backlog; pick the first unfinished task only
6. **docs/V1_PLAN.md** — per-feature architecture, limits, tests, risks
7. **HARDWARE.md** — board kit pin map and inventory
8. **docs/SECURITY_SCOPE.md** — attack boundaries and unsupported capabilities
9. **docs/V1_USER_GUIDE.md** — operator flows, limits and unsupported capabilities
10. **docs/HIL_CHECKLIST.md** — physical HIL checklist (not yet run; status boxes blank)
11. **DECISIONS.md** — decisions already made; propose ADRs for deviations
12. **docs/DEVELOPMENT.md** — build, flash and emulator commands

## 3. Key principles

### Pure core + thin port
- **Core:** platform-independent logic (frame construction, parsers, attack state, policy) —
  no ESP-IDF headers, host-tested against spec-derived vectors.
- **Port:** thin ESP-IDF / hardware adapter (`esp_wifi_*`, BLE, SPI, RMT, lwIP, LittleFS).
- **App:** UI and interaction only; calls services, never radios/buses directly.

### Component layout
```
components/<name>/
├── CMakeLists.txt
├── include/<name>.h
├── core/<feature>.c + <feature>_test.c
├── port/esp32_s3/<name>_port.c
└── app/<feature>_app.c        (or apps/app_<name>/ when it is a registered UI app)
```
Existing components carry a historical name prefix; refer to them by role and follow
`ARCHITECTURE.md` for current symbol/file conventions.

### Non-negotiables
- One task at a time; no batch commits; no TODOs (planned work belongs in TASKS.md).
- No simulator conditionals (`#ifdef WOKWI` never exists); GPIO numbers live only in board source;
  layering enforced; warnings are errors; no secrets anywhere.
- Every attack: explicit UI initiation, named target, duration limit, stop path, honest UI.
- Read-only CI locks (`check_radio_rx.py`, `check_lf_ro.py`) are rewritten by the tasks that
  add TX/offensive paths, together with an ADR; never weaken a lock silently.

## 4. V1 task sequence (matches TASKS.md)

**Foundation:** AKN-0001 Wi-Fi attack infrastructure (skeleton; complete radio/TX API) ·
AKN-0002 internal-flash wear-levelled FAT storage backend · AKN-0003 USB MSC storage export ·
AKN-0004 full-frame promiscuous RX + channel/RSSI history.

**Wi-Fi (features 1–5):** AKN-0005 Survey & Security Analyzer · AKN-0006 Deauth/Dissoc ·
AKN-0007 Beacon Spam / Probe Request Flood · AKN-0008 Evil Twin + Captive Portal ·
AKN-0009 PMKID / EAPOL capture + trigger + export.

**BLE (features 6–7):** AKN-0010 BLE TX / advertising infrastructure · AKN-0011 Scanner +
Advertising Spam · AKN-0012 BLE GATT Explorer.

**NFC/RFID and IR (features 8–9):** AKN-0013 RC522 Crypto1/MFAuthent offensive driver ·
AKN-0014 NFC/RFID ISO14443A Toolkit app · AKN-0015 IR Learn/Replay + profile manager.

**Network, System, Lab (features 10–12):** AKN-0016 Network Toolkit core · AKN-0017 HTTP
client + TLS inspection · AKN-0018 System / Files / Crypto · AKN-0019 Hardware Lab & Diagnostics
completion · AKN-0020 UI integration, launcher categories, V1 acceptance pass · AKN-0021 V1
documentation and HIL checklist review.

**V1.1 later (same hardware):** AKN-0022 raw L2 engine + ARP spoofing · AKN-0023 DNS spoofing
+ DHCP starvation · AKN-0024 WPS PIN brute force + BLE connection flood + variants.

## 5. Testing requirements

1. **Host tests** — required for all pure logic; `scripts/test_host.sh`. Byte-level vectors
   for frames, protocol parsers, state machines, policies; no ESP-IDF headers.
2. **Emulator tests** — `scripts/test_emu.sh` where a port seam exists; fake transports.
   Wokwi optional (ADR-0017).
3. **HIL** — real breadboard kit validation; CI success never implies physical verification.
   Mark `HIL_VERIFIED` only when observed. Gates: IR receiver model, buzzer, RC522, SD card
   (blocked: no card owned), CP2102, display/input/LED, no battery in V1.

## 6. Per-task checklist

```
[ ] Only this task's files changed
[ ] idf.py build clean, zero warnings
[ ] scripts/fmt.sh --check clean
[ ] scripts/check_layers.py clean
[ ] scripts/test_host.sh green (where host tests apply)
[ ] scripts/test_emu.sh green (where emulator scenarios apply)
[ ] Every acceptance criterion in TASKS.md demonstrably met
[ ] Docs updated in the same commit
[ ] PR names the task ID and lists the ACs as a checklist
```

## 7. Commit and PR style

- Subject: `AKN-XXXX: <imperative summary>` (≤ 72 chars).
- Body: what changed, why and how verified; paste logs/test output.
- One task per branch, one branch per PR.

## 8. When unsure

- Need a new architectural decision → write an ADR in DECISIONS.md and flag it.
- Task needs work owned by a later task → stop and report scope growth.
- Documented fact looks wrong → verify against board source or Baslangıc.md §3, fix the
  document, note it in the PR.

## 9. Starting point

Start with the first unfinished task in [TASKS.md](TASKS.md). AKN-0001 is scaffolded (one
commit); verify it against its acceptance criteria and continue with AKN-0002 unless the
reviewer directs otherwise.
