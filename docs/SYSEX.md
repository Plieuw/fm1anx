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
| `10 12 00` | current voice: Free EG | 0x300 |
| `11 nn 00` | user voice nn (0 to 127), whole voice | 0x1C2 to 0x4C2 |

The block sizes follow from the internal voice layout (`VOICE_FORMAT.md`), and those add up exactly.

## Still to verify with a real AN1x .syx

- The **order inside a user-voice message** (`11 nn 00`). The receiver now assumes address order: common, seq, scene 1, scene 2, Free EG.
  If a real file has a different byte count or order, only `write_user_voice()` needs changing.
- Free EG over SysEx: internally 0x80 means "empty". That value cannot be sent over MIDI, so the AN1x must encode it differently.
- Device number `n`: everything is accepted for now.

Testing: `./build/test_sysex file.syx` prints, for every message, the address, size, result and voice name.

## Local test without an AN1x

`tools/an1x_extract.py YOUR_DUMP.BIN syx factory.syx` makes 128 user-voice messages from the factory voices in your own firmware dump.
The file is only for your own testing and stays out of git (`*.syx` is in `.gitignore`).
