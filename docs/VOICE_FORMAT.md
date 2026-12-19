# AN1x voice block (0x496 = 1174 bytes)

First worked out by comparing the 8 Init voices and a real backup. Since then it has been checked and corrected against the AN1x Data List (Yamaha). The original method was comparing the 8 Init voices (Normal, Bass, Brass, Strings, EP, Organ, Sync, PWM) byte by byte.
Only the 149 bytes that differ between them can be pinned to a meaning. Everything else is marked as a guess.
Confidence: **sure** = clear across several Init types, **likely** = fits the LCD order and the values, **?** = open.

Every value is 7-bit (0 to 127). For signed parameters, **64 = centre (0)**.

## Overview

| Offset | Size | Section |
|---|---|---|
| 0x000 | 10 | Name (ASCII, space-padded): **sure** |
| 0x00A | 0x5E | Common: category, voice mode, effects, arp/seq settings (SysEx 10 00 00 = name + common, 0x68) |
| 0x068 | 0x300 | **Free EG**: 4 tracks × 192 steps, 0x80 = "no data": **sure** (SysEx 10 12 00) |
| 0x368 | 0x74 | **Scene 1**: 116 bytes (SysEx 10 10 00) |
| 0x3DC | 0x74 | **Scene 2**: same layout (SysEx 10 11 00) |
| 0x450 | 6 | Step-seq header (base unit, length …), SysEx 10 0E 00 = 0x450 to 0x495 |
| 0x456 | 16 | Step-seq notes (0x3C = C3): **sure** |
| 0x466 | 16 | Step-seq velocity: **sure** |
| 0x476 | 16 | Step-seq gate time: **sure** |
| 0x486 | 16 | Step-seq CC lane: likely |

The Init voices leave scene 1 and scene 2 almost identical. Only a few fine/detune and matrix bytes differ, so the morph is all in the user's hands.

## Common (offsets from the start of the block)

| Off | Meaning | Confidence |
|---|---|---|
| 0x0A | Category (1 Pf, 3 Or, 5 Ba, 6 St, 8 Br, 11 Ld, 12 Pd, XG-style list) | sure |
| 0x0F to 0x11 | voice/layer mode, unison and similar | ? |
| 0x14 to 0x27 | Variation effect: type (Organ = rotary), then parameters | likely |
| 0x28 to 0x2E | Reverb: type, return, time and similar | likely |
| 0x30 to 0x3B | Delay: type + parameters (Sync uses a tempo delay) | likely |
| 0x45 to 0x5F | Arp/seq settings (type, subdivision, gate 100, swing 50 …) | likely |

## Scene (offsets within the 116-byte scene): from the AN1x Data List

| Off | Parameter | Range |
|---|---|---|
| 0x00 | Poly mode | poly / mono / legato |
| 0x01 / 0x02 | Pitch bend up / down | −24..+24 (64 = 0) |
| 0x03 / 0x04 | PEG decay / PEG depth | −64..+63 / −64..+63 semitones |
| 0x05 | PEG switch | VCO1 / VCO2 / both |
| 0x06 / 0x07 | Portamento mode / time | normal, sus-key (poly), full time, fingered (mono) / 0–127 |
| 0x08 / 0x09 | LFO reset / LFO1 wave | off, key-on / 21 waves |
| 0x0A–0x0B | LFO1 speed (2 bytes) | 1–256 |
| 0x0C | LFO1 delay | 0–127 |
| 0x0D–0x0E | LFO2 speed (2 bytes) | 1–256 (LFO2 = triangle) |
| 0x0F | VCO algorithm | sync off + FM / sync + FM both / FM master / FM slave |
| 0x10–0x13 | Sync pitch, depth, source, pitch-mod switch | −64..+63, −64..+63, fixed/PEG/FEG/LFO1/LFO2, master/slave/both |
| 0x14–0x16 | FM depth, FM source 1, FM source 2 | −64..+63, fixed/PEG/FEG/LFO1/LFO2, VCO2/VCO1/VCO1-sub/PEG/FEG/LFO1/LFO2 |
| 0x17–0x1F | VCO1: wave, coarse, fine (±50 c), edge, PW (0–99%), PWM depth, PWM source, pitch mod depth (2 bytes, ±127) | |
| 0x20–0x28 | VCO2: same | |
| 0x29–0x2C | VCO1 level, VCO2 level, ring mod, noise | 0–127 |
| 0x2D–0x30 | FEG A, D, S, R | 0–127 |
| 0x31–0x34 | HPF cutoff, filter type (LPF24/18/12, BPF, HPF12, BEF), cutoff, resonance (0x0D–0x7F = −12..+102) | |
| 0x35–0x36 | FEG depth (2 bytes) | −128..+127 |
| 0x37–0x39 | FEG velocity sense, VCF key track (−32..+63), VCF mod depth | |
| 0x3A–0x3D | AEG A, D, S, R | 0–127 |
| 0x3E–0x41 | VCA feedback, VCA volume, AEG velocity sense, VCA mod depth | |
| 0x42 | Variation dry/wet | 1 = dry, 64 = D=W, 127 = wet |
| 0x43 | reserved | |
| 0x44–0x73 | Control matrix: 16 × (source, param, depth 64 = 0) | |

## What this means for fm1anx

- A scene is a flat list of 7-bit parameters. That makes morphing simple: `p = lerp(sceneA[i], sceneB[i], morph)` per parameter, with switches (wave, type, algorithm) jumping at 50%.
- Two VCOs with identical layouts: one `vco_params` struct, used twice.
- The **edge** parameter on the VCO: a brightness/rounding control on saw and pulse (low = close to a sine). That is a key part of the AN1x character, so it belongs in the engine.
- VCA feedback is a separate scene parameter (it feeds the output back into the mixer).
- A control matrix of 16 slots per scene.
- Free EG: 4 × 192 steps. On the FM-1, start with 4 × 64 steps, which saves RAM.
- Step seq: 16 steps of note, velocity, gate and CC.
