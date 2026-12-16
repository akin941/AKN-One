# AKN ONE — Security Scope & Attack Boundaries

This document defines what AKN ONE will and will not do as an attack-oriented cyberdeck.
It is binding on feature design, not a disclaimer. Every attack tool must fit within
these boundaries; anything outside them is rejected regardless of technical merit.

## 1. Product Thesis

AKN ONE is an **attack-focused cybersecurity testing device**. Unlike defense/education
tools that merely detect or simulate threats, AKN ONE actively performs attacks against
targets the operator owns or has explicit authorization to test. The device maximizes use
of all available components across every version for offensive security purposes.

## 2. Authorized Use Contexts

AKN ONE is designed for:
- **Owned hardware testing**: Testing devices, networks, and systems you own
- **Authorized penetration testing**: Systems with explicit written permission to attack
- **CTF competitions**: Capture-the-flag environments where attacks are expected
- **Lab environments**: Isolated test rigs for security research and development
- **Educational attack labs**: Learning offensive techniques in controlled settings

## 3. Attack Categories & Scope

### 3.1 Wi-Fi Attacks (In-Scope)
- Deauthentication attacks against specific APs/clients
- Evil twin / evil portal creation with captive portal pages
- Packet injection and monitoring
- PMKID capture for offline cracking
- WPS PIN brute force
- Beacon spam
- Channel jamming (2.4 GHz)

### 3.2 Network Attacks (In-Scope)
- ARP spoofing/poisoning on local networks
- DNS spoofing for MITM scenarios
- DHCP starvation attacks
- Basic port scanning and service enumeration
- Packet sniffing and analysis

### 3.3 Bluetooth/BLE Attacks (In-Scope)
- BLE device discovery and enumeration
- BLE spam/flooding
- Basic pairing attack
- RSSI-based proximity detection

### 3.4 RFID/NFC Attacks (In-Scope)
- Card reading, cloning, and emulation (Mifare Classic/Ultralight)
- UID spoofing for access control testing
- Mifare Classic nested authentication attack (key recovery)
- Tag writing and data manipulation
- Anti-collision testing

### 3.5 RF Jamming (In-Scope)
- 2.4 GHz channel jamming (Wi-Fi/BLE band)
- Sub-GHz signal disruption (where legally permitted)
- Carrier wave generation for interference testing

## 4. Explicit Exclusions (Out-of-Scope)

The following are **not** features of AKN ONE, regardless of technical feasibility:

### 4.1 Covert/Stealth Attacks
- No hidden background attack execution without user awareness
- All attacks must be initiated through the UI with explicit confirmation
- No autorun or scheduled attacks

### 4.2 Remote Exploitation
- No network-based remote code execution exploits
- No vulnerability scanning for CVEs (that's a different tool class)
- Focus is on RF, proximity, and local network attacks only

### 4.3 Cryptographic Breakthroughs
- No real-time WPA/WPA2 cracking (offline PMKID capture only)
- No RSA/ECC key factorization or brute force
- Relies on protocol weaknesses, not computational crypto-breaking

### 4.4 Cellular/GSM Attacks
- No IMSI catching / Stingray functionality
- No SMS interception or manipulation
- No cellular network jamming (different frequency bands)

### 4.5 Satellite/Long-Range RF
- No satellite signal interference
- No long-range RF attacks beyond typical handheld range (~10m for Wi-Fi, ~1m for NFC)

## 5. Hardware Constraints as Scope Boundaries

AKN ONE's attack capabilities are bounded by its hardware:
- **ESP32-S3 radio**: Limited to 2.4 GHz band (Wi-Fi/BLE), no 5 GHz support
- **MFRC522 RFID reader**: 13.56 MHz only, no LF (125 kHz) without module
- **No external antenna amplification**: Range limited by onboard antennas
- **Single radio at a time**: Cannot simultaneously attack multiple bands

## 6. Legal & Regulatory Considerations

Operators are responsible for:
- Obtaining authorization before attacking any system they don't own
- Complying with local RF transmission regulations (FCC/ETSI limits)
- Understanding that jamming may be illegal in some jurisdictions even on owned property
- Respecting privacy laws when capturing network traffic or card data

## 7. Version-Specific Scope Evolution

### V1 (Current Hardware)
All attacks using existing components: ESP32-S3 Wi-Fi/BLE, MFRC522 RFID, IR receiver/transmitter, SD card storage for captures and scripts.

### V2+ (Future Modules)
Additional attack capabilities may be added via module bus expansion:
- Sub-GHz RF attacks with CC1101-class modules
- 1-Wire/iButton attacks
- USB HID "BadUSB" style attacks
- Additional frequency bands with appropriate hardware

## 8. Design Principles for Attack Tools

Every attack tool in AKN ONE must follow these principles:

1. **Explicit initiation**: User must consciously start each attack through the UI
2. **Target specification**: Attacks require explicit target selection (SSID, MAC, card UID, etc.)
3. **Duration control**: All attacks have timeout or manual stop capability
4. **Result feedback**: Attack progress and results shown on screen
5. **Capture storage**: Successful captures saved to SD for later analysis
6. **No side effects**: Attacks must not permanently alter target state unless that's the attack's purpose (e.g., card writing)

## 9. Relationship to Other Documents

- [PROJECT.md](../PROJECT.md): Product definition and goals
- [ARCHITECTURE.md](../ARCHITECTURE.md): Technical implementation constraints
- [TASKS.md](../TASKS.md): Specific attack tool implementations planned
- [ROADMAP.md](../ROADMAP.md): Timeline for attack capability delivery

This document evolves with the product. Changes require an ADR in DECISIONS.md.