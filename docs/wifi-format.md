# Wi-Fi/BLE survey file — `logs/wifi_NNNN.txt`

> **Status (AKN ONE V1):** receive-only survey format v2 (AKN-0005, ADR-0056) keeps the
> aggregate/header fields of v1 and adds the per-AP detail (SSID, channel, band, PHY, first/last
> seen) and the passive security audit (RSN/WPA cipher suites, AKM, PMF, WPS, open/WEP). The
> v1 grammar is still read by `tools/akncard` for the old seed on the radio test image.

The Wi-Fi/BLE app (TASKS.md AKN-1008, AKN-0005) saves its survey to the user's own card, on a
confirmed press, as the next free `logs/wifi_NNNN.txt` (`0001` … `9999`; after `9999` a save is
refused with `no space`). Every line comes from pure, host-tested code: the Wi-Fi half from
`components/akn_wifi/wifi_log.c` (`test/host/test_wifi_log.c`), the security fields from
`components/akn_wifi/sec_audit.c` (`test/host/test_sec_audit.c`), the BLE half from
`ble_svc_line()` in `components/akn_ble/ble_svc.c` (`test/host/test_ble_svc.c`).

**What is in it** (docs/SECURITY_SCOPE.md §2): per-channel frame counts and RSSI, the distinct
BSSIDs, the AP detail table (SSID bytes as hex, channel, band, PHY, RSSI, frame count, first/last
capture timestamps), the security audit of each AP's latest beacon/probe response, the capture
summaries (channel, frame type/subtype, RSSI, BSSID, sequence number) and the BLE advertisers
(address, address type, RSSI, advertised local name). **Never** a frame body, EAPOL/key material
or any other payload. The SSID and BSSID stay on the device screen and on the operator's card;
nothing of the file reaches the console — the app logs only its name, size and hash.

## Format (version 2)

ASCII text, one record per line, `\n` line endings, no blank lines. In order:

```
# akn-one wifi survey v2
wifi channel=<c> aps=<n> frames=<total> captures=<held>/<pushed>
chan=<n> frames=<f> rssi=<min>/<max>/<last>                one per channel 1..14 that saw a frame
ap=<bssid> ssid=<hex|-> channel=<c> band=2.4 phy=<phy> rssi=<last>/<min>/<max> frames=<f> first=<us> last=<us>
sec=<bssid> label=<label> group=<cipher> ciphers=0x<mask> akms=0x<mask> pmf=<c><r> wps=<state> open=<0|1> wep=<0|1> rsn=<0|1> wpa=<0|1> privacy=<0|1> wps_cfg=<0|1> wps_locked=<0|1> wps_ver=<n> wps_present=<0|1> malformed=0x<bits>
ch=<n> t=<type>/<subtype> rssi=<dbm> bssid=<bssid> seq=<n>   the held capture summaries, oldest first
ble devices=<n> reports=<n>
dev=<addr> type=<t> rssi=<dbm> name=<name>                 one per advertiser, first seen first
-- end --
```

* `channel` is the radio's current channel (`0` before the first hop). `captures=<held>/<pushed>`:
  the ring keeps the newest 64 summaries (`WIFI_CAPTURE_RING`), `pushed` counts every frame ever
  summarised, so `held < pushed` means older summaries were overwritten.
* `<bssid>` is lower-case `aa:bb:cc:dd:ee:ff` (addr3). `ssid=` is the SSID's bytes as lower-case
  hex (`-` for a hidden/empty SSID, already copied out of the frame by `survey_add_at()`).
* The `ap=` line is one per AP table entry, first seen first (at most 32). `channel` is 1..14,
  `band` is `2.4` (the only band this radio observes), `phy` is `11b`, `11g`, `11n` or `unknown`
  (from the beacon's rates and HT-capability element). `rssi` is last/min/max dBm, `first` and
  `last` are the first/last capture timestamps in monotonic microseconds.
* The `sec=` line carries the audit of that AP's latest beacon/probe response:
  `label` is the observed mode (`open`, `WEP`, `WPA2-PSK`, `WPA3-SAE`, `WPA2/3-Personal`,
  `WPA2-Enterprise`, `WPA3-Enterprise`, `OWE`, `WPA-PSK`, `WPA-Enterprise`, `WPA2`, `unknown`);
  `group` is one `sec_cipher_name()`; `ciphers` and `akms` are the pairwise-cipher and AKM bitmasks
  (`sec_audit.h`); `pmf` is two bits `MFPC` `MFPR` from RSN Capabilities; `wps`
  is `absent`, `enabled` (IE present, well-formed, not locked) or `locked`; `open`/`wep` are the
  capability-privacy observations; `rsn`/`wpa`/`privacy`/`wps_cfg`/`wps_locked`/`wps_present` are
  the IE/attribute flags, `wps_ver` the WPS Version attribute, and `malformed` bit 0 RSN, bit 1
  WPA, bit 2 WPS, bit 3 IE-section.
* `type` and `subtype` are the 802.11 frame-control fields (`0/8` is a management beacon).
  `seq` is the sequence number (sequence-control >> 4).
* `type=` of a BLE device is the address type (`0` public, `1` random, …). `name` is the advertised
  local name with every byte outside `!`..`~` shown as `.`, or `-` when none was seen.
* The tables are bounded: at most 32 BSSIDs, 32 AP entries and 32 BLE devices.
* `-- end --` closes a complete file. No line exceeds 255 bytes (`WIFI_LOG_LINE`).

### Security findings: observation, not exploit claims

`sec_audit_findings()` (and the AP detail screen) phrase only what the received elements
advertise: `open (no privacy bit, no RSN/WPA IE)`, `WEP (privacy bit set, no RSN/WPA IE)`,
`PMF absent (RSN MFPC=0)`, `PMF capable (not required)`, `PMF required (802.11w)`,
`WPS enabled`, `WPS locked`, `WPS configured`, `TKIP cipher advertised`, `WPA (legacy) IE
advertised`, and malformed-element notes. A finding is never a vulnerability claim and no
active probing is performed.

## Writing, reading back and checking

The app's worker (`apps/app_wifi/wifi_files.c`) snapshots the survey (with its AP/security table),
the capture ring and the device list when the save is confirmed, lists `logs/` for the highest
existing `wifi_NNNN.txt`, writes the next one atomically (`AKN_FILE_WRITE_ATOMIC`: a failed save
leaves no partial file) while hashing what it writes (FNV-1a 32-bit), then opens the file again,
hashes it and reads it back line by line through the pure parser `wifi_log_parse_line()`
(`wifi_log.c`): the parsed survey's channel counters, BSSIDs, AP details and security audit are
compared field for field with the snapshot. Length, hash and parsed content must all match. The
log line is

```
wifi: capture saved wifi_0042.txt 3789 B hash 0xcee048e7 read back match
```

A mismatch is reported (`wifi: capture read-back mismatch …`, a "Save failed" alert); without a
mounted card the save is refused before it starts (`wifi: capture refused (<storage state>)`, a
"No card" alert).

## Example

Made from the spec-derived host vector (BSSID `00:11:22:33:44:55`, SSID `Akn`, not a real
network), the shape of the radio test image's seed
(`test/emu/radio_image/seed/akn/logs/wifi_0041.txt`):

```
# akn-one wifi survey v2
wifi channel=6 aps=1 frames=1 captures=1/1
chan=6 frames=1 rssi=-42/-42/-42
ap=00:11:22:33:44:55 ssid=- channel=6 band=2.4 phy=unknown rssi=-42/-42/-42 frames=1 first=0 last=0
sec=00:11:22:33:44:55 label=unknown group=NONE ciphers=0x00000000 akms=0x00000000 pmf=00 wps=absent open=0 wep=0 rsn=0 wpa=0 privacy=0 wps_cfg=0 wps_locked=0 wps_ver=0 wps_present=0 malformed=0x0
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
default 250 ms) with deterministic timestamps and feeds the app's History bar graph. The
service's fixed state budget rose to 32 KiB in ADR-0056 to hold the AP/security table.

The session's own capture log is written to the user's card only through the storage API;
the console still carries counts and header fields, never raw frame octets or identifiers.
The PCAP file-export UI is a later feature task; the writer core and the in-place ring
consumer path are implemented and host-tested now. AKN-0009 (ADR-0060) adds the first app
export path: the PMKID/handshake app writes its captured EAPOL frames through the same
`pcap_writer` core as `captures/<name>.pcap` (see below).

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

## PMKID / EAPOL handshake export — `captures/<name>.22000` and `.pcap` (AKN-0009, ADR-0060)

The `WiFi: PMKID/Handshake` app captures EAPOL-Key frames on the selected AP/channel from
the full 802.11 data frames and exports one capture as two files in `captures/`:

```
<ssid up to 8 safe chars>_<last 4 hex of BSSID>_<pmkid|hs>_<NNNN>.22000
<same stem>.pcap
```

(`NNNN` is the next free `0001`…`9999` index found by scanning `captures/`; the SSID is
reduced to `[A-Za-z0-9_-]` and `ap` when empty.) The `.22000` line is hashcat mode 22000
(`WPA-PBKDF2-PMKID+EAPOL`), lowercase hex fields separated by `*`:

```
WPA*01*PMKID*MAC_AP*MAC_STA*ESSID***
WPA*02*MIC*MAC_AP*MAC_STA*ESSID*NONCE_AP*EAPOL*MESSAGEPAIR
```

* PMKID/MIC are 16 bytes (32 hex), MACs 6 bytes (12 hex, no separators), ESSID 0–32 raw
  bytes (hex), NONCE_AP = ANonce from M1/M3 (64 hex), EAPOL = the complete EAPOL frame
  including its 4-octet header (hex), MESSAGEPAIR = `00` M1+M2, `01` M1+M4, `02` M2+M3,
  `03` M3+M4. The PMKID form leaves the last three empty fields (`***` after the ESSID).
* `eapol_core` accepts unprotected Data/QoS-Data frames with ToDS xor FromDS, LLC/SNAP
  `AA AA 03 00 00 00 88 8E`, EAPOL type 2 and RSN descriptor type 2; management
  (WPA3/SAE auth), protected/encrypted data frames and non-EAPOL payloads are skipped. It
  classifies M1–M4 from the Key Info install/ack/secure/mic bits and extracts a PMKID KDE
  (`0xDD 0x14 00 0F AC 04` + 16 bytes) from Key Data.
* The `.pcap` uses the existing `pcap_writer` core (`LINKTYPE_IEEE802_11 = 105`,
  little-endian, microsecond timestamps, truthful `incl_len`/`orig_len`) and contains the
  captured EAPOL 802.11 frames oldest first.
* `pmkid_store` writes both files atomically, then opens and reads each back: the `.22000`
  line is parsed by `wpa22000_parse_line()` and compared field by field with the capture;
  the `.pcap` global header, packet lengths and EOF are checked against the expected frame
  list. Only a validated pair counts as saved; a failure removes partial files, reports the
  error on screen (`save err: <label>`) and logs only `pmkid: saved type=<pmkid|hs> read back
  match` / `save failed: <err>` — never the SSID, MACs or key material.
* Offline cracking is a PC task (hashcat mode 22000); WPA3/SAE is out of scope. The UI
  states the single-radio limit (capture/trigger and AP mode are not simultaneous) and the
  trigger mode wraps the bounded AKN-0006 deauth policy. Real WPA2 capture and PC hashcat /
  pcap verification remain the HIL gate.

## Beacon/probe variant IEs (AKN-0024, ADR-0073)

`components/akn_wifi_attack/dot11_mgmt.c` adds pure, bounds-checked variant builders behind
the same 24-byte 802.11 header / 12-byte beacon fixed fields used by the AKN-0007 builders
(`test/host/test_dot11_mgmt.c` byte vectors):

* **IE helper** — `dot11_ie_append(out, off, cap, id, data, len)` appends `[id][len][data]`
  and returns the new offset, or `0` on bad args/overflow (`len > 255` refused).
* **Hidden SSID beacon** — `dot11_beacon_build_hidden()` emits the SSID IE with length 0
  (`00 00`) while keeping the normal supported-rates/DS IEs and capability field.
* **Full 32-byte and UTF-8 SSIDs** — the secure/UTF-8 paths accept an arbitrary byte string
  up to 32 octets (full length is not truncated). Built-in presets are `AKN-TEST-Ü`
  (`41 4b 4e 2d 54 45 53 54 2d C3 9C`, 11 bytes) and `AKN-📡`
  (`41 4b 4e 2d F0 9F 93 A1`, 8 bytes), cycled by `frame_index % 2`; frames carry the raw
  bytes in the SSID IE (the IE length counts bytes, not characters).
* **RSN-IE look beacon** — `dot11_beacon_build_rsn_look()` sets the capability field to
  `ESS | PRIVACY` (`0x0011`) and appends the 20-byte RSN IE (`30 14`):
  version `01 00`, group cipher CCMP `00 0F AC 04`, pairwise count 1 + CCMP `00 0F AC 04`,
  AKM count 1 + either PSK `00 0F AC 02` (WPA2-PSK look) or SAE `00 0F AC 08` (WPA3-SAE
  look), RSN capabilities `00 00`. No key, PMK, MIC or handshake material is built or sent;
  the app labels this mode `RSN IE look only` / `open/no encryption`. `FLOOD_MODE_BEACON_RSN_LOOK`
  alternates the two AKM looks by `frame_index & 1` with the built-in SSID `AKN-RSN`.
* **Mixed probe request** — `dot11_probe_build_mixed()` takes up to the configured SSID list
  and emits, by `variant % (count + 1)`, either one listed SSID IE or the wildcard SSID IE
  (length 0) when the remainder equals `count`; the IE set is SSID, Supported Rates,
  Extended Supported Rates (`32 04 0C 12 18 24`) and DS channel, so its length/IE layout
  differs from `dot11_probe_build()`.

`flood_ctrl` exposes these as `FLOOD_MODE_BEACON_RSN_LOOK`, `FLOOD_MODE_BEACON_HIDDEN`,
`FLOOD_MODE_BEACON_UTF8` and `FLOOD_MODE_PROBE_MIX` with the unchanged rate (10–1000 ms),
duration (≤60 s) and channel/hop limits; `frame_index` advances after each successful TX so
the presets rotate deterministically. `WiFi: Beacon/Probe` lists all 8 modes; the RSN-look
confirmation replaces the frame-level lines with `RSN IE look only` and `open/no encryption`.
Host vectors live in `test/host/test_dot11_mgmt.c`, `test/host/test_flood_ctrl.c` and
`test/host/test_ui_wifi_beacon.c`.
