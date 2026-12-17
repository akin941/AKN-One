# BLE advertising payloads and TX limits — AKN-0010

> **Status (AKN ONE V1):** infrastructure for the BLE advertising-spam feature (AKN-0011).
> Pure builders and the policy/arbiter core live in `components/akn_ble_attack/`; the
> NimBLE non-connectable port is `port/ble_attack_port.c`. Builders are host-tested
> (`test/host/test_ble_adv_build.c`), limits/arbiter in `test/host/test_ble_adv_policy.c`.
> ADR-0049 as amended by ADR-0053 governs what may transmit; SECURITY_SCOPE.md §3.3 states
> the operator boundary.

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
