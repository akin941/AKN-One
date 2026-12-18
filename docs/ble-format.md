# BLE advertising payloads, TX limits and GATT explorer — AKN-0010 / AKN-0012

> **Status (AKN ONE V1):** infrastructure (AKN-0010), scanner and spam app (AKN-0011) and
> GATT explorer (AKN-0012). Pure builders, policy/arbiter and spam controller live in
> `components/akn_ble_attack/`; the NimBLE non-connectable port is
> `port/ble_attack_port.c`. The pure GATT core (`gatt_core.c`) and NimBLE GATT client port
> (`port/ble_gatt_port.c`) live in `components/akn_ble_gatt/`. Builders are host-tested
> (`test/host/test_ble_adv_build.c`), limits/arbiter in `test/host/test_ble_adv_policy.c`,
> spam modes/state in `test/host/test_ble_spam_ctrl.c`, GATT formatting/model/state in
> `test/host/test_ble_gatt.c`. Parsed scanner fields live in `components/akn_ble/ble_adv.c`
> (`test/host/test_ble_adv.c`). ADR-0049 as amended by ADR-0053/ADR-0062 governs what may
> transmit or connect and ADR-0061/ADR-0062 the apps; SECURITY_SCOPE.md §3.3 states the
> operator boundary.

## Legacy advertising payload (`AKN_BLE_ADV_MAX = 31`)

A legacy advertising payload is a sequence of AD structures, each:

```
[length:1] [type:1] [data: length-1 bytes]
```

`length` counts the type octet plus the data. `ble_adv_ad_*()` builders append one
structure at an offset and return the new total length, or `0` when the input is bad or the
result would exceed the caller's capacity or 31 octets. Callers compose by passing the
returned length as the next offset.

| Builder | Type | Layout |
| --- | --- | --- |
| `ble_adv_ad_flags` | `0x01` | `02 01 <flags>` (common default `0x06`: LE General Discoverable, BR/EDR not supported) |
| `ble_adv_ad_uuid16` | `0x03` complete / `0x02` partial | `[1+2n] <type> u0_lo u0_hi ...` (little-endian on air) |
| `ble_adv_ad_uuid128` | `0x07` complete / `0x06` partial | `[1+16n] <type> <16 bytes per UUID, on-air order>` |
| `ble_adv_ad_name` | `0x09` complete / `0x08` shortened | `[1+n] <type> <name bytes>` (n ≤ 29 to fit a legacy payload) |
| `ble_adv_ad_mfg` | `0xFF` | `[3+n] FF <company lo> <company hi> <data>` |
| `ble_adv_ad_service_data16` | `0x16` | `[3+n] 16 <uuid lo> <uuid hi> <data>` |

## iBeacon (`ble_adv_build_ibeacon`)

Manufacturer Specific Data for Apple (`0x004C`) with the iBeacon header, followed by a
16-byte UUID in canonical order, big-endian major/minor and signed TX power. The full
builder prepends Flags `0x06`.

```
02 01 06                                            Flags
1A FF 4C 00 02 15                                   len=26, mfg, Apple 0x004C, type 0x02, len 0x15
<16-byte UUID>                                      canonical (printed) order
<major hi> <major lo> <minor hi> <minor lo> <tx>    BE major/minor, signed TX power at 1 m
```

Total: 30 octets (3 Flags + 27 iBeacon structure). `ble_adv_ad_ibeacon` emits the 27-octet
structure alone.

## Eddystone-URL (`ble_adv_build_eddystone_url`)

Service Data `0x16` with UUID `0xFEAA` (little-endian `AA FE`), frame type `0x10`, signed
TX power and the encoded URL. The builder folds `http://www.`, `https://www.`, `http://`,
`https://` into scheme bytes `0x00`–`0x03` and maps the reserved suffixes (`.org/`, `.com/`,
`.co.uk/`, …) to bytes `0x00`–`0x13`. Characters outside the Eddystone URL alphabet make
the build fail (`0`).

```
02 01 06                                            Flags (full builder only)
[6+url_len] 16 AA FE 10 <tx> <encoded url>          len = 1 + 2 + 1 + 1 + url_len
```

Example: `https://www.example.com/` with TX power −20 (`0xEC`) encodes as
`01 'e' 'x' 'a' 'm' 'p' 'l' 'e' 06` (scheme 0x01, literal name, `.com/` = 0x06).

## Eddystone-UID (`ble_adv_build_eddystone_uid`)

```
02 01 06                                            Flags (full builder only)
17 16 AA FE 00 <tx> <10-byte namespace> <6-byte instance> 00 00
```

Total: 27 octets (3 Flags + 24 structure); the trailing `00 00` is the reserved RFU field.

## Policy limits and the single-radio arbiter

Fixed constants in `akn_ble_attack.h` (not Kconfig-tunable):

| Limit | Value |
| --- | --- |
| Minimum advertising interval | 100 ms (160 × 0.625 ms units) |
| Maximum advertising interval | 10,240 ms (16,384 units) |
| Maximum run duration | 60,000 ms |
| Maximum payload burst | 32 configurations per run |
| Maximum run starts | 8 per 60,000 ms window |
| Minimum restart cool-down | 1,000 ms after a stop |

`ble_adv_policy_apply()` clamps the requested interval/duration/burst into these bounds
(interval units rounded up so the interval is never shortened) and rejects a zero field
with `AKN_ERR_INVALID_ARG`. `ble_radio_adv_begin()` applies the policy itself and records
the clamped duration; the caller checks `ble_radio_adv_expired()` and stops.

The BLE radio is single-owner: the arbiter has `IDLE`, `SCAN` and `ADV` modes. Advertising
is refused (`AKN_ERR_BUSY`) while the passive scan owns the radio, the scan is refused while
advertising owns it, and a second advertising start is refused. `ble_radio_scan_end()`
never releases advertising's ownership. The NimBLE port is started lazily by the attack
app, never at boot, is non-connectable and non-discoverable, and reuses the observer
transport's NimBLE session if it is already up.

## Scanner parsed advertisement fields (AKN-0011, ADR-0061)

`ble_adv_parse()` / `ble_adv_parse_ad()` populate the shared `ble_adv_t` and
`ble_svc_on_report_at()` stores each device's address, address type, name, RSSI,
`last_seen_ms`, report count and the latest raw AD section (up to 31 octets):

| Field | Source AD type | Notes |
| --- | --- | --- |
| Flags | `0x01` | `has_flags`, `flags` |
| UUID16 list | `0x02`/`0x03` | little-endian on air, list bounded by `BLE_ADV_MAX_UUIDS` |
| UUID128 list | `0x06`/`0x07` | `uuid128_complete` + `uuid128_len` octets (`16` per UUID) |
| Local name | `0x08`/`0x09` | bounded copy |
| Manufacturer data | `0xFF` | company ID (LE16) + payload, bounded copy |
| Service Data 16 | `0x16` | UUID + payload, stored in `svc_data16` |

Beacon detection is reported as `ble_beacon_t`: `iBeacon` when manufacturer data starts with
Apple `0x004C` + `02 15` and is at least 25 octets; Eddystone when Service Data is
`AA FE` (`0xFEAA`) with frame byte `0x00` (UID), `0x10` (URL) or any other frame
(`eddystone`); otherwise `none`. `ble_beacon_str()` returns the screen/log label.

## Spam modes and presets (AKN-0011, ADR-0061)

The pure `ble_spam_ctrl` composes payloads with `adv_build` and rotates them per interval:

| Mode | Payload mix |
| --- | --- |
| `adv_flood` | Flags plus a rotating random pick: 16-bit UUID group, 128-bit UUID, neutral name, or manufacturer data (`0xFFFF`) |
| `uuid_spam` | Alternating 16-bit UUID lists and 128-bit UUIDs |
| `name_spoof` | Neutral example names only (`Akn Sensor`, `Lab Beacon`, `Test Node`, …) — never real brand names |
| `ibeacon` | Complete iBeacon frame (UUID/major/minor/TX); presets A/B override the UUID/major/minor/TX |
| `eddystone` | Alternating Eddystone-URL (`https://example.com/`) and Eddystone-UID (namespace/instance) with TX; presets A/B override URL/TX |

Defaults are 250 ms interval, 5000 ms duration and burst 32 (burst 8/16/32 and duration
5/10/30/60 s selectable; interval 100/250/500/1000 ms). Every run is confirmed showing mode,
rate, burst, duration and `TX while scanning is not possible`. The passive scan is stopped
and its arbiter ownership released before TX; changed payloads consume the burst allowance
via `ble_radio_adv_renew_payload()`, while an unchanged payload (e.g. iBeacon) reuses the
configuration. On stop/error/done/exit the advertising port and arbiter are released and the
passive scan resumes.

## GATT explorer (AKN-0012, ADR-0062)

The GATT client lives in `components/akn_ble_gatt/`: `gatt_core.c` is pure C (host-tested,
no ESP-IDF headers) and `port/ble_gatt_port.c` is the only NimBLE caller in the component.
The single-radio arbiter in `adv_policy.c` gained `BLE_RADIO_CONNECT`; the app stops and
releases the passive scan before connecting, the scan is refused while connected, and the
scan resumes after the connection ends. `sdkconfig.defaults` enables
`CONFIG_BT_NIMBLE_ROLE_CENTRAL=y` and `CONFIG_BT_CTRL_BLE_MASTER=y`; the host is still
brought up lazily, never at boot. There is no write, notify-subscribe or pairing call in the
port API.

### UUID text

UUIDs are stored in the pure model as canonical (printed) byte order, most significant octet
first, with length 2 (16-bit), 4 (32-bit) or 16 (128-bit bytes). The port converts NimBLE's
little-endian `u128.value[16]` by reversing it (`akn_gatt_uuid_from_le128()`).

| Length | Text | Example |
| --- | --- | --- |
| 2 | `0x` + 4 lowercase hex digits | `0x180d` |
| 4 | `0x` + 8 lowercase hex digits | `0x00001234` |
| 16 | canonical dashed lowercase UUID | `00112233-4455-6677-8899-aabbccddeeff` |

### Properties

`akn_gatt_props_str()` decodes the characteristic property bit mask in bit order into
space-separated tokens, `-` when zero: `BROADCAST` (0x01), `READ` (0x02), `WRITE_NO_RSP`
(0x04), `WRITE` (0x08), `NOTIFY` (0x10), `INDICATE` (0x20), `SIGNED_WRITE` (0x40),
`EXTENDED` (0x80). `akn_gatt_props_has_read()` tests `READ`.

### Bounded model and lines

`akn_gatt_model_t` keeps at most 12 services and 32 characteristics in flat arrays with
per-service `chr_first`/`chr_count` ranges (characteristics append to the most recently
added service; `AKN_ERR_NO_MEM` once a table is full). Each service stores UUID,
`start_handle`, `end_handle`; each characteristic stores UUID, `def_handle`, `val_handle`
and `properties`. List/line helpers:

- `akn_gatt_service_line()` → `S<index> <uuid> h=<start>-<end> n=<chrs>`
- `akn_gatt_char_line()` → `<uuid> h=<val_handle> <properties>`
- `akn_gatt_format_value()` → contiguous lowercase hex (`0102ab`), `-` for empty, at most
  `AKN_GATT_VALUE_MAX = 16` bytes (`AKN_GATT_VALUE_STR = 33`).

### Connection state machine

`akn_gatt_ctrl_t`: `IDLE → CONNECTING → DISCOVERING → READY → DISCONNECTED`; connect and
discovery each carry a 10,000 ms deadline (`AKN_GATT_CONNECT_TIMEOUT_MS`,
`AKN_GATT_DISCOVERY_TIMEOUT_MS`), checked wrap-safely with caller-supplied milliseconds.
`akn_gatt_ctrl_tick()` moves CONNECTING/DISCOVERING to DISCONNECTED with reason `timeout`;
`akn_gatt_ctrl_cancel()` (BACK) moves any active state to `user`; `akn_gatt_ctrl_disconnected()`
records `remote`/`error` (`none` becomes `error`); only IDLE/DISCONNECTED accept a new
`connect`. Labels: states `idle/connecting/discovering/ready/disconnected`; reasons
`none/user/timeout/remote/error`.

### Port, read and app flow

The port connects with `ble_gap_connect` (10 s duration, central role), discovers all
primary services with `ble_gattc_disc_all_svcs` and each service's characteristics with
`ble_gattc_disc_all_chrs`, and snapshots progress/model to the app. One explicit
`ble_gattc_read` is allowed only after a separate confirmation dialog; its result (ok/fail,
handle, length, ≤16 bytes) is returned through the status snapshot and logged
(`gatt read result ok=1 handle=… len=… data=…`). Disconnect is `ble_gap_conn_cancel` while
connecting or `ble_gap_terminate` once connected, symmetric on BACK/timeout/app exit.
The `app_ble` flow is: scanner list → device detail (`OK: GATT explore`) → confirm dialog
(`connect to <addr>`, `owned/target device only`, `scan stops while connected`) → CONNECTING
→ DISCOVERING → SERVICES (UUID + handle range + count) → CHARS (UUID + value handle +
properties) → CHAR detail (`OK: read` only when READ is set; non-readable characters refuse
with an alert) → explicit read confirmation → VALUE shown and logged → BACK steps up, BACK on
SERVICES disconnects (`REASON user`) → DISCONNECTED screen → BACK/OK returns to the scanner
and resumes the passive scan. Timeouts show `REASON timeout` and `timed out`; connection
failure shows an alert and resumes the scan. Device addresses/names and UUIDs are drawn on
screen only; console logs carry indices, handles, counts and the explicit read result, never
device identity. The radio emulator image substitutes `akn_ble_gatt` with a fake port
(connect → discovering → ready with two canned services, read returns `41 4b 4e`).

## Connection flood (AKN-0024, ADR-0073)

`components/akn_ble_attack/conn_flood_ctrl.c/h` is a pure controller (no ESP-IDF headers)
that runs bounded lightweight connection attempts against **one explicitly selected owned
device**:

| Limit | Value |
| --- | --- |
| Target | one 6-byte address + address type `0..3`; all-zero address or type >3 refused |
| Attempt interval | 500–3000 ms (clamped, zero refused) |
| Connect timeout | 1000–5000 ms (clamped, zero refused) |
| Run duration | 1000–60,000 ms (clamped to the same 60 s ceiling as advertising) |
| Max attempts | 1–60 (clamped) |
| Start rate | 8 starts per 60,000 ms window, 1,000 ms minimum restart gap |
| Timeout grace | 1,000 ms past the attempt deadline before the controller cancels |

State machine: `IDLE → CONFIRMED → RUNNING → STOPPED`; stop reasons `NONE`, `DONE`, `USER`,
`TIMEOUT`, `ERROR`. The controller uses external `now_us`, invokes a connect-attempt callback
(`addr, addr_type, timeout_ms`) and a cancel callback on stop/duration/timeout, consumes
attempt results (`NONE`, `CONNECTED`, `FAILED`, `TIMEOUT`) via `conn_flood_ctrl_result()`,
and keeps counters for attempts/connected/errors plus elapsed/remaining milliseconds.
Attempts are scheduled `result + interval`; a successful connection counts as `connected`
and the port immediately terminates the link so the next attempt can run. The controller
owns the single-radio arbiter (`ble_radio_connect_begin/end`): passive scan and advertising
are refused while a flood owns the radio, and `conn_flood_ctrl_scan_begin/end()` prevent a
scan from starting during attempts. `stop()` cancels an active attempt through the stored
callback and releases the arbiter; `reset()` clears history. Labels: modes
`idle/confirmed/running/stopped`, stop reasons `none/done/user/timeout/error`, results
`none/connected/failed/timeout`.

### Port seam

`components/akn_ble_gatt/port/ble_gatt_port.c` adds
`akn_ble_gatt_port_conn_attempt(addr, addr_type, timeout_ms)`,
`akn_ble_gatt_port_conn_cancel()` and `akn_ble_gatt_port_conn_status_copy()` (active flag,
`result_seq`, result). The port validates the timeout bounds, ensures the NimBLE host is up,
refuses (`AKN_ERR_BUSY`) while a GATT explorer connect is active, calls `ble_gap_connect`
with the same connection parameters as the GATT client, discards a cancelled in-flight
connect, classifies `BLE_HS_ETIMEOUT` as `TIMEOUT` (other failures `FAILED`), and terminates
a successful link immediately so the attempt is lightweight. It uses only NimBLE calls
already in the GATT port allowlist (`ble_gap_connect`, `ble_gap_conn_cancel`,
`ble_gap_terminate`), so no radio-policy change was needed.

### App flow

`BLE: Scanner/Spam` → device detail → `RIGHT: conn flood` opens the setup screen for the
selected scanner device: interval (500/1000/2000/3000 ms), timeout (1000/2000/3000/5000 ms),
duration (5/10/30/60 s) and max attempts (5/10/20/60), with footer `owned device only` and
`scan stops during flood`. A confirmation dialog names the target address + type and the
selected bounds; on start the passive scan is stopped, the arbiter is taken and the running
screen shows attempts/connected/errors, elapsed/remaining, interval/timeout,
`scan off: conn owns radio` and `BACK stops now`. BACK stops immediately (cancels the active
attempt), the stopped screen shows the final stop reason/counters, and BACK/exit returns to
the scanner and resumes the passive scan. Long-BACK/app exit also cancels and leaves the
radio clean. Console logs carry numeric fields and state labels only — never the address.
Host tests: `test/host/test_ble_conn_flood.c` (policy/validation, cadence/counters,
timeout/cancel/error paths, limits/stop, arbiter/cooldown/start rate) and
`test/host/test_ui_ble.c` (setup/run/stop/done/exit; 240×240 narrow assertions).
