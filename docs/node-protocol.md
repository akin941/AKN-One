# AKN Node Protocol v1 (ESP-NOW helper node)

AKN-0029, ADR-0076. Pure implementation: `components/akn_node_proto/node_proto.c` +
`include/node_proto.h` (no ESP-IDF headers; host-tested in `test/host/test_node_proto.c`).
Node firmware: `node/` (ESP32-C3, target `esp32c3`). The AKN main-side Node Link that speaks
this protocol is AKN-0030 and is not in the main firmware yet.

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
| 4 | 1 | version | `0x01` |
| 5 | 1 | type | `node_msg_type_t`, 1..12; other values are refused |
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
- wrong magic or version → `AKN_ERR_INVALID_ARG`;
- `length` does not match `in_len - 15` (truncated or trailing bytes) or `length > 235` →
  `AKN_ERR_INVALID_ARG`;
- unknown `type` → `AKN_ERR_NOT_SUPPORTED`;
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

Replies carry `flags = NODE_PROTO_FLAG_REPLY` and echo the request `seq`. The node sets
`node_id` to its own id in replies.

### Error codes (`node_err_code_t`, u16 in `ERROR`, u8 in `ACK.status`)

| Value | Name | Meaning |
| --- | --- | --- |
| 0 | `NODE_ERR_NONE` | no error |
| 1 | `NODE_ERR_BAD_FRAME` | frame could not be decoded |
| 2 | `NODE_ERR_INVALID_ARG` | request payload failed validation |
| 3 | `NODE_ERR_BUSY` | another operation (deauth/beacon) is running |
| 4 | `NODE_ERR_RADIO` | radio/scan/configuration failure |
| 5 | `NODE_ERR_UNSUPPORTED` | message type not supported |
| 6 | `NODE_ERR_NOT_RUNNING` | `BEACON_STOP` when no beacon is running |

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

---

## 6. Node firmware error handling

| Situation | Reply |
| --- | --- |
| PING/STATUS_REQ/SCAN_REQ/BEACON_STOP with non-empty payload | `ERROR(INVALID_ARG)` |
| Invalid DEAUTH_REQ / BEACON_START fields | `ERROR(INVALID_ARG)` |
| DEAUTH_REQ / SCAN_REQ / BEACON_START while an operation is active | `ERROR(BUSY)` |
| Radio channel/scan/TX failure | `ERROR(RADIO)` (and `last_error = RADIO`) |
| Corrupt frame, CRC mismatch, wrong node_id, reply-type message | dropped silently |
| `BEACON_STOP` with no beacon active | `ACK(BEACON_STOP, NOT_RUNNING)` |

---

## 7. Verification

- Host: `test/host/test_node_proto.c` (`akn_node_proto_tests`): CRC vector, frame bytes,
  round-trips of every message, scan chunk limit (6 short SSIDs fit, 6 × 32-byte SSIDs refused,
  5 × 32-byte SSIDs fit), deauth/beacon bounds, corruption (bad magic/version/type/length/CRC/
  trailing/truncated), capacity edges.
- Policy: `scripts/check_node_policy.py` and `scripts/test_check_node_policy.py`.
- HIL: `docs/HIL_CHECKLIST.md` HIL-39 (not run in AKN-0029).
