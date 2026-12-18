# fm1anx engine (v0.1, host)

Written from scratch in C99 floats, with no hardware or malloc. Code: `firmware/engine/fm1anx_engine.[ch]`.
The engine reads an `an1x_voice_t` (a loaded AN1x patch) directly and morphs between scene 1 and scene 2.

```
VCO2 ──┬───────────────► mix ─► HPF ─► VCF (LPF24/18/12, BPF, HPF12, BEF) ─► VCA ─┬─► out
       └─ FM ─► VCO1 ──► (sync to master) ─┘   ▲                                │
                ring = VCO1·VCO2, noise ───────┘   └──── VCA feedback ◄───────────┘
```

## Testing

```
make render
./build/render backup.syx 87 out.wav   # chord, melody, held note with morph scene 1→2
```
Prints peak, RMS, NaN count and speed. Patches 1, 2, 6, 20, 69, 86, 87, 90, 105, 117 and 128 from a real backup: no NaN, peaks of 0.46 to 0.91, and 190 to 880× realtime on x86 with 8 voices.

## Morph
Per block (32 samples) all 116 scene bytes are blended: `v = s1 + (s2 − s1)·morph`.
Switches (wave, filter type, algorithm, sources, voice mode) jump at morph 0.5.
On the FM-1 the mod wheel or a knob drives the morph.

## AN1x parameters → engine

| AN1x (scene byte) | Engine | Status |
|---|---|---|
| 0x00 voice mode | 0 poly, 1 mono, 2 legato (key stack) | from backup (0..2) |
| 0x03/0x04 PEG decay/depth | pitch EG, ±24 semitones, 64 = 0 | likely |
| 0x05 PEG target | 1 VCO1, 2 VCO2, 3 both | from backup (1..3) |
| 0x07 / 0x0B LFO1/LFO2 speed | 0.05 to 50 Hz exp. LFO1 = triangle, LFO2 = sine | wave not yet found |
| 0x0F algorithm | 0 FM only, 1 to 3 hard sync VCO1 + FM | sync variants (bth/mst/slv) all the same for now |
| 0x10/0x11/0x12 sync pitch/depth/src | VCO1 = slave, semitones, 64 = 0. Src: 1 PEG 2 FEG 3 LFO1 4 LFO2 | src order estimated |
| 0x14 FM depth | VCO2 → VCO1 phase, 64 = 0 | likely |
| VCO wave | saw, pulse (polyBLEP), saw2, mix, innr1–3 | **innr/saw2 approximations** |
| VCO pitch / fine | 1 semitone/step / ±50 cents | sure / estimated |
| VCO edge | one-pole LPF at f0·2^(1..9 oct): low = round | AN1x sound, curve estimated |
| VCO PW / PWM | 64 = 50%, PWM bipolar, same source list | likely |
| VCO pmod | LFO1 → pitch, quadratic up to 12 semitones | estimated |
| levels, ring, noise | squared curve | |
| VCA feedback | output → mixer, with saturation | sure (parameter), amount estimated |
| FEG / AEG | exp. ADSR, 0..127 → 1 ms to 10 s | curve estimated |
| HPF, VCF cutoff | 20 Hz to 20 kHz exp. TPT SVF, 2nd stage saturated | |
| resonance | 0 to near self-oscillation | |
| FEG depth | unipolar, up to 7 octaves | **estimate** (backup values do not centre on 64) |
| FEG/AEG velocity, key track, VCF/VCA mod | 64 = 0 | from backup |

## Not yet built
- Control matrix (16 slots per scene): meaning of the source/destination numbers still unknown
- Common: portamento, unison/layer, effects (variation, delay, reverb)
- Free EG, arp, step seq (data is already loaded)
- BLEP correction on hard sync (now a fractional phase reset: some aliasing at high sync pitches)
- FM-1 platform layer: audio output, keys, knobs, display, BLE MIDI, written new
