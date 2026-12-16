# Host tools — `starkcard`

`tools/starkcard` reads, checks and exports the files STARK ONE writes to the user's card
(ADR-0039). It is **standard library only** and **read-only**: it parses and reports, and never
transmits, writes to a device or a card, opens a network connection, or bundles any codes, keys or
third-party data. The files it reads are the user's own.

Run it from `tools/`:

```
python3 -m starkcard check  FILE...        # exit 1 if any file is invalid
python3 -m starkcard show   FILE           # parse one file, print it as JSON
python3 -m starkcard export --json FILE...  # parse files, print a JSON array
```

## What it reads

A file is recognised by its **header line**, never by its name, so a renamed capture still reads.

| Format | Header | Written by | Document |
| --- | --- | --- | --- |
| IR capture | `stark-ir 1` | `ir_raw.c` | docs/ir-format.md |
| Sub-GHz capture | `stark-subghz 1` | `subghz_raw.c` | docs/subghz-format.md |
| NFC dump | `stark-nfc 1` | `nfc_dump.c` | docs/nfc-format.md |
| Wi-Fi/BLE survey | `# stark-one wifi survey v1` | `wifi_log.c`, `ble_svc.c` | docs/wifi-format.md |
| LF read | `# stark-one lf read v1` | `lf_log.c` | docs/lf-format.md |
| HID run record | `# stark-one hid run v1` | `hid_record.c` | docs/hid-format.md |
| HID script | `# stark-hid v1` | the user's own | docs/hid-format.md |

Each parser follows the firmware's own grammar: strict where the firmware is strict (the `rf` and
`nfc` files, and the HID script's policy limits), tolerant where it is tolerant (the `ir` file's
comments and unknown keys). An error names the line.

## Output

`check` prints one line per file (`OK` or `FAIL <reason>`) and exits non-zero if any file is
invalid. `show` and `export --json` print the parsed fields; `export` wraps each file as
`{"file": ..., <fields>}`, or `{"file": ..., "error": ...}` for an invalid one. The JSON is the
only export form, so it composes with `jq` and any viewer.

## How it stays in step with the firmware

`starkcard` is the reference reader for the firmware-log formats, which have no firmware parser.
To keep it from drifting, `test/host/gen_card_fixtures.c` writes one file of each kind with the
firmware's **own pure writers**, and the host test `stark_starkcard_fixtures` runs
`starkcard check` on them. A writer that changes a format without the tool following makes that
test fail (STARK-1403). The tool's own grammar and rejections are unit-tested in
`scripts/test_starkcard.py`, which runs in CI's script discovery.
