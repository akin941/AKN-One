# AKN ONE — V1 Attack Implementation Plan

This document provides comprehensive planning for implementing all V1 attack features. It is designed to be used by an implementation model to generate detailed tasks and code. Each section covers architecture, dependencies, testing strategy, and acceptance criteria.

## Overview

V1 transforms AKN ONE from a lab/education tool into a fully functional attack-oriented cyberdeck. All attacks use existing hardware (ESP32-S3 Wi-Fi/BLE radio, MFRC522 RFID reader) with no new component purchases required.

**Attack Categories:**
1. Wi-Fi Attacks (deauth, evil twin, packet injection, PMKID capture, WPS brute force)
2. Network Attacks (ARP spoofing, DNS spoofing, DHCP starvation)
3. Bluetooth/BLE Attacks (BLE spam/flooding, device enumeration)
4. RFID/NFC Attacks (card cloning/emulation, Mifare Classic attacks)
5. RF Jamming (2.4 GHz channel jamming)

---

## 1. Wi-Fi Attack Infrastructure

### Architecture

Wi-Fi attacks require the ESP32-S3 to operate in promiscuous mode and/or as an access point. The architecture follows a layered approach:

```
stark_wifi_attack/
├── core/           # Pure C attack logic (host-testable)
│   ├── deauth.c    # Deauthentication frame construction
│   ├── evil_twin.c # Evil twin AP management
│   ├── pmkid.c     # PMKID capture and parsing
│   └── wps.c       # WPS PIN brute force logic
├── port/           # ESP-IDF specific implementations
│   ├── wifi_tx.c   # Frame transmission via esp_wifi
│   ├── ap_mode.c   # Access point mode management
│   └── monitor.c   # Monitor/promiscuous mode handling
└── app/            # UI integration
    ├── deauth_app.c
    ├── evil_twin_app.c
    ├── pmkid_app.c
    └── wps_app.c
```

### Key Design Decisions

1. **Frame Construction**: Build 802.11 frames manually in pure C for maximum control and testability
2. **Monitor Mode**: Use ESP-IDF's `esp_wifi_set_promiscuous()` for packet capture
3. **AP Mode**: Switch to AP mode for evil twin attacks, with captive portal hosting
4. **MAC Spoofing**: Allow user to set custom MAC addresses for attacks

### Dependencies

- Existing Wi-Fi stack (ESP-IDF)
- SD card storage for captured data and scripts
- Display UI for attack configuration and results

---

## 2. Deauthentication Attack

### Goal
Force clients or APs to disconnect by sending deauthentication frames.

### Implementation Details

**Frame Construction:**
```c
// 802.11 Management Frame: Deauthentication
typedef struct {
    uint8_t frame_control[2];   // Type: Mgmt, Subtype: Deauth (0x0C)
    uint8_t duration[2];        // Duration/ID field
    uint8_t receiver_addr[6];   // RA: Target client or AP MAC
    uint8_t transmitter_addr[6];// TA: Source MAC (can be spoofed)
    uint8_t bssid[6];           // BSSID: AP's MAC address
    uint16_t reason_code;       // Reason code (e.g., 3 = Class 2 frame from nonassociated STA)
} deauth_frame_t;
```

**Attack Modes:**
1. **Targeted**: Send deauth to specific client/AP pair
2. **Broadcast**: Send deauth to all clients on a channel
3. **Continuous**: Repeat deauth frames at specified interval

**UI Flow:**
1. Scan for nearby networks (reuse existing Wi-Fi scan)
2. Select target network and optionally specific client
3. Configure attack parameters (duration, interval)
4. Start attack with confirmation
5. Show real-time status (frames sent, disconnections observed)

### Testing Strategy

**Host Tests:**
- Frame construction correctness (byte-level validation)
- MAC address parsing and formatting
- Attack parameter validation

**Emulator Tests:**
- Monitor mode packet capture simulation
- AP/client state transitions

**Hardware Tests:**
- Actual deauth against test network
- Verify client disconnection
- Measure attack effectiveness vs. distance

### Acceptance Criteria

1. Can construct valid 802.11 deauthentication frames with correct headers
2. Can target specific client/AP pairs or broadcast to all clients
3. Attack can be started, stopped, and configured through UI
4. Real-time feedback shows frames sent and observed disconnections
5. Works against WPA/WPA2 networks (verified on test network)

---

## 3. Evil Twin / Evil Portal Attack

### Goal
Create a rogue access point that mimics a legitimate network to capture credentials or inject content.

### Implementation Details

**AP Creation:**
```c
wifi_config_t config = {
    .ap = {
        .ssid = "Target_Network_Name",
        .ssid_len = 0,
        .channel = 6,
        .authmode = WIFI_AUTH_WPA2_PSK,
        .password = "optional_password",
        .max_connection = 4,
        .beacon_interval = 100
    }
};
esp_wifi_set_config(WIFI_IF_AP, &config);
```

**Captive Portal:**
- Host simple HTML page on ESP32 using HTTP server (ESP-IDF's `http_server` component)
- Page mimics popular login portals (Wi-Fi login, social media, etc.)
- Capture submitted credentials and store to SD card

**Attack Flow:**
1. User selects target network name to mimic
2. Configure captive portal template (built-in templates or custom HTML from SD)
3. Start evil twin AP
4. Monitor connected clients and captured data
5. Display captured credentials on screen and save to SD

**Built-in Portal Templates:**
- Generic Wi-Fi login page
- Social media login mimic
- Email service login mimic
- Custom template loader (from SD card)

### Testing Strategy

**Host Tests:**
- HTML template parsing and variable substitution
- Credential extraction from HTTP POST data
- URL encoding/decoding for captured data

**Emulator Tests:**
- AP mode configuration simulation
- Client connection handling logic

**Hardware Tests:**
- Create evil twin AP with test SSID
- Connect phone/laptop to verify association
- Submit credentials on captive portal and verify capture
- Test multiple simultaneous client connections

### Acceptance Criteria

1. Can create rogue AP with custom SSID, channel, and security settings
2. Captive portal serves HTML page to connected clients
3. Captured credentials are displayed on screen and saved to SD card
4. Multiple built-in portal templates available
5. Custom HTML templates can be loaded from SD card
6. Handles multiple simultaneous client connections (up to 4)

---

## 4. Packet Injection & Monitoring

### Goal
Inject custom packets into Wi-Fi networks and monitor traffic for analysis.

### Implementation Details

**Monitor Mode:**
```c
esp_wifi_set_promiscuous(WIFI_IF_STA, true);
esp_wifi_set_promiscuous_rx_cb(promiscuous_callback);
```

**Packet Injection:**
- Construct arbitrary 802.11 frames (management, control, data)
- Inject via `esp_wifi_80211_tx()` or monitor mode injection
- Support for custom payload data

**Monitoring Features:**
- Real-time packet capture and display
- Filter by frame type, source/destination MAC, SSID
- Save captured packets to SD card in PCAP-like format
- Basic protocol dissection (HTTP, DNS, TCP/IP headers)

### Testing Strategy

**Host Tests:**
- Frame parsing and dissection logic
- Packet filtering algorithms
- File format validation for saved captures

**Hardware Tests:**
- Capture real Wi-Fi traffic on test network
- Inject test packets and verify reception
- Validate captured data against known traffic patterns

### Acceptance Criteria

1. Can enter monitor/promiscuous mode and capture all nearby Wi-Fi traffic
2. Packet filtering by type, MAC address, and SSID works correctly
3. Custom packet injection with arbitrary payloads succeeds
4. Captured packets saved to SD card in documented format
5. Basic protocol dissection displays meaningful information on screen

---

## 5. PMKID Capture Attack

### Goal
Capture PMKID values from Wi-Fi networks for offline password cracking.

### Implementation Details

**PMKID Background:**
- PMKID = HMAC-SHA1(PMK, "PMK Name" + MAC(AP) + MAC(Supplicant))
- Sent during 4-way handshake or in EAPOL frames
- Can be captured without knowing the password
- Used for offline dictionary/brute-force attacks

**Capture Process:**
1. Enter monitor mode on target channel
2. Wait for EAPOL frames containing PMKID
3. Extract and parse PMKID value
4. Display and save to SD card with network info

**Frame Parsing:**
```c
// Look for EAPOL-Key frames (EAPOL type 3)
if (frame->type == MGMT && subtype == ACTION && 
    category == WLAN_CATEGORY_WPA && 
    eapol_type == EAPOL_KEY) {
    // Parse PMKID from key data
}
```

### Testing Strategy

**Host Tests:**
- EAPOL frame parsing logic
- PMKID extraction and validation
- File format for saved captures

**Hardware Tests:**
- Capture PMKID from test WPA/WPA2 network
- Verify captured value matches expected format
- Test against multiple networks simultaneously

### Acceptance Criteria

1. Can detect and capture EAPOL frames containing PMKID values
2. Correctly parses and extracts PMKID from frame data
3. Displays captured PMKID with associated network information (SSID, BSSID)
4. Saves captures to SD card in documented format compatible with cracking tools
5. Works against both WPA-PSK and WPA2-PSK networks

---

## 6. WPS PIN Brute Force Attack

### Goal
Brute-force WPS PIN codes to gain access to protected Wi-Fi networks.

### Implementation Details

**WPS Background:**
- WPS uses an 8-digit PIN (7 digits + 1 checksum)
- Vulnerable to brute-force due to split verification (first 4 digits, then last 3)
- Only ~11,000 combinations needed instead of 10 billion

**Attack Process:**
1. Detect WPS-enabled APs via probe responses or beacon frames
2. Send M1 message (WPS negotiation start)
3. Brute-force first 4 digits of PIN (send M3/M5 messages)
4. Once first half found, brute-force last 3 digits
5. Use discovered PIN to derive PSK and connect

**Rate Limiting Handling:**
- Implement backoff when AP locks out after failed attempts
- Randomize timing between attempts
- Support for "Pixie Dust" attack variant (if crypto libraries available)

### Testing Strategy

**Host Tests:**
- WPS message construction and parsing
- PIN checksum calculation
- Brute-force algorithm logic

**Hardware Tests:**
- Test against WPS-enabled router in lab environment
- Measure time to crack with known PIN
- Verify rate limiting handling works correctly

### Acceptance Criteria

1. Can detect WPS-enabled access points during scanning
2. Constructs valid WPS negotiation messages (M1-M8)
3. Brute-force algorithm correctly iterates through PIN space
4. Handles AP lockout/rate limiting with appropriate backoff
5. Successfully derives PSK from discovered PIN and connects to network
6. Displays progress and estimated time remaining during attack

---

## 7. Network Attack Infrastructure

### Architecture

Network attacks operate at Layer 2/3 on connected networks:

```
stark_net_attack/
├── core/           # Pure C attack logic
│   ├── arp.c       # ARP spoofing/poisoning
│   ├── dns.c       # DNS spoofing
│   └── dhcp.c      # DHCP starvation
├── port/           # ESP-IDF network stack integration
│   ├── eth.c       # Ethernet/Wi-Fi interface handling
│   └── packet.c    # Raw packet send/receive
└── app/            # UI integration
```

### Key Design Decisions

1. **Raw Socket Access**: Use ESP-IDF's socket API for raw packet manipulation
2. **Network Interface**: Attacks work on both Wi-Fi STA and Ethernet (if module present)
3. **Target Discovery**: ARP scanning to discover network hosts before attacks

---

## 8. ARP Spoofing/Poisoning Attack

### Goal
Insert attacker into communication between two hosts by poisoning their ARP caches.

### Implementation Details

**Attack Process:**
1. Discover target hosts via ARP scan
2. Send gratuitous ARP replies claiming victim's IP has attacker's MAC
3. Send spoofed ARP replies to gateway claiming victim's IP
4. Forward traffic between victims (optional MITM)
5. Capture and analyze forwarded traffic

**Frame Construction:**
```c
// ARP Reply: "IP X is at MAC Y"
typedef struct {
    uint16_t hw_type;      // 1 = Ethernet
    uint16_t proto_type;   // 0x0800 = IPv4
    uint8_t hw_len;        // 6
    uint8_t proto_len;     // 4
    uint16_t opcode;       // 2 = Reply
    uint8_t sender_mac[6];
    uint32_t sender_ip;
    uint8_t target_mac[6];
    uint32_t target_ip;
} arp_packet_t;
```

### Testing Strategy

**Host Tests:**
- ARP packet construction and parsing
- IP/MAC address manipulation logic

**Hardware Tests:**
- Test on isolated lab network with known hosts
- Verify ARP cache poisoning via `arp -a` on victims
- Confirm traffic interception works

### Acceptance Criteria

1. Can discover hosts on local network via ARP scanning
2. Constructs valid gratuitous ARP reply packets
3. Successfully poisons ARP caches of target hosts
4. Can optionally forward traffic between poisoned hosts (MITM mode)
5. Attack can be started, stopped, and targeted through UI

---

## 9. DNS Spoofing Attack

### Goal
Redirect users to attacker-controlled servers by providing fake DNS responses.

### Implementation Details

**Attack Process:**
1. Position as MITM via ARP spoofing (or run on gateway)
2. Intercept DNS queries from victims
3. Respond with fake IP addresses for targeted domains
4. Optionally host fake services at provided IPs

**DNS Response Construction:**
```c
// Simplified DNS response structure
typedef struct {
    uint16_t id;           // Match query ID
    uint16_t flags;        // 0x8180 = Standard response, no error
    uint16_t qdcount;      // Question count (1)
    uint16_t ancount;      // Answer count (1)
    // ... question section (copy from query)
    // ... answer section (fake A record)
} dns_response_t;
```

### Testing Strategy

**Host Tests:**
- DNS packet parsing and construction
- Domain name encoding/decoding
- Response ID matching logic

**Hardware Tests:**
- Test on lab network with controlled DNS queries
- Verify fake responses redirect traffic correctly
- Measure response time vs. legitimate DNS

### Acceptance Criteria

1. Can intercept DNS queries from target hosts
2. Constructs valid DNS responses with custom IP addresses
3. Response ID matches original query ID
4. Can target specific domains or spoof all DNS queries
5. Attack integrates with ARP spoofing for full MITM capability

---

## 10. DHCP Starvation Attack

### Goal
Exhaust DHCP server's address pool to prevent legitimate clients from obtaining addresses.

### Implementation Details

**Attack Process:**
1. Send rapid DHCPDISCOVER messages with different fake MAC addresses
2. Continue until DHCP server runs out of available leases
3. Optionally set up rogue DHCP server to provide bad configuration
4. Legitimate clients cannot obtain IP addresses → DoS

**DHCPDISCOVER Construction:**
```c
// DHCP Discover packet (simplified)
typedef struct {
    uint8_t op;            // 1 = Request
    uint8_t htype;         // 1 = Ethernet
    uint8_t hlen;          // 6
    // ... transaction ID, seconds, flags
    uint32_t ciaddr;       // Client IP (0 for discover)
    uint32_t yiaddr;       // Your IP (0)
    uint32_t siaddr;       // Server IP (0)
    uint32_t giaddr;       // Gateway IP (0)
    uint8_t chaddr[16];    // Client hardware address (fake MAC)
    // ... options including DHCP message type = 1 (Discover)
} dhcp_discover_t;
```

### Testing Strategy

**Host Tests:**
- DHCP packet construction with varying MAC addresses
- Transaction ID generation
- Option field encoding

**Hardware Tests:**
- Test against lab DHCP server with known address pool size
- Verify address exhaustion occurs
- Confirm legitimate clients cannot obtain addresses during attack

### Acceptance Criteria

1. Can generate DHCPDISCOVER packets with randomized fake MAC addresses
2. Attack rate is configurable (packets per second)
3. Successfully exhausts DHCP address pool on test network
4. Legitimate clients unable to obtain IP addresses during attack
5. Attack can be stopped and network recovers normally afterward

---

## 11. Bluetooth/BLE Attack Infrastructure

### Architecture

BLE attacks use ESP32-S3's built-in BLE controller:

```
stark_ble_attack/
├── core/           # Pure C attack logic
│   ├── spam.c      # BLE advertisement flooding
│   └── enum.c      # Device enumeration and analysis
├── port/           # ESP-IDF BLE stack integration
│   ├── adv.c       # Advertisement transmission
│   └── scan.c      # Scanning and discovery
└── app/            # UI integration
```

---

## 12. BLE Spam/Flooding Attack

### Goal
Overwhelm nearby BLE devices or scanners with excessive advertisements.

### Implementation Details

**Attack Types:**
1. **Advertisement Flooding**: Send rapid BLE advertisements to saturate airwaves
2. **Connection Flooding**: Initiate many connection attempts to target device
3. **UUID Spam**: Advertise random services/characteristics to confuse scanners

**Implementation:**
```c
// Create and send BLE advertisement
ble_adv_data_t adv_data = {
    .scan_resp = 0,
    .include_name = 1,
    .name_len = strlen("FakeDevice"),
    .name = (uint8_t*)"FakeDevice",
    // ... other fields
};

while (attack_running) {
    esp_ble_gap_start_advertising(&adv_params);
    vTaskDelay(10 / portTICK_PERIOD_MS);  // Rapid advertising
    esp_ble_gap_stop_advertising();
}
```

### Testing Strategy

**Host Tests:**
- Advertisement data construction and validation
- UUID generation logic

**Hardware Tests:**
- Measure advertisement rate with BLE scanner app on phone
- Verify nearby devices experience interference
- Test different flooding intensities

### Acceptance Criteria

1. Can generate and transmit BLE advertisements at configurable rates
2. Supports multiple flooding modes (adv spam, connection attempts, UUID spam)
3. Attack intensity is user-configurable through UI
4. Successfully interferes with normal BLE operation in test environment
5. Attack can be started, stopped, and monitored through UI

---

## 13. RFID/NFC Attack Infrastructure

### Architecture

RFID attacks use the existing MFRC522 reader/writer:

```
stark_rfid_attack/
├── core/           # Pure C attack logic
│   ├── clone.c     # Card cloning and emulation
│   └── mifare.c    # Mifare Classic specific attacks
├── port/           # MFRC522 driver integration (existing)
└── app/            # UI integration
```

### Key Design Decisions

1. **Reuse Existing Driver**: Build on top of existing `stark_nfc` component
2. **Card Database**: Store cloned card data in structured format on SD card
3. **Emulation Mode**: Use MFRC522's ability to emulate cards (if supported) or build software emulation

---

## 14. Card Cloning & Emulation Attack

### Goal
Copy RFID/NFC card data and emulate the original card for access control bypass.

### Implementation Details

**Cloning Process:**
1. Read target card UID, type, and all accessible sectors/blocks
2. Store complete card image to SD card with metadata (date, location, notes)
3. Write stored image to blank/rewritable card (Mifare Classic 1K/4K, Ultralight)

**Emulation Process:**
1. Load cloned card image from SD card
2. Configure MFRC522 or ESP32 to respond as emulated card
3. Present emulated card to reader for access control testing

**Supported Card Types:**
- Mifare Classic 1K/4K (most common for access control)
- Mifare Ultralight/Ultralight C
- ISO 14443-A compatible cards

### Testing Strategy

**Host Tests:**
- Card image format validation
- Sector/block data manipulation logic
- File I/O operations for card database

**Hardware Tests:**
- Clone real access control cards in lab environment
- Verify cloned cards work with original readers
- Test emulation against various reader types

### Acceptance Criteria

1. Can read complete data from Mifare Classic and Ultralight cards
2. Stores cloned card images to SD card with metadata
3. Can write stored images to blank/rewritable cards
4. Emulated cards successfully interact with test readers
5. Card database UI allows browsing, selecting, and managing cloned cards

---

## 15. Mifare Classic Nested Authentication Attack

### Goal
Implement the Mifare Classic nested authentication attack for key recovery over captured traces.

**Scope note:** The full computational nested attack is heavy; V1 implements a key-recovery path over captured authentication traces and simplified crypto operations, which is what the build capacity supports.

### Implementation Details

**Attack Concept:**
- Exploits nonce reuse in Mifare Classic authentication
- Requires two successful authentications to same sector
- Recovers key from known plaintext/ciphertext pairs

**Build-capacity approach:**
1. Use captured authentication traces recorded on target hardware
2. Walk the nested-authentication / key-recovery steps through the app UI
3. Perform key recovery over the captured trace using the supported crypto operations
4. Note real-world applicability and constraints

### Testing Strategy

**Host Tests:**
- Crypto operation correctness (XOR, bit manipulation)
- Authentication trace parsing logic
- Key-recovery output over captured traces

### Acceptance Criteria

1. Implements the nested authentication / key-recovery attack over captured traces
2. App UI walks each step and shows recovered keys
3. Shows theoretical key recovery with sample data
4. Provides context on real-world applicability and limitations
5. Clearly distinguishes between simulation and actual attack execution

---

## 16. RF Jamming Attack Infrastructure

### Architecture

RF jamming uses ESP32-S3's Wi-Fi radio to generate interference:

```
stark_rf_jam/
├── core/           # Pure C jamming logic
│   └── channel.c   # Channel selection and hopping
├── port/           # ESP-IDF RF transmission integration
│   └── tx.c        # Raw RF signal generation
└── app/            # UI integration
```

---

## 17. 2.4 GHz Channel Jamming Attack

### Goal
Disrupt Wi-Fi/BLE communications on specific channels or all channels.

### Implementation Details

**Jamming Techniques:**
1. **Channel-Specific**: Jam single channel with continuous transmission
2. **Channel Hopping**: Rapidly switch between channels to jam multiple
3. **Pulse Jamming**: Send periodic bursts of interference

**Implementation:**
```c
// Simple carrier wave jamming on specific channel
esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
while (jamming) {
    // Transmit continuous data or noise
    esp_wifi_80211_tx(WIFI_IF_STA, jam_frame, sizeof(jam_frame));
}
```

**Channel Coverage:**
- Wi-Fi channels 1-13 (2.4 GHz band)
- BLE uses same channels as Wi-Fi (channels 1, 6, 11 primarily)

### Testing Strategy

**Host Tests:**
- Channel selection and hopping logic
- Jamming pattern generation

**Hardware Tests:**
- Measure signal disruption on target channel with spectrum analyzer or Wi-Fi scanner
- Verify jamming effectiveness vs. distance
- Test impact on both Wi-Fi and BLE communications

### Acceptance Criteria

1. Can jam specific 2.4 GHz channels (1-13)
2. Supports channel hopping to jam multiple channels
3. Jamming intensity is user-configurable
4. Successfully disrupts Wi-Fi/BLE communications in test environment
5. Attack can be started, stopped, and monitored through UI

---

## Implementation Priority & Dependencies

### Phase 1: Foundation (Weeks 1-2)
1. Wi-Fi attack infrastructure setup
2. Deauthentication attack (simplest, validates architecture)
3. Packet monitoring/injection framework

### Phase 2: Advanced Wi-Fi Attacks (Weeks 3-4)
4. Evil twin/evil portal attack
5. PMKID capture attack
6. WPS PIN brute force attack

### Phase 3: Network Attacks (Weeks 5-6)
7. ARP spoofing/poisoning attack
8. DNS spoofing attack
9. DHCP starvation attack

### Phase 4: BLE & RFID Attacks (Weeks 7-8)
10. BLE spam/flooding attack
11. Card cloning/emulation attack
12. Mifare Classic nested authentication attack (key recovery)

### Phase 5: RF Jamming & Polish (Weeks 9-10)
13. 2.4 GHz channel jamming attack
14. UI polish and integration testing
15. Documentation and user guide updates

---

## Testing Strategy Overview

### Host Tests (Pure C Logic)
- Frame/packet construction and parsing
- Algorithm correctness (brute force, crypto operations)
- Data structure validation
- File format handling

### Emulator Tests (ESP-IDF Integration)
- Wi-Fi/BLE stack interaction simulation
- Network interface configuration
- Task scheduling and concurrency

### Hardware Tests (Real World Validation)
- Actual attack execution against test targets
- Range and effectiveness measurements
- User experience validation
- Battery impact assessment

---

## Risk Assessment & Mitigation

| Risk | Impact | Mitigation |
|------|--------|------------|
| ESP-IDF Wi-Fi API limitations | Some attacks may not be possible | Research alternative approaches, use raw socket access where needed |
| Regulatory compliance (RF transmission) | Legal issues in some regions | Document power levels, provide user warnings, limit to authorized testing |
| Battery drain during attacks | Reduced device usability | Implement power management, show battery impact estimates |
| Attack detection by targets | Reduced effectiveness | Implement stealth modes, randomize timing, use realistic traffic patterns |
| UI complexity for attack configuration | Poor user experience | Provide guided workflows, presets for common attacks, clear feedback |

---

## Success Metrics

1. **Functional**: All 13 attack types work as specified against test targets
2. **Usability**: Average user can execute basic attacks within 5 minutes of reading documentation
3. **Reliability**: Attacks succeed >90% of the time under controlled conditions
4. **Performance**: Attack execution overhead <10% of total operation time
5. **Documentation**: Complete user guide with examples for each attack type

---

## Notes for Implementation Model

- Follow existing codebase conventions (C11, 4-space indent, snake_case)
- Use pure C cores with ESP-IDF ports following established patterns
- All new components must pass layer checking (`scripts/check_layers.py`)
- Host tests required for all pure logic; emulator tests for integration
- Update TASKS.md with detailed implementation tasks as work progresses
- Document any deviations from this plan in DECISIONS.md as ADRs