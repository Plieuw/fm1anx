# fm1anx: panel, menus and buttons on the FM-1

UI design for fm1anx on the M-VAVE FM-1. The **hardware layout** follows the proven FM-1 conventions
(as in the InfeKt-FM1 firmware: 4 pots, K1–K4, 12 buttons, OCT−/OCT+, 27 keys F3–G5).
The **structure** follows the Yamaha AN1x: two scenes with morph, VCO → VCF → VCA, PEG/LFO,
Free EG, control matrix, arp/step SEQ, 4-block effects.
On fm1-base K1–K4 are endless encoders, so no pickup is needed in the firmware (the pickup in `fm1anx_ui_pot` stays for
pots); the firmware's control table is in FIRMWARE.md.
Parameter names, ranges and order come from the AN1x Data List (see VOICE_FORMAT.md, PERFORMANCE.md).

```
 MASTER  SELECT        ┌──────────┐     K1   K2   K3   K4
 VOICE   SCENE         │ DISPLAY  │    [FX ][OSC][VCF][MOD][MTX][UTL]
 [OCT−] [OCT+]         └──────────┘    [HOM][STO][ARP][SEQ][PLY][REC]
 ┌───────────────────────── 27 keys F3 – G5 ─────────────────────────┐
```

## 1. Controls

| Control (FM-1 print) | fm1anx | Like the AN1x |
|---|---|---|
| MASTER | Main volume | MASTER VOLUME |
| PRESET → **VOICE** | Choose voice (HOME/PLAY only). List open: OCT−/OCT+ = bank | VOICE / BANK |
| SELECT | Step through pages/blocks, lists, values | page buttons |
| ALGO → **SCENE** | **Scene control: morph scene 1 ↔ scene 2** (also CC1). SHIFT+SCENE = tempo | SCENE CONTROL slider |
| K1–K4 | The four parameters of the lit block | knob row |
| OCT− / OCT+ | Octave ±2 · in SEQ: steps 1–16 / transpose · together 0.3 s = PANIC | OCTAVE |
| SHIFT | = OCT− held 0.5 s (as on the FM-1) | SHIFT |

**SCENE knob = the AN1x feel.** Fully left = scene 1, fully right = scene 2, in between = morph of all
parameters (switches jump at the middle). The display shows a morph bar `S1 ━━━●━━━━ S2`.
The knob position is ignored for voices with Scene select = 1 or 2 until it is turned (pickup).

## 2. Buttons

Every menu page holds **8 knob settings**. The FM-1 has 4 pots, so a page has two halves:
**A = settings 1–4, B = settings 5–8** on K1–K4. Code: `firmware/ui/fm1anx_ui.[ch]`.

The pages follow the two systems of the AN1x panel (owner's manual):
- the **knob parameter groups** (SYNC/FM, PEG/LFO, VCO1, VCO2, VCF, MIX/VCF, VCA, ASSIGN): taken over 1:1,
  knob 1–8 = setting 1–8 in the same order;
- the **Edit matrix** on the right (EDIT ROTARY: Voice Scene Setup, Voice Common, Voice Free EG,
  Voice Arpeggio/SEQ, SEQ Edit/Setup, Utility Setup): its columns are merged into 8-setting pages where they belong,
  with the AN1x's own cursors (**Set No** for the ctrl matrix, **Track No** for the Free EG).

| Row | Button (FM-1 print) | Pages · from | Settings 1–4 (A) · 5–8 (B) |
|---|---|---|---|
| top | SEL → **OSC** | **VCO1** · knob group | Wave, Pitch, Fine, Edge · PW, PWM Depth, PWM Src, Pmod Depth |
| | | **VCO2** · knob group | same as VCO1 |
| | | **SYNC/FM** · knob group | Algorithm, Sync Pitch, Sync Pitch Depth, Sync Pitch Src · Sync Pmod Sw, FM Depth, FM Src 1, FM Src 2 |
| | | **MIX/VCF** · knob group | VCO1 Level, VCO2 Level, Ring Mod, Noise Level · HPF, VCF Type, Fmod Depth, Key Track |
| | ENV → **VCF** | **VCF** · knob group | Attack, Decay, Sustain, Release (FEG) · VCF Cutoff, Resonance, FEG Depth, Vel Sens |
| | | **VCA** · knob group | Attack, Decay, Sustain, Release (AEG) · Feedback, Volume, Amod Depth, Vel Sens |
| | LFO → **MOD** | **PEG/LFO** · knob group | PEG Decay, PEG Depth, PEG Sw, Port Time · LFO1 Wave, LFO1 Spd, LFO1 Dly, LFO2 Spd |
| | | **SCENE SETUP** · Edit matrix: Mode + Layer | Poly, Port (mode), LFO Rst, Porta Sw · Unison (layer mode), Pan, Separate, Detune |
| | | **CTRL MATRIX** · Edit matrix: Ctrl Matrix | Set No, Param, Source, Depth · Set No, Param, Source, Depth (two cursors; Set No 1–16 = scene sets, C1/C2 = common sets) |
| | EDIT → **MTX** | **FREE EG** · Edit matrix: Track Common + Track | Trigger, LoopType, Length, Key Track · Track No, Param, SceneSw, `--` (Track Job: REC = record, SHIFT+HOME = undo) |
| | FX → **FX** | **VARI EF** · Voice Common | Type, Dry:Wet, Param 1–2 · Param 3–6 |
| | | **EQ** · Voice Common | Low Freq, Low Gain, Mid Freq, Mid Gain · Mid Q, High Freq, High Gain, Dly>Rev |
| | | **DELAY** · Voice Common | Type, Return, Param 1–2 · Param 3–6 |
| | | **REVERB** · Voice Common | Type, Return, Time, High Damp · Diffusion, Init Dly, Er:Rev, LPF |
| | | **DLY/REV 2** | Delay Param 7, Reverb HPF |
| | GLO → **UTL** | **COMMON** · Voice Common | Tempo, Split Pnt, Scene Sel, Category · PB Up, PB Down |
| | | then the system pages (Utility Setup: MIDI, SYSEX, BLUETOOTH, AUDIO, KEY LIGHTS, ABOUT; not voice data) | |
| bottom | ARP | **ARP/SEQ** · Voice Arpeggio/SEQ | Arp/Seq on, Mode (arp/SEQ), Type, Subdivide · KbdMode, Hold, SceneSw |
| | | **PLAY EF/SEQ** · Play EF + SEQ Edit/Setup | Swing, Velocity, GateTime, Tempo · Base Unit, Length, LoopType, Ctrl No |
| | HOME | PLAY screen + QUICK | QUICK = the ASSIGN group (Knob 1–4 · Knob 5–8), see §4 · **tap: edit scene 1 ↔ 2** |
| | SAVE → **STO** | STORE | Store voice (incl. scenes, seq pattern, Free EG) → slot → name |
| | SEQ | step SEQ | step editor (see §6): Knob Event, Step Hold |
| | PLAY → **PLY** | ARP/SEQ ON | Arp/Seq on/off (CC90). SHIFT+PLY: arp ↔ step SEQ. Blinks on the beat |
| | REC | REC / HOLD | HOME: hold (arp/seq latch) · FREE EG: record · SEQ: step record · lists: confirm · held 1 s: BT on/off |

18 voice pages. Empty settings show `--`. Turning **Set No** or **Track No** only changes what the other settings
show (the other pots need a new pickup).

**Edit target.** Every scene parameter is edited in the chosen scene: **S1**, **S2** or **S1+2**
(the display shows it in the title strip). Tap on HOME: S1 ↔ S2; SHIFT+A#4 = S1, SHIFT+F#5 = S2,
SHIFT+A#4+F#5 = both. This replaces the "part A/B" of other firmware: on the AN1x the two scenes are the core.

## 3. Menu use: SELECT works the same in every section

1. **Menu button** → first page of that section, half A (settings 1–4 on K1–K4).
   Title strip: section, page, half, position and edit target, e.g. `VCF VCA  A 2/2  S1`.
2. **SELECT** (turn or press): half A → half B → next page A → … and wraps at the end; back the other way
   (SHIFT+SELECT when SELECT is a button). The display shows all 8 settings; the active half is lit, the other dimmed.
3. **Same menu button again**: jump to the next page (half A), e.g. OSC: VCO1 → VCO2 → SYNC/FM → MIX/VCF.
4. **Pickup on K1–K4**: after a page change a pot only takes over once it reaches or passes the stored value
   (the display shows an arrow towards it), so values never jump. Same on HOME/QUICK.
5. List settings (wave, filter type, source, param, arp type) step through their names; the Free EG track
   param shows the name of the menu setting it moves.
6. **Edit target** applies to every scene setting: S1, S2 or S1+2 (both written). Common settings ignore it.
7. **Value display as on the AN1x:** ±64 values as −64…+63, resonance −12…+102, FEG depth and pmod −128/−127…+127,
   LFO speed 1–256, note names (C3 = 60), BPM or MIDI, velocity "real", list names from the Data List.
8. **Compare:** SHIFT+STO = hear the stored version (as COMPARE on the AN1x). EDIT ALL/BACK from the old
   block list are gone: the menu button and SELECT already reach everything.

Scene settings are read live by the engine. Common, seq, matrix and FX edits return a refresh flag; the platform
then calls `fm1anx_perf_refresh()`, which re-reads them without stopping held notes or the arp/seq.

## 4. Playing (HOME)

| HOME page (SELECT) | K1 | K2 | K3 | K4 |
|---|---|---|---|---|
| QUICK 1–4 (default) | Knob 1 | Knob 2 | Knob 3 | Knob 4 |
| QUICK 5–8 | Knob 5 | Knob 6 | Knob 7 | Knob 8 |
| PLAY EF | Swing | Gate | Velocity | Tempo |

- **QUICK = the AN1x's eight knobs in Assign mode.** K1–K4 are Knob 1–4, K1–K4 on the second page are Knob 5–8
  (matrix sources 107–114). What each knob does comes from the voice's matrix, exactly as on the AN1x.
- The display shows per knob the matrix target of the current scene (e.g. `K5 VCF Cutoff`, `K8 Rev Return`),
  read with `fm1anx_perf_knob_info()`. No matrix slot for a knob: `--`.
- **Depth 0 = "Dirct" (direct control)**, as in the AN1x manual: the knob sets the parameter absolutely
  (value 0…127 over the knob travel). Other depths modulate around the stored value (−64…+63).
  Direct control only takes over once the knob is moved after loading a voice, so the stored sound is heard first.
- Direct control follows the scene that the SCENE morph is closest to (scene 1 below the middle, scene 2 above).
- Common matrix slots (Common Volume, Pan, Vari Param, Dly/Rev Return) also work from the knobs.

- Pitch bend / ribbon: the FM-1 has no ribbon. Ribbon X/Z via MIDI CC13/12; pitch bend via MIDI.

**SHIFT combinations**

| Combination | Function |
|---|---|
| SHIFT + HOME | UNDO (5 steps) |
| SHIFT + A#4 / F#5 | Edit scene 1 / scene 2 (both together: S1+2) |
| SHIFT + C#5 | Poly mode of the edit target: poly → mono → legato |
| SHIFT + D#5 | Layer mode: single → unison → dual → dual unison → split → split unison |
| SHIFT + key (in UTL › SPLIT) | Set split point |
| SHIFT + SCENE | Tempo 40–240 / MIDI |
| SHIFT + PLY | Arp ↔ step SEQ |
| SHIFT + SEQ | Stop the sequencer |
| SHIFT + STO | Compare with the stored version |
| OCT− + OCT+ (0.3 s) | PANIC: notes, hold, arp/seq, delay/reverb tails off |

## 5. Voices and storing

- **Banks A–F × 128 voices**, all user voices. An AN1x .syx (user voice 11 nn 00, one voice or a whole backup)
  is loaded via SysEx over USB/BT and lands in the chosen bank (UTL › SYSEX › RECEIVE → bank).
  UTL › SYSEX › SEND sends a voice or bank back as AN1x SysEx (so it also works with AN1x librarians).
- Below the first voice: **INIT** with 8 types (Normal, Bass, Brass, Strings, EP, Organ, Sync, PWM: fm1anx's own starting settings), then **RANDOM** (variation of the current voice).
- STO → slot (SELECT, bank with OCT−/OCT+) → REC → name (10 characters, AN1x length; SELECT = character, K1 = cursor, K2 = Aa) → category (K1, the AN1x categories) → REC.
- Edits stay in RAM (dot in the list) until STO or power-off.

## 6. Step SEQ (SEQ)

The **16 white keys F3–G5 = steps 1–16**, exactly the AN1x pattern length.

| State | K1 | K2 | K3 | K4 |
|---|---|---|---|---|
| no step held | Length 1–16 | Base unit (3/8 … 1/32) | Loop (fwd, back, alt A, alt B) | CC number (off, 1–95, AT) |
| step held | Note | Velocity (0 = rest) | Gate (1–200 %) | CC value |

- Tap a white key: step on/off (rest = velocity 0). Lit = in use, the running step blinks.
- REC: **step record**: play a note, it goes into the current step, cursor moves on (OCT−/OCT+ = octave).
- PLY starts the pattern. Keyboard mode (ARP › kbd mode) decides how keys play it: normal, or note-shift (keys left of the split transpose from C3).
- SAVE on the SEQ page stores the voice including the pattern (on the AN1x the pattern belongs to the voice).

## 7. Free EG (MTX › FREE EG, like VOICE FREE EG on the AN1x)

- 4 tracks, each with a parameter (the 56 from the Data List) and a scene switch (off/S1/S2/both): choose the track with Track No.
- **Record (like the AN1x):** on the FREE EG page, REC = record standby (display: REC STBY), the first key or REC starts.
  K1–K4 now control tracks 1–4. Their movement is recorded over the length (½–8 bars at tempo, or 1–16 s). REC again = stop.
- Playback by trigger (free / keyboard / all), loop (off, fwd, fwd-half, alt, alt-half) and key track.
- SHIFT+HOME during Free EG: undo the last recording.

## 8. Ctrl matrix (MOD › CTRL MATRIX, like Ctrl Matrix in VOICE SCENE SETUP)

- Half A and half B each have their own cursor: **Set No** (1–16 = sets of the edit-target scene, C1/C2 = the two
  common sets), then **Param** (the 45 of the Data List; for C1/C2: Common Volume, Pan, Vari Param, Dly/Rev Return),
  **Source** (CC1–95, AT, PB, key track, velocity, key random, MW, FV, FC, FS, ribbon X/Z, Knob 1–8) and
  **Depth** (−64…+63; 0 = direct control).
- So two sets can be compared or edited side by side (A: set 5, B: set 6).
- Shortcut: on a parameter page, hold SHIFT and turn a pot → "assign to Knob n" (sets a free set).

## 9. Display (HOME)

```
┌──────────────────────────────┐
│ A012  Padbells        [Pd]   │  bank/slot, name (10), category
│ S1 ━━━━━━●━━━━━━━━━ S2   e:S1│  morph bar, edit target
│ DUAL  ARP UpOct2  120 BPM  ● │  layer mode, arp/seq + type, tempo, beat
│ OCT +0   120 BPM   ARP       │  octave, tempo or clock, arp/seq
│ ━━━━━━━━━━━━━━━━━━━━━━━━━━━━ │  output level
└──────────────────────────────┘
```

## 10. Key lights

- Normal: the keys light when played. Layer SPLIT: left of the split point dimmed in scene-1 colour, right in scene-2 colour.
- SEQ: steps in use lit, current step blinks.
- A#4 / F#5 (scene 1 / 2) light while SHIFT is held, the active edit target brighter.

## 11. Consistency with the FM-1 conventions
Kept on purpose, so FM-1 users find their way around straight away: SHIFT = OCT− held, PANIC = OCT−+OCT+, UNDO = SHIFT+HOME,
SELECT steps through the halves and pages of every menu (8 settings per page), list knobs with a first-detent preview, REC = confirm/hold, SAVE lit while there are unsaved changes,
banks A–F × 128, 16 white keys as steps.
Changed for the AN1x: ALGO → **scene morph**, part A/B → **scene 1/2**, menu buttons → the AN1x sections, PLAY → ARP/SEQ ON,
matrix and Free EG under EDIT, LAYER/SPLIT under UTL, and step SEQ/Free EG laid out the AN1x way.

## 7b. FE DRAW (LFO › FE DRAW): drawing the Free EG, as AN1x Edit does

| Knob | A | B |
|---|---|---|
| 1 | Point: the cursor on the grid | Grid: 1/2, 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32 of a bar (Length in bars) or 4..64 points (Length in seconds) |
| 2 | Value: the point, -127..+127 (the knob's move from the scene value) | Track No |
| 3 | Curve to the next point: step, line, smooth, fast, slow | Shape: flat, ramp up/down, triangle, sine, square, random |
| 4 | Slew: a lag of up to one grid step over the whole track | Param (the track's destination) |

Every change is rendered straight into the track's 192 steps (1..255, 128 = no move): the voice stays AN1x data, for
SysEx, AN1x Edit and the hardware. The points are the editor's view only; on opening a track they are read from the
steps. A drawn value goes out as the destination's CC (scene value + point); after 400 ms rest the Free EG block
(10 12 00) goes out over USB, so AN1x Edit or an AN1x follows.
