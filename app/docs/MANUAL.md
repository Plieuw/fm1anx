# FM1ANX manual

FM1ANX is a two-scene virtual analog synth for the M-VAVE FM-1, laid out like the Yamaha AN1x. Every voice has
two scenes, and the SCENE knob (ALGO) morphs all of a voice's sound between them.

## The screen

![HOME: the voice, QUICK knobs 1-4, the scene morph bar and the footer](img/screen-home.png "HOME")

- **Header:** the voice (A001–A128, B001–B064) and its name. A `*` means it was edited and not stored yet. BLE lights
  while a computer is connected over Bluetooth.
- **Title strip:** where you are, for example `VCF VCF B 1/2 S1`: menu, page, half (A or B), page number and the
  scene you edit (S1, S2).
- **K1–K4:** the four settings the knobs turn now. Below them, dim, the other half of the page.
- **Morph bar:** where the SCENE knob is, from S1 to S2.
- **Footer:** octave, tempo, arpeggio/SEQ state and the output level.

## Controls

| Control | What it does |
|---|---|
| PRESET | the PRESET list: voices of the bank, loads where it stops (see Presets) |
| ALGO | SCENE: morph scene 1 ↔ scene 2 |
| SELECT | on a menu page: half A → half B → next page. On HOME: QUICK knobs 1–4 ↔ 5–8 |
| K1–K4 | the four settings shown. Turn fast for bigger steps |
| FX · SEL · ENV · LFO · EDIT · GLO · ARP | menus FX, OSC, VCF, MOD, MTX (Free EG), UTL (common), ARP. Pressed again: the next page |
| HOME | back to HOME. On HOME: edit scene 1 ↔ scene 2 |
| SAVE | STORE: PRESET picks the slot, SAVE again writes. Any menu button cancels |
| PLAY | arpeggio / step SEQ on or off |
| SEQ | arpeggio ↔ step SEQ |
| REC | hold on or off. Held 1 second: Bluetooth on or off |
| OCT− / OCT+ | octave −2 … +2 (in the PRESET list: bank A / B). Both together: all notes off |
| MASTER | volume |

The keys play with velocity, and pressing a held key harder is aftertouch. Notes go out over USB and Bluetooth MIDI.

## Menus

Every page has 8 settings, as the AN1x's knob groups: half A on K1–K4, then half B.

![VCF page, half B: cutoff, resonance, FEG depth, velocity](img/screen-vcf.png "VCF page")

| Menu | Pages |
|---|---|
| OSC (SEL) | VCO1, VCO2, SYNC/FM, MIX/VCF |
| VCF (ENV) | VCF (filter EG + filter), VCA (amp EG + amp) |
| MOD (LFO) | PEG/LFO, SCENE SETUP, CTRL MATRIX |
| MTX (EDIT) | FREE EG |
| FX | VARI EF, EQ, DELAY, REVERB, DLY/REV 2 |
| UTL (GLO) | COMMON |
| ARP | ARP/SEQ, PLAY EF/SEQ |

## QUICK

![QUICK, scene 2 being edited](img/screen-quick.png "QUICK")

On HOME, K1–K4 are the AN1x's assign knobs 1–4 (SELECT: 5–8). What each one moves comes from the voice's control
matrix, and its name shows beside it.

## Presets

Bank A holds 128 built-in voices: A001–A016 basses, A017–A032 leads, A033–A048 pads, A049–A064 keys and polys,
A065–A080 brass and strings, A081–A096 plucks and arps, A097–A112 sync, FM and ring, A113–A128 FX, noise and
drums. Each has a scene 2 for the SCENE knob, the 8 assign knobs (QUICK) on cutoff, resonance, FEG depth, release,
FEG decay, VCO1 edge, LFO1 speed and the variation effect, and vibrato on the mod wheel. A voice you store or load
over SysEx takes the slot's place; bank B starts empty.

Turn PRESET: the list opens on the voice you play and shows the bank's names. The voice loads where you stop
turning; a fast turn jumps several at a time and stops at the bank's first and last voice. The list closes by itself
two seconds later, or with HOME or a menu button.

- **OCT− / OCT+** while the list is open: bank A (128 voices) or bank B (64).
- **INIT** (one turn below the first voice): the starting voice Basic Saw. If you edited the voice, it asks
  `RESET PATCH?` first: REC loads INIT, HOME keeps your voice.
- **RANDOMIZE** (below INIT): every REC makes a new variation of the voice you arrived with (its sound settings in
  both scenes, not volume or tuning). HOME takes it back to how it was.

Store anything you like with SAVE.

## Storing

SAVE, turn PRESET to the slot, SAVE again. Empty slots play the starting voice Basic Saw.

## AN1x SysEx (USB)

Send AN1x bulk dumps to the FM-1 over USB:

- a user voice (`11 nn 00`) goes into slot nn of the bank shown: select an A voice for bank A, a B voice for bank B
  (B holds 64);
- a user step-SEQ pattern (`01 nn 00`) goes into pattern memory, for the step SEQ's select modes;
- the current buffer (`10 xx 00`) goes into the voice you are editing.

Each voice is written to flash as it arrives. The easiest way is the site's **Load AN1x voices** page: it sends a
.syx, a .mid or an AN1xEdit .an1 library a message at a time and shows, for each voice, the answer FM1ANX gives (stored in A003, or why not:
checksum, wrong size, no such slot in bank B). From another SysEx tool, leave about 100 ms between voices; if they
come faster the screen says `SYSEX TOO FAST`. SysEx works over USB, Bluetooth MIDI and the MIDI jack.

## MIDI

MIDI in on every channel: notes, pitch bend, aftertouch, the AN1x's CCs, clock, start and stop. Tempo 39 in a voice
follows MIDI clock.

## Keyboard lights during playback

While the arpeggiator or sequencer runs, bright keys show the generated pitches. Held trigger keys stay dim unless they are sounding. Pitches outside the 27-key range fold in by octaves. Even a very short gate lights for about 24 ms. While stopped, the sequencer shows the step overview again and the knob meter works as usual.
