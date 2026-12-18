# WPS/WSC PIN core format — `akn_wifi_attack` (AKN-0027, ADR-0075)

> **Status (AKN-0027):** pure host-verified core only. `wps_core.c/h` (WSC vendor IE,
> attribute TLV codec, M1–M8 classification/validation, M1/M2 skeleton builders) and
> `wps_pin.c/h` (PIN checksum, split-PIN candidate space, lockout/backoff scanner) contain
> **no crypto** (no Diffie-Hellman, AES or HMAC), **no EAPOL-Key transport framing** and
> **no radio/on-air code**. The on-air port (auth/association, EAPOL-WSC M1–M8 exchange) is
> **AKN-0028** (PLANNED). Pixie Dust offline crypto is out of scope.

## Security and authorisation policy

- **WPS PIN brute force: only against an AP the operator owns or is explicitly authorised to
  test.** The on-air port (AKN-0028) must add an explicit confirmation naming the target,
  bounded duration/attempts and an immediate stop, and must honour this core's backoff and
  lockout state machine.
- **Backoff/lockout policy is mandatory on air:** after N consecutive failures (default 3)
  the scanner enters BACKOFF for `base × lockout_count` (default 30 s, 60 s, 90 s); exceeding
  the maximum lockout count (default 3) enters LOCKED. An AP Setup Locked signal latches
  LOCKED through `wps_scan_ap_lockout()`.
- **Pixie Dust is not implemented** (no offline DH/keyspace crypto).
- **No key material in logs:** this core holds states, counters and candidate strings only;
  none of it is logged. PINs, nonces, public keys and Encrypted Settings are opaque bytes;
  the future port must keep them off console logs (AKN-0028 AC 3).
- **No persistence of cracked PINs** in AKN-0027.
- Encrypted Settings (`0x100F`), Credential (`0x100E`), Public Key (`0x1032`) and the nonces
  are carried as **raw opaque blobs**; the core never derives, encrypts, decrypts or
  authenticates them.

## WSC vendor information element

```
DD <len> 00 50 F2 04 <WSC attribute payload...>
```

| Offset | Field | Value |
| --- | --- | --- |
| 0 | Element ID | `0xDD` (vendor specific) |
| 1 | IE length | `4 + payload_len` (8-bit; max 255) |
| 2..4 | OUI | `00:50:F2` (Wi-Fi Alliance) |
| 5 | OUI type | `0x04` (WSC) |
| 6.. | Payload | WSC attribute TLVs |

`WPS_IE_MAX_PAYLOAD` is 251 octets (single IE). Multi-IE fragmentation is **not** part of
AKN-0027 and is deferred to AKN-0028 (`wps_ie_build` returns 0 when the payload exceeds 251).
Consequently an M1 without UUID-E (236 octets) and an M2 without Encrypted Settings (246
octets) fit one IE; M1 with UUID-E (256 octets) or M2D with a larger Encrypted Settings
blob need fragmentation in the port layer.

## WSC attribute TLV

Each attribute is **big-endian**:

```
type (2 octets) | length (2 octets) | value (length octets)
```

`wps_tlv_parse()` bounds-checks every header and value, rejects a truncated header (< 4
octets remaining) or truncated value with `AKN_ERR_INVALID_ARG`, keeps unknown attributes in
the list with `id`/`len`/`offset`, flags repeated IDs (`duplicate`), and refuses more than
`WPS_TLV_MAX_ATTRS` (32) TLVs with `AKN_ERR_NOT_SUPPORTED`. `wps_tlv_put()` is all-or-nothing
for one attribute (no partial write, builder length unchanged on `AKN_ERR_NO_SPACE`); the M1/M2
builders precompute the total size so a failed build writes nothing.

### Attribute IDs

| ID | Name | Length / value | Notes |
| --- | --- | --- | --- |
| `0x1004` | Auth Type Flags | 2 octets BE | bit flags |
| `0x1008` | Config Methods | 2 octets BE | bit flags |
| `0x100E` | Credential | nested TLV | opaque to this core |
| `0x100F` | Encrypted Settings | opaque blob (1..65535) | raw bytes, no crypto here |
| `0x1010` | Encryption Type Flags | 2 octets BE | bit flags |
| `0x1012` | Device Password ID | 2 octets BE (helper: u8/u16) | e.g. PIN method |
| `0x1016` | Enrollee Nonce | 16 octets | `wps_get_nonce()` |
| `0x101A` | Registrar Nonce | 16 octets | `wps_get_nonce()` |
| `0x1020` | MAC Address | 6 octets | `wps_get_mac()` |
| `0x1021` | Manufacturer | text | |
| `0x1022` | Message Type | 1 octet | classifies M1..M8/M2D/ACK/NACK/MSG/Done |
| `0x1023` | Model Name | text | |
| `0x1024` | Model Number | text | |
| `0x1026` | Network Key Index | 1 octet | |
| `0x1027` | Network Key | 8..64 octets | raw blob, no key derivation |
| `0x1032` | Public Key | opaque DH public key (1..192) | 192-octet layout; no crypto here; **verify** |
| `0x103A` | Request Type | 1 octet | **verify** |
| `0x1041` | Selected Registrar | 1 octet | **verify** |
| `0x1042` | Serial Number | text | **verify** |
| `0x1044` | WPS State | 1 octet | **verify** |
| `0x1045` | SSID | 1..32 octets | |
| `0x1047` | UUID-E | 16 octets | `wps_get_uuid()`; **verify** |
| `0x1048` | UUID-R | 16 octets | **verify** |
| `0x104A` | Version | 1 octet: `0x10` (1.0) or `0x20` (2.0) | |
| `0x1054` | Primary Device Type | 8 octets | **verify** |
| `0x1057` | AP Setup Locked | 1 octet | **verify** |

**Doğrulanması gereken (verify before AKN-0028 on-air use):** the attribute IDs marked
`verify` above, the message-type values marked `verify` below, and the exact per-message
required attribute matrix for M3–M7/M8 were transcribed from the task table and WSC protocol
knowledge rather than re-derived from a normative WSC specification in this repository.
AKN-0027 tests lock in the current table; AKN-0028 must confirm the values against the
Wi-Fi Simple Config specification and add real-capture byte vectors before transmitting.
The core itself does not break if a value changes — IDs are constants in one header and the
message table is one `switch` in `wps_core.c`.

### Message Type values

| Value | Kind | Label | Required attributes in this core |
| --- | --- | --- | --- |
| `0x01` | M1 | `M1` | Version, Message Type, MAC Address (6), Enrollee Nonce (16), Public Key (1..192) |
| `0x02` | M2 | `M2` | Version, Message Type, Enrollee Nonce (16), Registrar Nonce (16), Public Key (1..192) |
| `0x03` | M2D | `M2D` | M2 + Encrypted Settings (non-empty) |
| `0x04` | M3 | `M3` | Version, Message Type, Enrollee Nonce (16), Registrar Nonce (16), Encrypted Settings |
| `0x05` | M4 | `M4` | same as M3 (**verify**) |
| `0x06` | M5 | `M5` | same as M3 (**verify**) |
| `0x07` | M6 | `M6` | same as M3 (**verify**) |
| `0x08` | M7 | `M7` | same as M3 (**verify**) |
| `0x09` | M8 | `M8` | Version, Message Type, Enrollee Nonce (16), Registrar Nonce (16) (**verify**) |
| `0x0A` | ACK | `ACK` | Version, Message Type (**verify**) |
| `0x0B` | NACK | `NACK` | Version, Message Type (**verify**) |
| `0x0C` | MSG | `MSG` | Version, Message Type (**verify**) |
| `0x0D` | Done | `Done` | Version, Message Type (**verify**) |

Unknown Message Type values return `AKN_ERR_NOT_SUPPORTED`; malformed TLVs, duplicate IDs,
missing/mis-sized required attributes and versions other than `0x10`/`0x20` return
`AKN_ERR_INVALID_ARG` and zero the output. Extra attributes (e.g. Request Type, Device
Password ID, Config Methods, UUID-E/UUID-R) are accepted and readable through the helpers.

### Helpers

- `wps_msg_parse(payload, len, &msg)` / `wps_msg_valid(payload, &msg)` — classify + validate.
- `wps_msg_get_u8/get_u16_be/get_bytes/get_nonce/get_mac/get_encrypted_settings/get_public_key`
  — safe typed readers (`AKN_ERR_NOT_FOUND` when absent, `AKN_ERR_INVALID_ARG` on length/NULL).
- `wps_build_m1(&cfg, out, cap)` / `wps_build_m2(&cfg, out, cap)` — skeleton builders:
  Version, Message Type, MAC (M1), Enrollee Nonce, `optional UUID-E`, Registrar Nonce (M2),
  Public Key, `optional Encrypted Settings` (turns M2 into M2D). Public key is 1..192 octets
  (192 typical). No EAPOL-Key framing is emitted here.

## PIN checksum and split-PIN candidate space

Checksum (8th digit, digits `d1..d7` weighted 3,1,3,1,3,1,3):

```
check = (10 - (sum(d_i * w_i) mod 10)) mod 10
```

| PIN | Result | Note |
| --- | --- | --- |
| `12345670` | valid, non-trivial | vector |
| `12345671` | invalid | wrong check digit |
| `00000000` | valid, **trivial** flag set | checksum holds; caller policy decides accept/reject |

`wps_pin_validate(pin, 8, &trivial)` requires exactly 8 ASCII digits; `trivial` is true when
all 8 digits are identical (`00000000`, `55555555`, …). Candidate space:

- **FIRST half:** digits 1..4 = `0000..9999`, digits 5..7 = `000`, digit 8 = checksum
  → 10,000 candidates. First 10: `00000000`, `00010009`, `00020008`, `00030007`, `00040006`,
  `00050005`, `00060004`, `00070003`, `00080002`, `00090001`.
- **SECOND half:** after the first half is confirmed (`WPS_SEND_HALF_FOUND`), digits 1..4 stay
  fixed and digits 5..7 = `000..999`, digit 8 = checksum → 1,000 candidates.

## Scanner and lockout/backoff state machine

`wps_scan_t` is driven by `wps_scan_tick(s, now_us, send, ctx)`: one candidate per tick through
the callback `send(ctx, pin, phase, index)` returning `WPS_SEND_FAILED`,
`WPS_SEND_HALF_FOUND` (FIRST phase only), `WPS_SEND_FOUND` or `WPS_SEND_ERROR`.

```
IDLE --start()--> ITERATE
ITERATE --N consecutive failures--> BACKOFF --deadline--> ITERATE
ITERATE/BACKOFF --lockout_count > max_lockouts--> LOCKED
ITERATE/BACKOFF --AP lockout signal--> LOCKED (ap_locked)
ITERATE --first half confirmed--> SECOND phase ITERATE
ITERATE --full PIN confirmed--> DONE (found)
ITERATE --candidate space exhausted--> DONE (exhausted)
any state --stop()--> STOPPED; STOPPED --resume()--> ITERATE or BACKOFF
any state --restart()--> ITERATE at candidate 0 (fresh counters, same cfg)
callback WPS_SEND_ERROR--> ERROR
```

Defaults and bounds (`wps_scan_cfg_t`, `wps_scan_cfg_default()`): `max_failures` default 3
(range 1..10); `max_lockouts` default 3 (range 1..10); `backoff_base_ms` default 30000
(range 1..3,600,000). On each completed failure sequence, `lockout_count` increments; if it
exceeds `max_lockouts` the scanner becomes LOCKED, otherwise BACKOFF lasts
`backoff_base_ms × lockout_count` (30 s, 60 s, 90 s). The failure count persists across
stop/resume. `wps_scan_stop()` works from every state and keeps progress/counters for
`wps_scan_resume()` (STOPPED only); `wps_scan_restart()` resets progress, counters and
lockouts from any state. Counters: `attempted` (candidates built), `sent` (callback calls),
`backoff_count`, `lockout_count`, `elapsed_us`/`wps_scan_elapsed_ms()` (active time; time spent
stopped is excluded), `backoff_until_us`. The found PIN is stored in `found_pin` only on
`WPS_SEND_FOUND`; it is never logged by the core.

## Host tests and verification

- `test/host/test_wps_core.c` — TLV round-trip/truncation/duplicate/limit, vendor IE,
  M1/M2/M2D builders, safe readers, M1..M8/M2D classification and rejection vectors.
- `test/host/test_wps_pin.c` — checksum vectors, all 10,000 + 1,000 candidates checksum-valid,
  first-10 ordering, first-half→second-half transition, exhaustion, backoff timing (30/60/90 s
  and parametric), LOCKED, AP lockout, stop/resume/restart, callback error and bad inputs.

Status: **HOST_VERIFIED** (2 new host tests; no on-air code, no HIL applicable; AKN-0028 is
HIL-gated).
