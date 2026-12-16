# AKN ONE — Implementation Handoff Prompt

**To:** Implementation Model (coding agent)
**From:** Planning Agent
**Date:** December 16, 2026
**Status:** Ready for coding phase

---

## Project Overview

AKN ONE is an attack-oriented cyberdeck for cybersecurity testing. It transforms the ESP32-S3-based hardware platform into a comprehensive wireless/network/card attack toolkit. The firmware (AKN OS) provides 13+ attack types across Wi-Fi, network, Bluetooth/BLE, RFID/NFC, and RF jamming domains, plus supporting toolkits (IR, hardware diagnostics, crypto, security lab, file management, system monitoring, settings).

**Repository:** https://github.com/akin941/AKN-One
**Hardware:** ESP32-S3 N16R8 with 1.3" ST7789 TFT display, MFRC522 RFID reader, IR receiver/transmitter, SD card module
**Firmware Stack:** ESP-IDF v6.1, C11, FreeRTOS

---

## Your Task

Implement the AKN ONE firmware according to the planning documents provided. Work through TASKS.md sequentially, completing one task at a time and satisfying all acceptance criteria before moving to the next.

---

## Read Order (Critical)

Before writing any code, read these files in this exact order:

1. **AGENTS.md** — Working agreement, non-negotiables, per-task checklist
2. **PROJECT.md** — What we're building, why, definition of done
3. **ARCHITECTURE.md** — Normative structure, APIs, layering rules (pure core + thin port pattern)
4. **TASKS.md** — Your implementation backlog (start with AKN-0001)
5. **HARDWARE.md** — Hardware specifications and pin mappings
6. **WOKWI.md** — Simulator usage for testing
7. **DECISIONS.md** — Architectural decisions already made (don't re-decide)
8. **docs/SECURITY_SCOPE.md** — Attack boundaries, in-scope/out-of-scope definitions
9. **docs/V1_PLAN.md** — Comprehensive V1 implementation plan with architecture details

---

## Key Architecture Principles

### Pure Core + Thin Port Pattern
- **Core:** Platform-independent logic (frame construction, attack algorithms) — must be host-testable without ESP-IDF headers
- **Port:** Thin hardware abstraction layer that bridges core to ESP32-S3 specifics
- **App:** UI and user interaction layer

### Component Structure
Each new component follows this layout:
```
components/stark_<name>/
├── CMakeLists.txt
├── include/
│   └── stark_<name>.h          # Public API header
├── core/
│   ├── <feature>.c             # Platform-independent logic
│   └── <feature>_test.c        # Host tests (if applicable)
├── port/
│   └── esp32_s3/
│       └── stark_<name>_port.c # Hardware-specific implementation
└── app/
    └── <feature>_app.c         # UI integration
```

### Naming Conventions
- Public symbols: `stark_<component>_<verb>()` (e.g., `stark_wifi_attack_deauth()`)
- Internal symbols: `static`
- Files: `snake_case`
- Indentation: 4 spaces
- Line length: 100-column soft limit

---

## Implementation Sequence

### Phase 1: Foundation (Weeks 1-2)
- **AKN-0001:** Wi-Fi attack infrastructure setup (monitor mode, frame construction)
- **AKN-0002:** Deauthentication attack implementation
- **AKN-0003:** Packet monitoring and injection framework

### Phase 2: Advanced Wi-Fi Attacks (Weeks 3-4)
- **AKN-0004:** Evil twin/evil portal attack
- **AKN-0005:** PMKID capture and cracking support
- **AKN-0006:** WPS PIN brute force attack

### Phase 3: Network Attacks (Weeks 5-6)
- **AKN-0007:** ARP spoofing/poisoning
- **AKN-0008:** DNS spoofing
- **AKN-0009:** DHCP starvation

### Phase 4: Bluetooth/BLE & RFID/NFC Attacks (Weeks 7-8)
- **AKN-0010:** BLE spam/flooding attack
- **AKN-0011:** Card cloning/emulation framework
- **AKN-0012:** Mifare Classic nested authentication attack (key recovery)

### Phase 5: RF Jamming & Integration (Weeks 9-10)
- **AKN-0013:** 2.4 GHz channel jamming
- **AKN-0014:** Attack orchestration and automation framework
- **AKN-0015:** Comprehensive UI integration

### Phase 6: Additional Attack Features (Weeks 9-10)
- **AKN-0016:** BLE Connection Flood attack
- **AKN-0017:** BLE traffic capture / eavesdropping analysis
- **AKN-0018:** Wi-Fi Channel Analyzer
- **AKN-0019:** Wi-Fi RSSI Meter/History

### Phase 7: Non-Attack Toolkits (Weeks 11-14)
- **AKN-0020:** Infrared Toolkit completion
- **AKN-0021:** Hardware Diagnostics Toolkit
- **AKN-0022:** Crypto Toolkit
- **AKN-0023:** Security Lab
- **AKN-0024:** Files Management
- **AKN-0025:** System Monitoring
- **AKN-0026:** Settings Management

### Phase 8: Final Polish & Release (Weeks 15-16)
- **AKN-0027:** Comprehensive UI polish and integration testing
- **AKN-0028:** Complete documentation and user guide updates

---

## Testing Requirements

For each task, you must provide:

1. **Host Tests** (required for all pure logic):
   - Run with `scripts/test_host.sh`
   - Must pass without ESP-IDF or hardware dependencies
   - Validate byte-level correctness of frame construction, algorithms, etc.

2. **Emulator Tests** (where applicable):
   - Run with `scripts/test_emu.sh`
   - Use Wokwi simulator for integration scenarios
   - Verify end-to-end attack flows in simulated environment

3. **Hardware Validation** (documented but not blocking):
   - Real-world testing notes
   - Known limitations on actual hardware

---

## Per-Task Checklist

Before marking a task complete, verify:

```
[ ] Only this task's files changed
[ ] idf.py build clean, zero warnings
[ ] scripts/fmt.sh --check clean
[ ] scripts/test_host.sh green (if the task defines host tests)
[ ] scripts/test_emu.sh green (emulator scenarios; Wokwi is optional — ADR-0017)
[ ] Every acceptance criterion in TASKS.md demonstrably met
[ ] Docs updated in the same commit
[ ] PR names the task ID and lists the ACs as a checklist
```

---

## Commit Style

- Subject: `AKN-XXXX: <imperative summary>` (≤ 72 chars)
- Body: What changed, why, how verified. Include relevant log lines or test output.
- One task per branch, one branch per PR.

---

## Non-Negotiables

1. **One task at a time** — finish it completely before starting the next
2. **No simulator conditionals** — `#ifdef WOKWI` does not exist in this codebase (ADR-0010)
3. **GPIO numbers live only in `components/stark_board`**
4. **Layering is enforced** — pure cores must not include ESP-IDF headers
5. **Warnings are errors** — no `-Wno-*` on our components
6. **No TODOs** — planned work belongs in TASKS.md
7. **No secrets** — ever, anywhere
8. **Doc updates ship with the change** — same commit

---

## When Unsure

- If a task needs an architectural decision not yet made → write an ADR in DECISIONS.md, flag it, don't decide silently
- If a task appears to need work from a later task → stop and report scope growth
- If a documented fact looks wrong (pin, version, part name) → verify, fix the document, note in PR

---

## Starting Point

Begin with **AKN-0001: Wi-Fi attack infrastructure setup**. This establishes the foundation for all subsequent Wi-Fi attacks. Read its full specification in TASKS.md before writing any code.

Good luck! Build something that makes security professionals take notice.