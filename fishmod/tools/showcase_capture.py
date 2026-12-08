#!/usr/bin/env python3
"""Captures the showcase's views from one ROM (the mod's showcase script, or the vanilla bench's view mode): runs it
in ares with ares saving its raw frames (ARES_AUTOSHOT, fishmod/docs/offline.md), reads the marker in the top-left
corner (red = 8 * view number, blue 248 once the view is frozen) and keeps one frozen frame per view, the marker's
rows cut off. Writes <outdir>/view_NN.png.

Usage: fishmod/tools/showcase_capture.py <rom> <outdir> --views N [--ares PATH] [--display :190] [--timeout S]
"""
import argparse
import os
import shutil
import subprocess
import time

import numpy as np
from PIL import Image

from edge_ab_capture import SETTINGS, read_marker


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("rom")
    ap.add_argument("out")
    ap.add_argument("--views", type=int, required=True)
    ap.add_argument("--ares", default=os.environ.get("ARES", "ares"))
    ap.add_argument("--display", default=":190")
    ap.add_argument("--timeout", type=int, default=3600)
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    frames_dir = os.path.join(args.out, "frames")
    shutil.rmtree(frames_dir, ignore_errors=True)
    os.makedirs(frames_dir)
    env = dict(os.environ, DISPLAY=args.display, ARES_AUTOSHOT=frames_dir, ARES_AUTOSHOT_EVERY="10")
    if subprocess.run(["xdpyinfo"], env=env, capture_output=True).returncode != 0:
        subprocess.Popen(["Xvfb", args.display, "-screen", "0", "1600x1200x24"], stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
        time.sleep(2)
    cmd = [args.ares, "--system", "Nintendo 64", "--no-file-prompt"]
    for s_ in SETTINGS:
        cmd += ["--setting", s_]
    ares = subprocess.Popen(cmd + [args.rom], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    seen = {}  # view -> frozen frames seen so far; the second one is kept (the first may be mid-freeze)
    done = set()
    t0 = time.time()
    try:
        while time.time() - t0 < args.timeout and len(done) < args.views:
            for name in sorted(os.listdir(frames_dir))[:-1]:
                path = os.path.join(frames_dir, name)
                try:
                    img = np.asarray(Image.open(path).convert("RGB"))
                except OSError:
                    continue
                os.remove(path)
                m = read_marker(img)
                if not m or m[1] is None or m[0] > args.views or m[0] in done:
                    continue
                seen[m[0]] = seen.get(m[0], 0) + 1
                if seen[m[0]] >= 2:
                    # the picture without the marker: the lit area's rows below it (the VI's borders cut)
                    lit = np.nonzero(img.astype(int).sum(2) > 0)
                    y0, y1, x0, x1 = lit[0].min(), lit[0].max() + 1, lit[1].min(), lit[1].max() + 1
                    Image.fromarray(img[y0 + 18:y1, x0:x1]).save(os.path.join(args.out, "view_%02d.png" % m[0]))
                    done.add(m[0])
                    print("view", m[0], "captured", flush=True)
            time.sleep(0.5)
    finally:
        ares.kill()
        shutil.rmtree(frames_dir, ignore_errors=True)
    missing = sorted(set(range(1, args.views + 1)) - done)
    if missing:
        print("missing views:", missing)


if __name__ == "__main__":
    main()
