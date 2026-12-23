# HOME and pattern input in 2.5.4

The eight encoders and MIDI CC41–48 share the performance path. Assigned routes do not rewrite stored scenes. Local edits in empty positions retain SAVE support and follow the edit target. External CCs are temporary. The active scene's first valid matrix destination supplies the label. The common matrix comes next, then the other sounding scene in dual, split or an intermediate morph. Additional routes still respond. Direct controls pick up the stored value, including two-byte parameters. Relative controls start at their untouched source value. Loading a new patch clears knob movement.

Only empty positions use the FM1 defaults.

| CC | Empty slot | Uni-Bass scene 1 | Ice Pad scene 1 |
|---|---|---|---|
|41|Cutoff|FEG attack|VCO1 pitch|
|42|Resonance|FEG decay|VCO2 fine|
|43|FEG depth|FEG sustain|VCO2 level|
|44|FEG decay|FEG release|Noise|
|45|Algorithm|Cutoff|Cutoff|
|46|Sync pitch|Resonance|Resonance|
|47|Sync depth|FEG depth|Variation parameter|
|48|FM depth|Variation dry/wet|Delay return|

A host check against 128 v1.04 ROM voices at both endpoints exercised 2048 slots. 1361 selected scene assignments, 308 common, 151 other sounding scene, 228 defaults. No mismatches in destination, starting range or CC pickup. The ROM and recordings are excluded.

## MIDI

See Yamaha AN1x Data List [controllers](https://www.manualslib.com/manual/341018/Yamaha-An1x.html?page=12), [system](https://www.manualslib.com/manual/341018/Yamaha-An1x.html?page=14) and [effects](https://www.manualslib.com/manual/341018/Yamaha-An1x.html?page=6). Yamaha assignments are configurable. FM1 uses the default assign bank and keeps wheel/morph on CC1. CC7 and CC11 scale output across blocks. CC71–74 offset resonance, release, attack and cutoff around 64. CC75 keeps the existing decay mapping. CC90 switches pattern playback. CC91, 93 and 94 drive reverb, variation balance and delay. Mode 2 CC3 and CC8 are approximated as a normalized scene position and six layer ranges. CC28 has no dedicated PEG sustain in this engine. Other unused numbers remain available as matrix sources. The common variation parameter controls modulation rate or drive for the corresponding factory knob routes, using the existing FM1 rate table. Full hardware MIDI mode switching and every variation algorithm are outside this build.

## Pattern override

Local and omni keyboard events control the running pattern without adding a direct voice, including the second layer. Arp uses the held chord. SEQ transposes around note 60, or 48 in Shift & Norm. In selector modes the lower zone still selects a pattern. A second key or a latched chord change preserves the current step clock. A separately addressed MIDI layer outside the pattern keeps its independent part. Turning the pattern off restores direct playing.

Run make test for synthetic pickup, CC routing, transposition, gate release, dual layers and transport regressions.
