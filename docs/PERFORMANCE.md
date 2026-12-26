# fm1anx performance layer

Code: `firmware/engine/fm1anx_perf.[ch]`, written from scratch. Sits between MIDI/controls and the engine + effects:

```
MIDI notes/CC/clock, FM-1 knobs ─► perf ─┬─► arp / step seq ─► engine notes (layers: single/unison/dual/split)
                                         ├─► Free EG + matrix ─► engine scene offsets (global and per voice)
                                         └─► engine (stereo) ─► effects ─► out
```

API: `fm1anx_perf_set_patch`, `_note_on/_off`, `_cc`, `_pitchbend`, `_aftertouch`, `_clock` (24 ppqn), `_set_morph`, `_set_source` (knobs, ribbon …), `_process`.
Test: `make test` (`tests/test_perf.c`). All 128 voices from a real backup run through the full chain with no problems.
Source of the byte map: the AN1x Data List (Yamaha), checked against a real backup.

## Byte map (common block): from the AN1x Data List

| Byte | Parameter |
|---|---|
| 0x0B | Scene select: 1 scene 1, 2 scene 2, 3 scene control |
| 0x0C | Layer mode: single, unison, dual, dual unison, split, split unison |
| 0x0D | Layer pan: off, alternate, random |
| 0x0E | Layer separation 0–32 (stereo spread) |
| 0x0F | Unison detune 0–32 (in fm1anx 1.5 cent/step: estimate) |
| 0x10–0x11 | Tempo (2 bytes): 39 = MIDI clock, 40–240 BPM |
| 0x12 | Split point |
| 0x13 | Portamento switch (time and mode are in the scene) |
| 0x14–0x19 | Common matrix: 2 × (source, param, depth) |
| 0x50 / 0x51 | Arp/Seq on / Arpeggio or Step SEQ |
| 0x52 | Arp type 0–29 |
| 0x53 | Keyboard mode: arp chord / chord&normal, seq normal / note-shift&normal / ptn-sel&normal / ptn-sel&note-shift |
| 0x54 | Hold (arp on/off, seq off/mode1/mode2) |
| 0x55 | Scene switch: scene 1 / 2 / both |
| 0x56 | Arp subdivide 0–9: 3/8, 1/4, 3/16, 1/6, 1/8, 3/32, 1/12, 1/16, 1/24, 1/32 |
| 0x57 | Swing 50–83 % |
| 0x58–0x59 | Play velocity (2 bytes): 0 = real, 1–200 % |
| 0x5A–0x5B | Play gate time (2 bytes): 1–200 % |
| 0x5C | Free EG trigger: free, keyboard&MIDI, all |
| 0x5D | Free EG loop: off, fwd, fwd-half, alternate, alternate-half |
| 0x5E | Free EG length: 2–9 = ½, 1, 1½, 2, 3, 4, 6, 8 bars; 10–96 = 1.0–16.0 s |
| 0x5F | Free EG keyboard track (64 = 0) |
| 0x60–0x67 | Free EG tracks 1–4: (param 0–56, scene switch: off/scene 1/scene 2/both) |
| seq 0–3 | Base unit (subdivide list), length 1–16, loop (fwd, backward, alternate A, alternate B), CC number (0 off, 1–95, 96 = AT) |
| seq steps | note, velocity (0 = rest), gate (64 ≈ one step), CC value |

### Control matrix (scene 0x44–0x73, common 0x14–0x19)
- **Sources:** 1–95 MIDI CC, 96 AT, 97 PB, 98 key track, 99 velocity, 100 key random, 101 MW, 102 FV, 103 FC, 104 FS, 105 Ribbon X, 106 Ribbon Z, 107–114 Knob 1–8.
- **Params:** 1 Scene Tune, 2 Pitch Up, 3 Pitch Down, 4 PEG Decay, 5 PEG Depth, 6 Port Time, 7 LFO1 Speed, 8 LFO1 Delay, 9 LFO2 Speed, 10 Sync Pitch, 11 SyncPit Dp, 12 FM Depth, 13–18 VCO1, 19–24 VCO2, 25–28 mixer, 29–32 FEG, 33 HPF, 34 Cutoff, 35 Resonance, 36 FEG Depth, 37 VCF Mod Dp, 38–41 AEG, 42 VCA Feedback, 43 VCA Volume, 44 VCA Mod Dp, 45 Var D:W; common: volume, pan, variation param, delay/reverb return.
- Factory defaults: Knob 5 → Cutoff, Knob 6 → Resonance, Knob 8 → Var D:W, Ribbon X → Pitch Up. Slots at depth 64 are inactive.

### MIDI CC (Data List, mode 1 + AN1x mode 2)
CC1 Mod wheel **and scene control (morph)**, 4 FC, 5 Port time, 7 volume/FV, 10 pan, 11 expression, 12 Ribbon Z, 13 Ribbon X, 64 sustain, 65 portamento, 71 resonance, 72 AEG release, 73 AEG attack, 74 cutoff, 75 AEG decay, 90 arp/seq on, 91 reverb, 94 delay,
plus the AN1x scene CCs (9 poly mode, 14–37 LFO/VCO/sync/PEG/FM, 39 noise, 50–63 VCO2/VCF/VCA, 68–70 mixer, 76–87 VCO1/FEG/portamento/PWM). CCs 1–95 also work as matrix sources (and so the seq CC lane does too).

### Still estimated
- Curves: LFO speed 1–256 → Hz, portamento time, unison detune per step, EG times, the "up" variants of the LFO1 waves.
- Arp pattern types 15–29: the real patterns are not in the Data List text; fm1anx uses its own patterns.

## Behaviour
- **Arp:** steps at the subdivide and tempo. Hold latches the chord until a new chord after release. Keyboard mode chord&normal lets the keys sound as well.
  Types 15–29: the AN1x's own patterns are not in the firmware text. **The patterns in fm1anx are new, written in the spirit of the names.**
- **Step SEQ:** base unit, length and loop type (fwd/back/alt A/alt B) from the pattern. Note-shift: keys left of the split transpose (relative to C3), keys to the right play normally. Swing and gate time are play effects of the SEQ. Gate above one step overlaps the next note. The CC lane acts as an incoming CC.
- **Layers:** Unison uses two voices in poly and five in mono/legato. Dual and Split Unison stack five voices per active scene in mono/legato and fall back to Dual and Split in poly. Detune affects VCO1 only. Detune and Separate update held notes.
- **Portamento** in the log domain, from the last note played (poly and mono).
- **Free EG:** 4 tracks × 192 steps (128 = centre), length in bars or seconds, loop off/fwd/fwd-half/alt/alt-half, keyboard track, scene switch per track.
- **MIDI:** CC1 MW, CC4 FC, CC5 portamento time, CC7/11 volume, CC10 pan, CC16–19 + 80–83 knobs 1–8, CC64 sustain, CC65 portamento, CC120/123 all off. Other CCs as parameter edits via the parameter list. Pitch bend ±2 semitones, aftertouch as a source. Tempo from MIDI clock when it is running.

## Direct control (matrix depth 0)

A matrix slot with depth 0 ("Dirct" in the owner's manual) is direct control: once its source has been moved since
the voice was loaded, the source value sets the target parameter absolutely (0…127, 2-byte targets over their full
range). Scene slots apply for the scene the morph is closest to. The factory/backup voices use this for the eight
assign knobs. Most common targets in the user's 128-voice backup: Knob 1 AEG Attack, Knob 2 FEG Decay,
Knob 3 Sync Pitch, Knob 4 VarEF Dry:Wet, Knob 5 VCF Cutoff (87×), Knob 6 Resonance (89×), Knob 7 Dly Return,
Knob 8 Rev Return; it differs per voice.
The common slots use their own parameter list: off, Common Volume, Common Pan, Vari Param, Dly Return, Rev Return.

## Step-SEQ keyboard modes and user patterns

Per the owner's manual and Data List (common 0x53 in step-SEQ mode):

| Mode | Keys left of the split | Keys right of the split |
|---|---|---|
| 0 norm | (whole keyboard) triggers the voice pattern at its own pitch | |
| 1 shift&norm | shift the voice pattern, base C2 (MIDI 48) | play normally |
| 2 sel&norm | C1 = voice pattern, C#1, D1 … = user patterns starting at "C#1 assign" | play normally |
| 3 sel&shift | select as in mode 2 | shift the selected pattern, base C3 (MIDI 60, middle C) |

- "C#1 assign" is common 0x52 when Step SEQ is selected (Usr001–128), the arp type otherwise.
- Hold in the select modes: mode1 = a new pattern starts on every key, mode2 = it starts when the running loop ends.
- User patterns: 128 × 0x46 bytes, SysEx `01 nn 00`, same layout as the voice pattern (`10 0E 00`):
  base unit, length, loop type, CC number, 2 reserved, 16 notes, 16 velocities (0 = rest), 16 gate times, 16 CC values.
  `fm1anx_perf_set_user_patterns()` hands the bank to the performance layer; `an1x_sysex_parse()` reports them
  (`user_pattern`, `data`). The factory set can be exported from your own dump with `tools/an1x_extract.py FW.BIN patsyx`
  (local only).
- Checked on recordings made from middle C (MIDI 60): Uni-Bass (mode 1) sounds an octave above its stored pattern
  (its loudest VCO is the -12 one), so the base is C2 = 48 as in the manual; Terraform (mode 3) sounds as stored, so
  the base is middle C. The sync master runs at VCO1's own pitch (Init Sync, Init EP, Terraform all confirm it).

## Free EG, checked against the AN1x owner's manual (Dec 2026)

| | AN1x | fm1anx |
|---|---|---|
| Data | 4 tracks x 192 steps, the knob's move from its base position (the scene value) | 1..255 = -127..+127 parameter steps, 1:1 (was half depth before b34), added to the scene value, clipped to 0..127 |
| Trigger free | the first key after the voice is selected starts it, then it runs on | same (`fe_wait`) |
| Trigger kbd | every note on, keyboard or MIDI, restarts it; arp notes do not | same (was: first key only) |
| Trigger all | also every arp / step SEQ note | same (`play()`) |
| Loop | off (once, holds end), fwd, half (middle-end), alt, half alt | same |
| Length | 1/2..8 bars at the voice tempo, or 1.0..16.0 s | same |
| Key Track | -64..+63, C3 = base length; positive shortens higher notes | same; scale (an octave per octave at the ends) not documented, estimate |
| SceneSw | off, scene 1, scene 2, both | same; while morphing a scene-1 track fades with scene 1 |

### Mod wheel and Scene Control on FM1

ALGO and MIDI CC1 share one 7-bit position. ALGO moves two MIDI units per click and sends CC1 on channel 1 over USB and BLE. Incoming CC1 updates the display without echo. The same movement drives the scene blend and any CC1, MW or Scene matrix routes, so a voice may change several parameters at once. Scene 1 and 2 recall the corresponding endpoint. Scene Control retains the position. Recall alone does not activate Dirct routes or send MIDI.

Check with CC1 = 73, then one clockwise ALGO click. Expect CC1 = 75 and a continuous change on the S1–S2 slider. Check both endpoints with CC1 = 0 and 127.

### Stereo checks

With Pan off, Separate spreads Unison voices or separates the scenes in Dual and Split. Alternate cycles left, right, center. Random picks a position per note. The order and random distribution are implementation choices (AN1x manual p. 76). CC10 adds a persistent pan offset for the current voice. Test dry with Separate 32 and CC10 centered. At A4 with Detune 10 the estimated 1.5 cents per step gives about 3.81 Hz between the outer VCO1 frequencies. This is a firmware prediction awaiting hardware calibration.

### VOP3 approximations

[OpenAM-AN1x architecture](https://github.com/alanmarcero/OpenAM-AN1x/blob/main/docs/ARCHITECTURE.md) reports a pitch target of 4096 units per octave and filtering in the self-FM loop. Its [Vop3Dsp implementation](https://github.com/alanmarcero/OpenAM-AN1x/blob/main/src/hw/Vop3Dsp.cpp) separates the target from the glide state. FM1 rounds the key target before glide, retaining A4 = 440 Hz, independent VCO fine tuning and continuous FM increments. The largest equal-temperament deviation for integer keys is about 0.098 cents.

For VCO1 self-FM only, average the two preceding oscillator samples. This is a low-cost model of the feedback filter. The coefficients are an assumption pending hardware measurements. VCO2 modulation and the audible oscillator taps bypass this filter. No emulator code or ROM assets are imported.

### ARP timing, voice budget and Edge sine

- ARP and SEQ dispatch at the first audio sample on or after each deadline. The fractional step remainder carries across render calls. At 44.1 kHz, sixteenths at 120 BPM begin at frames 0, 5513, 11025, ... . The 15 custom rhythmic patterns are still approximations.
- [OpenAM's VOP3 model](https://github.com/alanmarcero/OpenAM-AN1x/blob/005a31608b5695e97099f0e8ddda224f6521b94c/docs/ARCHITECTURE.md) describes two groups of five voices and a 4096-word sine cycle. At full capacity mono Dual Unison keeps 5+5 voices. On an FM1 with a reduced budget, equal groups preserve both scene pitches and stereo balance. This fallback is specific to the FM1.
- Edge now interpolates on a 4096-position cycle generated from a 1025-entry signed quarter-wave. No ROM data is included. This does not change the provisional Inner waveform edges.
- The install page accepts a single v1 voice as packed by [VANIX Importer](https://github.com/TheLazyGeekGuy/vanix-importer/blob/1c87e42b1c65629060ed956ecc36e724c3bec811/convert_batch.py). Only a 1953-byte Yamaha user voice message is accepted. Additional messages, including separate user patterns, are rejected. The original slot and the active bank determine the destination. Back up before installation. Run `node tests/test_vanix.mjs` to test locally, optionally passing a path to a raw bank of AN1x user voices.

### Shared pattern and Free EG timing (build 67)

Use a bar length and Key Track 0 for tempo sync (AN1x Owner's Manual pp. 81–82).
A 16-step pattern at 1/16 spans a bar. A shorter pattern can repeat several
times within one Free EG cycle. Swing offsets the intermediate steps while the
EG follows musical time. Length in seconds preserves elapsed time across BPM
changes. A held key can still change length through Key Track.

The sequencer, arpeggiator, gate lengths and bar-based Free EG count the same
elapsed units per audio slice. Each frame adds BPM units and a quarter note
takes 60 × sample rate units. MIDI clock supplies a filtered tempo estimate.
Read the EG at the start of a slice, then consume elapsed time. Split at
notes, gate ends and loop turns, and retain fractional overshoot. Internal
alignment does not imply sample-accurate reception of external MIDI packets.

For a running pattern, MIDI Stop pauses the pattern and its bar-based EG,
Continue resumes the position and Start rewinds both. This is the FM1
transport policy. Time-based EG tracks retain their independent timing.

The 192 EG steps divide the length: step s starts at s/192 (12 steps per
sixteenth in a one-bar length). The last step holds to the end. A value from
the CC lane replaces the scene value; a Free EG track on the same parameter
adds its offset to it.

Local ROM checks at 44.1 kHz with the 1.04 bank, after one Free EG length

| Voice | Length | Steps | Free EG position |
|---|---|---:|---|
| 018 BPF Morph | 4 bars | 64 | start |
| 106 FreeEGRthm | 1 bar | 16 | midpoint, half loop |
| 117 Industrial | 4 bars | 64 | start within one sample |
| 007 Uni-Bass | 5.3 s | 39 | end, turning back |
| 023 Plastik | 4.0 s | 39 | midpoint, half loop |
