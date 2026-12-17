# Raw-L2 ARP spoof format and bounds (`akn_net_attack 1`)

The Net: ARP Spoof app (`app_net_attack`, AKN-0022, ADR-0071) poisons two ARP caches on an
authorised lab network over raw 802.11 data frames and restores them on stop, duration end
or app exit. The wire formats and the poisoning controller are pure and host-tested in
`components/akn_net_attack` (`net_l2.c`, `net_arp.c`); the radio calls live only in
`port/net_attack_port.c`.

**Scope and honesty.** Authorised lab network / owned AP and devices only. There is no
stealth mode, no autorun, no background run, no persistent state and no packet capture;
every run requires the warning screen, an explicit target/mode/parameter setup and a
confirmation dialog. Console logs carry counts, channel and state labels only — never an IP
or MAC address. The radio opens an unassociated `WIFI_MODE_STA` interface on one channel and
is closed on stop/exit.

## 802.11 data frame (non-QoS, 24-octet header)

Built by `net_l2_build_data()`:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | Frame Control byte 0: protocol 0, type data 2 (`0x08`), subtype 0 |
| 1 | 1 | Frame Control byte 1: bit 0 ToDS, bit 1 FromDS (others 0) |
| 2 | 2 | Duration (0) |
| 4 | 6 | Address 1 (RA/DA) |
| 10 | 6 | Address 2 (TA/SA) |
| 16 | 6 | Address 3 (DA/SA/BSSID) |
| 22 | 2 | Sequence Control (little-endian; 0 for controller frames) |
| 24 | 8 | LLC/SNAP: `AA AA 03 00 00 00` + EtherType big-endian (`08 06` for ARP, `08 00` IPv4) |
| 32 | n | Payload (≤ 1500 octets; `NET_L2_MAX_PAYLOAD`) |

The parser (`net_l2_parse_data`) accepts data frames, rejects protected frames, handles the
WDS address-4 header (ToDS+FromDS, +6 octets), QoS Control (subtype bit 3, +2) and HT
Control (QoS + Order bit, +4) offsets, and extracts LLC/SNAP only for the `AA AA 03 00 00 00`
prefix. ARP extraction (`net_arp_parse_frame`) accepts EtherType `0x0806` only.

## ARP packet (Ethernet/IPv4, 28 octets)

Built by `net_arp_build()`; multi-byte fields are big-endian:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 2 | HTYPE = 1 (Ethernet) |
| 2 | 2 | PTYPE = `0x0800` (IPv4) |
| 4 | 1 | HLEN = 6 |
| 5 | 1 | PLEN = 4 |
| 6 | 2 | OPER = 1 request / 2 reply |
| 8 | 6 | SHA (sender hardware address) |
| 14 | 4 | SPA (sender protocol address) |
| 18 | 6 | THA (target hardware address) |
| 24 | 4 | TPA (target protocol address) |

`net_arp_parse` refuses any other HTYPE/PTYPE/HLEN/PLEN/op or a payload shorter than 28
octets.

## Poison and restore frames

The controller models a victim host (`victim_mac`, `victim_ip`), the gateway/AP
(`gateway_mac`, `gateway_ip`) and the attacker (`attacker_mac`). Each poison round sends two
ARP replies:

| Direction | 802.11 | addr1 | addr2 | addr3 | ARP reply (SHA / SPA / THA / TPA) |
| --- | --- | --- | --- | --- | --- |
| Victim | FromDS | victim MAC | gateway MAC | attacker MAC | attacker MAC / gateway IP / victim MAC / victim IP |
| Gateway | ToDS | gateway MAC | attacker MAC | gateway MAC | attacker MAC / victim IP / gateway MAC / gateway IP |

Stop, duration end or app exit sends restore rounds with the real LAN mappings
(`NET_ARP_RESTORE_REPEATS = 3`, i.e. three pairs = six frames):

| Direction | 802.11 | addr1 | addr2 | addr3 | ARP reply (SHA / SPA / THA / TPA) |
| --- | --- | --- | --- | --- | --- |
| Victim | FromDS | victim MAC | gateway MAC | gateway MAC | gateway MAC / gateway IP / victim MAC / victim IP |
| Gateway | ToDS | gateway MAC | victim MAC | gateway MAC | victim MAC / victim IP / gateway MAC / gateway IP |

The result reports `restore: ok` only when all six restore frames were accepted by the radio;
otherwise `restore: err (n)` (and `restore: none` when no TX callback was available).

## Optional forwarding

In `forward` mode the port's promiscuous RX queue is polled while running. A non-protected
ToDS data frame with `addr2 = victim_mac` and `addr3 = gateway_mac` (victim → gateway) is
rewritten as a ToDS frame with `addr1 = gateway_mac`, `addr2 = attacker_mac`,
`addr3 = gateway_mac`, preserving the LLC/SNAP payload and sequence control, and re-sent.
Frames from the attacker MAC (loop guard), other MACs, FromDS/WDS frames and non-SNAP frames
are ignored or counted as forward errors. This is a simple, bounded loop (at most the RX
queue batch per tick); the return direction is not forwarded. `poison-only` mode counts RX
but forwards nothing and labels the run honestly as `POISON ONLY: traffic disrupted`.

## Controller bounds

| Limit | Value |
| --- | --- |
| Channel | 1–14 (survey AP channel or manual) |
| Poison interval | 500–5000 ms (UI presets 500 ms, 1 s, 2 s, 5 s) |
| Duration | 1000–60000 ms (UI presets 5 s, 10 s, 30 s, 60 s) |
| Restore repeats | 3 per mapping (6 frames) |
| Mode | `poison-only` or `forward` |
| Tick stall | a tick later than duration + 1000 ms finishes `timeout` |

Counters: poison sent/errors, restore sent/errors, RX victim→gateway frames, forwarded,
forward errors, elapsed/remaining time. A TX failure stops the run with `error` and still
attempts restore.

## Radio port and policy

`components/akn_net_attack/port/net_attack_port.c` is the only esp_wifi caller: lazy open
(`WIFI_MODE_STA` unassociated, RAM storage, no connect/config, one channel), raw frame TX
through `esp_wifi_80211_tx`, promiscuous RX with mgmt+data+ctrl filter into a bounded queue,
and symmetric close (promiscuous off, stop, deinit). `scripts/check_radio_policy.py` allows
the raw-L2 call set only in that port and pins its mode to `WIFI_MODE_STA`; the component's
pure cores carry no ESP-IDF header and no radio call. Receive transports and existing ports
are unchanged.

## Network reality limits

ARP poisoning only affects hosts on the same L2 segment that accept the injected ARP replies.
An AP may drop ToDS frames from an unassociated transmitter, and many client devices use
static ARP or dynamic ARP inspection; forwarding is not a general MITM proxy (no return-path
forwarding, no TLS stripping, no DNS/DHCP). Over-the-air behavior and cache restoration must
be verified on real lab hardware (`docs/HIL_CHECKLIST.md`, HIL-33). IPv6 NDP and automatic
target discovery are out of scope.
