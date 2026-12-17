# USB HID — scripts (`/akn/scripts/*.txt`) and run records (`logs/hid_NNNN.txt`)

> **Status (AKN ONE V1): dormant / out of V1 scope (archive reference).** HID typing remains
> dormant in V1 ([SECURITY_SCOPE.md](SECURITY_SCOPE.md) §4.8); this format document is kept as
> historical reference.

The HID Keyboard app (TASKS.md AKN-1206, ADR-0036) reads the user's own scripts from the card and
writes a record of each run back to it. Both formats come from pure, host-tested code in
`components/akn_hid`:
* scripts: `hid_script.c`, `hid_policy.c` (`test/host/test_hid_script.c`);
* records: `hid_record.c` (`test/host/test_hid_record.c`).

**Scope (docs/SECURITY_SCOPE.md §2, §4.8).** A script is typed only into a computer the user owns,
after a confirmation for each run. The firmware bundles no script and fetches none: the scripts on
the card are the user's own.

## Scripts — `akn-hid v1`

**Where they live.** Plain ASCII files in `/akn/scripts/` on the card, named like any storage file:
1–32 characters of `[A-Za-z0-9._-]`. The app lists the first 16 by name.

**The format.** One command per line, with `\n` or `\r\n` line endings:

```
# akn-hid v1                  line 1, exactly
# a comment                     any later line starting with '#'
TEXT <rest of the line>         types it (printable ASCII 0x20-0x7E, US layout; spaces kept)
ENTER                           one key
TAB                             one key
KEY <combo>                     modifiers and at most one key, joined by '+', e.g. KEY CTRL+ALT+T
DELAY <ms>                      waits 1-65535 ms (the policy caps a delay at 10 000)
```

* Blank lines are skipped.
* Commands are upper case. Key names are not case-sensitive.
* **Key names:** `ENTER ESC BACKSPACE TAB SPACE INSERT HOME PGUP DELETE END PGDN RIGHT LEFT DOWN UP
  F1`–`F12`, a single letter or digit, and the modifiers `CTRL SHIFT ALT GUI`.
* **No control flow.** There is no loop, repeat, include or jump. Any other word is an unknown
  command, so another tool's payload language is refused rather than half-run.

**The limits.** These are fixed, not settings (ADR-0036 §4). A script over any of them is refused
before the keyboard can be armed:

| Limit | Value |
| --- | --- |
| File size | 4 096 bytes (a larger file is refused by its size and never read) |
| Lines | 256 |
| Keystrokes | 2 048 (one per `TEXT` character and per key command) |
| One `DELAY` | 10 000 ms |
| The whole run | 120 s, estimated as 20 ms per keystroke (a press and a release, one report each 10 ms) plus the delays |
| Line length | 255 bytes |

## Run records — `logs/hid_NNNN.txt`

**When one is written.** "Save record" writes the last run, after a confirmation, to the next free
`logs/hid_NNNN.txt` (`0001` … `9999`; past `9999` a save is refused with `no space`). The file is
written atomically, then read back, and its length and FNV-1a are compared.

**What is in it.** What ran, not what was typed: the script's file name, its size and hash, and the
run's outcome. The script's content never appears in it. ASCII text with `\n` endings, in order:

```
# akn-one hid run v1
script name=<file> bytes=<n> hash=0x<FNV-1a of the file> lines=<n> keys=<n>
run end=<done|key|unplug|suspend|disarm> keys=<n> ms=<n> line=<n> stream=0x<hash>
-- end --
```

* **`keys`** (on `run`): the keystrokes pressed before the run ended.
* **`ms`:** from the start to the last report.
* **`line`:** the script line in progress when the run ended.
* **`stream`:** the FNV-1a of what a host should decode from the whole script: the printable
  characters, `\n` for Enter, `\t` for Tab, and 0x01/modifiers/usage for anything else. The
  emulator's fake host decodes the reports it received to the same hash (ADR-0037 §3).

**What reaches the console.** The console carries the same counts, durations and hashes, but never
the script's name or text. Lines start `hid:` (the service) and `hidapp:` (the app).
