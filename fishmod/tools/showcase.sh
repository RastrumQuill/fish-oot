#!/usr/bin/env bash
# Before/after pictures of Lake Hylia: the unmodified game (vanilla/vbench.c's view mode) and the mod
# (fishmod/scripts/showcase_N.inc.c) from the same fixed cameras, a clear morning, the HUD off, each captured in ares
# and laid side by side. Writes <outdir>/view_N_vanilla.png, view_N_mod.png and view_N.png (the pair).
#
# Usage: fishmod/tools/showcase.sh <outdir> [views...]   (default views: 1 2 3; needs ares, Xvfb, as harness.py)
set -euo pipefail
cd "$(dirname "$0")/../.."
OUT="$(realpath -m "$1")"; shift
VIEWS="${*:-1 2 3}"
mkdir -p "$OUT"
export ARES="${ARES:-/opt/src/ares/build/rundir/bin/ares}" DISP="${DISP:-:190}"
TREE="build/vanilla-bench"
for v in $VIEWS; do
    f="fishmod/scripts/showcase_$v.inc.c"
    eye=$(sed -n 's/^#define SHOWCASE_EYE //p' "$f"); at=$(sed -n 's/^#define SHOWCASE_AT //p' "$f")
    # the vanilla side: the bench tree with the view's defines in front of vbench.c
    vanilla/build.sh >/dev/null 2>&1 || true  # (the tree and its apply; the plain bench ROM is rebuilt and kept)
    python3 - "$TREE/src/code/vbench.c" "$eye" "$at" <<'P'
import sys
p, eye, at = sys.argv[1:]
s = open(p).read()
head = ("#define VBENCH_VIEW 1\n#define VBENCH_VIEW_EYE %s\n#define VBENCH_VIEW_AT %s\n"
        "#define VBENCH_VIEW_LINK { 2150.0f, -1160.0f, 4750.0f }\n#define VBENCH_VIEW_TIME 0x6000\n" % (eye, at))
open(p, "w").write(head + s)
P
    (cd "$TREE" && make VERSION=ntsc-1.2 REGION=US NON_MATCHING=1 COMPARE=0 -j4 rom compress >/dev/null)
    cp "$TREE/build/ntsc-1.2/oot-ntsc-1.2-compressed.z64" "$OUT/v.z64"
    fishmod/build.sh --script "showcase_$v" --hw --texpack --colpack --meshpack --gcc-all >/dev/null
    cp "$(ls -t fishmod/out/fish-oot-debug-showcase_$v-*.z64 | head -1)" "$OUT/m.z64"
    for side in v m; do
        rm -rf "$OUT/cap_$side"
        fishmod/tools/ares_capture.sh "$OUT/$side.z64" "$OUT/cap_$side" 30 30 >/dev/null 2>&1 || true
    done
    name() { [ "$1" = v ] && echo vanilla || echo mod; }
    for side in v m; do cp "$(ls "$OUT/cap_$side"/shot_*.png | tail -1)" "$OUT/view_${v}_$(name $side).png"; done
    python3 - "$OUT" "$v" <<'P'
import sys
from PIL import Image, ImageDraw
out, v = sys.argv[1:]
a = Image.open(f"{out}/view_{v}_vanilla.png").convert("RGB")
b = Image.open(f"{out}/view_{v}_mod.png").convert("RGB")
pad = 8
c = Image.new("RGB", (a.width + b.width + pad, a.height), (20, 20, 20))
c.paste(a, (0, 0)); c.paste(b, (a.width + pad, 0))
d = ImageDraw.Draw(c)
for x, t in ((10, "BEFORE (vanilla)"), (a.width + pad + 10, "AFTER (fish-oot)")):
    d.rectangle((x - 4, a.height - 30, x + 8 * len(t) + 6, a.height - 8), fill=(0, 0, 0))
    d.text((x, a.height - 26), t, fill=(255, 255, 255))
c.save(f"{out}/view_{v}.png")
P
    rm -rf "$OUT/v.z64" "$OUT/m.z64" "$OUT/cap_v" "$OUT/cap_m" fishmod/out/fish-oot-debug-showcase_$v-*.z64
done
echo "done: $OUT"
