# TASKS — AKN ONE implementation backlog

**How to use this file.** Work top to bottom. Take exactly one task, satisfy every
acceptance criterion, stop, and let it be reviewed. Do **not** batch tasks. Do **not**
implement anything a later task owns — an unused abstraction created early is a defect.

Every task is written to be completable in one focused session. If a task turns out to
be bigger than that, stop and split it rather than growing it.

**Legend:** `Deps` = task IDs that must be complete first. `AC` = acceptance criteria,
all of which must hold. Definition of done also requires [PROJECT.md §9](PROJECT.md).

---

# Phase 1: Foundation (Weeks 1-2)

## AKN-0001 — Wi-Fi attack infrastructure setup

**Goal.** Establish the architectural foundation for all Wi-Fi attacks with monitor mode, frame construction, and transmission capabilities.

**Files.** `components/stark_wifi_attack/` (new), including core/, port/, app/ subdirectories; CMakeLists.txt updates; ARCHITECTURE.md update.

**Deps.** none

**AC.**
1. Component structure follows pure core + thin port pattern established in codebase
2. Monitor/promiscuous mode can be entered and exited via `stark_wifi_attack_monitor()` API
3. Basic 802.11 frame construction functions exist for management frames (deauth, probe)
4. Frame transmission works via `esp_wifi_80211_tx()` integration
5. Layer checking passes (`scripts/check_layers.py`)
6. Host tests validate frame construction byte-level correctness

**Out of scope.** Specific attack implementations (those come in later tasks).

---

## AKN-0002 — Deauthentication attack implementation

**Goal.** Implement targeted and broadcast deauthentication attacks against Wi-Fi clients/APs.

**Files.** `components/stark_wifi_attack/core/deauth.c`, `components/stark_wifi_attack/app/deauth_app.c`, UI integration files, host tests.

**Deps.** AKN-0001

**AC.**
1. Can construct valid 802.11 deauthentication frames with correct headers and reason codes
2. Targeted mode: send deauth to specific client/AP pair (user selects from scan results)
3. Broadcast mode: send deauth to all clients on a channel
4. Continuous mode: repeat deauth frames at user-configurable interval
5. UI flow: scan → select target → configure parameters → start/stop attack
6. Real-time feedback shows frames sent and observed disconnections
7. Host tests validate frame construction; hardware test verifies actual client disconnection

**Out of scope.** WPA3-specific deauth handling (not in V1 scope).

---

## AKN-0003 — Packet monitoring and injection framework

**Goal.** Implement real-time packet capture, filtering, analysis, and custom packet injection.

**Files.** `components/stark_wifi_attack/core/monitor.c`, `components/stark_wifi_attack/port/monitor.c`, UI integration, host tests.

**Deps.** AKN-0001

**AC.**
1. Can enter monitor mode and capture all nearby Wi-Fi traffic
2. Packet filtering by frame type, source/destination MAC, SSID works correctly
3. Custom packet injection with arbitrary payloads succeeds via `esp_wifi_80211_tx()`
4. Captured packets saved to SD card in documented format (PCAP-like)
5. Basic protocol dissection displays meaningful information on screen (HTTP, DNS, TCP/IP headers)
6. Real-time packet capture and display works with configurable refresh rate
7. Host tests validate frame parsing and filtering logic

**Out of scope.** Advanced protocol analysis beyond basic header dissection.

---

# Phase 2: Advanced Wi-Fi Attacks (Weeks 3-4)

## AKN-0004 — Evil twin / evil portal attack

**Goal.** Create rogue access points that mimic legitimate networks to capture credentials via captive portals.

**Files.** `components/stark_wifi_attack/core/evil_twin.c`, `components/stark_wifi_attack/port/ap_mode.c`, captive portal HTML templates, UI integration, host tests.

**Deps.** AKN-0001, AKN-0003

**AC.**
1. Can create rogue AP with custom SSID, channel, and security settings (WPA2-PSK)
2. Captive portal serves HTML page to connected clients via ESP-IDF http_server component
3. Captured credentials are displayed on screen and saved to SD card with timestamp
4. Multiple built-in portal templates available (generic Wi-Fi login, social media mimic, email service mimic)
5. Custom HTML templates can be loaded from SD card
6. Handles multiple simultaneous client connections (up to 4)
7. Host tests validate HTML template parsing and credential extraction logic

**Out of scope.** HTTPS interception (requires certificate infrastructure not in V1).

---

## AKN-0005 — PMKID capture attack

**Goal.** Capture PMKID values from Wi-Fi networks for offline password cracking.

**Files.** `components/stark_wifi_attack/core/pmkid.c`, UI integration, host tests.

**Deps.** AKN-0001, AKN-0003

**AC.**
1. Can detect and capture EAPOL frames containing PMKID values in monitor mode
2. Correctly parses and extracts PMKID from frame data (HMAC-SHA1 validation)
3. Displays captured PMKID with associated network information (SSID, BSSID, timestamp)
4. Saves captures to SD card in documented format compatible with cracking tools (hashcat/john)
5. Works against both WPA-PSK and WPA2-PSK networks
6. Host tests validate EAPOL frame parsing and PMKID extraction logic

**Out of scope.** Offline password cracking itself (that's done on external machine).

---

## AKN-0006 — WPS PIN brute force attack

**Goal.** Brute-force WPS PIN codes to gain access to protected Wi-Fi networks.

**Files.** `components/stark_wifi_attack/core/wps.c`, UI integration, host tests.

**Deps.** AKN-0001, AKN-0003

**AC.**
1. Can detect WPS-enabled access points during scanning (via probe responses/beacon frames)
2. Constructs valid WPS negotiation messages (M1-M8) with correct formatting
3. Brute-force algorithm correctly iterates through PIN space using split verification (first 4 digits, then last 3)
4. Handles AP lockout/rate limiting with appropriate backoff and randomized timing
5. Successfully derives PSK from discovered PIN and connects to network
6. Displays progress and estimated time remaining during attack
7. Host tests validate WPS message construction, PIN checksum calculation, and brute-force algorithm logic

**Out of scope.** Pixie Dust attack variant (requires additional crypto libraries not in V1).

---

# Phase 3: Network Attacks (Weeks 5-6)

## AKN-0007 — ARP spoofing/poisoning attack

**Goal.** Insert attacker into communication between two hosts by poisoning their ARP caches.

**Files.** `components/stark_net_attack/` (new), including core/arp.c, port/, app/; UI integration, host tests.

**Deps.** AKN-0001

**AC.**
1. Can discover hosts on local network via ARP scanning
2. Constructs valid gratuitous ARP reply packets with correct headers
3. Successfully poisons ARP caches of target hosts (verified via `arp -a` on victims)
4. Can optionally forward traffic between poisoned hosts (MITM mode)
5. Attack can be started, stopped, and targeted through UI
6. Host tests validate ARP packet construction and IP/MAC address manipulation logic

**Out of scope.** IPv6 NDP spoofing (not in V1 scope).

---

## AKN-0008 — DNS spoofing attack

**Goal.** Redirect users to attacker-controlled servers by providing fake DNS responses.

**Files.** `components/stark_net_attack/core/dns.c`, UI integration, host tests.

**Deps.** AKN-0007

**AC.**
1. Can intercept DNS queries from target hosts (via ARP spoofing MITM position)
2. Constructs valid DNS responses with custom IP addresses and correct headers
3. Response ID matches original query ID for proper client association
4. Can target specific domains or spoof all DNS queries
5. Attack integrates with ARP spoofing for full MITM capability
6. Host tests validate DNS packet parsing, construction, and domain name encoding/decoding

**Out of scope.** DNSSEC bypass (not in V1 scope).

---

## AKN-0009 — DHCP starvation attack

**Goal.** Exhaust DHCP server's address pool to prevent legitimate clients from obtaining addresses.

**Files.** `components/stark_net_attack/core/dhcp.c`, UI integration, host tests.

**Deps.** AKN-0007

**AC.**
1. Can generate DHCPDISCOVER packets with randomized fake MAC addresses
2. Attack rate is configurable (packets per second) through UI
3. Successfully exhausts DHCP address pool on test network
4. Legitimate clients unable to obtain IP addresses during attack
5. Attack can be stopped and network recovers normally afterward
6. Host tests validate DHCP packet construction, transaction ID generation, and option field encoding

**Out of scope.** Rogue DHCP server setup (not in V1 scope).

---

# Phase 4: BLE & RFID Attacks (Weeks 7-8)

## AKN-0010 — BLE spam/flooding attack

**Goal.** Overwhelm nearby BLE devices or scanners with excessive advertisements.

**Files.** `components/stark_ble_attack/` (new), including core/spam.c, port/, app/; UI integration, host tests.

**Deps.** none (uses existing ESP32-S3 BLE stack)

**AC.**
1. Can generate and transmit BLE advertisements at configurable rates
2. Supports multiple flooding modes: advertisement spam, connection attempts, UUID spam
3. Attack intensity is user-configurable through UI
4. Successfully interferes with normal BLE operation in test environment (verified with phone scanner app)
5. Attack can be started, stopped, and monitored through UI
6. Host tests validate advertisement data construction and UUID generation logic

**Out of scope.** Targeted BLE device attacks beyond flooding (not in V1 scope).

---

## AKN-0011 — Card cloning & emulation attack

**Goal.** Copy RFID/NFC card data and emulate the original card for access control bypass.

**Files.** `components/stark_rfid_attack/` (new), including core/clone.c, app/; UI integration, host tests.

**Deps.** none (uses existing stark_nfc component)

**AC.**
1. Can read complete data from Mifare Classic 1K/4K and Ultralight cards
2. Stores cloned card images to SD card with metadata (date, location, notes, UID)
3. Can write stored images to blank/rewritable cards
4. Emulated cards successfully interact with test readers
5. Card database UI allows browsing, selecting, and managing cloned cards
6. Host tests validate card image format validation and sector/block data manipulation logic

**Out of scope.** Mifare DESFire attacks (different crypto, not in V1 scope).

---

## AKN-0012 — Mifare Classic nested authentication attack (key recovery)

**Goal.** Implement the Mifare Classic nested authentication attack for key recovery over captured traces using simplified crypto operations.

**Files.** `components/stark_rfid_attack/core/mifare.c`, UI integration, host tests.

**Deps.** AKN-0011

**AC.**
1. Implements key recovery over captured traces using simplified crypto operations
2. App UI walks each step and shows recovered keys
3. Shows theoretical key recovery with simplified crypto operations (XOR, bit manipulation)
4. Provides context on real-world applicability and limitations
5. Clearly distinguishes between simulation and actual attack execution in UI
6. Host tests validate crypto operation correctness and authentication trace parsing logic

**Out of scope.** Full computational nested attack requiring significant processing power.

---

# Phase 5: RF Jamming & Polish (Weeks 9-10)

## AKN-0013 — 2.4 GHz channel jamming attack

**Goal.** Disrupt Wi-Fi/BLE communications on specific channels or all channels through RF interference.

**Files.** `components/stark_rf_jam/` (new), including core/channel.c, port/, app/; UI integration, host tests.

**Deps.** AKN-0001

**AC.**
1. Can jam specific 2.4 GHz channels (1-13) with continuous transmission
2. Supports channel hopping to jam multiple channels rapidly
3. Jamming intensity is user-configurable through UI
4. Successfully disrupts Wi-Fi/BLE communications in test environment (verified with spectrum analyzer or Wi-Fi scanner)
5. Attack can be started, stopped, and monitored through UI
6. Host tests validate channel selection and hopping logic

**Out of scope.** 5 GHz band jamming (ESP32-S3 is 2.4 GHz only).

---

## AKN-0014 — UI polish and integration testing

**Goal.** Refine all attack tool UIs for consistency, usability, and proper integration with the main menu system.

**Files.** All app/ files across attack components; `apps/` launcher updates; theme adjustments if needed.

**Deps.** AKN-0002 through AKN-0013

**AC.**
1. All attack tools have consistent UI patterns (scan → select → configure → execute → results)
2. Main menu properly categorizes all attacks under appropriate sections
3. Attack status indicators and progress displays work correctly across all tools
4. Error handling and user feedback are consistent and informative
5. Integration testing verifies all 13 attack types can be launched from main menu
6. Battery impact estimates displayed for power-intensive attacks

**Out of scope.** New attack functionality (polish only).

---

## AKN-0015 — Documentation and user guide updates

**Goal.** Complete comprehensive documentation for all V1 attack features including user guides, examples, and safety information.

**Files.** `docs/` updates; README.md; PROJECT.md if needed; in-app help text.

**Deps.** AKN-0014

**AC.**
1. User guide includes step-by-step instructions for each of the 13 attack types
2. Examples provided for common attack scenarios (e.g., testing home Wi-Fi security)
3. Safety and regulatory information included (RF transmission warnings, authorized testing notes)
4. Hardware requirements clearly documented (existing components only for V1)
5. Troubleshooting section addresses common issues
6. All documentation reviewed for accuracy against implemented features

**Out of scope.** Video tutorials or external marketing materials.

---

# Phase 6: Additional Attack Features (Weeks 9-10)

## AKN-0016 — BLE Connection Flood attack

**Goal.** Overwhelm a target BLE device with rapid connection attempts to cause denial of service.

**Files.** `components/stark_ble_attack/core/flood.c`, UI integration, host tests.

**Deps.** AKN-0010

**AC.**
1. Can initiate rapid BLE connection attempts to a specific target device address
2. Connection rate is user-configurable through UI
3. Successfully causes target device to become unresponsive or drop connections in test environment
4. Attack can be started, stopped, and monitored through UI
5. Host tests validate connection attempt logic and timing

**Out of scope.** Targeted BLE protocol attacks beyond flooding.

---

## AKN-0017 — BLE traffic capture / eavesdropping analysis

**Goal.** Demonstrate BLE traffic interception and analysis capabilities through simulation.

**Files.** `components/stark_ble_attack/core/eavesdrop.c`, UI integration, host tests.

**Deps.** AKN-0010

**AC.**
1. Can scan for and display nearby BLE advertisements with device information
2. App UI shows captured advertisement/service data with device details
3. Shows sample intercepted data patterns (device names, service UUIDs, manufacturer data)
4. Provides context on security implications of unencrypted BLE traffic
5. Displays live captured traffic with source addresses and timestamps

**Out of scope.** Real-time decryption of encrypted BLE connections.

---

## AKN-0018 — Wi-Fi Channel Analyzer

**Goal.** Analyze channel usage, interference, and traffic density across all 2.4 GHz channels.

**Files.** `components/stark_wifi_attack/core/analyzer.c`, UI integration, host tests.

**Deps.** AKN-0003

**AC.**
1. Can scan all 13 channels and measure signal strength/traffic on each
2. Displays channel utilization graph showing busy vs. clear channels
3. Identifies sources of interference (overlapping APs, non-Wi-Fi devices)
4. Provides recommendations for optimal channel selection
5. Results can be saved to SD card

**Out of scope.** 5 GHz band analysis (ESP32-S3 is 2.4 GHz only).

---

## AKN-0019 — Wi-Fi RSSI Meter/History

**Goal.** Measure and track signal strength over time for network quality assessment.

**Files.** `components/stark_wifi_attack/core/rssi.c`, UI integration, host tests.

**Deps.** AKN-0003

**AC.**
1. Can measure RSSI of specific AP or all nearby networks
2. Displays real-time signal strength with historical graph
3. Logs RSSI measurements over time to SD card
4. Provides signal quality assessment (excellent/good/fair/poor)
5. Useful for identifying weak spots in network coverage

**Out of scope.** Advanced RF propagation modeling.

---

# Phase 7: Non-Attack Toolkits (Weeks 11-14)

## AKN-0020 — Infrared Toolkit completion

**Goal.** Complete IR receiver/transmitter functionality with protocol identification and remote control capabilities.

**Files.** `apps/app_ir/` updates, `components/stark_ir/` enhancements if needed, UI integration.

**Deps.** none (uses existing stark_ir component)

**AC.**
1. Can receive and identify common IR protocols (NEC, RC5, Sony SIRC, etc.)
2. Signal viewer displays pulse durations and protocol details
3. Remote control functionality works with user-defined device profiles
4. Profile manager allows saving/loading remote configurations to SD card
5. Hardware diagnostics test IR receiver and transmitter

**Out of scope.** Learning unknown protocols without reference signal.

---

## AKN-0021 — Hardware Diagnostics Toolkit

**Goal.** Provide comprehensive hardware testing and monitoring tools for all peripherals.

**Files.** `apps/app_diagnostics/` updates, new diagnostic apps as needed, UI integration.

**Deps.** none (uses existing stark_diag component)

**AC.**
1. UART console functionality works with authorized test hardware
2. I2C device discovery identifies connected devices and addresses
3. GPIO monitor shows pin states and allows manual control for testing
4. ADC monitor displays analog input readings in real-time
5. PWM test generates configurable waveforms on output pins
6. Frequency measurement tool measures signal frequencies accurately
7. Hardware self-test runs comprehensive checks on all peripherals
8. Peripheral information displays detailed specs of connected devices

**Out of scope.** External oscilloscope-level measurements beyond ESP32-S3 capabilities.

---

## AKN-0022 — Crypto Toolkit

**Goal.** Provide cryptographic calculation and utility tools for security testing.

**Files.** `components/stark_crypto/` (new), app integration, host tests.

**Deps.** none

**AC.**
1. MD5 calculator works correctly (educational/legacy use)
2. SHA-256 and SHA-512 calculators produce correct hashes
3. HMAC calculator supports configurable keys and algorithms
4. Password generator creates secure random passwords with configurable length/character sets
5. Random bytes generator uses ESP32-S3 hardware RNG for true randomness
6. Base64 encoder/decoder handles all valid inputs correctly
7. HEX/ASCII converter works bidirectionally
8. File integrity checker computes and verifies file hashes

**Out of scope.** Full cryptographic suite (AES, RSA, etc.) — focus on hash/utility tools.

---

## AKN-0023 — Security Lab

**Goal.** Create controlled laboratory environment for testing attack scenarios and validating defense mechanisms.

**Files.** `components/stark_lab/` enhancements, new lab apps, UI integration.

**Deps.** AKN-0002 through AKN-0019 (attack tools must exist first)

**AC.**
1. Deauthentication event detection and simulation works correctly
2. Wireless disconnection monitor tracks and logs connection drops
3. RF interference detection visualizes jamming effects on signal quality
4. Rogue access point awareness identifies unauthorized APs in scan results
5. Captive portal demonstration creates test evil twin scenarios
6. NFC authentication education demonstrates card emulation testing concepts
7. Access control concepts and bypass testing provide educational scenarios
8. Wireless security configuration audit evaluates network security settings
9. Security event logger records all lab activities with timestamps

**Out of scope.** Automated vulnerability scanning beyond manual test scenarios.

---

## AKN-0024 — Files Management

**Goal.** Provide comprehensive file browser and management interface for SD card storage.

**Files.** `apps/app_storage/` updates, new file manager app if needed, UI integration.

**Deps.** none (uses existing stark_storage component)

**AC.**
1. File browser navigates directory structure with proper icons for file types
2. Text file viewer displays contents of text-based files with scroll support
3. File information shows size, date modified, permissions for selected files
4. Storage information displays total/used/free space on SD card
5. Log export functionality saves system logs to user-accessible files
6. Delete confirmation prevents accidental file removal
7. Storage diagnostics checks SD card health and reports errors

**Out of scope.** Advanced file operations (compression, encryption) beyond basic management.

---

## AKN-0025 — System Monitoring

**Goal.** Provide comprehensive system information and monitoring tools for device status.

**Files.** `apps/app_selftest/` updates, new system monitor app if needed, UI integration.

**Deps.** none (uses existing stark_diag component)

**AC.**
1. CPU information displays processor type, speed, and current load
2. Internal RAM monitor shows used/free heap with real-time updates
3. PSRAM monitor displays external memory usage statistics
4. Flash information shows partition layout and free space
5. Uptime counter tracks device operating time accurately
6. Task diagnostics lists all FreeRTOS tasks with priority and stack usage
7. Module manager shows status of all loaded firmware modules
8. System logs display recent events with severity levels
9. Firmware version displays current build information
10. Hardware self-test runs comprehensive system checks
11. Restart functionality reboots device cleanly
12. Safe mode boots minimal configuration for troubleshooting
13. Error history maintains log of past system errors

**Out of scope.** Remote monitoring or network-based status reporting.

---

## AKN-0026 — Settings Management

**Goal.** Provide comprehensive device settings interface for user customization.

**Files.** `apps/app_settings/` updates, UI integration.

**Deps.** none (uses existing stark_settings component)

**AC.**
1. Display settings allow brightness adjustment and theme selection
2. Sound settings configure buzzer volume and notification tones
3. Input settings adjust button debounce timing and long-press duration
4. Theme settings provide light/dark mode options with custom color schemes
5. Network settings manage Wi-Fi/BLE configuration parameters
6. Storage settings control SD card mount points and auto-mount behavior
7. Module settings enable/disable optional firmware modules
8. Developer settings expose advanced debugging options
9. Factory reset restores default settings with confirmation dialog

**Out of scope.** User account management or cloud-based settings sync.

---

# Phase 8: Final Polish & Release (Weeks 15-16)

## AKN-0027 — Comprehensive UI polish and integration testing

**Goal.** Refine all tool UIs for consistency, usability, and proper integration with the main menu system across all V1 features.

**Files.** All app/ files; `apps/` launcher updates; theme adjustments if needed.

**Deps.** AKN-0002 through AKN-0026

**AC.**
1. All tools have consistent UI patterns (scan → select → configure → execute → results)
2. Main menu properly categorizes all features under appropriate sections
3. Status indicators and progress displays work correctly across all tools
4. Error handling and user feedback are consistent and informative
5. Integration testing verifies all V1 features can be launched from main menu
6. Battery impact estimates displayed for power-intensive operations

**Out of scope.** New functionality (polish only).

---

## AKN-0028 — Complete documentation and user guide updates

**Goal.** Finalize comprehensive documentation for all V1 features including user guides, examples, safety information, and technical reference.

**Files.** `docs/` updates; README.md; PROJECT.md if needed; in-app help text.

**Deps.** AKN-0027

**AC.**
1. User guide includes step-by-step instructions for each V1 feature
2. Examples provided for common use cases (security testing, hardware diagnostics)
3. Safety and regulatory information included (RF transmission warnings, authorized testing notes)
4. Hardware requirements clearly documented (existing components only for V1)
5. Troubleshooting section addresses common issues across all features
6. All documentation reviewed for accuracy against implemented features

**Out of scope.** Video tutorials or external marketing materials.

---

# Notes

- Task IDs use AKN-XXXX prefix to distinguish from legacy STARK tasks
- Each task follows the pure core + thin port architecture pattern
- Host tests required for all pure logic; emulator/hardware tests for integration
- Update DECISIONS.md with ADRs if architectural deviations are needed
- Follow existing codebase conventions: C11, 4-space indent, snake_case, 100-column soft limit
