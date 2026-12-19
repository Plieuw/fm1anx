# FM1ANX

FM1ANX turns the M-VAVE FM-1 into a two-scene virtual analog synth after the Yamaha AN1x (1997). It has two VCOs
with sync, FM and ring modulation, VCA feedback, the AN1x filter types, a Free EG, a control matrix, an arpeggiator
and step sequencer, and XG-era effects. The SCENE knob morphs every parameter between scene 1 and scene 2. It loads
AN1x voices and step-SEQ patterns over SysEx.

![FM1ANX on the FM-1's screen: voice A001 Basic Saw, the QUICK knobs and the scene morph bar](manual/img/screen-home.png "FM1ANX on the FM-1's screen")

This is version {{VERSION}}. You install it at your own risk, and the installer can put M-VAVE's own firmware back.

- [Try it in the browser](emu/). Play it right here, with sound. It runs the same code as the FM-1.
- [Install](install/) it from Chrome or Edge, with the FM-1 connected by USB. The installer can also load an AN1x
  voice file of yours (.syx, or .mid with AN1x SysEx as on AN1x voice disks) into bank A right after the install.
- 128 voices built in (bank A: basses, leads, pads, keys, brass and strings, plucks and arps, sync/FM/ring, FX and
  drums), each with a scene 2 to morph to and the 8 assign knobs set up. Also as AN1x SysEx:
  [.syx](voices/fm1anx-voices.syx), [.mid](voices/fm1anx-voices.mid).
- [Load AN1x voices](voices/): send an AN1x voice set (.syx or .mid) to FM1ANX any time; it shows each voice as
  it is stored.
- The [Manual](manual/) explains the screen, the controls, storing voices and SysEx.
- [Download {{PKG}}](firmware/{{PKG}}) for the command-line installer of fm1-base: `python3 tools/fm1_install.py {{PKG}}`.
- The [Source](https://github.com/Plieuw/fm1anx) is GPL-3.0. It's built on fm1-base and felucca-bsp (MPL-2.0),
  which come from Felucca by Leo Kuroshita, Hügelton Instruments.

No Yamaha firmware, code or voice data is included. AN1x is a trademark of Yamaha Corporation, M-VAVE and FM-1 are
trademarks of their owners. FM1ANX is not affiliated with either.

by plieuwski
