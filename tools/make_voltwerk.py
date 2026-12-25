#!/usr/bin/env python3
"""fm1anx: Voltwerk 128, the optional USB bank (app/site/Voltwerk128.syx). Designed for fm1anx by plieuwski; no
Yamaha voice data.

Starts from the first Voltwerk set (tools/voltwerk_base.syx: names, oscillators, filters, envelopes) and works each
voice out further, by its theme (eight blocks of 16) and its role (bass, lead, pad, percussion, sequence):
  - 45 voices play the step sequencer (a held key transposes the pattern), with patterns per theme, a CC lane
    (cutoff, FM depth, sync pitch or edge) and their own tempo; six keep the arpeggiator;
  - FM: algorithm, depth (both signs), depth modulation (PEG, FEG, LFOs), modulator and ratio; scene 2 differs, so
    the SCENE knob sweeps the FM;
  - sync: pitch, depth and its source, scene 2 an octave or so higher;
  - effects: all 14 variation types the menus offer, the delay types and reverb types spread by role;
  - category and level: each voice to the same loudness (build/bank_levels, three passes).

  python3 tools/make_voltwerk.py            writes app/site/Voltwerk128.syx and the built-in bank A
                                            (firmware/an1x/an1x_presets.c, through build/gen_presets)
  python3 tools/make_voltwerk.py --list     prints what each voice became
"""
import random
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / "tools/voltwerk_base.syx"
OUT = ROOT / "app/site/Voltwerk128.syx"
C_SIZE, S_SIZE, Q_SIZE, FE = 0x68, 0x74, 0x46, 0x600
VCO1, VCO2 = 0x17, 0x20

# --- reading and writing the bank --------------------------------------------------------------------------------
def load(path):
    msgs = [m for m in Path(path).read_bytes().split(b"\xf7") if m]
    vs = []
    for m in msgs:
        d = bytearray(m[9:-1])
        vs.append({"c": d[:C_SIZE], "fe": d[C_SIZE:C_SIZE + FE], "s": [d[C_SIZE + FE:C_SIZE + FE + S_SIZE],
                   d[C_SIZE + FE + S_SIZE:C_SIZE + FE + 2 * S_SIZE]], "q": d[C_SIZE + FE + 2 * S_SIZE:]})
    return vs


def save(vs, path):
    out = bytearray()
    for n, v in enumerate(vs):
        data = bytes(v["c"]) + bytes(v["fe"]) + bytes(v["s"][0]) + bytes(v["s"][1]) + bytes(v["q"])
        body = bytes([len(data) >> 7, len(data) & 127, 0x11, n, 0]) + data
        out += bytes([0xF0, 0x43, 0x00, 0x5C]) + body + bytes([(-sum(body)) & 127, 0xF7])
    Path(path).write_bytes(out)


def name(v): return bytes(v["c"][:10]).decode("latin1").strip()


def cl(x, lo=0, hi=127): return max(lo, min(hi, int(round(x))))


def sset(v, off, val, sc=None):
    for i in ((0, 1) if sc is None else (sc,)): v["s"][i][off] = cl(val)


def w14(c, off, x): x = cl(x, 0, 16383); c[off], c[off + 1] = x >> 7, x & 127


# --- themes and roles --------------------------------------------------------------------------------------------
# 0 rave, 1 cellar techno, 2 Rotterdam, 3 industrial, 4 psy insects, 5 sunrise trance, 6 computer, 7 Autobahn
TEMPO = [128, 132, 172, 138, 145, 138, 125, 118]
SEQ = {"Tarmac Bs", "BleepBox", "RaveGate", "VeloStab", "LazerTag",
       "Dry Acid", "Substation", "Piston", "Lockstep", "BoltBass", "DubSteam",
       "Rdam 92", "Stuiter", "Basement", "Hakkuh", "Flyer 94",
       "Presswerk", "Hydraulik", "Staalwals", "RotorFM", "BadValve",
       "Chitin", "AntFarm", "LiquidQ", "PixelGnat", "Mantis", "OrbitClik",
       "Spiral303", "AcidTide", "TempleKey", "SunSerum", "GlassWave",
       "Zigzag", "ModemKey", "AcidByte", "BreakBit", "MechFunk", "BootDisk",
       "Schaltuhr", "Tastwerk", "Zugfunk", "Linie 8", "Rechner", "Impuls", "Kabelton"}
ACID = {"Dry Acid", "Spiral303", "AcidTide", "AcidByte", "LiquidQ", "Hakkuh"}
KEYS = [("perc", ("Kick", "Tom", "Snr", "Hat", "Klap", "Hit", "Roll", "Snap", "Disc", "Slagboom", "Rivet")),
        ("bass", ("Bs", "Bass", "Sub", "Basement", "Kelder", "Substation", "Bolt", "Cellar", "Piston", "Rdam")),
        ("pad", ("Pad", "Hall", "Fog", "Mist", "Air", "Choir", "Rise", "Sun", "Glow", "Lotus", "Wind", "Dawn",
                 "Halo", "licht", "Flur", "Rain", "Hangar", "Vent", "Heimweg", "Nachtbus", "Saffron", "Amber")),
        ("lead", ("Lead", "Horn", "Whistle", "Hoorn", "Reed", "Kite", "Line", "Sirene", "Siren", "Ansage", "Tin"))]
CAT = {"bass": 5, "lead": 11, "pad": 12, "perc": 16, "seq": 13, "keys": 1}


def role(nm):
    if nm in SEQ: return "seq"
    for r, keys in KEYS:
        if any(k in nm for k in keys): return r
    return "keys"


# --- step patterns: (notes in semitones from the held key or None = rest, accents, slides) per theme --------------
X = None
PAT = {
    "acid": [[0, 0, 12, 0, 3, 0, 15, 0, 0, 10, 0, 12, 7, 0, 3, 5], [0, 12, 0, 0, 7, 0, 12, 10, 0, 0, 5, 3, 0, 12, 0, 7],
             [0, X, 0, 12, X, 0, 15, 12, 0, X, 3, 0, 10, X, 12, 0]],
    0: [[0, X, 0, 7, X, 0, 12, X, 0, X, 0, 10, X, 7, 12, X], [0, 0, X, 12, 0, X, 7, 0, X, 0, 12, X, 3, 0, X, 5]],
    1: [[X, X, 0, X, X, X, 0, 12, X, X, 0, X, X, 7, 0, X], [X, 0, X, 0, X, 0, X, 0, X, 0, X, 3, X, 0, X, 5],
        [0, X, X, 0, X, X, 0, X, X, 0, X, X, 3, X, 0, X]],
    2: [[0, 0, 0, 0, 12, 0, 0, 0, 0, 0, 7, 0, 0, 12, 0, 0], [0, X, 0, 0, 12, X, 0, 0, 3, X, 3, 0, 15, X, 0, 7]],
    3: [[0, X, 6, 0, X, 0, 6, X, 0, 1, X, 0, 6, X, 12, X], [0, 0, X, 0, 13, X, 0, 0, X, 6, 0, X, 0, 7, X, 1]],
    4: [[X, 0, 0, 0, X, 0, 0, 0, X, 0, 0, 0, X, 0, 3, 0], [X, 0, 12, 0, X, 0, 12, 7, X, 0, 12, 0, X, 10, 12, 0],
        [X, 0, 0, 7, X, 0, 0, 5, X, 0, 0, 3, X, 0, 12, 0]],
    5: [[0, 12, 7, 12, 3, 12, 7, 12, 0, 12, 7, 12, 5, 12, 7, 12], [0, 7, 12, 15, 12, 7, 0, 7, 5, 8, 12, 17, 12, 8, 5, 8],
        [12, 0, 7, 0, 15, 0, 7, 0, 14, 0, 7, 0, 12, 0, 10, 0]],
    6: [[0, 12, 24, 12, 0, 12, 24, 12, 3, 15, 27, 15, 7, 19, 31, 19], [0, 4, 7, 12, 7, 4, 0, 4, 5, 9, 12, 17, 12, 9, 5, 9]],
    7: [[0, X, 0, 12, X, 0, 10, X, 0, X, 0, 12, X, 7, 10, X], [0, 0, 7, 7, 10, 10, 7, X, 5, 5, 7, 7, 3, 3, 0, X],
        [0, X, X, 0, 12, X, 0, X, 7, X, X, 7, 10, X, 12, X]],
}
SEQ_BASE = {0: 7, 1: 7, 2: 7, 3: 7, 4: 7, 5: 7, 6: 9, 7: 7}       # 7 = 1/16, 9 = 1/32
SEQ_CC = {"cut": 74, "fm": 35, "sync": 22, "edge": 76, "reso": 71}


def make_seq(v, nm, th, r, pal):
    c, q = v["c"], v["q"]
    acid = nm in ACID
    pats = PAT["acid"] if acid else PAT[th]
    pat = pats[r.randrange(len(pats))]
    if r.random() < 0.3:                                    # some start elsewhere in the bar
        k = r.choice((2, 4, 6)); pat = pat[k:] + pat[:k]
    q[0], q[1] = SEQ_BASE[th], 16 if th != 6 else r.choice((8, 16))
    q[2] = r.choice((0, 0, 0, 2)) if th in (6, 7) else 0
    lane = "cut" if acid else pal
    q[3] = SEQ_CC[lane]
    base_cut = v["s"][0][0x33]
    for i in range(16):
        n = pat[i % len(pat)]
        q[6 + i] = 60 + (n if n is not None else 0)
        acc = (i % 4 == 0) or r.random() < 0.25
        q[22 + i] = 0 if n is None else (cl(112 + r.randrange(16)) if acc else cl(70 + r.randrange(25)))
        slide = acid and n is not None and r.random() < 0.28
        q[38 + i] = 96 if slide else (r.choice((40, 48, 56)) if th in (1, 2, 3) else r.choice((48, 56, 60)))
        ph = i / 16.0
        if lane == "cut":
            q[54 + i] = cl(base_cut - 18 + 36 * (0.5 + 0.5 * __import__("math").sin(6.283 * ph * r.choice((1, 2)))) + (14 if acc else 0))
        elif lane == "fm":
            q[54 + i] = cl(64 + (v["s"][0][0x14] - 64) * (0.4 + 0.9 * ((i * 5) % 16) / 15.0))
        elif lane == "sync":
            q[54 + i] = cl(64 + 6 + 30 * (((i * 3) % 8) / 7.0))
        elif lane == "edge":
            q[54 + i] = cl(30 + 90 * ((i % 8) / 7.0))
        else:
            q[54 + i] = cl(40 + 50 * (1 if acc else 0.3))
    q[4] = q[5] = 0
    c[0x50], c[0x51], c[0x52] = 1, 1, 0
    c[0x53], c[0x54] = 0, 0
    c[0x56] = q[0]
    c[0x57] = r.choice((50, 50, 54, 58)) if th in (1, 4, 7) else 50   # swing
    w14(c, 0x5A, 100)
    t = TEMPO[th] + r.choice((-4, -2, 0, 0, 2, 4))
    c[0x10], c[0x11] = t >> 7, t & 127
    if acid:                                                # 303: mono legato, a short glide, more resonance
        sset(v, 0x00, 2); sset(v, 0x06, 0); sset(v, 0x07, 22)
        sset(v, 0x34, max(v["s"][0][0x34], 80))
        sset(v, 0x32, 0)
    elif th in (1, 2, 3, 4) and r.random() < 0.6:
        sset(v, 0x00, 1)                                    # mono basslines and stabs
    # a sequence wants a short note: shorten long releases
    for sc in (0, 1):
        s = v["s"][sc]
        s[0x3D] = min(s[0x3D], 40); s[0x3C] = min(s[0x3C], 110)
        s[0x30] = min(s[0x30], 50)


# --- FM, sync ----------------------------------------------------------------------------------------------------
def set_fm(v, rl, r):
    mag = {"bass": (10, 30), "lead": (16, 42), "perc": (24, 56), "pad": (6, 22), "seq": (12, 40), "keys": (14, 36)}[rl]
    d = r.randint(*mag) * (1 if r.random() < 0.75 else -1)
    src = r.choice((0, 2, 2, 1, 3, 4)) if rl != "pad" else r.choice((0, 3, 4))
    mod = r.choice((0, 0, 0, 1, 2))
    sset(v, 0x14, 64 + d, 0)
    d2 = d * r.choice((0.3, 0.5, 1.6, 2.0, -1.0))
    sset(v, 0x14, 64 + max(-60, min(60, d2)), 1)
    sset(v, 0x15, src); sset(v, 0x16, mod)
    if mod == 0 and r.random() < 0.6:                       # a ratio from VCO2's coarse pitch, kept quiet in the mix
        sset(v, VCO2 + 1, 64 + r.choice((7, 12, 19, 24, -12, 5, 17)))
        for sc in (0, 1): v["s"][sc][0x2A] = min(v["s"][sc][0x2A], 36)
    if v["s"][0][0x0F] not in (1, 2, 3): sset(v, 0x0F, 0)
    return d


def set_sync(v, rl, r):
    p = r.randint(6, 34) if rl != "pad" else r.randint(4, 16)
    sset(v, 0x0F, r.choice((1, 2, 3)))
    sset(v, 0x10, 64 + p, 0); sset(v, 0x10, 64 + min(60, p + r.choice((7, 12, 12, 19))), 1)
    src = r.choice((1, 2, 2, 3, 4))
    sset(v, 0x12, src)
    sset(v, 0x11, 64 + r.choice((-1, 1)) * r.randint(8, 34) if src else 64)
    return p


# --- effects -----------------------------------------------------------------------------------------------------
VAR_DEF = [[6, 54, 0, 77, 0, 0], [8, 70, 0, 50, 0, 0], [14, 60, 10, 158, 0, 0], [12, 60, 100, 0, 0, 0],
           [20, 60, 50, 148, 0, 0], [20, 127, 0, 0, 0, 0], [40, 64, 0, 60, 0, 0], [36, 0, 64, 64, 128, 0],
           [44, 50, 64, 0, 0, 0], [2, 4, 24, 3, 100, 0], [30, 80, 40, 30, 0, 0],
           [60, 40, 64, 50, 64, 64], [40, 40, 64, 50, 64, 64], [50, 0, 60, 46, 0, 0]]
VAR_BY_ROLE = {"bass": (11, 12, 13, 9, 10, 4, 12, 13), "lead": (2, 4, 11, 12, 5, 8, 7, 1), "pad": (0, 1, 3, 4, 2, 6, 7, 3),
               "perc": (9, 11, 8, 13, 12, 2), "seq": (10, 4, 5, 2, 11, 13, 12, 9, 8), "keys": (6, 0, 1, 4, 8, 3, 5, 12)}
WET = {0: 60, 1: 60, 2: 55, 3: 60, 4: 60, 5: 90, 6: 100, 7: 45, 8: 70, 9: 127, 10: 110, 11: 120, 12: 120, 13: 120}


def set_var(v, rl, r, used):
    choices = list(VAR_BY_ROLE[rl])
    choices.sort(key=lambda t: used.get(t, 0) + r.random() * 2)   # spread the types over the bank
    t = choices[0]
    used[t] = used.get(t, 0) + 1
    p = list(VAR_DEF[t])
    if t in (0, 1, 2, 3, 4, 5, 6, 10): p[0] = cl(p[0] * r.uniform(0.5, 2.2)); p[1] = cl(p[1] * r.uniform(0.7, 1.4))
    if t == 2: p[3] = r.choice((60, 158, 190, 40))                           # flanger feedback (99 = 0)
    if t == 4: p[3] = r.choice((128, 160, 190, 96))
    if t == 5: p[3] = r.randrange(6)
    if t == 7: p[0] = r.choice((12, 17, 19, 31, 36)); p[2], p[3] = 64 - r.randint(4, 12), 64 + r.randint(4, 12)
    if t == 9: p[2], p[3], p[4] = r.randint(14, 30), r.randint(2, 5), 100
    if t == 10: p[2] = r.randint(20, 90); p[3] = r.randint(30, 90)
    if t in (11, 12): p[0] = r.randint(15, 70); p[2], p[4] = 64 + r.randint(-4, 6), 64 + r.randint(-6, 4)
    if t == 13: p[0], p[1], p[2] = r.randint(20, 80), r.randrange(4), r.randint(44, 60)
    c = v["c"]
    c[0x1A] = t
    for i, x in enumerate(p): w14(c, 0x1C + 2 * i, x)
    wet = cl(WET[t] * r.uniform(0.8, 1.05))
    sset(v, 0x42, wet)
    return t


DLY_BY_ROLE = {"bass": (2, 5, 0), "lead": (4, 3, 1, 8), "pad": (1, 3, 6, 0), "perc": (7, 5, 6, 8), "seq": (4, 4, 2, 3),
               "keys": (0, 1, 4, 2)}
DLY_DEF = [[2499, 3749, 4999, 90, 131, 0, 54], [2499, 3749, 4999, 4999, 131, 0, 54], [4250, 84, 4500, 84, 8, 0, 0],
           [1100, 88, 2000, 88, 8, 0, 0], [5, 84, 8, 0, 0, 0, 0], [0, 19, 5, 10, 64, 0, 8], [1, 19, 5, 10, 64, 0, 8],
           [0, 19, 5, 10, 64, 0, 8], [0, 19, 5, 10, 64, 0, 8]]
REV_BY_ROLE = {"bass": (3, 11, 4), "lead": (7, 0, 5), "pad": (1, 2, 10, 9, 8), "perc": (3, 4, 11, 6), "seq": (4, 7, 3, 9),
               "keys": (0, 5, 7, 8)}
RET = {"bass": (0, 14, 6, 14), "lead": (18, 40, 14, 30), "pad": (24, 50, 30, 60), "perc": (6, 24, 4, 20),
       "seq": (16, 40, 8, 24), "keys": (12, 30, 16, 36)}


def set_dly_rev(v, rl, r, th):
    c = v["c"]
    t = r.choice(DLY_BY_ROLE[rl])
    p = list(DLY_DEF[t])
    tempo = TEMPO[th]
    if t == 4: p[0] = r.choice((5, 5, 7, 8, 4, 3)); p[1] = r.randint(70, 96)
    elif t in (0, 1):
        q = 600000 / tempo                                  # a quarter in 0.1 ms
        p[0], p[1], p[2] = cl(q * 0.5, 0, 6599), cl(q * 0.75, 0, 6599), cl(q, 0, 6599)
        p[4] = 99 + r.randint(10, 40)
    elif t in (2, 3): p[0], p[2] = r.randint(1200, 4000), r.randint(1600, 5000); p[1] = p[3] = 64 + r.randint(10, 30)
    else: p[1], p[3] = r.randint(8, 40), r.randint(0, 40); p[4] = 64 + r.randint(0, 30)
    c[0x30] = t
    for i, x in enumerate(p): w14(c, 0x32 + 2 * i, x)
    lo, hi, rlo, rhi = RET[rl]
    c[0x31] = r.randint(lo, hi)
    c[0x40] = r.choice(REV_BY_ROLE[rl])
    c[0x41] = r.randint(rlo, rhi)
    c[0x43] = r.randint(20, 60) if rl in ("pad", "lead") else r.randint(8, 30)
    c[0x2F] = r.choice((0, 1))


# --- the design pass ---------------------------------------------------------------------------------------------
FM_P = [0.55, 0.6, 0.5, 0.7, 0.65, 0.45, 0.8, 0.6]
SYNC_P = [0.3, 0.3, 0.35, 0.5, 0.45, 0.35, 0.3, 0.4]


def design(vs):
    used, log = {}, []
    for i, v in enumerate(vs):
        nm, th = name(v), i // 16
        r = random.Random("voltwerk:" + nm)
        rl = role(nm)
        v["c"][0x0A] = CAT[rl]
        notes = []
        fm = v["s"][0][0x14] != 64 or r.random() < FM_P[th]
        if rl == "pad" and r.random() < 0.5: fm = False
        if fm: notes.append(f"FM {set_fm(v, rl, r):+d}")
        else: sset(v, 0x14, 64)
        if r.random() < SYNC_P[th] or v["s"][0][0x0F] in (1, 2, 3):
            notes.append(f"sync +{set_sync(v, rl, r)}")
        pal = "fm" if fm and r.random() < 0.6 else ("sync" if v["s"][0][0x0F] in (1, 2, 3) else r.choice(("cut", "edge", "reso", "cut")))
        if rl == "seq":
            make_seq(v, nm, th, r, pal); notes.append("SEQ")
        elif v["c"][0x50] & 1:
            notes.append("ARP")
        notes.append(f"var {set_var(v, rl, r, used)}")
        set_dly_rev(v, rl, r, th)
        notes.append(f"dly {v['c'][0x30]} rev {v['c'][0x40]}")
        log.append(f"{i + 1:3d} {nm:10s} {rl:4s} " + ", ".join(notes))
    return log


def measure(vs):
    tmp = ROOT / "build/voltwerk_level.syx"
    save(vs, tmp)
    out = subprocess.run([str(ROOT / "build/bank_levels"), str(tmp)], capture_output=True, text=True, check=True).stdout
    return [(float(l.split()[1]), float(l.split()[2])) for l in out.splitlines()]


def loud(v, m):                                             # the held rms, or the peak for a short sound
    return max(m[0], m[1] - 17.0)


def level(vs, target=-31.0, passes=7):
    """VCA Volume is about 0.375 dB a step (measured): each voice to the target, both scenes alike"""
    subprocess.run(["make", "-s", "build/bank_levels"], cwd=ROOT, check=True)
    for _ in range(passes):
        for v, m in zip(vs, measure(vs)):
            step = (target - loud(v, m)) / 0.375
            for sc in (0, 1):
                s = v["s"][sc]
                want = s[0x3F] + step
                if want > 127:                              # VCA at the top: more into the mixer (VCO1/2, ring, noise)
                    g = min(10 ** ((want - 127) * 0.375 / 20.0), 2.5)
                    for o in (0x29, 0x2A, 0x2B, 0x2C):
                        if s[o]: s[o] = cl(s[o] * g, 1, 127)
                s[0x3F] = cl(want, 20, 127)
            if s[0x3F] == 127 and step > 0 and v["c"][0x1A] in (11, 12, 13):   # a saturating insert: its Out Level
                c = v["c"]; o = 0x1C + 2 * (5 if c[0x1A] != 13 else 3)
                w14(c, o, min(100, ((c[o] << 7) | c[o + 1]) + step * 2))
    return [loud(v, m) for v, m in zip(vs, measure(vs))]


if __name__ == "__main__":
    vs = load(BASE)
    log = design(vs)
    res = level(vs)
    save(vs, OUT)
    rms = sorted(res)
    short = [f"{name(v)} {x:.1f}" for v, x in zip(vs, res) if abs(x + 31.0) > 2.0]
    if short: print("off target:", ", ".join(short))
    print(f"{OUT.relative_to(ROOT)}: 128 voices, level {rms[0]:.1f} .. {rms[-1]:.1f} dB (median {rms[64]:.1f})")
    subprocess.run(["make", "-s", "build/gen_presets"], cwd=ROOT, check=True)
    c = subprocess.run([str(ROOT / "build/gen_presets"), str(OUT)], capture_output=True, text=True, check=True).stdout
    (ROOT / "firmware/an1x/an1x_presets.c").write_text(c)
    if "--list" in sys.argv: print("\n".join(log))
