# Loading AN1x patches via SysEx

fm1anx accepts the AN1x's own SysEx, so `.syx` files from an AN1x (or a librarian) can be sent straight to the FM-1.
Code: `firmware/an1x/an1x_sysex.[ch]`, test: `make test`.

## Format

| Message | Bytes |
|---|---|
| Bulk dump | `F0 43 0n 5C BH BL AH AM AL <data> CS F7`, count = BH·128 + BL, checksum makes (BH…data+CS) & 0x7F = 0 |
| Parameter change | `F0 43 1n 5C AH AM AL <data> F7` |

Addresses come from the SysEx table in the AN1x v1.04 firmware (0xE2C2A) and from the AN200 manual (the AN200 accepts AN1x dumps):

| Address | Block | Size |
|---|---|---|
| `10 00 00` | current voice: name + common | 0x68 |
| `10 0E 00` | current voice: step seq | 0x46 |
| `10 10 00` | current voice: scene 1 | 0x74 |
| `10 11 00` | current voice: scene 2 | 0x74 |
| `10 12 00` | current voice: Free EG, **2 bytes per step** (hi, lo) | 0x600 |
| `11 nn 00` | user voice nn (0 to 127): common, Free EG (2 B/step), scene 1, scene 2, seq | **0x796 (1942)** |

The block sizes follow from the internal voice layout (`VOICE_FORMAT.md`), and those add up exactly.

## Verified with a real AN1x backup

Checked against a real backup `.syx` with 128 user voices (`F0 43 00 5C 0F 16 11 nn 00 … F7`, 1953 bytes per message):

- All 128 messages load (checksum OK, names correct).
- A user voice uses the **same order as the internal voice block**. The Free EG goes as 2 bytes per step: 0x80 (empty) = `01 00`.
- The factory voices in the backup (Floyd75 … VirtlScene) match the ROM voices except for 4 to 8 bytes: the checksum, scene byte 0x43 (0 in ROM, filled in a backup), seq byte 5, and common bytes the user edited. So the layout is right.
- Device number `n`: everything is accepted for now.

Testing: `./build/test_sysex file.syx` prints, for every message, the address, size, result and voice name.

## Local test without an AN1x

`tools/an1x_extract.py YOUR_DUMP.BIN syx factory.syx` makes 128 user-voice messages from the factory voices in your own firmware dump.
The file is only for your own testing and stays out of git (`*.syx` is in `.gitignore`).
