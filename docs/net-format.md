# `akn-net 1` — Network Toolkit result report

The Net: Toolkit app (`app_net_toolkit`, AKN-0016/AKN-0017) can save the results gathered in the
current session to V1 storage (`akn_storage`, AKN-0002) as the next free
`captures/net_NNNN.txt` (for example `net_0001.txt`; numbering continues from the highest
existing matching file). Nothing is written automatically: the operator presses
`Save results` on the tools screen.

The console log never carries the SSID, password, IP addresses, MAC addresses, DNS names or
the report content; it records counts, types and state labels only. The results are drawn
on screen and written to the user's own storage volume (`SECURITY_SCOPE.md` §2).

## Format

UTF-8/ASCII text, one record per line, LF line endings. The first line is the version tag.

```
akn-net 1
local <ip>
subnet <network>/<prefix> network <network> broadcast <broadcast> range <first>-<last> hosts <n>
ping <network>/<prefix> probes <n> live <n> timeouts <n>
host <ip> <rtt>
arp <n>
entry <ip> <mac>
portscan <ip> scanned <n> open <n>
port <ip>:<port> <service>
dns <type> rcode <rcode> answers <n>
answer <type> <value> <ttl>
dns <type> error <error>
```

Sections appear in that order when they have data; each is optional and only reflects the
last completed operation of its kind in the session:

- `local` — the connected station IPv4 address (present after a successful connect).
- `subnet` — the last valid subnet-calculator result (`/prefix`, network, broadcast, usable
  host range and usable host count; `/32` has 1 host, `/31` has 2).
- `ping` — the last IPv4 sweep summary (`probes`, live hosts seen, timeouts), followed by
  one `host` line per live host stored in the bounded list (up to 64), with the RTT formatted
  as `<1 ms` or rounded whole milliseconds. A stopped or duration-capped sweep still
  reports the probes it completed.
- `arp` — the count and one `entry` line per ARP table entry captured when the ARP view was
  opened (up to 16), with lowercase colon-separated MAC.
- `portscan` — the last TCP connect scan summary for the target host, followed by one `port`
  line per open port stored (up to 64) with the service hint (`ssh`, `http`, `https`,
  `unknown`, ...).
- `dns` — the last lookup: `rcode <rcode> answers <n>` with one `answer` line per stored
  record (up to 8; value and TTL), or `error <error>` when the lookup failed before a
  response (for example `Timeout`).

The report is bounded to 4096 bytes; if a session's result does not fit, saving fails with
`No space` (logged as `nettool: save failed: No space`). Saving is refused when no storage is
mounted (`no card`) or the internal volume is exported over USB (`storage busy: exported
over USB`); the file is written atomically (`AKN_FILE_WRITE_ATOMIC`).

## Bounds and radio rules

- Station mode only (`WIFI_MODE_STA`), one operator-configured SSID/password, explicit
  confirmation naming the SSID. Single radio: Wi-Fi attack apps cannot run at the same time;
  the UI states this. Closing the app or `Disconnect` disconnects and brings the radio to
  idle.
- Ping sweep: subnet at most a `/24` (254 targets), 200 ms per-target timeout, 45 s overall
  duration cap, stop on BACK/OK.
- TCP port scan: 1..65535 target port and bounded range of at most 1024 ports, 300 ms
  non-blocking connect timeout, 60 s overall duration cap, stop on BACK/OK.
- DNS lookup: A, AAAA and PTR over the component's own UDP/53 query/response codec using
  the DNS server learned from DHCP, 3 s timeout, at most 8 stored answers.
- ARP table: lwIP `etharp_get_entry()` snapshot, at most 16 entries shown/saved.
- HTTP GET/HEAD (AKN-0017, ADR-0066): at most one bounded request at a time on the open
  station, plain HTTP over TCP or HTTPS through the inspection-mode mbedTLS client (SNI,
  verification disabled, no trust-store read/write, `verify: not verified (inspection)`),
  5 s connect/read timeouts, 3 s DNS timeout, 512-byte body preview with binary/long-body
  and `chunked (preview only)` marks, stop on BACK/OK; request URLs, hosts, headers and
  bodies are never logged and are not written to the `akn-net 1` report.
- TLS certificate inspection (AKN-0017, ADR-0066): one mbedTLS handshake to a confirmed
  host:port (default 443), 5 s connect/handshake timeout, 3 s DNS timeout, stop on BACK/OK,
  displays subject/issuer/validity/expiry/SAN/key/chain summary with the honest
  `verify: not verified (inspection)` label and makes no trust changes; certificate fields
  and the host are never logged and are not written to the `akn-net 1` report.
