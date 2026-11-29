# The review fixes on the console (27 November)

Three things only the console can answer, queued in `fishmod/pc/queue.txt`.

**1. `fish-oot-fixab-new.bps` against `fish-oot-fixab-old.bps`** (old, new, old, new): the frame-log bench
(`pcprof_frames`, the short route at Lake Hylia; `fishmod/build.sh --script pcprof_frames --hw --texpack --colpack
--meshpack --gcc-all`). "Old" is the code of the 27 November mod-strips test (commit e521a59), rebuilt so the ROM is 33 MB like the others. "New" has everything since:

- the strip pass keeps the game's draw order wherever a surface blends (0.6% more triangle command bytes over the
  whole game, none at the lake);
- the remeshed lake bed's vertices carry their own normals (the bed's shading table is about 11.5 KB bigger; no work
  per frame);
- the D-pad's buttons on the C buttons' own code, the fishing fixes, the weather's guard.

What decides it: the frame time, the RDP time and the slow-frame share should be the same within the run-to-run
spread of the two "old" legs. A difference beyond that is a regression to find.

**2. `fish-oot-hwscenes.bps`** (`--script hw_scenes`): every scene in the entrance table by its first entrance, 150
frames each, Link running, rolling and swinging, opening cutscenes played out; each frame's record over USB and
`FISHMOD-DONE` at the end. In ares the walk no longer crashes (the grotto crash was the walk's own: no return point
for the grotto's exit). What it answers: that no scene crashes or hangs on the console with the strips, the texture
pack and the collision pack all on, and what each scene costs there. If it stops, the last scene in the log is the
one to look at.

**3. `releases/hwsuite/hw-replay-g14o2.bps`**: the recorded opening replayed from power-on (`fishmod/docs/hw-suite.md`).
It has never run on the console (its first upload failed on the image's size, since fixed; then it fell out of the
queue). It's an older build: the question is whether a recording replays on the console at all. It overwrites the
cart's save memory with the recording's empty one.

Not for the console: the leap, the lure, the bait and the D-pad were checked in ares by scripts (`fight_leap`,
`fight_lure`, `bait_keep`, `dpad`); how they feel is for a hand on the controller.

## 29 November: the first try, and the ROMs' size

The first run of this queue: `fixab-old-1` and `fixab-new-1` finished; then an upload timed out, `fixab-old-2` (the
same file as `fixab-old-1`) showed Link crumpled and `sc64deployer debug` dropped out 90 seconds in, and the next
upload timed out again. The ROM in the cart had been read back the same as sent before that run started: the cart or
its link, not the build. The runner now writes `cart.log` after any run that doesn't finish (the cart's own report,
and the ROM read back out of it again: still as sent, or not).

All three ROMs were rebuilt at 33 MB (the build padded to the next 8 MB; they were 32 KB over 32 MB, so 40 MB).
"New" and the scene walk also have the sky fix (a sky texture is never shown while it's being read).

## The cart check (29 November)

**`fish-oot-cartcheck.bps`** (`--script hw_cartcheck`): after the first try's crumpled Link, and an RCP hang in the scene
walk ("HungUp on Thread 4 / RCP is HUNG UP!!", right after a cutscene) that the same ROM doesn't give in ares. Both,
and the upload timeouts, are what a console misreading the cart would give; or the hang is a real fault of the build
on hardware. This tells the two apart: the game reads the ROM's first 32 MB off the cart bus 30 times (the PI's DMA, as
it reads its own files), and each pass's sum goes on screen and over USB:

    FISHMOD-CART pass 7 sum 4911B5B7 same

- Every pass "same", sum `4911B5B7` (what `fishmod/tools/cartsum.py` gives for this ROM, and what ares gives): the
  console reads the cart right. The hang is then the build's, and the scene it stopped in (the run's debug.log) is
  where to look.
- Any pass "DIFFERS", or a sum that isn't `4911B5B7`: the cart, its seating or its contacts. Nothing run since the
  trouble began says anything about the build.
