# AN1x v1.04 firmware: reference map

Notes taken from my own AN1x v1.04 firmware dump. They record **what the instrument has**
(structure, parameters, value ranges, menu lists), so it can be rebuilt on the FM-1 from scratch.
There is no Yamaha code or preset data in this repo. Use `tools/an1x_extract.py` on your own dump.

## The dump

| | |
|---|---|
| File | `YAMAHA_AN1x_1.04.BIN`, 1 MiB, ~245 used 4 KiB blocks (data ends ~0xF4000, rest 0xFF) |
| Byte order | stored **16-bit byte-swapped**. Swap each byte pair first |
| CPU | Hitachi **H8/300H**, big-endian, running Hitachi **HI8-3** µITRON RTOS ("HI8-3H V1.0 (c) Hitachi, Ltd. 1992") |
| Vectors | 32-bit table at 0x000000, reset → 0x0009D8 |
| Version | "Test Mode V1.04" @0xE2D0E, boot banner "YAMAHA 1997 / Welcome to AN1x" @0x9B371 |
| Ghidra | Language H8/300H, big-endian, base address 0, load the swapped image |

The H8 handles panel, LCD, MIDI, memory, morphing, arp/seq and Free EG.
It also prepares coefficients and loads a program block for the sound hardware.
See the [1.04 comparison](ROM_REFERENCE.md) for the upload path and tests.
The block alone does not establish the arithmetic or timing inside the DSPs.

## Memory map (swapped image)

| Offset | Content |
|---|---|
| 0x0000 to ~0x1000 | vectors, RTOS banner, "CS3x TEST Ver.0" (shared code base with the CS2x/CS6x family) |
| 0x6CDA0 | **128 factory voices**, 0x496 (1174) bytes each, 10-char name at block start |
| 0x93BA0 | 13 extra/demo voices |
| 0x9773E | **8 Init voices**: Normal, Bass, Brass, Strings, EP, Organ, Sync, PWM |
| 0x9B360 | boot screen texts |
| 0xC3000 to 0xC6400 | LCD strings: parameter names, value lists, menus, errors |
| 0xE2D00 | test mode |

At 1174 bytes, one voice = common + 2 scenes + Free EG + step-seq data.
The exact field layout comes from Ghidra or from comparing the 8 Init voices byte by byte.

## Voice architecture (from the LCD parameter list)

**Per scene** (scene 1 and scene 2, morphed by the Scene Control slider or the mod wheel):

- **VCO1 / VCO2:** Wave, Pitch, Fine, Edge, PW, PWM depth + source, pitch-mod depth, Level
  - Waves: `saw`, `pulse`, `saw2`, `mix`, `innr1`, `innr2`, `innr3`
  - PWM sources: `fixed`, `PEG`, `FEG`, `LFO1`, `LFO2`, `LFO2p`, `LFO2f`, `VCO1s`
- **Sync / FM algorithm:** `only FM`, `Sync+FMbth`, `Sync+FMmst`, `Sync+FMslv`. Settings: Sync Pitch, depth, source, pmod switch, FM Depth, FM Source 1/2
- **Mixer:** VCO1 Level, VCO2 Level, Ring Mod, Noise Level, **VCA Feedback** (the output fed back into the mixer, the AN1x "grit")
- **HPF:** cutoff
- **VCF:** types `LPF24`, `LPF18`, `LPF12`, `BPF`, `HPF12`, `BEF`. Settings: Cutoff, Resonance, FEG depth, velocity sense, key track, mod depth
- **FEG / AEG:** ADSR + velocity sense
- **PEG:** decay, depth, switch
- **LFO1:** wave, speed, delay. Waves: sine, sine180, tri, tri180, squ, squ180, saw down, saw up, s/h, s/h2
- **LFO2:** speed. LFO reset
- **Portamento:** time, mode (full time / fingered), switch per scene
- **Poly modes:** `poly`, `mono`, `legato`

**Common:** volume, pan, layer mode, unison/separation, velocity curves (norm, soft1, soft2, easy, wide, hard).

**Controller matrix:** sources MW, FV, FC, FS, Ribbon X (RBNX), Ribbon Z (RBNZ), AfterTouch, PB, key track, velocity, key random, Knob1 to Knob8.

**Free EG:** 4 tracks recorded live from knob movements. Length is set in seconds or bars. Trigger: free, kbd or all. Direction: fwd or half.

## Effects

- **Variation:** Chorus 1/2, Flanger, Symphonic, Phaser, Auto Pan, Rotary Sp, Pitch Change, Aural Exciter, Compressor, Wah, Dist, OverDrive, Amp Sim, plus Dist→RotSp / Comp→Dist / Wah→Dist. Connection: serial or parallel
- **Delay:** Dly LCR, Dly LR, Echo, Cross Dly, Tempo Dly, Early Ref 1/2, Gate Rev, Rev Gate
- **Reverb:** Hall 1/2/3, Room 1/2, Stage 1/2, Plate, White Room, Tunnel, Canyon, Basement
- **Bypass:** off, only Rev, only Dly, Dly & Rev, All EF

## Arp / step sequencer

- **Arp types:** Up/Down/UpDwnA/UpDwnB/Random × Oct 1/2/4, plus the patterns Techno-A to D, DAHouse, SyncopaA/B, SyncoEcho, TekkEchoA/B, PulseLine and BassLine A to D
- **Arp settings:** subdivision, swing, gate time, hold, transpose channel
- **Step SEQ:** note, velocity, gate time and a CC lane per step. Play modes: forward, backward, alternate A/B
- **Key modes:** chrd, chrd&norm, norm, shift&norm, sel&norm, sel&shift

## Factory voice names

001 to 128 run Relaxx … VirtlScene (`an1x_extract.py FW.BIN voices`).
The voice data is Yamaha's and does not go into this repo.
New FM-1 patches can borrow the *ideas* (Init types, morph scenes) and should get their own names.
