# fm1anx: the FM-1 firmware

The engine, menus and SysEx receiver are joined to the FM-1 hardware in `app/`, on top of
**fm1-base** (Charles Vestal) and its **felucca-bsp** HAL (Hügelton Instruments), included as the git submodule
`base/`. Both are MPL-2.0 per file: their files keep that licence, fm1anx's own files are not forced under it.

```
app/app.c       the firmware: render, controls, screen, flash banks, SysEx
app/app.h       the contract with the platform, flash layout
app/fm1.toml    build settings (engine units compiled apart at -O2, packed RAM layout, BLE MIDI)
app/tests/      host simulator scripts (basic.txt, sysex.txt)
base/           fm1-base (submodule, with felucca-bsp inside)
```

## Building

```
git clone --recursive https://github.com/Plieuw/fm1anx && cd fm1anx
make test                                   # engine, SysEx, menu tests (host cc)
python3 base/tools/build.py app --host      # host simulator: app/build/host/fm1anx_host
app/build/host/fm1anx_host app/tests/basic.txt app/build/host   # screens (PNG) and audio (WAV) there
base/tools/setup_toolchain.sh               # JieLi toolchain + AC79 SDK files (Linux x86-64)
python3 base/tools/build.py app             # the device build: app/build/fm1anx*.fwsc
```

The device build needs the JieLi toolchain (`jl-update.oss-cn-shenzhen.aliyuncs.com`, pinned in
`base/tools/toolchain.lock`) and the AC79 SDK (`gitee.com/Jieli-Tech`; a Bluetooth build needs a whole checkout,
`AC79_SDK=...`). Install the `.fwsc` like any fm1-base firmware.

## Install site (GitHub Actions)

The site carries no voice data. The installer's own step (`app/site/install_app.js`) asks for an AN1x voice file on
the user's computer (.syx, or .mid with the SysEx inside) and sends it to FM1ANX after the install, 160 ms a message.
Repository variable `PUBLISH_SITE` = `false` puts a placeholder up instead. The package also goes to the branch
`beta-enc`, AES-encrypted with its key sealed by `tools/beta_pub.pem`, for private test installers; no workflow
artifact is uploaded.


`.github/workflows/firmware.yml` builds on every push to `main`: tests (`tests/run_fm1_tests.sh`), the release package
`fm1anx-0.1-bN.fwsc` (N = run number), the browser emulator, and the site from fm1-base's `make_site.py`
(front page `app/site/landing.md`, manual `app/docs/MANUAL.md`, web installer, emulator), deployed to
https://plieuw.github.io/fm1anx/ (install: `/install/`, Chrome or Edge, FM-1 over USB).
`tools/patch_installer.py` makes the install page find the FM-1 as HAWK CHUA's does: the names of the other
plieuwski firmwares count as FM-1 names, and when nothing answers every other (non-Bluetooth) port is asked too.

## Threads

- **Audio interrupt** (`app_render`, 128 frames): reads MIDI in (omni: notes, CC, pitch bend, channel pressure,
  clock/start/stop), takes the main loop's events, runs `fm1anx_perf_process` (engine + FX) and writes 24-bit stereo
  with MASTER as gain.
- **Main loop** (`app_frame`, ~60 Hz): keys, buttons, encoders, screen, flash. It never touches the engine directly:
  note on/off, voice change, refresh, morph, assign knobs and panic go through a 64-entry event queue.
- **USB interrupt** (`app_sysex_byte`): SysEx bytes into an 8 KiB ring; the main loop parses them.
- **Overload** (`app_overload`): the render took over 90 % of its time → one voice is shed (8 down to 4 at most).

Maths: the FM-1 links no libm, so the engine uses fm1-base's float `fastmath.h` everywhere (also in `make test` and
the host renders), through `firmware/engine/fm1anx_math.h`. Menu texts use a small own `snprintf`
(`firmware/ui/fm1anx_fmt.c`).

## Checking against the AN1x's demo songs

The AN1x's 11 demo songs are in its ROM: `tools/an1x_extract.py FW.BIN demos DIR` writes them as event lists
(F1 00 starts a song, F2 ends it, F3 n waits n ticks, F4 lo hi waits lo + 128·hi (7-bit bytes), FF 00 before SysEx,
the rest MIDI with status bytes; the ticks are a fixed 1/384 s, the tempo written into them), `extrasyx` writes the
13 demo voices they play. `./build/song voices.syx patterns.syx Song.txt out.wav` plays one through the engine, for
an A/B with a recording of the AN1x playing it (local files only: Yamaha data).

What the demo songs showed (Dec 2026, recordings of Wonder, Splinklr, Slapper, Hardcore at one recording gain):

- The songs set receive channels 1 and 2 (system 00 00 08/09) and send the same notes on both channels; a dual
  voice then plays its scene-1 layer from one channel and scene 2 from the other. A note on one layer must not
  retrigger the same note on the other layer.
- Assign knobs (CC 41-48) are absolute, from 0: a knob at 0 adds nothing, at 127 the full matrix depth.
- VCA volume is a Yamaha-style attenuator (0.375 dB per step); the XG distortion's output sits far below the dry
  level; the mixer and the ladder input saturate softly (fixed-point accumulators, no hard clip).
- Cutoff: 9 octaves over 0..127 (pivot 75), close to the single-note fit at value 62. FEG depth stays at the
  recorded 0.127 octave per step.
- Timing: the recorder ran at 44.1 kHz within ~0.05 %.
- Headroom (Dec 2026, the edge recording): the AN1x keeps a full-level sine clean (edge 0 is a sine at the wave's
  own fundamental, ~8 dB over the square at edge 127). The mixer, the ladder input and the outputs are linear up to a
  knee and bend only above it; the ladder's feedback term saturates (that sets the self-oscillation), not its state.
- Still open: Slapper's bass (the AN1x plays a wobbling sub-octave, likely its non-linear VCA feedback) and
  Splinklr's bright scene-2 "sprinkles" (pulse with edge 0 is a sine here).

## Memory

| What | Where | Size |
|---|---|---|
| FX lines (delay, variation, reverb) | `.pool` | 275 KiB |
| Screen canvas (bands of 240×80) | `.pool` | 37.5 KiB |
| Engine, perf, 2 voice buffers, SysEx ring + buffer, sector buffer | `.bss` | ~23 KiB |
| Bank A, 128 voices | flash data area `0x97000–0xC2000` | 3 voices per 4 KiB sector |
| User step-SEQ patterns, 128 × 0x46 | flash `0xC2000–0xC5000` | read in place by the step SEQ |
| Bank B, 64 voices | flash XDATA1 `0xE5000–0xFB000` | sector tails `0xF00–0xF07` kept erased |
| Settings (octave, voice, assign knobs, BLE) | store object | |

`ram_layout = "packed"`: RAM code, data and pool share one 464 KiB budget (the build checks it). First device
build (0.1-b2): image 278 KB, SRAM 451 KB of 475 KB used (pool 343 KB, .data+.bss 101 KB), 23 KB free.
Empty bank A slots play the built-in voices: Voltwerk 128 (`app/site/Voltwerk128.syx`, made by
`tools/make_voltwerk.py` and levelled with `build/bank_levels`). `build/gen_presets` reads that bank through the
firmware's own SysEx parser and writes `firmware/an1x/an1x_presets.c` (sparse changes to the init voice, Free EG
against a flat track), so a built-in voice is the voice the bank loads; CI checks the file is up to date, and
`make test` renders each voice. (The earlier built-in set, `tools/make_presets.py`, is no longer used.) Empty bank B slots play the own init voice `Basic Saw` (`firmware/an1x/an1x_init.c`, written from the parameter meanings;
no Yamaha voice data).

## Screen

The AN1x's green backlit LCD on top: voice number and name, the SCENE 1 / SCENE 2 buttons (the edited scene
filled), and where you are. Below it a soft-synth panel in AN1x blue, Serum-like: the four settings of the shown half
as knobs. Each knob shows its value (blue arc, from the centre for bipolar settings), scene 1 and scene 2 as two marks
outside the track, and its modulation live: the green outer ring spans how far it moved lately, the dot is where it
sounds now (the newest voice's cutoff with FEG/LFO/key track, PW with PWM, sync pitch; other scene settings with the
control matrix and Free EG). The other half as small knobs, the SCENE morph as a macro slider, then octave, tempo,
arp and the level. The engine's display tap (`live_cutoff`, `live_pw`, `live_sync`) only reads: the sound is unchanged.

## Controls

| Control | HOME (QUICK) | Menu page | STORE |
|---|---|---|---|
| K1–K4 | assign knobs 1–4 / 5–8 | the 4 settings of the half shown | |
| SELECT | knobs 1–4 ↔ 5–8 | half A → B → next page | |
| ALGO = SCENE | morph scene 1 ↔ 2 (65 steps) | same | |
| PRESET = VOICE | PRESET list (InfeKt-FM1 style): voices of the bank, loads where it settles, stops at the ends; below the first INIT, then RANDOMIZE; list open: OCT−/OCT+ = bank A/B, REC on INIT/RANDOMIZE acts, HOME closes (on RANDOMIZE: undo) | same | destination |
| FX SEL ENV LFO EDIT GLO ARP | menus FX, OSC, VCF, MOD, MTX, UTL, ARP (again: next page) | | cancel |
| HOME | tap again: edit scene 1 ↔ 2 | back to HOME | cancel |
| SAVE | STORE: PRESET picks the slot, SAVE writes | | write |
| PLAY | arp/SEQ on/off (lit when on) | | |
| SEQ | arpeggio ↔ step SEQ | | |
| REC | hold on/off · held 1 s: Bluetooth on/off | | |
| OCT− / OCT+ | octave ±2 · both: panic | | |

Encoders turn ×4 when turned fast (3 or more detents in one frame). The keys send velocity, and the hardest-pressed
key's pressure as channel aftertouch; both go out over USB and Bluetooth MIDI. The SAVE light means "edited, not
stored" (`*` after the name).

## MIDI (as the AN1x)

- In, all channels: notes, pitch bend, channel aftertouch, clock / start / stop, every AN1x CC (mode 1 and the
  scene CCs of mode 2, `docs/PERFORMANCE.md`), CC1 also morphs the scenes.
- Program change: a voice; bank select (CC0 / CC32) 0 = bank A 1-128, any other value = bank B 1-64.
- Out (USB and Bluetooth, channel 1): the keys (velocity, aftertouch), and every knob move of a scene setting
  that has an AN1x CC, as that CC, like the AN1x's own knobs.
- SysEx, as an editor (AN1xEdit) uses it: parameter changes (`F0 43 1n 5C 10 ..`) edit the voice at once and
  quietly; dump requests (`F0 43 2n 5C ah am al F7`) are answered with bulk dumps: user voice `11 nn 00` (bank A as
  stored or built in), user pattern `01 nn 00`, the edit buffer's blocks `10 00/0E/10/11/12 00` (`10 7F 00`: all
  five). The identity request (`F0 7E 7F 06 01 F7`) gets the AN1x's reply (`F0 7E 7F 06 02 43 00 41 1A 02 00 00 00 7E F7`).

## SysEx in (USB)

| Message | Goes to |
|---|---|
| user voice `11 nn 00` | slot nn+1 of the bank shown (A: 1–128, B: 1–64), in flash |
| user pattern `01 nn 00` | pattern nn+1, in flash |
| current buffer `10 xx 00` | the edit buffer (parts not sent stay) |

Every AN1x message is answered over USB: `F0 7D 41 4E 58 kind nn code F7` (kind 1 voice stored in slot nn, code 1 = bank B;
2 pattern; 3 edit buffer; 0x7E too fast; 0x7F refused, code: 1 not AN1x, 2 cut short, 3 checksum, 4 size, 5 address,
6 no slot in B, 7 flash). The site's `voices/` page (`app/site/voices.html`) sends a file and shows the answers.
SysEx over Bluetooth and the jack goes the same way as USB's.

A voice write erases one or two sectors (8–17 ms each, sound held). Sent faster than the flash takes them, the
8 KiB ring overflows: the screen says `SYSEX TOO FAST`. An AN1x itself sends at MIDI speed (0.6 s a voice) and is
fine; from a computer, leave ~50 ms between voices.

## Not done yet / to check on the FM-1

- CPU (Dec 2026): oscillators are naive waves with 2-point polyBLEP (they were 16-tap BLIT-SWS with a leaky
  integrator, whose drift put a 25 Hz rumble under detuned pulses); envelopes at control rate (AEG ramps across the
  32-sample block); noise and ring only when used; a release ends at -70 dB; the reverb runs at half rate; flat EQ
  bands skipped.
- Voices: 10, divided as the AN1x does (overload sheds down to 5). Unison: 2 voices a note in poly, 5 in mono /
  legato, spread by Separate and detuned by Unison Detune; dual / split unison stack (5 a scene) only in mono /
  legato, in poly they are dual / split.
- CPU: the second core renders part of the voices and the effects, one 32-sample block behind (`cpu2 = true`,
  `fm1anx_set_worker`, `fm1anx_set_post`; one core after a failure of it, `cpu2_fallback`). The footer shows the render's load (`2C` = two cores) and, in red, dropouts since the start
  (`X n`). Overload still sheds voices; `cpu_clock = 396` and hot code in RAM (`PLAT_RAM_CODE` / `.c1_text`) are the
  next steps if the load stays high.
- The UTL system pages (MIDI channel, SysEx device number) are not there yet: MIDI is omni, out on channel 1.
- Voice naming in STORE, the step-SEQ editor and Free EG recording from the panel.

## Cleaner top end, the DAC, the Aphex exciter (b40)

- Oscillators: 4-point polyBLEP (integrated cubic B-spline over the samples at d-2..d+1, two samples delay) instead
  of the 2-point one: aliasing on a 1.5 kHz saw below 16 kHz from -43 to -60 dB (test_osc). Its sinc^4 droop is
  lifted back to the old brightness by a 3-tap FIR on the oscillator mix (-0.149, 1.298, -0.149; within 0.5 dB to
  16 kHz).
- DAC + output stage on the final mix, fitted to the AN1x's own output (noise 127 recorded, flat to ~8 kHz, -1.2 dB
  at 12, -2.4 at 15, -4.3 at 18, -7.4 at 20, -10 at 21 kHz): a pole (k 0.8436 at 44.1 kHz) and a biquad low pass
  (21.2 kHz, Q 0.3), within 0.7 dB; a 6 Hz coupling high pass; ~-98 dBFS converter hiss. From 2.5.15 in the
  hardware's order: an 18-bit DAC (rounded to 2^17 steps a side, held at full scale), the two uPC4570 stages
  (pole, biquad), the NJM4556 driver (unity buffer, coupling, hiss).
- Aural Exciter as the Aphex it is licensed from: side chain HPF 12 dB/oct at P1, a harmonics generator (nearly
  linear when quiet, 3rd + 2nd harmonics as the level rises; P2 drive), HPF again, mixed in low under the dry (P3).
