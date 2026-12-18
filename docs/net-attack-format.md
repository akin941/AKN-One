# Raw-L2 network attack formats and bounds (`akn_net_attack 1`)

The Net: ARP Spoof app (`app_net_attack`, AKN-0022, ADR-0071) poisons two ARP caches on an
authorised lab network over raw 802.11 data frames and restores them on stop, duration end
or app exit. The Net: DNS/DHCP app (`app_net_dnsdhcp`, AKN-0023, ADR-0072) adds two tools on
the same raw-L2 position: DNS spoofing over the ARP poison/forward state and bounded DHCP
starvation with a broadcast DHCPDISCOVER flood. The wire formats and controllers are pure
and host-tested in `components/akn_net_attack` (`net_l2.c`, `net_arp.c`, `net_ip_udp.c`,
`net_dns_spoof.c`, `net_dhcp_flood.c`); the radio calls live only in
`port/net_attack_port.c`.

**Scope and honesty.** Authorised lab network / owned AP and devices only. There is no
stealth mode, no autorun, no background run, no persistent state and no packet capture;
every run requires the warning screen, an explicit target/mode/parameter setup and a
confirmation dialog. Console logs carry counts, channel and state labels only — never an IP,
MAC address or domain name. The radio opens an unassociated `WIFI_MODE_STA` interface on one
channel and is closed on stop/exit. DNS spoofing answers only A/IN queries for the explicit
rule list (no wildcards, no suffix matching, no DNSSEC bypass); DHCP starvation offers no
rogue DHCP server and no lease assignment.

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

## IPv4/UDP header codec (AKN-0023)

`net_ip_udp.c` provides the 20-octet IPv4 header (version 4, IHL 5, total length 20 +
payload, ID, flags 0, TTL, protocol, header checksum, src/dst) and the 8-octet UDP datagram
(sport, dport, length, checksum). Multi-byte fields are big-endian. `net_ipudp_ipv4_checksum()`
computes the ones-complement header checksum (a valid header including its checksum sums to
`0xFFFF`); `net_ipudp_ipv4_parse()` verifies version/IHL/total length/checksum and exposes the
fragment field so callers can refuse MF/offset. `net_ipudp_build()` computes the IPv4
pseudo-header checksum and stores `0xFFFF` if the result is zero; `net_ipudp_parse()` accepts
a checksum of 0 (not computed) or verifies a nonzero checksum with the pseudo header.
Odd-length payloads are zero-padded for the checksum.

## DNS spoof (AKN-0023, ADR-0072)

**Query parsing.** `net_dns_spoof_parse_query()` accepts a DNS message (`len >= 12`) with
QR=0, opcode 0, QDCOUNT=1 and reads the 16-bit ID, the RD flag, one uncompressed QNAME
(labels 1–63 octets, no `0xC0` pointer and no reserved label bits in the question section,
total name <= 253 octets), QTYPE, QCLASS and the question-end offset. Trailing bytes after
the question (for example EDNS) are tolerated but not copied. `net_dns_spoof_parse_frame()`
extracts a query from a received victim→gateway frame only: non-protected ToDS data frame,
`addr2 = victim MAC`, `addr3 = gateway MAC`, LLC/SNAP EtherType `0x0800`, IPv4 non-fragmented
(`frag & 0x3FFF == 0`) protocol 17, valid IP header checksum, UDP destination port 53 with a
valid checksum or 0, and a valid DNS query.

**Rules.** `net_dns_spoof_rules_t` holds up to 8 entries (`domain -> IPv4`), entered in the
app as `domain=ipv4;domain=ipv4` lines (`;` or newline separated in the core parser).
Domains are validated (labels 1–63 of `[A-Za-z0-9_-]`, total <= 253, no leading/trailing
dot), stored lowercase and matched exactly and case-insensitively — `www.example.test` does
not match rule `example.test`; there is no wildcard or suffix match. The default app rule
is `example.test=192.168.1.50`.

**Response format (`net_dns_spoof_build_answer`).** Same transaction ID, flags `0x8400`
with RD copied from the query (`QR=1`, `AA=1`, `RA=0`, `RCODE=0`), QDCOUNT=1, ANCOUNT=1,
NSCOUNT=0, ARCOUNT=0, the original question section byte-for-byte (case preserved), then one
answer: name pointer `C0 0C`, TYPE A (1), CLASS IN (1), TTL 60 (inside the 30–300 s band),
RDLENGTH 4 and the configured IPv4 in network order. The response fits `NET_DNS_SPOOF_MSG_MAX`
(512 octets). An unmatched domain, or a query whose QTYPE/QCLASS is not A/IN, produces **no
answer** and `answered = false`; the controller forwards that frame normally.

**Controller over ARP poison/forward (`net_dns_ctrl_*`).** Confirm requires
`mode = forward`, a valid ARP victim/gateway/attacker config and 1–8 rules. Tick runs the
existing ARP poison/restore controller (interval 1 s in the app, duration 5–60 s). While
running, a matching victim→gateway UDP/53 DNS A query is answered with a FromDS 802.11 data
frame (`addr1 = victim MAC`, `addr2 = gateway MAC / BSSID`, `addr3 = gateway MAC`), IPv4 from
`gateway_ip:53` to `victim_ip:<query sport>` with computed IP/UDP checksums, and the query is
not forwarded; the RX counter advances. Every other frame — unmatched or non-A DNS queries,
other UDP/TCP/IPv4 traffic — goes through the ARP forward path (ToDS rewrite with the
attacker MAC, loop guard on the attacker MAC). Counters: `dns_queries`, `dns_answers`,
`dns_errors` alongside the ARP poison/restore/RX/forward counters. Stop, duration end, stall
timeout or app exit sends the ARP restore frames (3 repeats per mapping, 6 frames) and
reports `restore: ok`/`err`.

**App flow (`Net: DNS/DHCP`, id `dnsdhcp`).** Tool menu → `DNS Spoof (MITM)` warning
(`authorised lab network only`, no stealth, no DNSSEC bypass, no autorun) → channel picker
(survey AP or manual 1–14) → victim/gateway IP+MAC, attacker MAC, rule editor, duration
(5/10/30/60 s) → explicit confirmation naming channel/rules/duration and victim/gateway
targets + `authorised lab network only` → running screen (poison sent/errors, RX, DNS
answers/errors, forwarded/errors, elapsed/remaining, `BACK stops and restores`) → stop →
result with restore status and counters.

## DHCP starvation (AKN-0023, ADR-0072)

**DHCPDISCOVER payload (`net_dhcp_build_discover`).** BOOTP fixed data (236 octets): op=1
(BOOTREQUEST), htype=1, hlen=6, hops=0, random 32-bit xid, secs, flags (0x8000 broadcast in
frame builds), ciaddr/yiaddr/siaddr/giaddr = 0, chaddr = the generated MAC (16-octet field,
10 zero bytes), sname/file zero; magic cookie `63 82 53 63` at offset 236; options:
53 = 1 (DHCPDISCOVER), 55 = parameter request list `1 3 6 15 26 28 51 58 59`, optional 12
(hostname, 1–63 octets), optional 60 (vendor class, 1–63 octets), optional 50 (requested IP,
4 octets when configured), end 255; zero padding to at least 300 octets (max 352).

**Frame (`net_dhcp_build_frame`).** 802.11 broadcast data frame with `ToDS=0`, `FromDS=0`,
`addr1 = addr3 = ff:ff:ff:ff:ff:ff`, `addr2 = chaddr = generated MAC`, sequence 0, LLC/SNAP
EtherType `0x0800`, IPv4 `0.0.0.0 -> 255.255.255.255` (protocol 17, checksum computed), UDP
`sport 68 -> dport 67` (checksum computed) and the 300-octet discover payload (360 octets
total). No association, no ARP frame.

**Randomized MACs (`net_dhcp_macgen_*`).** xorshift32 bytes (zero state replaced by a fixed
constant), first octet forced to `(b & 0xFE) | 0x02` (unicast + locally administered), and
each candidate checked against a 32-entry ring of the last emitted MACs to reject repeats;
a seed reproduces the same sequence deterministically.

**Controller bounds (`net_dhcp_ctrl_*`).** Channel 1–14; rate 5–50 packets/s; burst interval
100–1000 ms (the app uses 200 ms so 5–50 pps maps to 1–10 frames per burst with exact
fractional carry); duration 1000–60000 ms (app presets 5/10/30/60 s). External `now_us` and
a TX callback: the first burst is due on the first tick at or after start, missed bursts
catch up at most 16 per tick and then resync, duration end stops with `done` (or `timeout`
when late by more than 1 s), a TX error stops with `error`, and `stop`/`stop_user` ends all
traffic immediately (no frame after stop). Counters: `bursts`, `sent`, `errors`,
`unique_macs`, elapsed/remaining. The app passes a time-derived seed at confirmation.

**App flow.** Tool menu → `DHCP Starve` warning (`authorised lab network only`, broadcasts
DHCPDISCOVER, **no rogue DHCP server offered**, no autorun) → channel picker → rate
(5/10/25/50 per second, 200 ms bursts) and duration (5/10/30/60 s) → explicit confirmation
naming channel/rate/duration and `authorised lab network only` → running screen (sent/errors,
unique MACs, elapsed/remaining, `BACK stops`) → stop → result. **Network reality:** a DHCP
server that already leased addresses to the flooded MACs may keep the pool occupied for a
lease time after stop; the result screen states `pool may stay full after stop` and
`wait or restart lab DHCP` — recovery time depends on the lab DHCP lease configuration.

## Radio port and policy

`components/akn_net_attack/port/net_attack_port.c` is the only esp_wifi caller: lazy open
(`WIFI_MODE_STA` unassociated, RAM storage, no connect/config, one channel), raw frame TX
through `esp_wifi_80211_tx`, promiscuous RX with mgmt+data+ctrl filter into a bounded queue,
and symmetric close (promiscuous off, stop, deinit). `scripts/check_radio_policy.py` allows
the raw-L2 call set only in that port and pins its mode to `WIFI_MODE_STA`; the component's
pure cores (`net_l2`, `net_arp`, `net_ip_udp`, `net_dns_spoof`, `net_dhcp_flood`) carry no
ESP-IDF header and no radio call. The DHCP flood reuses the same port TX path (no new radio
call); the DNS spoof tool uses the existing promiscuous RX queue. Receive transports and
existing ports are unchanged.

## Network reality limits

ARP poisoning only affects hosts on the same L2 segment that accept the injected ARP replies.
An AP may drop ToDS frames from an unassociated transmitter, and many client devices use
static ARP or dynamic ARP inspection; forwarding is not a general MITM proxy (no return-path
forwarding, no TLS stripping). DNS spoofing only rewrites matching A answers (no AAAA, CNAME
follow, DNSSEC validation or wildcard); DHCP starvation only floods DISCOVERs (no rogue DHCP
server, no lease offer, pool recovery depends on the lab server's lease policy). Over-the-air
behavior, DNS answers on the real victim and cache restoration must be verified on real lab
hardware (`docs/HIL_CHECKLIST.md`, HIL-33/34/35). IPv6 NDP and automatic target discovery are
out of scope.
