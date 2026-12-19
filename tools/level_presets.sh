#!/bin/sh
# fm1anx: level the built-in voices to about the same loudness (a held 3-note chord, -20 dB RMS; arps and drums as
# they play), a few passes: tools/make_presets.py -> build/test_presets -> tools/preset_levels.txt. plieuwski
set -e
cd "$(dirname "$0")/.."
for pass in 1 2 3; do
    python3 tools/make_presets.py --syx build/presets.syx > /dev/null
    make -s build/test_presets
    ./build/test_presets build/presets.syx > build/preset_levels.log || true
    python3 - <<'P'
import re
from pathlib import Path
import sys
sys.path.insert(0, "tools")
import make_presets as m
vs = m.bank()
rms = [float(re.search(r"rms\s+(-?[\d.]+)", l).group(1)) for l in Path("build/preset_levels.log").read_text().splitlines() if re.match(r"A\d{3} ", l)]
out = []
for v, r in zip(vs, rms):
    vol = v.s[0][0x3F]
    new = vol * 10 ** ((-20.0 - r) / 40.0)
    out.append(str(max(40, min(127, round(new)))))
Path("tools/preset_levels.txt").write_text(" ".join(out) + "\n")
print("levels:", min(rms), max(rms))
P
done
python3 tools/make_presets.py --syx build/presets.syx
