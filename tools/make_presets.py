#!/usr/bin/env python3
"""fm1anx: the built-in voices (bank A 1-128), designed for fm1anx by plieuwski from the parameter meanings in the
AN1x Data List and the engine's own curves (docs/ENGINE.md). No Yamaha voice data.

Each voice starts from fm1anx's init voice (firmware/an1x/an1x_init.c) and lists what it changes; scene 2 is a
morph target (the SCENE knob), the 8 assign knobs (QUICK) are direct controls (matrix depth 0) of the main sound
settings, the mod wheel brings in vibrato. Writes firmware/an1x/an1x_presets.c (sparse: only the bytes that differ).

  python3 tools/make_presets.py            (also: --syx OUT.syx, the 128 voices as AN1x user-voice SysEx)
"""
import random
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# --- the init voice, as firmware/an1x/an1x_init.c builds it -------------------------------------------------------
S_SIZE, C_SIZE, Q_SIZE = 0x74, 0x68, 0x46
VCO1, VCO2 = 0x17, 0x20
WAVE, PITCH, FINE, EDGE, PW, PWMD, PWMS, PMOD = range(8)


def init_scene(two=False):
    s = [0] * S_SIZE
    s[0x01], s[0x02] = 66, 62
    s[0x03], s[0x04], s[0x05] = 64, 64, 3
    s[0x0A], s[0x0B] = 0, 80
    s[0x0D], s[0x0E] = 0, 60
    s[0x10], s[0x11], s[0x13] = 64, 64, 1
    s[0x14] = 64
    for b in (VCO1, VCO2):
        s[b + WAVE], s[b + PITCH], s[b + FINE], s[b + EDGE] = 0, 64, 64, 127
        s[b + PW], s[b + PWMD], s[b + PMOD], s[b + PMOD + 1] = 64, 64, 1, 0
    s[0x29] = 100
    s[0x2E], s[0x30] = 64, 30
    s[0x33], s[0x34] = 110, 25
    s[0x35], s[0x36] = 1, 0
    s[0x37], s[0x38], s[0x39] = 64, 64, 64
    s[0x3B], s[0x3C], s[0x3D] = 64, 127, 30
    s[0x3F], s[0x40], s[0x41] = 100, 80, 64
    s[0x42] = 1
    for k in range(16):
        s[0x44 + 3 * k + 2] = 64
    if two:
        s[0x33] = 70                            # the init voice's scene 2 is darker
    return s


def init_common():
    c = [0] * C_SIZE
    c[0:10] = list(b"Basic Saw ")
    c[0x0B] = 3
    c[0x10], c[0x11] = 0, 120
    c[0x12] = 60
    c[0x16], c[0x19] = 64, 64
    c[0x28], c[0x29], c[0x2A], c[0x2B], c[0x2C], c[0x2D], c[0x2E] = 30, 64, 60, 64, 10, 90, 64
    c[0x43], c[0x45], c[0x47], c[0x4B], c[0x4F] = 30, 8, 8, 64, 60
    c[0x55], c[0x56], c[0x57], c[0x59], c[0x5B] = 3, 7, 50, 100, 100
    c[0x5C], c[0x5E], c[0x5F] = 1, 20, 64
    return c


def init_seq():
    q = [0] * Q_SIZE
    q[0], q[1] = 7, 16
    return q


# --- a voice being designed --------------------------------------------------------------------------------------
MX = {"cutoff": 34, "reso": 35, "fegdepth": 36, "aegrel": 41, "fegdec": 30, "edge1": 15, "lfo1spd": 7, "vardw": 45,
      "pw1": 16, "pw2": 22, "sync": 10, "fm": 12, "detune2": 20, "noise": 28, "ring": 27, "porta": 6, "aegatk": 38,
      "vcfmod": 37, "pmod1": 18, "pmod2": 24, "feedback": 42, "hpf": 33}
KNOB1, MW, AT = 107, 101, 96


class V:
    def __init__(self, name):
        self.c, self.s, self.q = init_common(), [init_scene(), init_scene(True)], init_seq()
        n = (name + " " * 10)[:10]
        self.c[0:10] = list(n.encode("ascii"))
        self.mx = []
        self.knobs = ["cutoff", "reso", "fegdepth", "aegrel", "fegdec", "edge1", "lfo1spd", "vardw"]
        self.vol(110)
        self.reverb(20)

    # scene settings: both scenes, or one (sc = 0 / 1)
    def set(self, off, val, sc=None):
        for i in ((0, 1) if sc is None else (sc,)):
            self.s[i][off] = max(0, min(127, int(round(val))))
        return self

    def set2(self, off, raw, sc=None):          # a 2-byte value (MSB, LSB 7 bits each)
        raw = max(0, min(16383, int(round(raw))))
        for i in ((0, 1) if sc is None else (sc,)):
            self.s[i][off], self.s[i][off + 1] = raw >> 7, raw & 127
        return self

    def osc(self, n, wave=None, pitch=0, fine=0, edge=None, pw=None, pwmd=0, pwms=None, level=None, sc=None):
        b = VCO1 if n == 1 else VCO2
        if wave is not None: self.set(b + WAVE, wave, sc)
        self.set(b + PITCH, 64 + pitch, sc)
        self.set(b + FINE, 64 + fine, sc)
        if edge is not None: self.set(b + EDGE, edge, sc)
        if pw is not None: self.set(b + PW, pw, sc)
        self.set(b + PWMD, 64 + pwmd, sc)
        if pwms is not None: self.set(b + PWMS, pwms, sc)
        if level is not None: self.set(0x29 if n == 1 else 0x2A, level, sc)
        return self

    def filt(self, cutoff, reso=0, typ=None, feg=0, keytrk=0, vel=0, lfo=0, sc=None):
        self.set(0x33, cutoff, sc)
        self.set(0x34, 25 + reso, sc)
        if typ is not None: self.set(0x32, typ, sc)
        self.set2(0x35, 128 + feg, sc)
        self.set(0x38, 64 + keytrk, sc)
        self.set(0x37, 64 + vel, sc)
        self.set(0x39, 64 + lfo, sc)
        return self

    def feg(self, a, d, s, r, sc=None):
        for o, v in zip((0x2D, 0x2E, 0x2F, 0x30), (a, d, s, r)): self.set(o, v, sc)
        return self

    def aeg(self, a, d, s, r, vel=None, sc=None):
        for o, v in zip((0x3A, 0x3B, 0x3C, 0x3D), (a, d, s, r)): self.set(o, v, sc)
        if vel is not None: self.set(0x40, 64 + vel, sc)
        return self

    def vol(self, v, sc=None): return self.set(0x3F, v, sc)

    def mono(self, legato=True, porta=0):
        self.set(0x00, 2 if legato else 1)
        if porta:
            self.c[0x13] = 1
            self.set(0x07, porta)
        return self

    def lfo1(self, speed, wave=0, delay=0):
        self.set2(0x0A, speed); self.set(0x09, wave); self.set(0x0C, delay)
        return self

    def lfo2(self, speed): return self.set2(0x0D, speed)

    def vib(self, depth=6, speed=96, delay=40):  # mod wheel brings in LFO1 vibrato on both VCOs
        self.lfo1(speed, 0, delay)
        self.mx.append((MW, MX["pmod1"], 64 + depth))
        self.mx.append((MW, MX["pmod2"], 64 + depth))
        return self

    def pmod(self, raw_delta, n=None):           # LFO1 pitch mod, always on (2-byte, 128 = 0)
        for b in ((VCO1, VCO2) if n is None else ((VCO1,) if n == 1 else (VCO2,))):
            self.set2(b + PMOD, 128 + raw_delta)
        return self

    def unison(self, detune=10, spread=20):
        self.c[0x0C], self.c[0x0F], self.c[0x0E] = 1, detune, spread
        return self

    def sync(self, pitch, depth=0, src=0, alg=1):
        self.set(0x0F, alg); self.set(0x10, 64 + pitch); self.set(0x11, 64 + depth); self.set(0x12, src)
        return self

    def fm(self, depth, src2=0, alg=0):
        self.set(0x0F, alg); self.set(0x14, 64 + depth); self.set(0x16, src2)
        return self

    def peg(self, depth, decay=0, sw=3):
        self.set(0x04, 64 + depth); self.set(0x03, 64 + decay); self.set(0x05, sw)
        return self

    def reverb(self, ret, time=30, typ=0, damp=7, predelay_ms=15):
        self.c[0x40], self.c[0x41], self.c[0x43], self.c[0x45] = typ, ret, time, damp
        self.c[0x47], self.c[0x4B], self.c[0x4F] = 8, 64, 56
        pd = int(predelay_ms * 10)
        self.c[0x48], self.c[0x49] = pd >> 7, pd & 127
        return self

    def delay(self, ret, note=8, fb=0.35):       # tempo delay: note index (5 = 1/8, 8 = 1/4 dotted ...), feedback
        self.c[0x30], self.c[0x31] = 4, ret
        fbv = 64 + int(fb * 64)
        self.c[0x32], self.c[0x33] = 0, note
        self.c[0x34], self.c[0x35] = fbv >> 7, fbv & 127
        return self

    def chorus(self, wet=50, typ=0, params=(6, 54, 77, 106)):
        self.c[0x1A] = typ
        for i, p in enumerate(params):
            self.c[0x1C + 2 * i], self.c[0x1D + 2 * i] = p >> 7, p & 127
        return self.set(0x42, wet)

    def var(self, typ, wet, params):
        return self.chorus(wet, typ, params)

    def arp(self, typ=0, subdiv=7, tempo=120, hold=0, gate=80):
        self.c[0x50], self.c[0x51], self.c[0x52], self.c[0x56] = 1, 0, typ, subdiv
        self.c[0x10], self.c[0x11], self.c[0x54] = tempo >> 7, tempo & 127, hold
        self.c[0x5A], self.c[0x5B] = gate >> 7, gate & 127
        return self

    def scene_select(self, v):
        self.c[0x0B] = v
        return self

    def done(self):
        for k in range(16):                         # the matrix: the 8 assign knobs, then the extra routings
            for sc in (0, 1):
                self.s[sc][0x44 + 3 * k: 0x44 + 3 * k + 3] = [0, 0, 64]
        rows = [(KNOB1 + i, MX[n], 64) for i, n in enumerate(self.knobs)] + self.mx
        for k, (src, prm, depth) in enumerate(rows[:16]):
            for sc in (0, 1):
                self.s[sc][0x44 + 3 * k: 0x44 + 3 * k + 3] = [src, prm, depth]
        return self


# --- the 128 ------------------------------------------------------------------------------------------------------
def bank():
    R = random.Random(1997)
    out = []

    # 1-16 basses
    def bass(name, w1=0, w2=0, sub=-12, cut=62, res=10, fegd=26, dec=60, mono=True, porta=0, edge=127, s2cut=None,
             fm=0, sync=None, drive=False):
        v = V(name).osc(1, w1, edge=edge).osc(2, w2, pitch=sub, level=70).filt(cut, res, 0, fegd, keytrk=16)
        v.feg(0, dec, 10, 40).aeg(0, 80, 110, 18, vel=10).vol(118).reverb(4)
        if mono: v.mono(True, porta)
        if fm: v.fm(fm, 0, 0)
        if sync is not None: v.sync(sync[0], sync[1], 2)
        if drive: v.var(12, 50, (60, 80, 0, 0))
        v.filt(s2cut if s2cut else cut + 22, res + 12, 0, fegd + 8, keytrk=16, sc=1)
        return v
    out += [bass("Sub Floor", 1, 0, -12, 50, 0, 18, 50, edge=40),
            bass("Acid Line", 0, 0, 0, 52, 70, 40, 52, porta=30),
            bass("Fat Saw Bs", 0, 0, -12, 66, 12, 24, 66),
            bass("Pulse Bass", 1, 1, -12, 60, 20, 30, 56),
            bass("Rubber Bs", 3, 0, -12, 58, 30, 34, 48, porta=20),
            bass("Deep Mono", 0, 1, -24, 54, 6, 20, 70),
            bass("Growler", 2, 0, -12, 60, 40, 30, 60, drive=True),
            bass("FM Thump", 0, 0, -12, 64, 8, 22, 50, fm=18),
            bass("Sync Bass", 0, 0, -12, 62, 14, 26, 54, sync=(14, 20)),
            bass("Round Bass", 1, 1, -12, 56, 0, 14, 60, edge=60),
            bass("Squelch", 0, 1, -12, 48, 80, 46, 46),
            bass("Wobble Bs", 0, 0, -12, 62, 30, 10, 80),
            bass("Reese", 0, 0, 0, 72, 8, 10, 90),
            bass("Funk Pluck", 1, 0, -12, 58, 26, 38, 40, mono=False),
            bass("Drive Bass", 0, 1, -12, 70, 16, 24, 62, drive=True),
            bass("Moog-ish", 0, 0, -12, 60, 36, 28, 58, porta=24)]
    out[11].filt(60, 30, 0, 6, keytrk=16, lfo=20).lfo2(130)
    out[12].osc(2, 0, pitch=-12, fine=8, level=100).unison(6, 10)

    # 17-32 leads
    def lead(name, w1=0, w2=0, p2=0, f2=6, cut=94, res=20, fegd=14, porta=20, edge=127, extra=None):
        v = V(name).osc(1, w1, edge=edge).osc(2, w2, pitch=p2, fine=f2, level=90).filt(cut, res, 0, fegd, keytrk=24)
        v.feg(0, 70, 70, 40).aeg(0, 80, 120, 40, vel=8).mono(True, porta).vib(6, 100, 50).delay(28, 5, 0.3).reverb(24)
        v.filt(min(127, cut + 16), res + 14, 0, fegd + 10, keytrk=24, sc=1)
        if extra: extra(v)
        return v
    out += [lead("Saw Lead", 0, 0, 0, 7),
            lead("Square Ld", 1, 1, 12, 4),
            lead("Sync Lead", 0, 0, 0, 0, extra=lambda v: v.sync(18, 24, 2)),
            lead("Solo Mini", 0, 1, -12, 3, 88, 34, 22),
            lead("Whistler", 1, 1, 12, 0, 104, 10, 0, edge=10),
            lead("Screamer", 0, 0, 7, 10, 98, 50, 20, extra=lambda v: v.var(11, 60, (70, 90, 0, 0))),
            lead("PWM Lead", 1, 1, 0, 8, 92, 16, 12, extra=lambda v: v.osc(1, 1, pwmd=30, pwms=3).osc(2, 1, 0, 8, pwmd=-26, pwms=3, level=90)),
            lead("FM Lead", 0, 0, 0, 0, 100, 12, 8, extra=lambda v: v.fm(28)),
            lead("Fifth Lead", 0, 0, 7, 0, 92, 20, 16),
            lead("Hollow Ld", 3, 1, 12, 5, 86, 24, 18, edge=80),
            lead("Bright Ld", 2, 0, 0, 9, 110, 18, 10),
            lead("Ring Lead", 0, 0, 5, 0, 96, 14, 12, extra=lambda v: v.set(0x2B, 70).osc(1, 0, level=60)),
            lead("Glide Ld", 0, 1, -12, 4, 90, 26, 16, porta=60),
            lead("Soft Lead", 1, 1, 12, 3, 80, 6, 8, edge=30),
            lead("Feedback L", 0, 0, 0, 6, 96, 30, 14, extra=lambda v: v.set(0x3E, 70)),
            lead("Unison Ld", 0, 0, 0, 5, 96, 16, 12, extra=lambda v: v.unison(14, 24))]

    # 33-48 pads
    def pad(name, w1=0, w2=0, p2=0, f2=8, cut=86, res=8, atk=80, rel=96, lfo=0, chor=50, extra=None):
        v = V(name).osc(1, w1).osc(2, w2, pitch=p2, fine=f2, level=95).filt(cut, res, 0, 8, keytrk=12, lfo=lfo)
        v.feg(atk, 90, 90, rel).aeg(atk, 90, 120, rel, vel=4).chorus(chor).reverb(52, 48, 1).lfo2(40).vib(4, 80, 60)
        v.filt(min(127, cut + 18), res + 8, 0, 18, keytrk=12, lfo=lfo + 4, sc=1).aeg(max(0, atk - 30), 90, 120, rel + 8, sc=1)
        if extra: extra(v)
        return v
    out += [pad("Warm Pad", 0, 0, 0, 8),
            pad("Glass Pad", 1, 1, 12, 5, 96, 12, 70, extra=lambda v: v.osc(1, 1, pwmd=24, pwms=4).osc(2, 1, 12, 5, pwmd=-24, pwms=4, level=95)),
            pad("Strings 97", 0, 0, 0, 10, 92, 4, 70, 90, extra=lambda v: v.unison(8, 26)),
            pad("Slow Sweep", 0, 0, 0, 7, 70, 30, 96, 100, extra=lambda v: v.filt(66, 30, 0, 30, keytrk=12).feg(110, 110, 40, 100)),
            pad("Choir Pad", 3, 3, 12, 6, 84, 6, 84, extra=lambda v: v.filt(84, 30, 3, 8, keytrk=12)),
            pad("Dark Pad", 0, 1, -12, 6, 66, 10, 90),
            pad("Shimmer", 2, 2, 19, 4, 104, 4, 86, 110),
            pad("Wide Pad", 0, 0, 0, 12, 88, 6, 80, extra=lambda v: v.unison(16, 32)),
            pad("PWM Pad", 1, 1, 0, 7, 88, 8, 80, extra=lambda v: v.osc(1, 1, pwmd=34, pwms=3).osc(2, 1, 0, 7, pwmd=34, pwms=4, level=95)),
            pad("Space Pad", 0, 0, 7, 5, 90, 20, 96, 116, lfo=8),
            pad("Velvet", 3, 0, 0, 6, 80, 2, 84),
            pad("Breath Pad", 1, 0, 0, 5, 86, 10, 90, extra=lambda v: v.set(0x2C, 40)),
            pad("Bell Pad", 0, 0, 0, 0, 96, 4, 70, extra=lambda v: v.fm(20).set(0x29, 90)),
            pad("Sync Pad", 0, 0, 0, 0, 90, 10, 84, extra=lambda v: v.sync(10, 14, 3)),
            pad("Ether", 2, 1, 12, 9, 94, 16, 100, 120, lfo=10),
            pad("Analog Str", 0, 0, 12, 9, 96, 2, 64, 86, extra=lambda v: v.osc(2, 0, 0, 9, level=95).unison(6, 20))]

    # 49-64 keys and polys
    def poly(name, w1=0, w2=0, p2=0, f2=6, cut=84, res=10, fegd=22, dec=70, sus=30, rel=50, extra=None):
        v = V(name).osc(1, w1).osc(2, w2, pitch=p2, fine=f2, level=85).filt(cut, res, 0, fegd, keytrk=20, vel=14)
        v.feg(0, dec, sus, rel).aeg(0, dec + 10, 90, rel, vel=20).chorus(30).reverb(30)
        v.filt(min(127, cut + 14), res + 10, 0, fegd + 10, keytrk=20, vel=14, sc=1)
        if extra: extra(v)
        return v
    out += [poly("Poly Brass", 0, 0, 0, 6, 78, 8, 30, 66, 60, 44, extra=lambda v: v.peg(4, 10, 3).feg(30, 70, 60, 44)),
            poly("Prophetic", 0, 1, 0, 5, 82, 14, 26),
            poly("Juno Keys", 1, 1, 0, 0, 88, 6, 20, extra=lambda v: v.osc(1, 1, pwmd=20, pwms=3).chorus(70)),
            poly("E.Piano 97", 0, 0, 12, 0, 96, 0, 10, 86, 20, 56, extra=lambda v: v.fm(16).set(0x2A, 60)),
            poly("Clav Poly", 1, 1, 0, 3, 92, 30, 30, 50, 0, 30, extra=lambda v: v.osc(1, 1, pw=20).osc(2, 1, 0, 3, pw=30, level=85)),
            poly("Organ 1x", 1, 1, 12, 0, 108, 0, 0, 40, 127, 30, extra=lambda v: v.aeg(0, 40, 127, 26).var(6, 80, (30, 60, 0, 0))),
            poly("Stab Poly", 0, 0, 7, 0, 80, 20, 34, 56, 0, 36),
            poly("Hoover", 0, 0, 0, 14, 90, 12, 20, extra=lambda v: v.unison(20, 30).peg(-10, 20, 3)),
            poly("Bright Ply", 2, 2, 12, 6, 100, 8, 18),
            poly("Soft Keys", 1, 0, 12, 3, 74, 0, 16, 80, 20, 60, extra=lambda v: v.osc(1, 1, edge=30)),
            poly("Harpsi", 1, 1, 12, 0, 100, 18, 24, 50, 0, 40, extra=lambda v: v.osc(1, 1, pw=24)),
            poly("Synth Comp", 0, 1, 0, 4, 76, 26, 30, 60, 30, 40),
            poly("OB Poly", 0, 0, 0, 9, 84, 10, 26, 72, 50, 50, extra=lambda v: v.unison(8, 20)),
            poly("Mallet", 0, 0, 24, 0, 98, 0, 10, 60, 0, 60, extra=lambda v: v.fm(30).aeg(0, 66, 0, 60)),
            poly("Chord Poly", 0, 0, 7, 0, 82, 16, 24, 60, 20, 50),
            poly("Vintage Ky", 3, 1, 0, 5, 86, 6, 20, 70, 40, 54)]

    # 65-80 brass and strings
    def brass(name, w=0, cut=76, fegd=36, atk=24, extra=None):
        v = V(name).osc(1, w).osc(2, w, 0, 8, level=90).filt(cut, 10, 0, fegd, keytrk=16, vel=20).peg(6, 8, 3)
        v.feg(atk, 70, 70, 40).aeg(10, 80, 118, 40, vel=16).chorus(30).reverb(34)
        v.filt(min(127, cut + 16), 20, 0, fegd + 8, keytrk=16, vel=20, sc=1)
        if extra: extra(v)
        return v
    out += [brass("SynthBrass"), brass("Fat Brass", 0, 72, 40, 30, lambda v: v.unison(10, 20)),
            brass("Horn Sect", 3, 74, 34), brass("Bright Brs", 2, 84, 30, 16),
            brass("Soft Horns", 0, 66, 26, 50), brass("Brass Swell", 0, 64, 40, 70, lambda v: v.aeg(70, 90, 120, 60)),
            brass("Trumpets", 1, 82, 30, 14, lambda v: v.vib(6, 104, 50)), brass("Stab Brass", 0, 80, 44, 4, lambda v: v.aeg(0, 66, 40, 30)),
            brass("Strings A", 0, 90, 8, 60, lambda v: v.aeg(64, 90, 120, 86).unison(10, 28).filt(90, 2, 0, 8, keytrk=16)),
            brass("Strings B", 0, 96, 6, 70, lambda v: v.aeg(74, 90, 120, 96).unison(14, 32).chorus(60)),
            brass("Pizz Str", 0, 90, 20, 0, lambda v: v.aeg(0, 60, 0, 50).filt(86, 4, 0, 20, keytrk=16)),
            brass("Solina-ish", 1, 98, 4, 60, lambda v: v.aeg(60, 90, 120, 90).var(3, 80, (40, 60, 80, 0))),
            brass("Cello Ens", 0, 78, 12, 50, lambda v: v.osc(2, 0, -12, 6, level=90).aeg(50, 90, 120, 80)),
            brass("Tutti", 0, 86, 24, 30, lambda v: v.osc(2, 0, 12, 6, level=80).unison(8, 24)),
            brass("Fanfare 1x", 1, 88, 30, 10, lambda v: v.osc(2, 1, 7, 0, level=80)),
            brass("Low Brass", 0, 66, 36, 30, lambda v: v.osc(2, 0, -12, 4, level=90))]

    # 81-96 plucks and sequences
    def pluck(name, w1=0, w2=0, p2=12, cut=70, res=24, fegd=40, dec=44, arp=None, extra=None):
        v = V(name).osc(1, w1).osc(2, w2, pitch=p2, fine=4, level=70).filt(cut, res, 0, fegd, keytrk=24, vel=20)
        v.feg(0, dec, 0, dec).aeg(0, dec + 14, 0, dec, vel=24).delay(34, 5, 0.4).reverb(24)
        v.filt(min(127, cut + 14), res + 16, 0, fegd + 8, keytrk=24, vel=20, sc=1)
        if arp is not None: v.arp(arp, 7, 124, 1)
        if extra: extra(v)
        return v
    out += [pluck("Pluck 97", 0, 0), pluck("Pling", 1, 1, 24, 80, 10, 30, 40), pluck("Arp Up 16", 0, 1, 12, 70, 30, 40, 40, 1),
            pluck("Arp Random", 1, 0, 7, 76, 26, 36, 44, 13), pluck("Trance Gt", 0, 0, 0, 66, 40, 44, 50, 15,
                                                                         lambda v: v.unison(10, 24)),
            pluck("Seq Bass", 0, 1, -12, 58, 40, 40, 40, 0, lambda v: v.mono(False)), pluck("Bounce", 1, 1, 12, 72, 30, 36, 36, 6),
            pluck("Techno Seq", 0, 0, 0, 62, 56, 46, 38, 16), pluck("Harp Pluck", 1, 1, 12, 90, 4, 20, 70),
            pluck("Kalimba", 0, 0, 24, 92, 0, 10, 40, None, lambda v: v.fm(34)), pluck("Echo Pluck", 0, 0, 12, 74, 20, 36, 40, None,
                                                                                       lambda v: v.delay(60, 6, 0.55)),
            pluck("Zap Pluck", 0, 0, 0, 80, 30, 50, 36, None, lambda v: v.peg(30, 4, 3)),
            pluck("Arp Down 8", 0, 1, 12, 74, 22, 34, 50, 3, lambda v: v.arp(4, 4, 118, 1)),
            pluck("House Arp", 1, 0, 0, 70, 30, 36, 40, 19), pluck("Glassy Seq", 2, 2, 19, 86, 16, 30, 46, 7),
            pluck("Syncopate", 0, 0, 7, 68, 34, 40, 40, 20)]

    # 97-112 sync, FM and ring
    def sfx(name, extra, cut=100, base=None):
        v = V(name).filt(cut, 10, 0, 10, keytrk=20).feg(0, 80, 60, 40).aeg(0, 90, 110, 40).reverb(30)
        extra(v)
        return v
    out += [sfx("Sync Sweep", lambda v: v.sync(4, 34, 2).feg(0, 96, 20, 50).set(0x10, 64 + 30, 1)),
            sfx("Hard Sync", lambda v: v.sync(19, 0, 0).set(0x10, 64 + 31, 1)),
            sfx("FM Bell", lambda v: v.fm(30).osc(2, 0, 19).aeg(0, 100, 0, 90).chorus(30)),
            sfx("FM Growl", lambda v: v.fm(40).filt(80, 30, 0, 30).mono()),
            sfx("Ring Bell", lambda v: v.set(0x2B, 100).set(0x29, 30).osc(2, 0, 17, 0, level=20).aeg(0, 96, 0, 80)),
            sfx("Ring Mod", lambda v: v.set(0x2B, 90).osc(2, 1, 7, 0).lfo1(60)),
            sfx("Metal Hit", lambda v: v.fm(44).osc(2, 0, 23).aeg(0, 70, 0, 60).filt(110, 20, 3)),
            sfx("Sync Brass", lambda v: v.sync(12, 20, 2).peg(4, 10).feg(30, 70, 70, 40)),
            sfx("FM Bass", lambda v: v.fm(26).osc(1, 0, -12).osc(2, 0, -12).mono().filt(80, 10, 0, 20)),
            sfx("Tine", lambda v: v.fm(22).osc(2, 0, 12).aeg(0, 86, 0, 70).set(0x29, 80)),
            sfx("Sync Lead2", lambda v: v.sync(24, 20, 3).mono(True, 20).vib(6)),
            sfx("Gong", lambda v: v.set(0x2B, 80).osc(2, 0, 6, 30).aeg(0, 116, 0, 110).reverb(60, 60, 2)),
            sfx("Clang", lambda v: v.fm(50).osc(2, 0, 30).aeg(0, 60, 0, 50)),
            sfx("Wired", lambda v: v.sync(30, 30, 3).set(0x2B, 50).lfo1(120)),
            sfx("Digital 97", lambda v: v.fm(36).osc(1, 1, pw=20).osc(2, 1, 7)),
            sfx("Ringed Pad", lambda v: v.set(0x2B, 60).osc(2, 0, 7, 9).aeg(80, 90, 120, 100).chorus(50).reverb(50, 50))]

    # 113-128 atmospheres, noise and drums
    out += [sfx("Wind", lambda v: v.osc(1, level=0).set(0x2C, 120).filt(70, 60, 3, 0, lfo=30).lfo2(30).aeg(100, 100, 120, 100).reverb(60, 60)),
            sfx("Ocean", lambda v: v.osc(1, level=0).set(0x2C, 110).filt(60, 20, 0, 0, lfo=40).lfo2(10).aeg(110, 100, 120, 110).reverb(70, 66, 2)),
            sfx("Laser", lambda v: v.peg(-60, 10).aeg(0, 70, 0, 50).sync(20, 30, 1)),
            sfx("Zap", lambda v: v.peg(50, 6).aeg(0, 60, 0, 40).filt(110, 40)),
            sfx("Kick 1x", lambda v: v.osc(1, 0, -24, edge=0).peg(40, 4, 1).aeg(0, 66, 0, 50).set(0x2A, 0).filt(70, 0)),
            sfx("Snare 1x", lambda v: v.set(0x2C, 120).osc(1, 0, -12, edge=10, level=60).aeg(0, 56, 0, 44).filt(110, 10, 0, 0).set(0x2A, 0)),
            sfx("Hat 1x", lambda v: v.osc(1, level=0).set(0x2C, 127).aeg(0, 34, 0, 30).filt(120, 20, 4).set(0x2A, 0)),
            sfx("Tom 1x", lambda v: v.osc(1, 0, -12, edge=0).peg(20, 6, 1).aeg(0, 70, 0, 56).set(0x2A, 0)),
            sfx("Noise Swp", lambda v: v.osc(1, level=0).set(0x2C, 120).filt(40, 70, 0, 60).feg(100, 100, 0, 90).aeg(60, 100, 120, 80)),
            sfx("Drone", lambda v: v.osc(2, 0, -12, 7).filt(70, 30, 0, 0, lfo=20).lfo2(16).aeg(90, 90, 127, 110).reverb(60, 60)),
            sfx("Sci-Fi", lambda v: v.fm(40, 3).lfo1(140, 17).aeg(20, 90, 110, 80)),
            sfx("Alarm", lambda v: v.pmod(20, 1).lfo1(150, 10).osc(1, 1).mono()),
            sfx("Rain", lambda v: v.osc(1, level=0).set(0x2C, 100).filt(100, 50, 3, 0, lfo=20).lfo2(200).aeg(80, 100, 120, 90).reverb(70, 60)),
            sfx("Haunted", lambda v: v.osc(1, 3).osc(2, 3, 5, 12).lfo1(30).pmod(6).aeg(100, 100, 120, 110).reverb(80, 66, 2)),
            sfx("Morph Me", lambda v: v.osc(1, 0).osc(2, 1, 12, sc=1).filt(60, 40, 0, 20, sc=0).filt(110, 10, 0, 0, sc=1)
                .sync(0, 0, 0).set(0x0F, 1, 1).set(0x10, 64 + 24, 1)),
            sfx("fm1anx", lambda v: v.osc(2, 0, 7, 6).unison(12, 24).filt(80, 30, 0, 30).feg(40, 90, 50, 60).chorus(40).delay(30, 6, 0.4))]
    assert len(out) == 128, len(out)
    trim = ROOT / "tools/preset_levels.txt"     # the voices' volumes, levelled by tools/level_presets.sh
    if trim.exists():
        vols = [int(x) for x in trim.read_text().split()]
        for v, vol in zip(out, vols):
            v.vol(vol)
    for v in out:
        v.done()
    return out


def sparse(v):
    """(area, offset, value) for every byte that differs from the init voice: area 0 common, 1/2 scene 1/2, 3 seq"""
    base = (init_common(), init_scene(), init_scene(True), init_seq())
    now = (v.c, v.s[0], v.s[1], v.q)
    return [(a, i, now[a][i]) for a in range(4) for i in range(len(base[a])) if now[a][i] != base[a][i]]


def write_c(voices, path):
    lines = ["/* fm1anx: the built-in voices, bank A 1-128 (tools/make_presets.py writes this file: edit that).",
             " * Designed for fm1anx by plieuwski; no Yamaha voice data. Each voice is fm1anx's init voice plus the",
             " * bytes listed: area 0 common, 1 scene 1, 2 scene 2, 3 step SEQ. */",
             '#include "an1x_presets.h"', '#include "an1x_init.h"', "",
             "typedef struct { uint8_t area, off, val; } d_t;"]
    offs, data = [], []
    for v in voices:
        offs.append(len(data))
        data += sparse(v)
    offs.append(len(data))
    lines.append(f"static const d_t k_d[{len(data)}] = {{")
    for k in range(0, len(data), 10):
        lines.append("    " + " ".join(f"{{{a},{o},{x}}}," for a, o, x in data[k:k + 10]))
    lines.append("};")
    lines.append(f"static const uint16_t k_at[{len(offs)}] = {{")
    for k in range(0, len(offs), 16):
        lines.append("    " + " ".join(f"{o}," for o in offs[k:k + 16]))
    lines.append("};")
    lines += ["", "int an1x_preset(int n, an1x_voice_t *v)",
              "{",
              "    if (n < 0 || n >= AN1X_PRESETS) return 0;",
              "    an1x_voice_init(v);",
              "    for (int i = k_at[n]; i < k_at[n + 1]; i++) {",
              "        const d_t *d = &k_d[i];",
              "        uint8_t *b = d->area == 0 ? v->common : d->area == 3 ? v->seq : v->scene[d->area - 1];",
              "        b[d->off] = d->val;",
              "    }",
              "    return 1;",
              "}", ""]
    Path(path).write_text("\n".join(lines))
    return len(data)


def write_syx(voices, path):
    out = bytearray()
    for n, v in enumerate(voices):
        data = bytes(v.c) + bytes(0x600) + bytes(v.s[0]) + bytes(v.s[1]) + bytes(v.q)
        cnt = len(data)
        body = bytes([cnt >> 7, cnt & 127, 0x11, n, 0]) + data
        cs = (-sum(body)) & 127
        out += bytes([0xF0, 0x43, 0x00, 0x5C]) + body + bytes([cs, 0xF7])
    Path(path).write_bytes(out)


def write_mid(voices, path, gap_ticks=120):
    """a Standard MIDI File (format 0) with the 128 user-voice SysEx, as AN1x voice disks have them: plays into an
    AN1x or FM1ANX from any sequencer, 120 ticks (~125 ms at 120 BPM, 480 ppq) apart"""
    def vlq(n):
        b = [n & 127]
        while n > 127:
            n >>= 7
            b.insert(0, (n & 127) | 128)
        return bytes(b)
    syx = Path(path).with_suffix(".tmp.syx")
    write_syx(voices, syx)
    msgs = [m + b"\xf7" for m in syx.read_bytes().split(b"\xf7") if m]
    syx.unlink()
    trk = bytearray(b"\x00\xff\x03" + vlq(17) + b"FM1ANX voices A  ")
    for k, m in enumerate(msgs):
        trk += vlq(gap_ticks if k else 0) + b"\xf0" + vlq(len(m) - 1) + m[1:]
    trk += b"\x00\xff\x2f\x00"
    hdr = b"MThd" + (6).to_bytes(4, "big") + (0).to_bytes(2, "big") + (1).to_bytes(2, "big") + (480).to_bytes(2, "big")
    Path(path).write_bytes(hdr + b"MTrk" + len(trk).to_bytes(4, "big") + bytes(trk))


if __name__ == "__main__":
    vs = bank()
    n = write_c(vs, ROOT / "firmware/an1x/an1x_presets.c")
    print(f"128 voices, {n} bytes of changes -> firmware/an1x/an1x_presets.c")
    if "--syx" in sys.argv:
        write_syx(vs, sys.argv[sys.argv.index("--syx") + 1])
    if "--mid" in sys.argv:
        write_mid(vs, sys.argv[sys.argv.index("--mid") + 1])
    for i, v in enumerate(vs):
        print(f"A{i + 1:03d} {bytes(v.c[:10]).decode()}", end="  " if (i + 1) % 6 else "\n")
    print()
