#!/usr/bin/env python3
"""an1x_extract.py - inspect your own Yamaha AN1x v1.04 firmware dump.

The dump is stored 16-bit byte-swapped (the CPU is a big-endian Hitachi
H8/300H). This tool un-swaps it and lists what is inside. It never writes
Yamaha data into this repo: point it at your own .BIN and keep the output local.

usage:
  an1x_extract.py FW.BIN swap  OUT.bin      # write un-swapped image (load in Ghidra: H8/300H, BE, base 0)
  an1x_extract.py FW.BIN voices             # list the 128 factory + extra/init voice names
  an1x_extract.py FW.BIN voice N            # hexdump voice block N (1-128, or i1..i8 for Init voices)
  an1x_extract.py FW.BIN strings [LO HI]    # printable strings with offsets (default UI region)
  an1x_extract.py FW.BIN syx OUT.syx        # factory voices as AN1x user-voice SysEx (local test file)
  an1x_extract.py FW.BIN initsyx OUT.syx    # the 8 Init voices as user voices 1-8 (local test file)
  an1x_extract.py FW.BIN patsyx OUT.syx     # the 128 factory user step-SEQ patterns (local test file)
  an1x_extract.py FW.BIN extrasyx OUT.syx   # the 13 demo voices as user voices 1-13 (local test file)
  an1x_extract.py FW.BIN demos OUTDIR       # the 11 demo songs as event lists (tick status data..., local)
"""
import re
import sys

VOICE_SIZE = 0x496          # 1174 bytes per voice block (name included)
FACTORY_NAME0 = 0x6CDA0     # name of factory voice 001 "Relaxx"
EXTRA_NAME0 = 0x93BA0       # 13 extra/demo voices, then 8 Init voices
INIT_NAME0 = 0x9773E        # "InitNormal"
USER_PAT0 = 0x9185A         # 128 factory user step-SEQ patterns, 0x46 bytes each
DEMO_SONG0 = 0x9B7D5        # the 11 demo songs (names at 0x9B772)
UI_LO, UI_HI = 0xC2000, 0xC7000


def load(path):
    raw = open(path, 'rb').read()
    out = bytearray(len(raw))
    out[0::2] = raw[1::2]
    out[1::2] = raw[0::2]
    if b'Hitachi' not in out[:0x1000]:
        sys.exit('does not look like an AN1x dump (no Hitachi banner after byteswap)')
    return bytes(out)


def name(d, off):
    return d[off:off + 10].decode('ascii', 'replace').rstrip()


def bulk(ah, am, al, data, dev=0):
    """Yamaha bulk: F0 43 0n 5C BH BL AH AM AL data CS F7"""
    n = len(data)
    body = bytes([n >> 7, n & 0x7F, ah, am, al]) + bytes(c & 0x7F for c in data)
    cs = (-sum(body)) & 0x7F
    return bytes([0xF0, 0x43, dev & 0x0F, 0x5C]) + body + bytes([cs, 0xF7])


def hexdump(d, start, length):
    for o in range(start, start + length, 16):
        chunk = d[o:min(o + 16, start + length)]
        asc = ''.join(chr(c) if 32 <= c < 127 else '.' for c in chunk)
        print(f'{o:06x}  {chunk.hex(" "):<47}  {asc}')


def main(a):
    if len(a) < 2:
        sys.exit(__doc__)
    d = load(a[0])
    cmd = a[1]
    if cmd == 'swap':
        open(a[2], 'wb').write(d)
        print('wrote', a[2])
    elif cmd == 'voices':
        for i in range(128):
            print(f'{i + 1:03d}  {name(d, FACTORY_NAME0 + i * VOICE_SIZE)}')
        for i in range(21):
            tag = f'x{i + 1:02d}' if i < 13 else f'i{i - 12}'
            print(f'{tag:>3}  {name(d, EXTRA_NAME0 + i * VOICE_SIZE)}')
    elif cmd == 'voice':
        n = a[2]
        off = INIT_NAME0 + (int(n[1:]) - 1) * VOICE_SIZE if n.startswith('i') \
            else FACTORY_NAME0 + (int(n) - 1) * VOICE_SIZE
        print(f'# {name(d, off)}  @0x{off:x}  (name appears to open the block)')
        hexdump(d, off, VOICE_SIZE)
    elif cmd in ('syx', 'initsyx', 'extrasyx'):
        # Local test file: factory voices (syx) or the 8 Init voices (initsyx, as user voices 1-8) as
        # AN1x user-voice bulk messages (11 nn 00), same format as a real AN1x backup (0x796 bytes).
        # Keep it local, never commit it.
        out = bytearray()
        base0, count = {'syx': (FACTORY_NAME0, 128), 'initsyx': (INIT_NAME0, 8), 'extrasyx': (EXTRA_NAME0, 13)}[cmd]
        for i in range(count):
            b = base0 + i * VOICE_SIZE
            blk = d[b:b + VOICE_SIZE]
            common, free_eg = blk[0:0x68], blk[0x68:0x368]
            s1, s2, seq = blk[0x368:0x3DC], blk[0x3DC:0x450], blk[0x450:0x496]
            eg = b''.join(bytes([c >> 7, c & 0x7F]) for c in free_eg)   # 2 bytes/step
            data = bytes(common + eg + s1 + s2 + seq)                    # = real AN1x order
            out += bulk(0x11, i, 0x00, data)
        open(a[2], 'wb').write(out)
        print(f'wrote {a[2]} ({count} voices, {len(out)} bytes)')
    elif cmd == 'demos':
        # The demo songs (after the song-name table): F1 00 starts a song, F2 ends it; F3 n waits n ticks,
        # F4 lo hi waits lo + 128*hi (7-bit); FF 00 comes before a SysEx; the rest is MIDI with status bytes. A program
        # change picks one of the 13 demo voices. Ticks: 240 per quarter note at the voice's tempo.
        import os
        names = ["Slapper", "KINGofAN", "Vintages", "Hardcore", "Kangaroo", "MegaDron", "Splinklr", "Rocket",
                 "Wonder", "WithCS1x", "TempoChk"]
        size = {0x80: 3, 0x90: 3, 0xA0: 3, 0xB0: 3, 0xC0: 2, 0xD0: 2, 0xE0: 3}
        i = DEMO_SONG0
        os.makedirs(a[2], exist_ok=True)
        for nm in names:
            while d[i] == 0xFF:
                i += 1
            assert d[i] == 0xF1, hex(i)
            i += 2
            t, lines = 0, []
            while d[i] != 0xF2:
                b = d[i]
                if b == 0xF3: t += d[i + 1]; i += 2
                elif b == 0xF4: t += d[i + 1] | d[i + 2] << 7; i += 3   # 7-bit: lo never reaches 128
                elif b == 0xFF and d[i + 1] == 0 and d[i + 2] == 0xF0:
                    j = d.index(0xF7, i); lines.append(f"{t} " + d[i + 2:j + 1].hex(' ')); i = j + 1
                elif b & 0x80 and (b & 0xF0) in size:
                    n = size[b & 0xF0]; lines.append(f"{t} " + d[i:i + n].hex(' ')); i += n
                else:
                    i += 1
            i += 1
            open(os.path.join(a[2], nm + ".txt"), "w").write("\n".join(lines) + "\n")
            print(f"{nm}: {len(lines)} events, {t} ticks")
    elif cmd == 'patsyx':
        # Local test file: the 128 factory user step-SEQ patterns as AN1x bulk messages (01 nn 00, 0x46 bytes).
        out = bytearray()
        for i in range(128):
            out += bulk(0x01, i, 0x00, bytes(d[USER_PAT0 + i * 0x46:USER_PAT0 + (i + 1) * 0x46]))
        open(a[2], 'wb').write(out)
        print(f'wrote {a[2]} (128 user patterns, {len(out)} bytes)')
    elif cmd == 'strings':
        lo = int(a[2], 16) if len(a) > 2 else UI_LO
        hi = int(a[3], 16) if len(a) > 3 else UI_HI
        for m in re.finditer(rb'[\x20-\x7e]{4,}', d[lo:hi]):
            print(f'{lo + m.start():06x}  {m.group().decode()}')
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main(sys.argv[1:])
