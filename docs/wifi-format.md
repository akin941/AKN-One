# Wi-Fi/BLE survey file — `logs/wifi_NNNN.txt`

> **Status (AKN ONE V1): historical reference.** The receive-only survey format below comes
> from the V0.x programme. V1 adds PCAP capture and hashcat 22000 export alongside the survey
> log ([SECURITY_SCOPE.md](SECURITY_SCOPE.md) §3.1, [V1_PLAN.md](V1_PLAN.md) §2.5).

The Wi-Fi/BLE app (TASKS.md AKN-1008) saves its survey to the user's own card, on a
confirmed press, as the next free `logs/wifi_NNNN.txt` (`0001` … `9999`; after `9999` a save is
refused with `no space`). Every line comes from pure, host-tested code: the Wi-Fi half from
`components/akn_wifi/wifi_log.c` (`test/host/test_wifi_log.c`), the BLE half from
`ble_svc_line()` in `components/akn_ble/ble_svc.c` (`test/host/test_ble_svc.c`).

**What is in it — aggregate and header fields only** (docs/SECURITY_SCOPE.md §2): per-channel
frame counts and RSSI, the distinct BSSIDs, the capture summaries (channel, frame type/subtype,
RSSI, BSSID, sequence number) and the BLE advertisers (address, address type, RSSI, advertised
local name). **Never** a frame body, an SSID, EAPOL/key material or any other payload. Nothing of
the file is printed to the console: the app logs only its name, size and hash.

## Format (version 1)

ASCII text, one record per line, `\n` line endings, no blank lines. In order:

```
# akn-one wifi survey v1
wifi channel=<c> aps=<n> frames=<total> captures=<held>/<pushed>
chan=<n> frames=<f> rssi=<min>/<max>/<last>          one per channel 1..14 that saw a frame
ap=<bssid>                                            one per distinct BSSID, first seen first
ch=<n> t=<type>/<subtype> rssi=<dbm> bssid=<bssid> seq=<n>   the held capture summaries, oldest first
ble devices=<n> reports=<n>
dev=<addr> type=<t> rssi=<dbm> name=<name>            one per advertiser, first seen first
-- end --
```

* `channel` is the radio's current channel (`0` before the first hop). `captures=<held>/<pushed>`:
  the ring keeps the newest 64 summaries (`WIFI_CAPTURE_RING`), `pushed` counts every frame ever
  summarised, so `held < pushed` means older summaries were overwritten.
* BSSIDs are lower-case `aa:bb:cc:dd:ee:ff` in frame order (addr3). BLE addresses are lower-case,
  most significant octet first (NimBLE holds them least significant first).
* `type` and `subtype` are the 802.11 frame-control fields (`0/8` is a management beacon).
  `seq` is the sequence number (sequence-control >> 4).
* `type=` of a BLE device is the address type (`0` public, `1` random, …). `name` is the advertised
  local name with every byte outside `!`..`~` shown as `.`, or `-` when none was seen.
* The tables are bounded: at most 32 BSSIDs and 32 BLE devices.
* `-- end --` closes a complete file. No line exceeds 79 bytes.

## Writing and checking

The app's worker (`apps/app_wifi/wifi_files.c`) snapshots the survey, the capture ring and the
device list when the save is confirmed, lists `logs/` for the highest existing `wifi_NNNN.txt`,
writes the next one atomically (`AKN_FILE_WRITE_ATOMIC`: a failed save leaves no partial file)
while hashing what it writes (FNV-1a 32-bit), then reads the file back and compares length and
hash. The log line is

```
wifi: capture saved wifi_0042.txt 3789 B hash 0xcee048e7 read back match
```

A mismatch is reported (`wifi: capture read-back mismatch …`, a "Save failed" alert); without a
mounted card the save is refused before it starts (`wifi: capture refused (<storage state>)`, a
"No card" alert).

## Example

The radio test image's seed (`test/emu/radio_image/seed/akn/logs/wifi_0041.txt`), made from
the spec-derived host vector (BSSID `00:11:22:33:44:55`, not a real network):

```
# akn-one wifi survey v1
wifi channel=6 aps=1 frames=1 captures=1/1
chan=6 frames=1 rssi=-42/-42/-42
ap=00:11:22:33:44:55
ch=6 t=0/8 rssi=-42 bssid=00:11:22:33:44:55 seq=256
ble devices=0 reports=0
-- end --
```

## Full-frame capture record (AKN-0004, ADR-0052)

The survey log above keeps aggregate and header fields only. Alongside it the Wi-Fi service
keeps a bounded in-memory ring of **raw frames** (`components/akn_wifi/capture_core.h`) for
the frame parser and a PCAP export writer:

| Field | Meaning |
| --- | --- |
| `timestamp_us` | capture time, monotonic `esp_timer` microseconds |
| `len` | captured octets in `data` (1..2346) |
| `wire_len` | on-air frame length reported by the radio, including FCS |
| `rssi` | dBm |
| `channel` | 2.4 GHz channel 1..14 |
| `truncated` | capture is incomplete (`wire_len > len` or flagged by the transport) |
| `data[2346]` | raw frame octets |

The documented maximum is **2346 octets** (`WIFI_CAPTURE_FRAME_MAX`, the maximum 802.11
MPDU length: 2304-octet MSDU plus MAC header, LLC/SNAP and FCS). A larger frame is copied
truncated with `truncated = true` and the true `wire_len`; **truncated captures are never
handed to `dot11_parse`** and never counted in the survey or the summary ring above. The
ring holds 8 records (oldest overwritten) inside the PSRAM-backed service state (≤ 20 KiB
ring budget, static-asserted; ADR-0052). A separate pure 32-window channel/RSSI history
(`history_core`) records the channel-hop schedule (channels 1..14, `AKN_WIFI_HOP_MS` dwell,
default 250 ms) with deterministic timestamps.

The session's own capture log is written to the user's card only through the storage API;
the console still carries counts and header fields, never raw frame octets or identifiers.
The PCAP file-export UI is a later feature task; the writer core and the in-place ring
consumer path are implemented and host-tested now.

## PCAP export (`pcap_writer`)

Classic libpcap file format, little-endian, microsecond timestamps, network
`LINKTYPE_IEEE802_11 = 105`. Every file is:

**Global header (24 bytes):**

| Offset | Size | Field | Value |
| --- | --- | --- | --- |
| 0 | 4 | magic | `0xa1b2c3d4` (`d4 c3 b2 a1` on disk) |
| 4 | 2 | version major | 2 |
| 6 | 2 | version minor | 4 |
| 8 | 4 | thiszone | 0 |
| 12 | 4 | sigfigs | 0 |
| 16 | 4 | snaplen | 2346 |
| 20 | 4 | network | 105 (`LINKTYPE_IEEE802_11`) |

**Packet record (16-byte header + `incl_len` bytes):**

| Offset | Size | Field | Value |
| --- | --- | --- | --- |
| 0 | 4 | `ts_sec` | `timestamp_us / 1_000_000` |
| 4 | 4 | `ts_usec` | `timestamp_us % 1_000_000` |
| 8 | 4 | `incl_len` | captured octets (`len`) |
| 12 | 4 | `orig_len` | on-air frame length (`wire_len`) |
| 16 | `incl_len` | packet data | raw captured octets |

Truncation is truthful: for a flagged capture `incl_len < orig_len`. `pcap_write_ring()`
writes the global header and every held ring frame oldest-first through a byte sink without
copying frames through the UI task (the storage layer supplies the sink).
