# Module ID EEPROM format

> **Status (AKN ONE V1): dormant / out of V1 scope (archive reference).** V1 has no module-bus
> connector ([Baslangıc.md](../Baslangıc.md) §3); the read-only EEPROM description below is kept
> as a historical reference.

Normative for AKN-0501 (ADR-0021). A module's 24C02-class ID EEPROM holds one
descriptor at offset 0. Multi-byte fields are little-endian. The firmware only reads
these 32 bytes and has no way to write a chip. Programming happens off the device.

| Offset | Size | Field | Rule |
| --- | --- | --- | --- |
| 0 | 2 | Magic | `53 4D` ("SM") |
| 2 | 1 | Format version | 1 |
| 3 | 1 | Reserved | 0 |
| 4 | 2 | Module ID | Not 0x0000 or 0xFFFF |
| 6 | 1 | Hardware revision | Any |
| 7 | 1 | Reserved | 0 |
| 8 | 4 | Capability bits | `akn_caps.h`, TASKS.md V0.5 |
| 12 | 18 | Name | 1–18 printable ASCII bytes, no leading space, NUL-padded, nothing after the first NUL |
| 30 | 2 | CRC-16/CCITT-FALSE | Over bytes 0–29 (poly 0x1021, init 0xFFFF; check value of "123456789" is 0x29B1) |

## Results

| Result | When | Effect |
| --- | --- | --- |
| `ok` | All rules hold | A known entry, if its capability combination is supported |
| `blank` | All 32 bytes are 0xFF | Generic entry, no capabilities |
| `bad magic` | Bytes 0–1 differ | Generic entry, no capabilities |
| `bad version` | Byte 2 is not 1 | Generic entry, no capabilities |
| `bad crc` | The CRC does not match | Generic entry, no capabilities |
| `bad field` | A reserved byte, the ID or the name breaks its rule | Generic entry, no capabilities |
| `truncated` | Fewer than 32 bytes were read | Treated as a read error |

## Capability bits

| Bit | Name | Meaning | Who confirms it |
| --- | --- | --- | --- |
| 0, 1 | `IR_TX`, `IR_RX` | Onboard IR; a slot descriptor declaring either is an unsupported combination | `akn_ir` |
| 2 | `NFC` | A PN532-class reader answers on the shared I²C bus; exclusive; not with `MOD_SPI` | `akn_nfc` |
| 3 | `MOD_SPI` | The module uses `MOD_CS` on the shared SPI2 bus | (wiring: never effective) |
| 4 | `MOD_IRQ` | The module uses `MOD_IRQ0` and `MOD_IRQ1` | (wiring: never effective) |
| 5 | `SUBGHZ` | A CC1101-class radio answers on a claimed slot; exclusive; needs both `MOD_SPI` and `MOD_IRQ`, otherwise an unsupported combination | `akn_subghz`, after reading `PARTNUM` 0x00 and `VERSION` 0x14 or 0x04 |

A CC1101 module declares `0x00000038` (`SUBGHZ | MOD_SPI | MOD_IRQ`). Bit 5 was an unknown
bit before AKN-0601 (ADR-0022 §2): an older descriptor that sets it without both wiring
bits is now an unsupported combination (generic entry), the one that sets all three is
supported. The layout of format v1 does not change.

A module that declares **`MOD_SPI` and no function bit** (`0x00000008`, or `0x00000018` with `MOD_IRQ`) is a *SPI breakout*:
nothing in this firmware owns it, so the lab's SPI probe (ADR-0023 §6, AKN-0706) may send one bounded, confirmed transaction
to it on its own chip select. Any function bit (`NFC`, `SUBGHZ`, the IR bits, or a bit this firmware does not know) makes the
slot a driver's and the probe refuses it. The test catalogue's entry 34 is this module: id `0x0B01`, revision 1, caps
`0x00000008`, name `SPI breakout` (`scripts/gen_module_vectors.py`; entries 1 to 33 keep their meaning). Declaring `MOD_SPI`
grants nothing by itself, like any descriptor: the probe checks the table and the lease on every transaction.

## Programming a chip

The firmware never writes an ID EEPROM (ADR-0021 §2; the lab tools refuse writes to the
slot addresses, ADR-0023 §5), so a module's chip is programmed off the device.
`scripts/gen_module_vectors.py --emit DIR [LABEL ...]` writes each catalogue entry as a
256-byte 24C02 image, `DIR/NN_label.bin`: the 32-byte descriptor at offset 0 and the rest
erased (0xFF). `NN` is the 1-based catalogue index the `emu_mod_slot` pokes and the
bring-up procedures use (32 the CC1101 module, 34 the SPI breakout); `--list` prints the
catalogue. The images are byte-identical to the ones the firmware's parser is host-tested
on (`test/fake/fake_module_catalog.h`), so a chip programmed from one reads back with the
result the catalogue names (AKN-0803). The programmer must drive the chip at 3.3 V
([docs/archive/legacy-bringup/v1-parts.md](archive/legacy-bringup/v1-parts.md) §3.4, ADR-0024).

## What a descriptor is not

A descriptor is device metadata. It declares what a module says it is. It is not proof of
identity and grants nothing: a capability counts only once a driver in this firmware
confirms it (ADR-0021 §2). Nothing is loaded or executed from an EEPROM.

Unknown capability bits are shown in the inspector and otherwise ignored, so a future
module is listed rather than refused.

The vectors in `test/fake/fake_module_catalog.h` come from an independent encoder,
`scripts/gen_module_vectors.py`, and were never read from a real module. A real 24C02 is
checked at V1 (`docs/archive/legacy-bringup/v1-modules.md`).
