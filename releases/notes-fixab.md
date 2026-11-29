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

## Results (console, run 20261129-0246)

| | old (2 runs) | new (2 runs) | difference |
|---|---|---|---|
| frame time | 57.79 / 57.86 ms | 57.38 / 57.28 ms | -0.5 ms |
| update | 25.92 / 25.99 ms | 25.21 / 25.20 ms | -0.75 ms |
| RSP | 38.03 / 38.00 ms | 37.67 / 37.65 ms | -0.36 ms |
| RDP | 47.74 / 47.74 ms | 47.45 / 47.43 ms | -0.30 ms |
| slow frames | 67.8 / 69.0% | 67.2 / 67.7% | -1 point |

Each build's two runs agree (the same frames, the same sets, the same hash). The fixes cost nothing: a little faster.

The replay ran on the console for the first time: 5,000 frames, 214 checks, in step, no repairs.

## The hang

The scene walk stopped twice at the same place: "HungUp on Thread 4 / RCP is HUNG UP!!" as the walk leaves
Ganondorf's room at the end of his introduction (between the heartbeats at frames 25,620 and 25,820; in ares frame
25,700 is his title card, then the fade to the next scene). The ROM read back out of the cart afterwards was still as
sent: not the cart. ares runs through it.

The walk leaves that room mid-introduction, which the game never does: it may be the walk's own doing, as the grotto
crash was. `hw_ganon` is the walk over three scenes (Lake Hylia, Ganondorf's room, Mido's house; 2,722 frames, each
build reaching FISHMOD-DONE in ares), built four ways:

- `fish-oot-hang-shipped.bps`: `--hw --texpack --colpack --meshpack --gcc-all`
- `fish-oot-hang-nostrips.bps`: the same with `--no-strips`
- `fish-oot-hang-notexpack.bps`: the same without `--texpack`
- `fish-oot-hang-vanilla.bps`: `--gcc-all` alone (the game's own microcode, no strips, no packs)

All four hang: the walk's. The last doesn't: the mod's, and which of the first three do says where.

The cart check (`fish-oot-cartcheck.bps`) is no longer in the queue: the read-back answered its question.

### First round (console, run 20261129-1514)

| | texture pack | strips | |
|---|---|---|---|
| hang-shipped | on | on | hung |
| hang-nostrips | on | off | hung (still running at 8 minutes: stopped) |
| hang-notexpack | off | on | done |
| hang-vanilla | off | off | done |

The texture pack's. Not the strips, and not the walk's own doing (the vanilla build makes the same exit).

### Second round: which part of the texture pack

`tools/texpack.py` does four things, each with a switch. The same test, one off in each:

- `fish-oot-hang-noci.bps`: `TEXPACK_CI=0` (no textures made indexed; the display-list pass alone)
- `fish-oot-hang-nogeo.bps`: `TEXPACK_GEO=0` (no repeats or mirrors halved)
- `fish-oot-hang-noreload.bps`: `TEXPACK_RELOAD=0` (a load the same as the one before it is kept)
- `fish-oot-hang-nosync.bps`: `TEXPACK_SYNC=0` (no pipe syncs removed)

The one that doesn't hang is the part at fault. All four reach FISHMOD-DONE in ares.

(Found on the way, and fixed in these builds: the sync removal didn't count a call to another list as drawing, and
took a sync from between a call and a change of modes in four lists, on Death Mountain Trail and in the Graveyard.)
