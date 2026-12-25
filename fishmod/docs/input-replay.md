# Recording a playthrough and playing it back

A playthrough of the real game, from power-on, recorded once and played back by any later build. It's the profilers'
path through the whole game (every system, cutscenes and all), and the input for a profile-guided build.

Code: `src/code/fishmod_debug_inputrec.inc.c`. PC side: `fishmod/tools/inputrec.py`. Report: `fishmod/tools/sysprof.py`.

## Recording (you play)

1. Build the recording ROM (the game as shipped, plus the recorder, the PC-sampling profiler and the frame log):

   ```bash
   fishmod/build.sh --script inputrec --hw --colpack --meshpack --gcc-all
   ```

2. On the PC, start the capture **before** switching the console on (the save memory is sent in the first second):

   ```bash
   mkdir rec1 && cd rec1 && sc64deployer debug
   ```

3. Upload the ROM and play. Any save works: the cart's save memory is recorded as the game found it, so a session can
   start from a new file or from one already hours in. Every half minute the terminal prints a line like
   `FISHMOD-REC 12:30, 41 game states, 310 packets, 0 words dropped`. If the dropped count is ever not 0, the PC wasn't
   keeping up and that recording has a hole: stop and start another.

4. Stop whenever: switch the console off, then stop `sc64deployer`. A recording cut off anywhere is good up to its
   last second. Sessions are separate recordings (one per power-on); play as many as you like, each from the save the
   last one left.

5. Join the packets into one file:

   ```bash
   fishmod/tools/inputrec.py join rec1 -o session1.finp
   fishmod/tools/inputrec.py info session1.finp        # length, scenes visited, scenes never visited
   fishmod/tools/inputrec.py info -v session1.finp     # every game state and scene, in order
   ```

The same folder also holds that session's console profile and frame log (`n64prof.py`, `framelog.py`, `sysprof.py`
read it as it is): the recording session is itself a real-hardware profile of the playthrough.

What to play, for coverage: `info` lists the scenes a recording never loaded. Across sessions, the aim is every scene,
both ages, day and night, each dungeon and boss, the minigames, the pause menu's pages, text and shops, and the
cutscenes.

Nothing is drawn over the picture while recording or replaying (debug text is off unless a script defines
`FISHMOD_SCREEN_TEXT`); what a run has to say comes over USB to the terminal.

## Playing it back

```bash
fishmod/build.sh --script inputplay_clean --no-timers --hw --colpack --meshpack --gcc-all   # for ares (see below)
fishmod/build.sh --script inputplay --hw --colpack --meshpack --gcc-all                      # for the console
fishmod/tools/inputrec.py attach fishmod/out/fish-oot-debug-inputplay....z64 session1.finp replay1.z64
```

`replay1.z64` (64 MB: the recording sits at 0x03000000) plays the session by itself, in ares or on the console, with
the profiler and frame log running. Over USB it prints `FISHMOD-REPLAY` lines and, at the end, a last one and
`FISHMOD-DONE`.

### How it stays in step

A different build doesn't run the same frames: an object's file arrives a frame later, a sound that a text box waits
for ends a frame sooner. Pure input replay goes wrong at the first such frame and never recovers. So the replay
repairs itself:

- Every game state (the logo, the file select, every scene loaded) starts from the recording's save context, whatever
  happened before it. A scene always starts as it did when recorded.
- Once a second the random numbers are set to the recording's, and Link is put back where the recording had him if
  he's more than 40 units away.
- A scene the replay leaves before the recording did: the rest of its inputs are skipped.
- A scene the replay is still in when the recording left: 5 seconds' grace, then it's left by force for the next one.

The report counts each of those (`gFishmodReplay`, and the `FISHMOD-REPLAY` lines):

| count | meaning |
|---|---|
| `early` (and frames skipped) | scenes left before the recording did |
| `late` / `forced` | scenes still going when the recording left / of those, ended by force |
| `snaps` | times Link was moved back to the recorded place |
| `rng` | times the random numbers differed at the once-a-second check |

All zeros means the replay ran exactly as recorded. Small counts mean it wandered and was put back: still the same
path through the game for a profile, but the frames around a repair aren't what was played.

Variants for testing: `inputplay_loose` (counts drift, repairs nothing: what a build drifts by on its own),
`inputplay_perturb` (knocks the random numbers out of step every 7 seconds: tests the repairs).

## Measure with the clean build

The in-ROM profiler is not a few percent. The same 5,000 recorded frames (the opening), replayed under ares's exact
profiler by two builds of the same code (17 Nov):

| per frame | `inputplay` (sampler, frame log, debug timers) | `inputplay_clean --no-timers` |
|---|---:|---:|
| CPU working (cycles) | 2,516,565 | 1,749,575 (30% less) |
| of that, the game's own code | 2,320,480 | 1,741,283 (25% less) |
| data cache fills | 15,968 | 11,064 |
| code cache fills | 12,261 | 8,322 |

The sampler's own code is 4.5% of the run. The rest is what its 4,000 interrupts a second do to everything else: the
OS's exception, dispatch and timer code (libultra down from 725k to 286k cycles a frame), and the caches it empties
under the game (`SkinMatrix_MtxFMtxFMult`, untouched code, costs 45% less in the clean build). So a number measured
on a build with the sampler running is a number about that build. For comparing two versions of the game, and for
anything about the caches, use `inputplay_clean --no-timers` under ares; keep the sampler builds for what only the
console can say (the RDP, real bus timing), compared like with like.

## Profiling a replay

Exactly, in ares (the build from `fishmod/tools/build_ares.sh`, with `ares-prof.patch`):

```bash
OVL=$(mips-linux-gnu-nm build/ntsc-1.2/oot-ntsc-1.2.elf | awk '/ gFishmodOvlMap$/ {print $1}')
END=$(mips-linux-gnu-nm build/ntsc-1.2/oot-ntsc-1.2.elf | awk '/ gFishmodReplay$/ {printf "%x", strtonum("0x"$1) + 48}')
ARES_CPUPROF=cpu.bin ARES_CPUPROF_OVL=$OVL ARES_CPUPROF_MARK=$END ARES_FAST=1 fishmod/tools/ares_run.sh 0 replay1.z64 SECONDS
# cpu.bin.seg0000.0 is the profile up to the recording's last frame (the game idles on after it)
fishmod/tools/sysprof.py report cpu.bin.seg0000.0 --frames FRAMES --elf build/ntsc-1.2/oot-ntsc-1.2.elf -o report.md --json report.json
```

`ARES_CPUPROF_OVL` is new: the game keeps a map of where each overlay (actors, Link, the pause menu, the file select)
is loaded, and ares counts their instructions at the addresses the ELF has for them. Without it a whole-game profile
can't tell one actor's code from another's that was later loaded at the same place.

On the console: run `replay1.z64` under `sc64deployer debug`; the folder of packets is the profile
(`sysprof.py report FOLDER --elf ...`).

`sysprof.py report` gives every system's share of the CPU's working time, then for each system its files, its
costliest functions (calls, cycles and instructions per call, cache fills) and their costliest lines.
`sysprof.py compare before.json after.json` puts two runs side by side by system and by function: the check after an
optimization.

### Hot code by size

```bash
fishmod/tools/hotcode.py cpu.bin --elf ELF --frames N [--why] [--match REGEX [--all]]
```

A search over the profile for code that may be fighting the instruction cache (16 KB, direct mapped). Two lines,
filters for what to look at and not targets:

- **hot**: a routine with at least 0.25% of the working time whose code per call is over 4 KB;
- **per item**: code that runs 8 or more times a frame (per fish, actor, prop, collision polygon), a routine called
  that often or a loop inside one, whose code per item is over 2 KB.

"Code per call" is the routine's own instructions that run in at least a quarter of its calls, plus the same for
everything it calls from those (direct calls, followed down; calls through pointers are counted, not followed).
Each row also has the instruction-cache fills counted inside its path: the measured cost, next to the size that
suggests it. `--why` lists the routines a path is made of by size (what to split off or shrink); `--match` searches by
routine, file or system (`--match scatter --all` shows the props' code whether or not it's over a line).
`--hot-kb`, `--item-kb`, `--item-calls` move the lines.

### Without a recording: every scene

`--script prof_scenes` walks every scene in the entrance table (150 frames each, Link running, rolling, swinging;
opening cutscenes play out) with no player. It's the path to profile until there's a recorded playthrough, and a
check that a change didn't cost some scene the playthrough spends little time in.

It used to crash at its 17th scene (the grottos, entrance 0x3F). That was the walk's doing, not the game's: Link,
put in a grotto with no hole behind him, ran into the grotto's way out, which goes back to "where he dropped in":
nothing had written that down, so he was loaded at entrance 0, at the origin, with no start mode and so no Navi, and
the first Navi message spot he stood in wrote through the null pointer. The walk now leaves the return point a hole
would have (Hyrule Field) before each scene. `FISHMOD_SWEEP_FROM` / `FISHMOD_SWEEP_ONLY` in a copy of the script take
the walk up part-way or to a few entrances; the whole of it is over an hour in the emulator.

### A compiler's profile

`sysprof.py dump cpu.bin -o cpu.n64p` writes ares's exact counts as an n64prof dump, so `n64prof.py llvm cpu.n64p
--elf ELF -o game.prof` makes the sample profile from exact execution counts instead of timer samples.

For a profile-guided build: `n64prof.py llvm` turns a console profile into the sample profile `fishmod/build.sh`'s
clang option takes (`PGO_PROFILE=...`).

## Testing (no controller needed)

`--script inputrec_test` is a recording made by a script instead of a player: a new file at the file select, the
opening cutscene and its text, then out of Link's house. Run it in ares with `ARES_SC64_DIR=folder`, join, attach to
an `inputplay` build, run that, and read the counts.

A recording is still good for builds from after 25 Dec, but its replay isn't the same run as in an older build: a held
button used to be replayed as pressed again on every frame, and never as let go. Compare replays (their counts, hashes
and frame times) only between builds on the same side of that change. Taps shorter than a game frame are only in
recordings made since then.

## The recording's format

`'FINP'`, version 1, the save memory's size, the stream's length in words, the save context's size in words, three
spare words; the save memory; the stream. The stream's words are described at the top of the `.inc.c`. A recording only
fits builds whose save context is the same size (the replay says so and plays nothing otherwise).
