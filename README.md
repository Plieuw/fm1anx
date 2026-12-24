# fm1anx

An AN1x-inspired virtual analog synth firmware for the **M-VAVE FM-1**.

It aims for the character of Yamaha's AN1x (1997): two VCOs with sync/FM/ring, VCA feedback,
a multimode filter, Free EG and above all **scene morphing**. The DSP engine is written new for the FM-1.

- `docs/FIRMWARE.md`: **the FM-1 firmware** (`app/` on fm1-base + felucca-bsp in `base/`): building, controls, memory, SysEx
- `docs/AN1X_REFERENCE.md`: structure of the AN1x, taken from the v1.04 firmware (parameters, menus, memory map)
- `docs/VOICE_FORMAT.md`: the AN1x voice block, field by field
- `docs/SYSEX.md`: loading AN1x patches (.syx) via SysEx
- `docs/ENGINE.md`: the engine and how each AN1x parameter is mapped
- `docs/CALIBRATION.md`: what was measured on AN1x recordings and how the engine was fitted
- `docs/UI.md`: panel, menus and buttons on the FM-1 (AN1x structure)
- `docs/PERFORMANCE.md`: arp, step sequencer, Free EG, control matrix, unison/dual/split, portamento
- `docs/FX.md`: the effects (variation, EQ, delay, reverb) in XG-era Yamaha style
- `docs/ROM_REFERENCE.md`: what the 1.04 ROM confirms (tables, DSP programs; addresses only, no ROM content)
- `docs/CHANGELOG.md`: what changed per DSP version, with the measurements
- `VERSION`: the release number (CI, installer, splash read it)
- `app/`: the FM-1 firmware itself (`python3 base/tools/build.py app --host` for the simulator, without `--host` for the device)
- `firmware/ui/`: menu model, 8 settings per page in two halves on K1–K4 (`make test` includes the UI test)
- `firmware/engine/`: the synth engine + effects (`make render` renders a .syx patch to a stereo WAV)
- `firmware/an1x/`: AN1x voice struct + SysEx receiver (`make test`)
- `tools/an1x_extract.py`: inspect your own AN1x firmware dump (un-swap, voices, strings)

No Yamaha firmware, code or preset data is included or committed (see `.gitignore`).
AN1x is a trademark of Yamaha Corporation. This project is not affiliated with Yamaha.

by plieuwski
