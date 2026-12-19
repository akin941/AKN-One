# AKN Node Protocol v1/v2/v3 (ESP-NOW helper node)

AKN-0029, ADR-0076 (v1 Wi-Fi); AKN-0031, ADR-0078 (v2 BLE second radio); AKN-0032,
ADR-0079 (v2 passive PMKID/handshake capture); AKN-0036, ADR-0084 (v3 optional RC522
NFC read + IR capture/transmit). Pure implementation:
`components/akn_node_proto/node_proto.c` + `include/node_proto.h` (no ESP-IDF headers;
host-tested in `test/host/test_node_proto.c`). Node firmware: `node/` (ESP32-C3, target
`esp32c3`). The AKN main-side Node Link that speaks this protocol is AKN-0030
(`components/akn_node_link`, `Node: Link` app).

Version 3 is backward compatible: the original Wi-Fi types 1..12 still go on the wire with
version **1** (byte-for-byte the v1 frame), the BLE types 13..16 plus the passive PMKID types
17..20 carry version **2**, and the optional NFC/IR helper types 21..25 carry version **3**.
The decoder accepts versions 1..3 and rejects a frame whose version is below the minimum for
its type (a v1 frame with a BLE type, a v2 frame with an NFC type, or a version 0/4 frame).

> **Security note — ESP-NOW is unencrypted.** This protocol has no session, no key, no
> authentication and no replay window; any device on the control channel that knows this
> format can send commands. It is for an isolated lab channel with the owner's own devices
> only. *"ESP-NOW şifresizdir; lab ağı, yabancı cihazla çalıştırma."* (ESP-NOW is plain;
> run it on a lab network, never with foreign devices.)

---

## 1. Frame format

One ESP-NOW payload carries exactly one frame. Multi-byte fields are **big-endian**.
ESP-NOW payload maximum is 250 octets (the IDF limit), so the whole frame is ≤ 250 octets.

| Octet | Size | Field | Notes |
| --- | --- | --- | --- |
| 0..3 | 4 | magic | `"AKN2"` = `41 4B 4E 32` |
| 4 | 1 | version | `0x01` for types 1..12; `0x02` for types 13..20; `0x03` for types 21..25 (`type_min_version`) |
| 5 | 1 | type | `node_msg_type_t`, 1..25; other values are refused |
| 6 | 1 | flags | `NODE_PROTO_FLAG_NONE = 0x00`, `NODE_PROTO_FLAG_REPLY = 0x01` (informational) |
| 7..8 | 2 | node_id | `0` = any node (broadcast target for a command); otherwise the target node id (node default is 1) |
| 9..10 | 2 | seq | request/response correlation, echoed in the reply |
| 11..12 | 2 | length | payload length, 0..235 (`NODE_PROTO_MAX_PAYLOAD`) |
| 13..13+length-1 | length | payload | message-specific, see §3 |
| 13+length..14+length | 2 | CRC16-CCITT | big-endian, over header + payload (`octets 0..12+length`) |

Constants: `NODE_PROTO_HDR_LEN = 13`, `NODE_PROTO_CRC_LEN = 2`, `NODE_PROTO_MAX_PAYLOAD = 235`,
`NODE_PROTO_MAX_FRAME = 250`.

**CRC:** CRC16-CCITT, polynomial `0x1021`, init `0xFFFF`, no reflection, no final XOR
(check value `"123456789"` → `0x29B1`). It is an integrity check, not a security mechanism.

**Decode rules (strict):**
- `NULL` pointer, length < 15 or > 250 → `AKN_ERR_INVALID_ARG`;
- wrong magic, version outside 1..3, or version below the type's minimum (v1 frame with a
  BLE/PMKID/NFC/IR type, v2 frame with an NFC/IR type) → `AKN_ERR_INVALID_ARG`;
- `length` does not match `in_len - 15` (truncated or trailing bytes) or `length > 235` →
  `AKN_ERR_INVALID_ARG`;
- unknown `type` → `AKN_ERR_NOT_SUPPORTED` (checked before CRC and version);
- CRC mismatch → `AKN_ERR_IO`;
- typed payload decoders check the exact expected payload length and all field bounds; a
  mismatch or out-of-range value → `AKN_ERR_INVALID_ARG`.

The node **drops** corrupt/undecodable frames and frames addressed to another node
(`node_id != 0` and `node_id != own node_id`) without replying. A valid command with a bad
argument gets an `ERROR` reply; a command that is a reply type (PONG, STATUS, SCAN_RESULT,
DEAUTH_DONE, ACK, ERROR) is ignored.

---

## 2. Message types

| Value | Name | Direction | Payload |
| --- | --- | --- | --- |
| 1 | `PING` | main → node | empty |
| 2 | `PONG` | node → main | `uptime_ms` u32 |
| 3 | `STATUS_REQ` | main → node | empty |
| 4 | `STATUS` | node → main | `uptime_ms` u32, `channel` u8, `last_error` u8, `tx_ok` u32, `tx_err` u32 |
| 5 | `SCAN_REQ` | main → node | empty |
| 6 | `SCAN_RESULT` | node → main | `chunk_idx` u8, `chunk_total` u8, `count` u8, records (`count` × record) |
| 7 | `DEAUTH_REQ` | main → node | `bssid` 6, `client` 6, `flags` u8, `channel` u8, `reason` u8, `duration_ms` u16, `interval_ms` u16 |
| 8 | `DEAUTH_DONE` | node → main | `sent` u32, `tx_ok` u32, `tx_err` u32, `reason` u8 |
| 9 | `BEACON_START` | main → node | `channel` u8, `interval_ms` u16, `ssid_count` u8, entries (`ssid_count` × (`ssid_len` u8 + SSID bytes)) |
| 10 | `BEACON_STOP` | main → node | empty |
| 11 | `ACK` | node → main | `acked_type` u8, `status` u8 |
| 12 | `ERROR` | node → main | `code` u16 |
| 13 | `BLE_SCAN_REQ` | main → node | `duration_s` u8 (v2) |
| 14 | `BLE_SCAN_RESULT` | node → main | `chunk_idx` u8, `chunk_total` u8, `count` u8, records (v2) |
| 15 | `BLE_ADV_START` | main → node | `channel` u8, `mode` u8, `interval_ms` u16, `duration_s` u8 (v2) |
| 16 | `BLE_ADV_STOP` | main → node | empty (v2) |
| 17 | `PMKID_START` | main → node | `channel` u8 (1..14), `duration_s` u8 (5..60) (v2) |
| 18 | `PMKID_RESULT` | node → main | `chunk_idx` u8, `chunk_total` u8, `total_len` u16, `kind` u8, `ssid_len` u8, `ssid`, `bssid` 6, line bytes (v2) |
| 19 | `PMKID_STOP` | main → node | empty (v2) |
| 20 | `PMKID_DONE` | node → main | `rx_frames` u32, `eapol_frames` u32, `pmkid_count` u8, `hs_count` u8, `tx_err` u32, `rx_err` u32, `stop_reason` u8 (v2) |
| 21 | `NFC_REQ` | main → node | `timeout_s` u8 (1..5 s) (v3) |
| 22 | `NFC_RESULT` | node → main | `chunk_idx` u8, `chunk_total` u8 (1..4), `total_len` u16 (6..16), `data_len` u8, chunk bytes of the tag record (`found`, `uid_len`+UID, ATQA u16, SAK u8, card type code) (v3) |
| 23 | `IR_CAPTURE_REQ` | main → node | `duration_s` u8 (2..10 s) (v3) |
| 24 | `IR_CAPTURE_RESULT` | node → main | `protocol` u8, `flags` u8, `addr_bits` u8, `cmd_bits` u8, `address` u16, `command` u16, `raw_count` u16, `line_len` u8, summary line bytes (v3) |
| 25 | `IR_SEND_REQ` | main → node | `protocol` u8 (1..7), `flags` u8 (bit0 toggle), `address` u16, `command` u16, `repeats` u8 (1..3) (v3) |

Replies carry `flags = NODE_PROTO_FLAG_REPLY` and echo the request `seq`. The node sets
`node_id` to its own id in replies.

### Error codes (`node_err_code_t`, u16 in `ERROR`, u8 in `ACK.status`)

| Value | Name | Meaning |
| --- | --- | --- |
| 0 | `NODE_ERR_NONE` | no error |
| 1 | `NODE_ERR_BAD_FRAME` | frame could not be decoded |
| 2 | `NODE_ERR_INVALID_ARG` | request payload failed validation |
| 3 | `NODE_ERR_BUSY` | another operation (deauth/beacon/BLE adv/PMKID capture/NFC read/IR capture or send, or Wi-Fi vs BLE single-radio conflict) is running |
| 4 | `NODE_ERR_RADIO` | radio/scan/configuration failure |
| 5 | `NODE_ERR_UNSUPPORTED` | message type not supported |
| 6 | `NODE_ERR_NOT_RUNNING` | `BEACON_STOP` / `BLE_ADV_STOP` / `PMKID_STOP` when nothing is running |

`STATUS.last_error` holds the last error code the node sent (0 after boot).

---

## 3. Payload layouts

### PONG (4 octets)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | `uptime_ms` u32 (node uptime since boot) |

### STATUS (14 octets)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | `uptime_ms` u32 |
| 4 | 1 | `channel` u8 — current radio channel (1..14) |
| 5 | 1 | `last_error` u8 (`node_err_code_t`) |
| 6 | 4 | `tx_ok` u32 — successful raw 802.11 TX count (radio counter) |
| 10 | 4 | `tx_err` u32 — failed raw 802.11 TX count |

No temperature, no RSSI, no heap in STATUS (v1).

### SCAN_RESULT (3 + records)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `chunk_idx` u8 (0-based) |
| 1 | 1 | `chunk_total` u8 (≥ 1) |
| 2 | 1 | `count` u8 (0..6; 0 only for an empty scan, one chunk with `count = 0`) |
| 3 | ... | `count` records |

Record (variable length):

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 6 | `bssid` (AP MAC) |
| 6 | 1 | `channel` u8 (1..14) |
| 7 | 1 | `rssi` i8 (dBm) |
| 8 | 1 | `flags` u8 — bit 0 `NODE_SCAN_FLAG_PRIVACY` (AP has privacy/auth), other bits 0 |
| 9 | 1 | `ssid_len` u8 (0..32) |
| 10 | `ssid_len` | `ssid` bytes |

**Chunk limits:** at most `NODE_PROTO_SCAN_CHUNK_APS = 6` records per chunk **and** payload ≤ 235
octets. Six records with full 32-byte SSIDs would be 3 + 6 × 42 = 255 octets and do not fit,
so the encoder refuses it and the node packs greedily: a chunk ends when the next record would
exceed 235 octets or when 6 records are already in it. A scan returns at most
`NODE_PROTO_SCAN_MAX_APS = 32` APs. The main side must accept a variable number of chunks and
must not assume fixed chunk sizes.

### DEAUTH_REQ (19 octets)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 6 | `bssid` — unicast, not all-zero, not broadcast, first octet bit 0 = 0 |
| 6 | 6 | `client` — ignored when `broadcast`; otherwise unicast, not all-zero, not equal to `bssid` |
| 12 | 1 | `flags` — bit 0 = `broadcast` (deauth to broadcast, i.e. from BSSID to all); other bits must be 0 |
| 13 | 1 | `channel` u8 (1..14) |
| 14 | 1 | `reason` u8 (non-zero; 802.11 reason code, e.g. 7) |
| 15 | 2 | `duration_ms` u16 (100..3000) |
| 17 | 2 | `interval_ms` u16 (20..500) |

The node tunes to `channel`, sends a deauth every `interval_ms` until `duration_ms` elapses,
then restores its control channel and sends `DEAUTH_DONE` with the request `seq`.

### DEAUTH_DONE (13 octets)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | `sent` u32 — frames attempted |
| 4 | 4 | `tx_ok` u32 |
| 8 | 4 | `tx_err` u32 |
| 12 | 1 | `reason` u8 — 0 `COMPLETED`, 1 `ERROR`, 2 `ABORTED` |

### BEACON_START (4 + entries)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `channel` u8 (1..14) |
| 1 | 2 | `interval_ms` u16 (20..1000) |
| 3 | 1 | `ssid_count` u8 (1..4, `NODE_PROTO_BEACON_MAX_SSIDS`) |
| 4 | ... | `ssid_count` entries of `ssid_len` u8 (0..32) + `ssid` bytes |

The whole payload must still fit in 235 octets. The node tunes to `channel`, sends one beacon
per interval cycling through the SSIDs (BSSIDs `02:41:4B:4E:00:<index>`; the 802.11 Beacon Interval field inside the frame is the fixed 100 TU, `interval_ms` is the node's send schedule), replies
`ACK(BEACON_START, NONE)`, and stops automatically after
`NODE_PROTO_BEACON_MAX_DURATION_MS = 60000` ms, restoring the control channel. `BEACON_STOP`
restores the control channel and replies `ACK(BEACON_STOP, NONE)`; when no beacon is running
it replies `ACK(BEACON_STOP, NODE_ERR_NOT_RUNNING)`.

### BLE_SCAN_REQ (1 octet)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `duration_s` u8 (1..5) — passive BLE scan duration |

### BLE_SCAN_RESULT (3 + records)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `chunk_idx` u8 (0-based) |
| 1 | 1 | `chunk_total` u8 (1..24) |
| 2 | 1 | `count` u8 (0..6; 0 only for an empty scan, one chunk with `count = 0`) |
| 3 | ... | `count` records |

Record (variable length):

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 6 | `addr` — BLE device address (6 octets, on-air order) |
| 6 | 1 | `addr_type` u8 (0..3: public / random / public identity / random identity as reported by NimBLE) |
| 7 | 1 | `rssi` i8 (dBm) |
| 8 | 1 | `adv_len` u8 (0..31) |
| 9 | `adv_len` | `adv` bytes — raw Advertising Data AD structures (no PDU header); name/UUID/manufacturer/beacon fields are parsed on the main side with the existing `akn_ble` `ble_adv` parser |

The node keeps at most `NODE_PROTO_BLE_SCAN_MAX_DEVICES = 24` devices (first seen, duplicate
addresses merged with latest RSSI/AD) and packs greedily: at most
`NODE_PROTO_BLE_SCAN_CHUNK_RECORDS = 6` records per chunk **and** payload ≤ 235 octets.
The decoder refuses `addr_type > 3`, `adv_len > 31`, `chunk_total == 0` / `> 24`,
`chunk_idx >= chunk_total`, `count > 6`, and a payload whose length is not exactly the sum of
the records.

### BLE_ADV_START (5 octets) / BLE_ADV_STOP (0 octets)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `channel` u8 — `0` = all advertising channels (37+38+39), `37`/`38`/`39` single |
| 1 | 1 | `mode` u8 — 1 `FLOOD` (ADV flood), 2 `UUID_SPAM`, 3 `NAME_SPOOF`, 4 `IBEACON`, 5 `EDDYSTONE` |
| 2 | 2 | `interval_ms` u16 (100..1000) — advertising interval |
| 4 | 1 | `duration_s` u8 (5..60) — the node stops automatically after `duration_s` (maximum 60 s) |

The node replies `ACK(BLE_ADV_START, NONE)` after the advertisement is running, or
`ERROR(INVALID_ARG)` / `ERROR(BUSY)` / `ERROR(RADIO)`. Advertisements are non-connectable and
non-discoverable (broadcaster only). `BLE_ADV_STOP` (empty payload) replies
`ACK(BLE_ADV_STOP, NONE)`, or `ACK(BLE_ADV_STOP, NOT_RUNNING)` when nothing is running, or
`ERROR(BUSY)` while a Wi-Fi operation owns the radio.

### PMKID_START (2 octets)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `channel` u8 (1..14) |
| 1 | 1 | `duration_s` u8 (5..60) |

**Passive only:** the node does not send deauth, association or any other 802.11 frame in
this message set. It accepts the request on its control channel, replies
`ACK(PMKID_START, NONE)` (or `ERROR(INVALID_ARG)` / `ERROR(BUSY)`), then arms promiscuous RX
(management + data + control filter, bounded queue) and tunes to `channel` on the next loop
tick. The capture runs for `duration_s`, ends on `PMKID_STOP`, and restores the control
channel afterwards. While a capture is active every other command (SCAN/DEAUTH/BEACON/BLE)
gets `ERROR(BUSY)`; a PMKID_START while any operation is active also gets `ERROR(BUSY)`.

### PMKID_RESULT (12 + `ssid_len` + chunk bytes)

A `WPA*01*`/`WPA*02*` hashcat 22000 line can exceed the 235-octet payload, so each new finding
is sent as `chunk_total` fragments in order (`chunk_idx` 0..`chunk_total-1`).

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `chunk_idx` u8 (0-based) |
| 1 | 1 | `chunk_total` u8 (1..16) |
| 2 | 2 | `total_len` u16 (full 22000 line length, 1..1400) |
| 4 | 1 | `kind` u8 — 1 `PMKID`, 2 `HS` (4-way handshake) |
| 5 | 1 | `ssid_len` u8 (0..32; 0 when the SSID was not observed) |
| 6 | `ssid_len` | `ssid` bytes (learned from beacons/probe responses on the capture channel) |
| 6+`ssid_len` | 6 | `bssid` (AP MAC) |
| 12+`ssid_len` | ... | that chunk's bytes of the 22000 line (at least 1, ≤ 191 with a 32-byte SSID) |

Bounds: `chunk_total` 1..16, `chunk_idx < chunk_total`, `total_len` 1..1400,
`chunk_total <= total_len`, `chunk_idx + data_len <= total_len`, exact payload length; the
encoder refuses anything larger than 235 payload octets (a 32-byte SSID leaves 191 line
bytes per chunk, so a 1400-byte line needs 8 chunks). Every chunk repeats the same header;
the main side reassembles fragments strictly in order (a gap, duplicate/overlap or header
mismatch is an error) and keeps at most 16 findings per capture.

### PMKID_DONE (19 octets)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | `rx_frames` u32 — 802.11 frames consumed from the promiscuous queue |
| 4 | 4 | `eapol_frames` u32 — well-formed EAPOL-Key frames parsed |
| 8 | 1 | `pmkid_count` u8 (0..16 stored findings) |
| 9 | 1 | `hs_count` u8 (0..16 stored findings) |
| 10 | 4 | `tx_err` u32 — failed ESP-NOW sends of result/done frames |
| 14 | 4 | `rx_err` u32 — dropped promiscuous frames (queue overflow / oversized) |
| 18 | 1 | `stop_reason` u8 — 0 `COMPLETED` (duration elapsed), 1 `STOPPED` (PMKID_STOP), 2 `ERROR` (tune failure), 3 `ABORTED` |

The node sends `PMKID_DONE` on the capture channel **before** restoring its control channel,
so the main side receives it while tuned to the capture channel.

### PMKID_STOP (0 octets)

`PMKID_STOP` (empty payload) ends an active capture: the node stops promiscuous RX, sends
`PMKID_DONE(..., STOPPED)` with the stop request's `seq` on the capture channel, then restores
its control channel. When no capture is active it replies
`ACK(PMKID_STOP, NOT_RUNNING)`; while another operation is active it replies `ERROR(BUSY)`.
`PMKID_START` is acknowledged on the control channel by `ACK(PMKID_START, NONE)` before the
node tunes; result chunks and the duration-expiry `PMKID_DONE` echo the `PMKID_START` `seq`.

### NFC_REQ (1 octet) / NFC_RESULT (5 + chunk bytes)

`NFC_REQ`: `timeout_s` u8 (1..5 s). The node polls the optional RC522 (WUPA, anticollision,
SELECT over the cascade levels) until a tag answers or `timeout_s` elapses; the RF field is
off between reads. The answer is one tag record sent in `chunk_total` (1..4) ordered
`NFC_RESULT` chunks (the 16-byte record fits one chunk in practice; the main side still
reassembles chunks strictly in order and accepts at most `NODE_LINK_NFC_MAX_RECORDS = 1`
record per read).

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `chunk_idx` u8 (0-based) |
| 1 | 1 | `chunk_total` u8 (1..4) |
| 2 | 2 | `total_len` u16 — record length `6 + uid_len` (6..16) |
| 4 | 1 | `data_len` u8 (1..230; total payload ≤ 235) |
| 5 | `data_len` | that chunk's bytes of the tag record |

Tag record (`node_nfc_tag_t`, 6..16 octets):

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `found` u8 — 0 = no tag before the timeout, 1 = a tag answered |
| 1 | 1 | `uid_len` u8 (0..10; 0 when `found = 0`) |
| 2 | `uid_len` | `uid` bytes (4, 7 or 10 bytes for ISO14443A) |
| 2+`uid_len` | 2 | `atqa` u16 — SENS_RES, big-endian as in `nfc_tag_t` |
| 4+`uid_len` | 1 | `sak` u8 — SEL_RES |
| 5+`uid_len` | 1 | `type` u8 — `node_nfc_type_t` (0 unknown, 1 NTAG213, 2 NTAG215, 3 NTAG216, 4 Ultralight, 5 Type 2, 6 Classic Mini, 7 Classic 1K, 8 Classic 4K, 9 ISO-DEP) |

Bounds: `chunk_total` 1..4, `chunk_idx < chunk_total`, `total_len` 6..16,
`chunk_total <= total_len`, `chunk_idx + data_len <= total_len`, exact payload length; the
record decoder requires `len == 6 + uid_len`, `uid_len <= 10`, `type <= 9` and an all-zero
ATQA/SAK/type with `uid_len = 0` when `found = 0`. The node answers `ERROR(INVALID_ARG)` for
a bad request, `ERROR(RADIO)` when the SPI bus or the RC522 does not answer, and
`ERROR(BUSY)` while another node operation is active.

### IR_CAPTURE_REQ (1 octet) / IR_CAPTURE_RESULT (11 + line bytes)

`IR_CAPTURE_REQ`: `duration_s` u8 (2..10 s). The node listens on its RMT RX channel for one
frame up to `duration_s` and decodes it with the existing pure NEC/NECX/RC5/RC6/SIRC12/15/20
decoders (raw timings at most `IR_MAX_DURATIONS = 256`).

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `protocol` u8 — 0 RAW, 1 NEC, 2 NECX, 3 RC5, 4 RC6, 5 SIRC12, 6 SIRC15, 7 SIRC20 |
| 1 | 1 | `flags` u8 — bit 0 `repeat`, bit 1 `toggle`, other bits 0 |
| 2 | 1 | `addr_bits` u8 (0..16) |
| 3 | 1 | `cmd_bits` u8 (0..16) |
| 4 | 2 | `address` u16 (must fit in `addr_bits`) |
| 6 | 2 | `command` u16 (must fit in `cmd_bits`) |
| 8 | 2 | `raw_count` u16 (0..256; bounded raw pulse count) |
| 10 | 1 | `line_len` u8 (0..64) |
| 11 | `line_len` | printable ASCII summary generated by the node (e.g. `NEC addr=0x0010 cmd=0x12`, `RAW n=68` or `no signal`); informational |

When nothing is received the node replies with `protocol = RAW`, `raw_count = 0`, line
`no signal`. Bounds: protocol 0..7, flags only bits 0..1, `addr_bits/cmd_bits <= 16`, fields
fit their bit widths, `raw_count <= 256`, `line_len <= 64`, line bytes 0x20..0x7E, exact
payload length ≤ 235. The node answers `ERROR(INVALID_ARG)` for bad bounds, `ERROR(RADIO)` on
an RMT failure and `ERROR(BUSY)` while another node operation is active.

### IR_SEND_REQ (7 octets)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | `protocol` u8 — 1..7 (NEC, NECX, RC5, RC6, SIRC12/15/20; RAW has no timings to send) |
| 1 | 1 | `flags` u8 — bit 0 `toggle` (RC5/RC6), other bits 0 |
| 2 | 2 | `address` u16 — must fit the protocol width (NEC 8, NECX 16, RC5 5, RC6 8, SIRC12 5, SIRC15 8, SIRC20 13) |
| 4 | 2 | `command` u16 — must fit the protocol width (8 for NEC/NECX/RC6, 7 for RC5/SIRC) |
| 6 | 1 | `repeats` u8 — total frames sent, 1..3 |

The node encodes the frame with the existing pure `ir_encode` and checks it through the pure
tx gate (`ir_tx_check`: 1..3 frames, ≤ 1 s of signal together, 30–60 kHz carrier; the gate
receives `repeats - 1` extra frames), then transmits on RMT. It replies
`ACK(IR_SEND_REQ, NONE)` on success, `ERROR(INVALID_ARG)` for a rejected frame/timing,
`ERROR(BUSY)` while another node operation is active, or `ERROR(RADIO)` on an RMT failure.

**NFC/IR concurrency decision (v3).** NFC (SPI2) and IR (RMT) share neither the 2.4 GHz radio
nor each other's bus, but the C3 node command loop is single-threaded and a bounded NFC read
(up to 5 s) or IR capture (up to 10 s) blocks it, which would starve the tick-driven deauth/
beacon/BLE/PKMID timers and ESP-NOW receive path. The node therefore **serialises** NFC/IR
with the radio commands: `NFC_REQ`, `IR_CAPTURE_REQ` and `IR_SEND_REQ` get `ERROR(BUSY)` while
any operation (scan/deauth/beacon/BLE adv/PMKID) is active, and radio commands are
unreachable while a blocking NFC/IR command runs (the same single-command rule as the
blocking scans). No data cache or channel change is involved; boot initialises no peripheral
(SPI/RMT are opened lazily on the first command). There are no STOP messages for NFC/IR: the
operation is bounded by the request (NFC timeout 1..5 s, IR capture duration 2..10 s, IR send
≤ 1 s of signal).

### ACK (2 octets) / ERROR (2 octets)

`ACK`: `acked_type` u8 (a valid command type), `status` u8 (`node_err_code_t`).
`ERROR`: `code` u16 (`node_err_code_t`).

---

## 4. Limits (single source: `node_proto.h`)

| Limit | Value |
| --- | --- |
| Max frame / payload | 250 / 235 octets |
| Header / CRC | 13 / 2 octets |
| Scan max APs | 32 |
| Scan records per chunk | 6 (and payload ≤ 235) |
| Scan timeout | 3000 ms (blocking active scan in unassociated STA) |
| Beacon max SSIDs | 4 (each ≤ 32 octets) |
| Beacon interval | 20..1000 ms |
| Beacon max duration | 60000 ms (auto-stop) |
| Deauth duration | 100..3000 ms |
| Deauth interval | 20..500 ms |
| Channel | 1..14 |
| SSID length | 0..32 |
| BLE scan duration | 1..5 s (passive) |
| BLE scan max devices / records per chunk | 24 / 6 (and payload ≤ 235) |
| BLE adv data | ≤ 31 octets per device |
| BLE addr_type | 0..3 |
| BLE adv channels | 0 (all) / 37 / 38 / 39 |
| BLE adv modes | 1..5 (FLOOD, UUID_SPAM, NAME_SPOOF, IBEACON, EDDYSTONE) |
| BLE adv interval | 100..1000 ms |
| BLE adv max duration | 5..60 s (node auto-stop at 60 s) |
| PMKID duration | 5..60 s (passive) |
| PMKID max findings / chunks / line | 16 / 16 / 1400 octets |
| PMKID chunk line bytes | ≤ 235 − 12 − SSID length (≤ 191 with a 32-byte SSID) |
| PMKID RX queue / frame | 8 frames / 600 octets per frame, promiscuous MGMT+DATA+CTRL |
| NFC timeout | 1..5 s (node polls until a tag answers or the timeout elapses) |
| NFC UID / record / chunks | ≤ 10 bytes / 6..16 bytes / 1..4 chunks, ≤ 1 record per read |
| NFC type code | 0..9 (matches `nfc_tech_t`) |
| IR capture duration / raw count | 2..10 s / ≤ 256 durations |
| IR line / flags / bits | ≤ 64 printable ASCII / bits 0..1 / `addr_bits`,`cmd_bits` ≤ 16 |
| IR send protocol / repeats | 1..7 / 1..3 total frames, ≤ 1 s of signal, 30..60 kHz |
| ESP-NOW peer | broadcast (`FF:FF:FF:FF:FF:FF`), channel 0 = current Wi-Fi channel |

---

## 5. Channel model (important)

ESP-NOW is carried on the node's current Wi-Fi channel. The node boots on a **control channel**
(channel 1), with the radio in **unassociated `WIFI_MODE_STA`** started and **no TX at boot**.
For `DEAUTH_REQ` and `BEACON_START` the node saves the control channel, calls
`esp_wifi_set_channel(request.channel)` for the run, and restores the control channel when
the run ends (before sending `DEAUTH_DONE`, or on `BEACON_STOP` / auto-stop). `SCAN_REQ` runs
a blocking active scan with 20..120 ms active per-channel time (a 13-channel scan stays under
the 3 s `NODE_PROTO_SCAN_TIMEOUT_MS` bound) and restores the control channel before sending the results.
a blocking active scan (≤ 3 s) and restores the control channel before sending the results.
Consequences:

- the main device must be on the node's control channel to exchange ESP-NOW frames; during a
  deauth/beacon run the node is on the operation channel and cannot receive ESP-NOW;
- a scan's results and the final `DEAUTH_DONE` are sent after the node is back on the control
  channel;
- there is no mid-run cancel of a deauth in v1: it ends at `duration_ms`.

**PMKID channel handoff (AKN-0032).** The node acknowledges `PMKID_START` on its control
channel, then tunes to the requested capture channel for the whole run (passive promiscuous
RX, plus ESP-NOW results and `PMKID_STOP` on that channel). The main side must switch its
Node Link radio to the capture channel after the START ACK (the Node app does this via
`akn_node_link_set_channel`) and back to the control channel after `PMKID_DONE`, which the
node sends on the capture channel before restoring its own control channel. If the main side
leaves the capture running (app exit), the node finishes at `duration_s`, sends its DONE to
nobody, stops promiscuous RX and restores its control channel.

**Single radio — Wi-Fi and BLE never run together.** The ESP32-C3 shares one 2.4 GHz radio
between Wi-Fi (ESP-NOW/802.11) and BLE (NimBLE observer/broadcaster). Wi-Fi commands
(SCAN_REQ, DEAUTH_REQ, BEACON_START) and BLE commands (BLE_SCAN_REQ, BLE_ADV_START) are
mutually exclusive: while a Wi-Fi operation (deauth/beacon) is active the node answers
`BLE_SCAN_REQ` / `BLE_ADV_START` / `BLE_ADV_STOP` with `ERROR(BUSY)`; while BLE adv is active
(`node_ble_adv_active()`) the node answers `SCAN_REQ` / `DEAUTH_REQ` / `BEACON_START` with
`ERROR(BUSY)`. `BLE_SCAN_REQ` is a blocking 1..5 s passive scan (same pattern as SCAN_REQ) and
is refused with `ERROR(BUSY)` if any operation is already active. The BLE host (NimBLE,
observer + broadcaster roles only, central/peripheral disabled) is initialised lazily on the
first BLE command; no BLE transmission happens at boot.

**v3 optional peripherals (AKN-0036).** NFC/IR do not use the 2.4 GHz radio and do not
change the control channel. Because the command loop is single-threaded they are serialised
with the radio operations as described in §3: the node answers `ERROR(BUSY)` on either side
of the conflict, and the main side never expects concurrent NFC/IR + radio work (the Node app
shows the BUSY error as a normal result). The main-side Node Link switches to the capture
channel only for PMKID; NFC/IR leave its radio on the control channel. Boot opens neither
SPI nor RMT; each is brought up lazily on the first command and the RC522 field is switched
off after every read.

---

## 6. Node firmware error handling

| Situation | Reply |
| --- | --- |
| PING/STATUS_REQ/SCAN_REQ/BEACON_STOP with non-empty payload | `ERROR(INVALID_ARG)` |
| Invalid DEAUTH_REQ / BEACON_START fields | `ERROR(INVALID_ARG)` |
| DEAUTH_REQ / SCAN_REQ / BEACON_START while any operation (Wi-Fi or BLE) is active | `ERROR(BUSY)` |
| BLE_SCAN_REQ / BLE_ADV_START / BLE_ADV_STOP while a Wi-Fi operation is active, or BLE_SCAN_REQ / BLE_ADV_START while BLE adv is active | `ERROR(BUSY)` |
| Invalid BLE_SCAN_REQ / BLE_ADV_START fields, or BLE_ADV_STOP with non-empty payload | `ERROR(INVALID_ARG)` |
| BLE host/radio start or advertising failure | `ERROR(RADIO)` |
| Radio channel/scan/TX failure | `ERROR(RADIO)` (and `last_error = RADIO`) |
| Corrupt frame, CRC mismatch, wrong node_id, reply-type message | dropped silently |
| `BEACON_STOP` with no beacon active | `ACK(BEACON_STOP, NOT_RUNNING)` |
| `BLE_ADV_STOP` with no BLE adv active | `ACK(BLE_ADV_STOP, NOT_RUNNING)` |
| Invalid PMKID_START fields or non-empty PMKID_STOP | `ERROR(INVALID_ARG)` |
| PMKID_START while any operation (including PMKID) is active, or PMKID_STOP while a Wi-Fi/BLE operation is active | `ERROR(BUSY)` |
| PMKID_STOP with no capture active | `ACK(PMKID_STOP, NOT_RUNNING)` |
| Promiscuous start / channel tune failure | `ERROR(RADIO)` or `PMKID_DONE(ERROR)` |
| Passive capture: any 802.11 TX from `node_pmkid.c` | forbidden by `check_node_policy.py` |
| Invalid NFC_REQ / IR_CAPTURE_REQ / IR_SEND_REQ fields | `ERROR(INVALID_ARG)` |
| NFC_REQ / IR_CAPTURE_REQ / IR_SEND_REQ while any node operation is active | `ERROR(BUSY)` |
| RC522 / SPI or RMT channel failure during NFC/IR | `ERROR(RADIO)` |
| IR send rejected by the pure tx gate | `ERROR(INVALID_ARG)` |

---

## 7. Verification

- Host: `test/host/test_node_proto.c` (`akn_node_proto_tests`): CRC vector, frame bytes,
  PMKID_START/STOP/PMKID_RESULT/PMKID_DONE round-trips and strict bounds (chunk index/total/order,
  total_len 1400, SSID 32 + 191 bytes = 250-octet frame, 300-byte line in two chunks, kinds,
  counts, stop reasons, version 2 min version),
  round-trips of every message, scan chunk limit (6 short SSIDs fit, 6 × 32-byte SSIDs refused,
  5 × 32-byte SSIDs fit), deauth/beacon bounds, BLE scan/adv round-trips and bounds (attempts
  0/6 s refused, addr_type 4, adv_len 32, chunk_total 0/25, chunk_idx ≥ total, count 7, 6 × 31
  refused / 5 × 31 fits; channel/mode/interval/duration bounds), protocol version
  compatibility (old types v1 accepted, v1 frame with a BLE type rejected, versions 0/3
  rejected, unknown type `NOT_SUPPORTED`), corruption (bad magic/version/type/length/CRC/
  trailing/truncated), capacity edges.
- Node policy: `scripts/check_node_policy.py` also requires promiscuous RX with MGMT+DATA+CTRL
  filters in `node_radio.c` (symmetric enable/disable), pins `eapol_parse_frame` /
  `eapol_handshake_*` / `wpa22000_format_*` to `node_pmkid.c`, forbids any 802.11 TX there, and
  requires the pure `eapol_core.c`/`wpa22000.c` sources in the node CMake; it keeps
  `ble_gap_*` / `ble_hs_*` / `nimble_port_*`
  inside `node_ble.c` only, forbids central/connect/peripheral/GATT calls, requires passive
  scan (`passive = 1`) and non-connectable advertising, and pins `sdkconfig.defaults`
  (`CONFIG_BT_ENABLED=y`, NimBLE observer + broadcaster, central/peripheral off). AKN-0036
  (ADR-0084) also pins SPI bus/device + GPIO calls to `node_nfc.c` (which must call the pure
  `rc522_bind`/`rc522_detect`/`rc522_activate`), RMT calls to `node_ir.c` (which must create
  RMT RX/TX channels and call the pure IR codec/tx gate), requires
  `node/components/akn_node/include/node_pins.h`, forbids SPI/GPIO/RMT calls and peripheral
  driver headers elsewhere (and radio/NimBLE calls in the two files via the existing rules),
  and requires the pure `rc522.c`/`nfc_ident.c`/`ir_codec.c` (and protocol codec/tx-guard)
  sources in the node CMake.
- Node host verification: `test/host/test_node_proto.c` covers NFC_REQ/NFC_RESULT chunking and
  bounds, IR_CAPTURE_REQ/RESULT and IR_SEND_REQ bounds, version 3 compatibility (v2+v3 frames
  refused for v3 types, v1..v3 accepted for older types, version 0/4 refused, unknown type 26
  refused); `test/host/test_node_link.c` covers NFC chunk assembly/no-tag/errors/timeout/BUSY,
  IR capture/send/ACK/BUSY/ERROR/timeout and stop-from-state. The Node app host UI tests
  (`test/host/test_ui_node.c`, `test/host/test_ui_narrow_node.c`) cover NFC read, IR capture,
  IR send (repeats 1..3, confirmation, BUSY) and no UID/address/command in logs. Emulator:
  `test/emu/radio/v2-node-nfc-ir.toml` on the radio image (fake seam, canned NFC/IR replies +
  BUSY on the second IR send).
- Policy: `scripts/check_node_policy.py` and `scripts/test_check_node_policy.py`.
- HIL: `docs/HIL_CHECKLIST.md` HIL-39 (not run in AKN-0029; NFC/IR steps written in AKN-0036,
  not run).


## Transport note (AKN-0040, ADR-0088)

The S3 main firmware receives ESP-NOW **unicast** frames from the node; ESP-NOW **broadcast**
frames from the node are not delivered to the S3 receive callback on real hardware (S3
ESP32-S3, ESP-IDF 6.1). The node therefore sends every reply unicast to the MAC of the request
sender (`info->src_addr`). Requests from the S3 may still be broadcast (the C3 receives those).
Both sides keep the radio awake with `esp_wifi_set_ps(WIFI_PS_NONE)`.
