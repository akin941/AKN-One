# The `.ir` file format

> **Status (AKN ONE V1): current.** IR learn/decode and replay of the operator's own captures
> remain in V1 scope ([SECURITY_SCOPE.md](SECURITY_SCOPE.md) §3.6, [V1_PLAN.md](V1_PLAN.md)).

AKN ONE stores IR captures as small text files under `/sd/akn/captures/` so they can be
read and edited on a PC. Parsed and written by `components/akn_ir/ir_raw.c` (AKN-0302);
profile naming and file management are in `components/akn_ir/ir_profile.c` and the IR app
(AKN-0015, ADR-0064).

```
akn-ir 1
protocol NEC
address 0x0010
command 0x0012
carrier 38000
timings 9000 4500 560 560 560 1690 … 560
```

| Line | Meaning |
| --- | --- |
| `akn-ir 1` | Format and version; must be the first line that is not blank or a comment |
| `timings …` | **Required.** 1–256 durations in microseconds, alternating mark and space, starting with a mark; each 1–65535. Decimal or `0x` hex |
| `carrier N` | Carrier frequency in Hz, 20000–60000. Missing: the decoded protocol's (NEC/NECX 38000, RC5/RC6 36000, SIRC 40000), 38000 for raw |
| `protocol`, `address`, `command`, `toggle 1`, `repeat 1` | Informational, written by the firmware. On reading they are **re-derived from the timings**; a file whose fields disagree with its timings takes the decoded values. A signal no decoder accepts is written `protocol RAW` and shown on screen as `unknown (raw)` |

Anything after `#` on a line is a comment; unknown keys are ignored; a line longer than
1700 characters, a missing header or `timings`, or an out-of-range value makes the whole
file invalid (the app shows it as `(invalid)` and will not send it).

## Profile names and management

- A profile is `<base>.ir`. The operator-entered base is 1–29 characters from
  `[A-Za-z0-9._-]` and must not start with `.`; the full name stays within the storage
  rule of 32 characters, never ends in `.tmp` and cannot leave `captures/`. Invalid
  names are refused with the reason (`empty`, `too long`, `starts with .`, `bad char`).
- The app lists every valid `.ir` profile, saves a capture as either the next
  `ir_NNNN.ir` (`Save last`) or a named profile (`Save as...`, atomic write), renames
  and deletes profiles from the selected file's action screen (delete asks for
  confirmation). Names are compared case-insensitively for conflicts (FAT), so
  `Remote.ir` and `remote.ir` cannot coexist.
- While storage is exported over USB, or busy, profile writes/renames/deletes are
  refused with `storage busy: exported over USB` (on screen and in the log); no file is
  touched.
- Writing a profile and reading it back parses to the same timings, frame fields and
  carrier (NEC/NECX/RC5/RC6/SIRC/raw round-trip, host-tested).

**Replay sends the timings**, with the carrier, through the transmit gate (AKN-0304:
at most 1 s of signal, at most 3 repeats, at least 1 s between transmissions, after a
confirmation that names the signal and says `Own devices only`). A running transmission
has a stop path (`Stop TX`, `akn_ir_transmit_stop()`) and its result is logged and shown
in the action screen's status row. The format holds signals of our own devices
(SECURITY_SCOPE §2); it is not a code database. The IR receiver and transmitter are
optional hardware: when a direction's board pin or RMT channel is unavailable the app
says `IR receiver not detected` / `IR transmitter not detected` (a passive receiver or
LED cannot be electrically sensed on its data/output pin, so an unwired module simply
yields no captures; the app never claims it is present). The Flying Fish obstacle
sensors are not IR remote receivers and are never used as one.
