# RFID/1-Wire read file — `logs/lf_NNNN.txt`

> **Status (AKN ONE V1): dormant / out of V1 scope (archive reference).** V1 has no 125 kHz LF
> module ([Baslangıc.md](../Baslangıc.md) §3); the read-only LF format below is kept as a
> historical reference.

The RFID/1-Wire app (TASKS.md AKN-1106) saves its last tag read and its last 1-Wire scan to the
user's own card, on a confirmed press. The file is the next free `logs/lf_NNNN.txt` (`0001` …
`9999`; after `9999` a save is refused with `no space`). Every line comes from pure, host-tested
code: `components/akn_lf/lf_log.c` (`test/host/test_lf_log.c`).

**What is in it.** The file holds the tag's type and identifier, and each 1-Wire device's ROM
code, family and temperature, of tags and devices **we own** (docs/SECURITY_SCOPE.md §2). It is the
user's own record on their own card:
* It is never printed. The console carries only the file's name, size and hash.
* It is never used to emulate or write anything. There is no such function in the firmware
  (ADR-0034 §4).

## Format (version 1)

ASCII text, one record per line, `\n` line endings, no blank lines. In order:

```
# akn-one lf read v1
tag em4100 version=0x<vv> id=0x<8 hex> rate=<32|64> frames=<n>      or
tag hid bits=26 facility=<f> card=<c> frames=<n>                    or
tag hid bits=<n> data=0x<11 hex> frames=<n>                          or
tag none
onewire devices=<n>                                                  or  onewire none
dev rom=<ff>-<serial 12 hex>-<crc> family=<name> temp=<°C> res=<9..12>   one per device
-- end --
```

* **`tag`:** the last read.
  * EM4100: the version (customer) byte, the 32-bit ID, the data rate RF/32 or RF/64, and the
    number of agreeing frames.
  * HID Prox: the H10301 facility and card for a 26-bit card. Any other length gives the 44 data
    bits.
  * `none` when the last read found nothing, or when no read was made.
* **`onewire`:** the last scan. `none` when no scan was made.
* **`dev`:**
  * The ROM is written as family, the 48-bit serial (most significant byte first) and the CRC.
  * `family` is the part name (`DS18B20`, `DS1990A`, `DS1822`, `DS18S20`, `DS2431`) or `unknown`.
  * A thermometer adds `temp` in °C to 1/16 °C (four decimals) and its resolution. A thermometer
    whose read failed shows `temp=failed`.
* No line exceeds 95 bytes.

## Writing and checking

The app's worker (`apps/app_lf/lf_work.c`) does the save:
1. Lists `logs/` for the highest `lf_NNNN.txt`.
2. Writes the next one atomically (`AKN_FILE_WRITE_ATOMIC`), hashing what it writes (FNV-1a,
   32-bit).
3. Reads it back and compares length and hash.

```
lfapp: saved lf_0001.txt 211 B hash 0x61110ebc read back match
```

Two other outcomes:
* **Mismatch:** reported as `lfapp: read-back mismatch …` with a "Save failed" alert.
* **No mounted card:** the save is refused before it starts (`lfapp: save refused (<state>)`, a
  "No card" alert).

## Example

The LF test image's spec-derived vectors (`em_00`, and 1-Wire codes 0 and 1); no real tag or
device:

```
# akn-one lf read v1
tag em4100 version=0x6c id=0x1cafbedb rate=64 frames=33
onewire devices=2
dev rom=28-ec820286782d-da family=DS18B20 temp=25.0625 res=12
dev rom=01-b95bfba8aae7-1c family=DS1990A
-- end --
```
