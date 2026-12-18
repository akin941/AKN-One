# WPS/WSC PIN core and on-air engine format — `akn_wifi_attack` (AKN-0027/0028/0034, ADR-0075/0081/0082)

> **Status (AKN-0027 + AKN-0028 + AKN-0034):** host-verified pure cores + ESP-IDF port and the
> operator UI app `WiFi: WPS PIN` (AKN-0034, ADR-0082). The emulator radio-image scenario
> passes with a fake WPS port; **HIL-38 has not been run**. AKN-0027 delivered `wps_core.c/h` (WSC vendor IE,
> attribute TLV codec, M1–M8 classification/validation, M1/M2 skeleton builders) and
> `wps_pin.c/h` (PIN checksum, split-PIN candidate space, lockout/backoff scanner). AKN-0028
> adds the pure on-air engine (`wps_crypto.c/h`, `wps_dh.c/h`, `wps_air_core.c/h`,
> `wps_air_sm.c`) and the target-only radio port (`port/wps_air_port.c`,
> `include/akn_wps_air_port.h`). No ESP-IDF header appears in the pure WPS/reference code and
> no PIN/PSK/key material is logged anywhere. Pixie Dust offline crypto is out of scope.
> **Verification status:** crypto/DH/framing/state machine are covered by host KATs and
> in-test fake-registrar M1–M8 round-trips; on-air interoperability with a real AP and the
> correct WSC constants against a live capture remain **doğrulanması açık** (HIL-38, AKN-0034).

## Security and authorisation policy

- **WPS PIN brute force: only against an AP the operator owns or is explicitly authorised to
  test.** The on-air engine/port (AKN-0028) enforces the ≤5 s attempt bound, immediate stop
  and the scanner's backoff/lockout state machine. The `WiFi: WPS PIN` app (AKN-0034) opens
  with a warning (`authorised lab only`, `3 wrong PINs can lock WPS`, `PIN/PSK are not
  logged`), names the target SSID/BSSID/channel and bounds in an explicit confirmation, and
  keeps BACK as an immediate stop on the running screen.
- **Backoff/lockout policy is mandatory on air:** after N consecutive failures (default 3)
  the scanner enters BACKOFF for `base × lockout_count` (default 30 s, 60 s, 90 s); exceeding
  the maximum lockout count (default 3) enters LOCKED. An AP Setup Locked signal latches
  LOCKED through `wps_scan_ap_lockout()`.
- **Pixie Dust is not implemented** (no offline DH/keyspace crypto).
- **No key material in logs:** this core holds states, counters and candidate strings only;
  none of it is logged. PINs, nonces, public keys and Encrypted Settings stay off console
  logs in the AKN-0028 port too (no key/SSID logging).
- **No persistence of cracked PINs** in AKN-0027/AKN-0028. The AKN-0034 result file
  `captures/wps_result_NNNN.txt` is written only after a second explicit confirmation and
  contains the PIN/SSID/PSK in plain text (see "UI app and result file" below).
- In the AKN-0027 core, Encrypted Settings (`0x100F`), Credential (`0x100E`), Public Key
  (`0x1032`) and the nonces are carried as **raw opaque blobs**; the core never derives,
  encrypts, decrypts or authenticates them. In AKN-0028 the on-air engine handles them with
  the crypto/DH described below.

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
| `0x1003` | Auth Type | 2 octets BE | inside Credential |
| `0x1004` | Auth Type Flags | 2 octets BE | bit flags |
| `0x1005` | Authenticator | 8 octets | first 8 of HMAC over prev + current prefix |
| `0x1008` | Config Methods | 2 octets BE | bit flags |
| `0x1009` | Config Error | 2 octets BE | NACK (15 = Setup Locked) |
| `0x100E` | Credential | nested TLV | SSID/Network Key/Auth/Encr/MAC |
| `0x100F` | Encrypted Settings | opaque blob (1..65535) | also Encryption Type inside Credential |
| `0x1010` | Encryption Type Flags | 2 octets BE | bit flags |
| `0x1012` | Device Password ID | 2 octets BE (helper: u8/u16) | e.g. PIN method |
| `0x1014` | E-Hash1 | 32 octets | HMAC(AuthKey, E-S1‖PSK1‖PK_E‖PK_R) |
| `0x1015` | E-Hash2 | 32 octets | HMAC(AuthKey, E-S2‖PSK2‖PK_E‖PK_R) |
| `0x1016` | E-SNonce1 | 16 octets | **corrected** (was mislabelled Enrollee Nonce) |
| `0x1017` | E-SNonce2 | 16 octets | |
| `0x101A` | Enrollee Nonce | 16 octets | **corrected** (was 0x1016); `wps_get_nonce()` |
| `0x101E` | Key Wrap Authenticator | 8 octets | inside encrypted plaintext |
| `0x1020` | MAC Address | 6 octets | `wps_get_mac()` |
| `0x1021` | Manufacturer | text | |
| `0x1022` | Message Type | 1 octet | classifies M1..M8/M2D/ACK/NACK/MSG/Done |
| `0x1023` | Model Name | text | |
| `0x1024` | Model Number | text | |
| `0x1026` | Network Key Index | 1 octet | |
| `0x1027` | Network Key | 8..64 octets | credential passphrase |
| `0x1032` | Public Key | 192-octet DH group 5 public key | zero-padded big-endian; **confirmed** |
| `0x1039` | Registrar Nonce | 16 octets | **corrected** (was 0x101A); `wps_get_nonce()` |
| `0x103A` | Request Type | 1 octet | **verify** |
| `0x103C` | RF Bands | 1 octet | |
| `0x103D` | R-Hash1 | 32 octets | HMAC(AuthKey, R-S1‖PSK1‖PK_E‖PK_R) |
| `0x103E` | R-Hash2 | 32 octets | HMAC(AuthKey, R-S2‖PSK2‖PK_E‖PK_R) |
| `0x103F` | R-SNonce1 | 16 octets | encrypted in M4 |
| `0x1040` | R-SNonce2 | 16 octets | encrypted in M6 |
| `0x1041` | Selected Registrar | 1 octet | **verify** |
| `0x1042` | Serial Number | text | **verify** |
| `0x1044` | WPS State | 1 octet | **verify** |
| `0x1045` | SSID | 1..32 octets | |
| `0x1047` | UUID-E | 16 octets | `wps_get_uuid()`; **verify** |
| `0x1048` | UUID-R | 16 octets | **verify** |
| `0x104A` | Version | 1 octet: `0x10` (1.0) or `0x20` (2.0) | |
| `0x1054` | Primary Device Type | 8 octets | **verify** |
| `0x1057` | AP Setup Locked | 1 octet | **verify** |

**Doğrulanması açık / verify notes (AKN-0028):** the nonce IDs were corrected against the
WSC/hostap reference in AKN-0028 (`0x101A` Enrollee Nonce, `0x1039` Registrar Nonce) and the
M3–M8 sets were corrected accordingly; the remaining `verify`-marked IDs above and the on-air
interoperability of the byte layouts (auth/assoc, EAPOL/EAP Expanded, M1–M8, padding, Key
Wrap Auth) are derived from the BSD hostap/reaver reference and independent host tests, but
**have not yet been confirmed against a live capture of a real AP**. HIL-38 (AKN-0034) must
confirm them on the owner's AP and update this section if any value differs. The constants
are centralised in `wps_core.h`/`wps_air_core.h`; the on-air parser tables live in
`wps_air_core.c` and `wps_air_sm.c`.

### Message Type values

| Value | Kind | Label | Required attributes (AKN-0028 protocol-correct) |
| --- | --- | --- | --- |
| `0x01` | M1 | `M1` | Version, Message Type, MAC Address (6), Enrollee Nonce (16), Public Key (192) |
| `0x02` | M2 | `M2` | Version, Message Type, Enrollee Nonce (16), Registrar Nonce (16), UUID-R (16), Public Key (192) (+ Authenticator in on-air parser) |
| `0x03` | M2D | `M2D` | M2 + Encrypted Settings (non-empty) |
| `0x04` | M3 | `M3` | Version, Message Type, Registrar Nonce (16), E-Hash1 (32), E-Hash2 (32) (+ Authenticator on air) |
| `0x05` | M4 | `M4` | Version, Message Type, Enrollee Nonce (16), R-Hash1 (32), R-Hash2 (32), Encrypted Settings (+ Authenticator) |
| `0x06` | M5 | `M5` | Version, Message Type, Registrar Nonce (16), Encrypted Settings (+ Authenticator) |
| `0x07` | M6 | `M6` | Version, Message Type, Enrollee Nonce (16), Encrypted Settings (+ Authenticator) |
| `0x08` | M7 | `M7` | Version, Message Type, Registrar Nonce (16), Encrypted Settings (+ Authenticator) |
| `0x09` | M8 | `M8` | Version, Message Type, Enrollee Nonce (16), Encrypted Settings (+ Authenticator); Credential inside |
| `0x0A` | ACK | `ACK` | Version, Message Type, Enrollee Nonce (16), Registrar Nonce (16) |
| `0x0B` | NACK | `NACK` | Version, Message Type, Enrollee Nonce (16), Registrar Nonce (16), Config Error (2) |
| `0x0C` | MSG | `MSG` | Version, Message Type |
| `0x0D` | Done | `Done` | Version, Message Type, Enrollee Nonce (16), Registrar Nonce (16) |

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

Status (AKN-0027): **HOST_VERIFIED** (pure core; on-air engine/port delivered by AKN-0028).

## On-air engine (AKN-0028, ADR-0081)

### Crypto and DH (`wps_crypto.c/h`, `wps_dh.c/h`)

- **SHA-256 / HMAC-SHA256 / AES-128**: clean self-contained implementations (no ESP-IDF, no
  heap); KATs in `test_wps_crypto.c`: FIPS 180-4 `"abc"`, RFC 4231 case 1, FIPS 197 AES-128
  block, NIST SP 800-38A CBC block, multi-block CBC round-trip.
- **WSC key schedule**: `DHKey = SHA-256(shared[192])`,
  `KDK = HMAC-SHA256(DHKey, N1 || MAC_E || N2)`,
  `KDF(KDK, "Wi-Fi Easy and Secure Key Derivation", 80) -> AuthKey(32) || KeyWrapKey(16) ||
  EMSK(32)`; `PSK1 = HMAC(AuthKey, PIN[0..4))[0..16)`, `PSK2 = HMAC(AuthKey, PIN[4..8))[0..16)`;
  `E-Hash/R-Hash = HMAC(AuthKey, SNonce(16) || PSK(16) || PK_E(192) || PK_R(192))`.
  `Authenticator = HMAC(AuthKey, PreviousWscMsg || CurrentPrefixBeforeAuthAttr)[0..8]`;
  `KeyWrapAuth = HMAC(KeyWrapKey, PlainBeforeKWA)[0..8]`.
- **Encrypted Settings**: 16-octet zero IV prefix + AES-128-CBC(KeyWrapKey, IV=0, plaintext).
  Encrypt uses WPS padding `0x80` then zero octets to the next 16-octet boundary (always at
  least one octet); decrypt accepts WPS padding or PKCS#5-style repeated pad bytes, then
  `wps_air_decrypt_settings()` verifies Key Wrap Auth over the plaintext prefix before the
  KWA attribute. **Doğrulanması açık:** real-AP padding/attribute ordering against a live
  capture (HIL-38).
- **DH group 5**: RFC 3526 §2 1536-bit prime, g = 2, fixed-width 48 × 32-bit limb Montgomery
  modexp; public key = 192-octet big-endian zero-padded; shared = `PK_peer^x mod p`; peer and
  private scalar validation rejects `< 2`, `>= p-1`; generated private x is retried until in
  range with ≤ 1024-bit minimum length (top 64 octets non-zero).

### 802.11 / EAPOL/EAP / WSC frames (`wps_air_core.c`)

- **Auth/Assoc**: open-system auth request (FC 0x00B0, algo 0, seq 1, status 0) and response
  parse (status at body+4); association request FC 0x0000 with capability 0x0431, listen
  interval 10, SSID IE, supported rates IE `01 08 82 84 8B 96 0C 12 18 24`, extended rates IE
  `32 04 30 48 60 6C`, WSC Request Type IE `DD 0E 00 50 F2 04 10 4A 00 01 10 10 3A 00 01 02`;
  assoc response parse (status at body+2).
- **Data frames**: 802.11 data FC ToDS=1/FromDS=0 non-QoS (`08 01`) + LLC/SNAP
  `AA AA 03 00 00 00 88 8E` for TX; RX accepts FromDS=1/ToDS=0 non-QoS (`08 02`) from the AP
  only (addr1=STA, addr2/3=BSSID). Sequence control is supplied by the caller/port; the state
  machine increments by `0x10` per frame.
- **EAPOL/EAP**: EAPOL-Start (`01 01 00 00`); EAP-Response/Identity (code 2, type 1,
  identity `AKN-One`); EAP-Response Expanded: 802.1X type 0 + EAP type 0xFE + vendor
  `00 37 2A` + vendor type `00 00 00 01` (Simple Config) + opcode + WSC TLVs; EAP-Failure
  builder; parser for EAP-Request/Identity, EAP-Request Expanded, EAP-Failure/Success.
  Opcodes: Start=1, Msg=2, Ack=3, Nack=4, Done=5.
- **M1** (Enrollee → Registrar): Version, MsgType M1, UUID-E, MAC, Enrollee Nonce, Public Key,
  Auth/Encr/Conn flags, Config Methods, WPS State, Manufacturer/Model, Primary Device Type,
  RF Bands, Assoc State, Device Password ID, Config Error.
- **M3/M5/M7** (Enrollee → Registrar): M3 = Version, MsgType M3, Registrar Nonce, E-Hash1/2
  (commits to E-SNonce1/2 generated by RNG), Authenticator. M5 = Version, MsgType M5, Registrar
  Nonce, Encrypted Settings{E-SNonce1, KWA}, Authenticator. M7 = Version, MsgType M7, Registrar
  Nonce, Encrypted Settings{E-SNonce2 [, optional SSID/Auth Type/Encr Type/Network Key when
  `include_m7_settings`], KWA}, Authenticator. (Note: task summary mentioned Enrollee Nonce /
  R-SNonce1 in M7; the protocol-correct message carries the Registrar Nonce and E-SNonce2.)
- **M2/M4/M6/M8 + ACK/NACK/Done parsers**: M2 = both nonces, UUID-R, Public Key (192),
  Authenticator, optional Encrypted Settings (M2D). M4 = Enrollee Nonce, R-Hash1/2, Encrypted
  Settings, Authenticator. M6/M8 = Enrollee Nonce, Encrypted Settings, Authenticator. NACK =
  nonces + Config Error (15 = Setup Locked). Credential parse extracts SSID, Network Key,
  Auth Type, Encr Type, MAC Address; `wps_air_build_credential()` is used by tests/fake APs.
  Truncated/mis-sized/duplicate/unknown TLVs are rejected.

### Bounded attempt state machine (`wps_air_sm.c`)

```
IDLE -> AUTH -> ASSOC -> EAPOL_START -> IDENTITY -> M1_SENT -> M3_SENT -> M5_SENT -> M7_SENT -> DONE
                                                                                        \-> FAILED (outcome/reason)
any active state --stop()--> STOPPED (secrets wiped)
```

- Inputs are callbacks only: `now_us` at start/on_rx/tick, `tx(ctx, frame, len)`, `rng(ctx,
  out, len)`. No clock, heap, I/O or logging in the pure code.
- Each waiting step retransmits the same frame up to **3 retries** at **600 ms** spacing; a
  hard **5 s per-PIN-attempt deadline** ends the attempt as TIMEOUT. TX callback failures are
  counted and retried; exhausting retries with no successful TX yields ERROR/TX.
- Outcomes: `SUCCESS`, `HALF_FOUND`, `PIN_FAILED` (reasons NACK / EAP_FAILURE / R_HASH_MISMATCH /
  CONFIG_ERROR), `AP_LOCKED` (NACK Config Error 15), `TIMEOUT`, `ERROR` (RNG/CRYPTO/
  AUTHENTICATOR/MALFORMED/STATUS/CREDENTIAL/TX), `STOPPED`. A WSC NACK triggers a best-effort
  EAP-Failure; a wrong R-Hash1/R-Hash2 also ends as PIN_FAILED.
- First-half split mode (`cfg.first_half_only`): on M4 with a matching R-Hash1 the attempt ends
  `HALF_FOUND` (no M5 sent); a mismatch is `PIN_FAILED`. Full mode continues M5→M6→M7→M8 and
  extracts Credentials from M8.
- `wps_air_report()` returns state/outcome/reason/counters and **only on SUCCESS** copies
  PIN (8-digit), SSID, PSK (Network Key), Auth/Encr type; failures leave those fields empty.
- `wps_air_scan_feedback()` maps reports onto `wps_send_result_t` for `wps_pin.c`: SUCCESS →
  FOUND; HALF_FOUND → HALF_FOUND (scanner moves to SECOND phase); PIN_FAILED/TIMEOUT → FAILED
  (failure counter/backoff/lockout); AP_LOCKED → FAILED + `ap_lockout` flag (caller latches
  `wps_scan_ap_lockout`); ERROR/STOPPED/NONE → ERROR. Thus NACK feeds the existing 3
  failures / 30 s × lockout / max 3 lockouts policy.

### Port (`port/wps_air_port.c`, `include/akn_wps_air_port.h`)

- Target-only. `akn_wps_air_port_open(bssid, channel)` lazily initialises the radio in
  unassociated `WIFI_MODE_STA` with RAM storage, never calls `esp_wifi_connect`/writes station
  config, filters promiscuous RX to MGMT+DATA, sets the channel and enables promiscuous;
  `close()` disables promiscuous, stops and deinitialises.
- `start(cfg)` validates the SSID and `wps_scan_cfg_t` (all-zero → defaults) and arms
  `wps_scan_t`. `step()` drives one scanner tick; `scan_send_cb` runs one `wps_air` attempt
  (≤5 s, stop-aware) via `esp_timer_get_time`, `esp_fill_random`, raw TX
  `esp_wifi_80211_tx(WIFI_IF_STA, frame, len, true)` with **≥100 ms** between frames, and
  feeds RX frames from the bounded queue into `wps_air_on_rx`. Results go through
  `wps_air_scan_feedback` + `wps_scan_ap_lockout`; `status()` reports scanner state/phase/
  stop reason, `ap_locked`, counters and (FOUND only) PIN/SSID/PSK.
- `stop()` is immediate: outside a step it marks STOPPED and closes the radio; during a step
  the attempt loop aborts on the stop flag, calls `wps_air_stop`, marks STOPPED and closes the
  radio before returning. Terminal states also close the radio. Nothing starts at boot.
  Logs (if added later) carry state/counters only — no PIN/SSID/PSK/key material.
- **AKN-0034 additions (backward-compatible):** `akn_wps_air_port_start_single(cfg, pin)`
  runs one explicit 8-digit PIN (validated with `wps_pin_validate`, wiped on
  stop/close/terminal) as a full M1–M8 attempt under the same scanner backoff/lockout
  policy for the "Single PIN" mode. `akn_wps_air_port_status_t` adds live `stage`
  (auth/assoc/EAP/M1–M8 via `wps_air_state_t`), `last_outcome`/`last_reason`,
  `candidate_index`, `first_half` (after HALF_FOUND), `consecutive_failures`,
  `lockout_count` and `retry_after_ms` (backoff/lockout remaining) so the UI can show
  progress, status and countdowns honestly.
- **Doğrulanması açık:** real on-air auth/assoc/EAPOL-WSC exchange, 100 ms pacing behaviour,
  channel choice and AP lockout timing are HIL-only (HIL-38, not run). The UI and the
  emulator fake seam are host/emulator verified only.

### Host tests and verification (AKN-0028)

- `test/host/test_wps_crypto.c` (5 tests): SHA-256/HMAC KATs, AES-128 FIPS-197 + CBC NIST
  vector + alias round-trip, KDF/derive-keys/PSK/E-Hash/Auth/KWA vectors, Encrypted Settings
  round-trip/wrong key/truncation/PKCS#5 accept.
- `test/host/test_wps_dh.c` (3 tests): RFC 3526 group-5 public/shared vectors, zero padding,
  mutual shared secret, invalid scalars/peer keys, RNG retry + failure.
- `test/host/test_wps_air_core.c` (5 tests): auth/assoc/data/EAP builders + parsers, M1/M3/M5/
  M7 round-trips with KWA/Authenticator verification, M2–M8 parser rejects, Credential codec.
- `test/host/test_wps_air_sm.c` (8 tests): full M1–M8 exchange against an in-test fake
  registrar, split-PIN HALF_FOUND/wrong first half, wrong second half, NACK/AP-locked/
  EAP-Failure, timeout/retries/5 s deadline/TX failure, stop/wipe/bad inputs, malformed-frame
  rejection, feedback mapping + `wps_pin` backoff/second-phase integration.
- Corrected `test/host/test_wps_core.c` for the confirmed nonce IDs and M3–M8 sets.
- Radio policy (`scripts/check_radio_policy.py` + 37 unit tests): `wps_air_port.c` pinned to
  `WIFI_MODE_STA`; pure attack cores (including the WPS air engine) reject any `esp_*` call.

### UI app and result file (AKN-0034, ADR-0082)

`apps/app_wps` (`id = "wps"`, title `WPS: PIN`, WiFi category, last row after WiFi: Survey)
is a single-screen-in, single-screen-out state machine:

1. **Warning** — `WPS PIN test`, `authorised lab only`, `3 wrong PINs can lock WPS`,
   `owned AP only; 5 s/attempt`, `PIN/PSK are not logged`, `split or single PIN mode`;
   OK continues, BACK exits.
2. **Target** — survey APs that advertise a WPS vendor IE (channel 1–14), plus a
   `Manual BSSID/channel` row. If none are known: `No WPS APs - run Survey first` is shown
   before the manual row. Manual entry edits a 17-char BSSID (lowercase hex/colon) and
   channel 1–14.
3. **Mode** — `Mode` = `Split PIN scan` (all 10,000 first-half + 1,000 second-half
   candidates) or `Single PIN` (8-digit editor validated with the WPS checksum; invalid
   checksum is rejected on screen). `Start` opens the confirmation:
   `Start WPS PIN?` naming SSID, channel, BSSID, mode bounds (`split 10000+1000 3f/30s` or
   `single ******** 3f/30s`) and `owned/authorised AP only`.
4. **Running** — SSID/BSSID/mode, live stage (`auth`, `assoc`, `EAPOL start`, `EAP ID`,
   `M1/M2`, `M3/M4`, `M5/M6`, `M7/M8`, `M8 done`, failed/stopped), attempts, split progress
   `first n/10000` and `second m/1000` (or `single PIN ********`), failures `f/3`,
   `lockouts l/3`, `first half found` when the scanner enters phase 2, masked PIN,
   `retry after X s` during backoff/lockout, `BACK stops now` and `PIN/PSK not logged`.
   BACK stops immediately and the port closes the radio. If the port cannot be opened the
   app alerts `WPS port unavailable` and returns to setup.
5. **Result** — `DONE: WPS PIN found` (PIN, wrapped SSID/PSK, auth/encr hex, attempts;
   `OK: Save  BACK: target`), `LOCKED: router WPS locked` or `LOCKED: max lockouts`,
   `NACK: router rejected PIN`, `TIMEOUT: no response`, `EXHAUSTED: no PIN found`,
   `STOPPED: user stopped`, or `ERROR: <reason>`, with `retry after X s` where the scanner
   policy has a backoff remaining. Only `DONE` shows PIN/SSID/PSK.
6. **Save** — OK opens `Save WPS result?` stating
   `captures/wps_result_NNNN.txt`, `PIN/SSID/PSK in plain text`, `authorised test only`,
   `keep this file private`. On confirm the atomic write is read back byte-exact and the
   saved path is shown; errors are reported on screen.

**Logs:** console log lines carry state/count/mode/channel only (`wps: start mode=split
ch=7`, `wps: done result=done attempts=3 retry=0`, `wps: saved index=1`, ...). PIN, PSK,
SSID and BSSID are never logged; the host tests and emulator scenario assert this.

**Result record** (`captures/wps_result_NNNN.txt`, first free index 0001–9999):

```
akn-wps-result 1
pin=12345670
ssid=LabAP
psk=LabPsk123456
bssid=00:11:22:33:44:55
channel=7
mode=split
auth=0x0020
encr=0x0004
attempts=3
note=authorised-test-record
```

Non-printable bytes in SSID/PSK are replaced with `.` so the record stays line-oriented;
`auth`/`encr` are the WSC values from the AP's credential. The file contains the PIN and
PSK in plain text by design for the operator's authorised test record; keep it private and
delete it after the test.

### Host tests and verification (AKN-0034)

- `test/host/test_ui_wps.c`: warning/target/exit flow, split success result + save +
  log hygiene, single checksum/success/save, NACK/LOCKED/TIMEOUT/ERROR results, split
  backoff + stop, manual target, invalid manual BSSID, port unavailable alert, storage save
  error, exit while running, store name parser.
- `test/host/test_ui_narrow_wps.c`: 240×240 pixel assertions for setup → single → DONE →
  save → saved, split progress/`first half found`/backoff, manual BSSID editor → LOCKED.
- Emulator: `test/emu/radio/v2-wps-pin.toml` with the fake WPS port in the radio image
  (`emu_wps_scene` poke: split/single success, fail, NACK, locked, timeout, error,
  unavailable). Status: **PASS** (see VALIDATION §3.28).

Status (AKN-0028/0034): **HOST_VERIFIED** + emulator scenario **PASS**; prod + kit builds
clean. **HIL_OPEN:** HIL-38 on a real owned AP has not been run.
