# AN1x voice block (0x496 = 1174 bytes)

Worked out by comparing the 8 Init voices and confirmed against a real AN1x backup (`SYSEX.md`). Method: comparing the 8 Init voices (Normal, Bass, Brass, Strings, EP, Organ, Sync, PWM) byte by byte.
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

## Scene (offsets within the 116-byte scene)

| Off | Meaning | Confidence |
|---|---|---|
| 0x00 | voice mode / mono flag (1 on Init Bass and Init Sync) | likely |
| 0x01 to 0x02 | ? (constant) | ? |
| 0x03 to 0x05 | PEG decay, PEG depth, PEG/LFO switch | likely |
| 0x07 | LFO1 speed | likely |
| 0x0B | LFO2 speed | likely |
| 0x0E | LFO2 depth or LFO1 delay | ? |
| 0x0F | Sync/FM algorithm | likely |
| 0x10 to 0x12 | Sync pitch, sync pitch depth, source/switch (Sync voice: 82 / 74 / 1) | sure |
| 0x13 to 0x16 | FM depth, FM source 1/2 | likely |
| **0x17 to 0x1F** | **VCO1**: wave (0 saw, 1 pulse), pitch (64 = 0, 52 = −1 oct), fine, edge (brightness, low = rounder), PW (64 = 50%), PWM depth, PWM source, ?, pitch-mod depth | sure |
| **0x20 to 0x28** | **VCO2**: same layout | sure |
| 0x29 to 0x2C | VCO1 level, VCO2 level, ring mod, noise | sure |
| 0x2D to 0x30 | FEG attack, decay, sustain, release | sure |
| 0x31 to 0x34 | HPF cutoff, VCF type (0 LPF24 … 2 LPF12), VCF cutoff, resonance | sure |
| 0x35 to 0x39 | ?, FEG depth, FEG velocity sense, VCF key track, VCF mod depth | likely |
| 0x3A to 0x3D | AEG attack, decay, sustain, release | sure |
| 0x3E | **VCA feedback** (Init Bass = 30) | sure |
| 0x3F | VCA volume | sure |
| 0x40 to 0x41 | AEG velocity sense, VCA mod depth | likely |
| 0x42 | ? (1 / 64 / 127 per type) | ? |
| 0x43 | ? (0 in ROM, set in backups) | ? |
| **0x44 to 0x73** | **Control matrix: 16 slots × 3 bytes** (destination, source/curve, depth with 64 = 0) | likely |

## What this means for fm1anx

- A scene is a flat list of 7-bit parameters. That makes morphing simple: `p = lerp(sceneA[i], sceneB[i], morph)` per parameter, with switches (wave, type, algorithm) jumping at 50%.
- Two VCOs with identical layouts: one `vco_params` struct, used twice.
- The **edge** parameter on the VCO: a brightness/rounding control on saw and pulse (low = close to a sine). That is a key part of the AN1x character, so it belongs in the engine.
- VCA feedback is a separate scene parameter (it feeds the output back into the mixer).
- A control matrix of 16 slots per scene.
- Free EG: 4 × 192 steps. On the FM-1, start with 4 × 64 steps, which saves RAM.
- Step seq: 16 steps of note, velocity, gate and CC.
