# fm1anx performance layer

Code: `firmware/engine/fm1anx_perf.[ch]`, written from scratch. Sits between MIDI/controls and the engine + effects:

```
MIDI notes/CC/clock, FM-1 knobs ─► perf ─┬─► arp / step seq ─► engine notes (layers: single/unison/dual/split)
                                         ├─► Free EG + matrix ─► engine scene offsets (global and per voice)
                                         └─► engine (stereo) ─► effects ─► out
```

API: `fm1anx_perf_set_patch`, `_note_on/_off`, `_cc`, `_pitchbend`, `_aftertouch`, `_clock` (24 ppqn), `_set_morph`, `_set_source` (knobs, ribbon …), `_process`.
Test: `make test` (`tests/test_perf.c`). All 128 voices from a real backup run through the full chain with no problems.

## Byte map (common block) and status

How it was worked out: value distributions across the 128 voices of a real backup, matched against the firmware's LCD lists (arp types, key modes, Free EG lengths, parameter lists, matrix sources).

| Byte | Meaning | Status |
|---|---|---|
| 0x0B | Scene select (1 scene 1, 2 scene 2, 3 both) | likely, matches LCD "scne1/scne2/both" |
| 0x0C | **Layer mode**: 0 single, 1 unison, 2 dual (scene 1 + 2 together), 3 dual unison, 4 split | likely (3 unused in the backup) |
| 0x0D | Free EG trigger: free / kbd / all | likely, matches LCD "free/kbd/all" |
| 0x0E | Layer pan (0–32 → stereo spread) | likely |
| 0x0F | Separation (detune between layers, 0.02 semitone per step) | likely, amount estimated |
| 0x10 / 0x11 | Portamento on / time (0.001 · 2^(v·12/127) s) | likely, curve estimated |
| 0x12 | Split point (60 = C3 in almost every patch) | sure |
| 0x13 | Free EG loop: 0 forward, 1 ping-pong | estimate (LCD "fwd/half") |
| 0x14–0x19 | Common matrix, 2 slots (source, destination, depth) | likely |
| 0x50 | Arp/Seq on | sure: arp patches |
| 0x51 | 0 Arp, 1 Step SEQ | sure: SEQ patches have 16 programmed steps |
| 0x52 | Arp type 0–29: Up/Down/UpDwnA/UpDwnB/Random × Oct 1/2/4, then Techno-A … BassLineD | sure (LCD list, values 0–29) |
| 0x53 / 0x54 | Arp Hold / SEQ Hold | likely |
| 0x55 | Arp/Seq active in scene 1 / 2 / both | likely |
| 0x56 | Free EG length: ¼, ½, 1, 1½, 2, 3, 4, 6, 8 bars | likely (LCD "Length bar" list) |
| 0x57 | Swing (50–75%) | sure |
| 0x59 | Arp gate time (%) | sure |
| 0x5B | SEQ gate scale (%) | likely |
| 0x5D | Subdivision: 1/4, 1/6, 1/8, 1/12, 1/16 | estimate (default 4 = 1/16) |
| 0x5E | **Tempo = value + 80 BPM** (Init 40 = 120 BPM) | estimate; MIDI clock always wins |
| 0x5F | Transpose (64 = 0) | likely |
| 0x60–0x67 | Free EG tracks 1–4: (destination, on). Destination d = entry d−1 of the long parameter list | likely: gives cutoff/resonance, sync pitch, FM depth … |
| seq hdr[1] | Number of steps (1–16) | sure (4, 8, 12, 16 seen) |
| seq hdr[3] | CC lane number (parameter list) | likely (Poptart: 40 = VCO2 Fine) |
| seq steps | note, velocity (0 = rest), gate (64 ≈ one step, more = tie/glide), CC | sure |

### Control matrix (scene 0x44–0x73)
16 slots per scene: **source, destination, depth (64 = 0)**. Slots are blended by the morph.
- Sources (firmware lists): 96 AfterTouch, 97 PB, 98 key track, 99 velocity, 100 key random, 101 MW, 102 FV, 103 FC, 104 FS, 105 Ribbon X, 106 Ribbon Z, **107–114 Knob 1–8**, 115 Scene.
  Key track, velocity and key random work **per voice**.
- Destinations: firmware list "Param Off, Scene Tune, PEG Decay … Rev Return" (0–49): scene parameters, plus tune, portamento time, common volume/pan, delay/reverb return.
- Many factory slots come pre-assigned at depth 64 (inactive); they only work once the depth is set.

## Behaviour
- **Arp:** steps at the subdivision and tempo, swing on pairs, gate per step. Hold latches the chord until a new chord after release.
  Types 15–29: the AN1x's own patterns are not in the firmware text. **The patterns in fm1anx are new, written in the spirit of the names.**
- **Step SEQ:** transposed by the last key held (relative to C3). Gate above one step overlaps the next note: legato/glide in mono patches. The CC lane sets its parameter per step.
- **Layers:** unison = 2 voices per note, dual = scene 1 + scene 2 layered (each with its own sound), dual unison = 4, split = scene 1 below / scene 2 from the split point. Stereo through layer pan.
- **Portamento** in the log domain, from the last note played (poly and mono).
- **Free EG:** 4 tracks × 192 steps (128 = centre) over the length in bars, trigger free/kbd/all.
- **MIDI:** CC1 MW, CC4 FC, CC5 portamento time, CC7/11 volume, CC10 pan, CC16–19 + 80–83 knobs 1–8, CC64 sustain, CC65 portamento, CC120/123 all off. Other CCs as parameter edits via the parameter list. Pitch bend ±2 semitones, aftertouch as a source. Tempo from MIDI clock when it is running.
