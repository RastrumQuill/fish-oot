#!/usr/bin/env bash
# Before/after pictures of Lake Hylia: the unmodified game (vanilla/vbench.c's view mode) and the mod
# (fishmod/scripts/showcase.inc.c) from the same fixed cameras (fishmod/scripts/showcase_stops.h), a clear morning
# held still, the HUD off; each view captured from ares's raw frames (fishmod/tools/showcase_capture.py) and the two
# laid side by side. Writes <outdir>/vanilla/view_NN.png, <outdir>/mod/view_NN.png and <outdir>/pair_NN.png.
#
# Usage: fishmod/tools/showcase.sh <outdir>   (needs ares with the ARES_AUTOSHOT patch, Xvfb)
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$(pwd)"
OUT="$(realpath -m "$1")"
mkdir -p "$OUT"
export ARES="${ARES:-/opt/src/ares/build/rundir/bin/ares}"
TREE="$ROOT/build/vanilla-bench"
STOPS=fishmod/scripts/showcase_stops.h
N=$(grep -c '^SHOWCASE_STOP(' "$STOPS")

# the vanilla side: the bench tree (vanilla/build.sh sets it up and applies the bench), the view mode switched on
vanilla/build.sh >/dev/null
cp "$STOPS" "$TREE/src/code/vbench_showcase_stops.h"
python3 - "$TREE/src/code/vbench.c" <<'P'
import sys
p = sys.argv[1]
s = open(p).read()
z = p.replace("vbench.c", "z_play.c")
t = open(z).read()
old = "        Interface_Draw(this);"
assert t.count(old) == 1
open(z, "w").write(t.replace(old, "        { extern s32 gVBenchNoInterface; if (!gVBenchNoInterface) Interface_Draw(this); }"))
open(p, "w").write("#define VBENCH_VIEW 1\n#define VBENCH_VIEW_LINK { -3300.0f, -800.0f, 4600.0f }\n"
                   "#define VBENCH_VIEW_TIME 0x6000\n" + s)
P
(cd "$TREE" && make VERSION=ntsc-1.2 REGION=US NON_MATCHING=1 COMPARE=0 -j4 rom compress >/dev/null)
cp "$TREE/build/ntsc-1.2/oot-ntsc-1.2-compressed.z64" "$OUT/vanilla.z64"
vanilla/build.sh >/dev/null  # (the plain bench back as it was)

# the mod's side
fishmod/build.sh --script showcase --hw --texpack --colpack --meshpack --gcc-all >/dev/null
mv "$(ls -t fishmod/out/fish-oot-debug-showcase-*.z64 | head -1)" "$OUT/mod.z64"

python3 fishmod/tools/showcase_capture.py "$OUT/vanilla.z64" "$OUT/vanilla" --views "$N" &
python3 fishmod/tools/showcase_capture.py "$OUT/mod.z64" "$OUT/mod" --views "$N" --display :191
wait
rm -f "$OUT/vanilla.z64" "$OUT/mod.z64"

python3 - "$OUT" "$STOPS" <<'P'
import os, re, sys
from PIL import Image, ImageDraw
out, stops = sys.argv[1:]
titles = re.findall(r'^SHOWCASE_STOP\(.*"(.*)"\)', open(stops).read(), re.M)
for i, title in enumerate(titles, 1):
    a, b = (os.path.join(out, side, "view_%02d.png" % i) for side in ("vanilla", "mod"))
    if not (os.path.exists(a) and os.path.exists(b)):
        continue
    a, b = (Image.open(p).convert("RGB") for p in (a, b))
    s = 3  # (the N64's picture, scaled up with sharp pixels)
    a = a.resize((a.width * s, a.height * s), Image.NEAREST)
    b = b.resize((b.width * s, b.height * s), Image.NEAREST)
    pad, bar = 12, 34
    c = Image.new("RGB", (a.width + b.width + pad, a.height + bar), (16, 16, 20))
    c.paste(a, (0, bar)); c.paste(b, (a.width + pad, bar))
    d = ImageDraw.Draw(c)
    d.text((10, 10), "BEFORE: the original game   -   " + title, fill=(230, 230, 230))
    d.text((a.width + pad + 10, 10), "AFTER: fish-oot", fill=(230, 230, 230))
    c.save(os.path.join(out, "pair_%02d.png" % i))
P
echo "done: $OUT"
