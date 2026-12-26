# The 98 CPU ideas: paused, not applied

Nothing here is built. The game's source is unchanged by these ideas.

- `ideas.json` the ideas (element N is idea N); `impl.json` what each change does, why it's exact, the review.
- `ideas/N.patch` one idea alone (`billboard_helper.patch` is shared by 36, 37, 55, 92, 95, 96).
- `all.patch` everything together plus the stage mode, against commit 73dec3f. It overlaps the test changes made since
  (25e9a5a, 0fe52ba); drop those hunks. PreRender.c needs `#include "z_math.h"` (it's in all.patch).
- `cmp3.txt` cycles per idea over the tour, old against new. Functions shared by several ideas count in each.
- `tools/` the scratch scripts (paths point at a scratch folder). `stages/` staged fights and menus: unfinished drafts,
  not shown to build; `GUIDE.txt` says how the stage mode works.

## Where it stands

- Tour of every scene (30,438 frames): working CPU 92,323 to 86,035 M cycles (-6.8%), in the emulator, test builds.
  Drawing, collision, actors and sound identical, but for the Guays (skipped frames chosen by address) and one frame of
  Ganon (uncleared memory). Both came from older code and are fixed in 0fe52ba; the tour hasn't been run since.
- Not run by the tour, so unmeasured: 9, 12, 16, 22, 23, 38, 42, 46, 71, 75-78, 83, 85, 86, 89, 90, 97. 17 is for
  release builds. Several others ran only a few frames.
- No gain seen: 6/15, 10. Look slower alone but save in what they call: 35, 53.

## Next

1. Finish the stages, run them on both builds, compare.
2. Apply the winners, build a release, run the tour again.
3. Lake Hylia's memory: with 300 fish the test build ran out and fish failed to appear. A release build, child at the
   north shore, had 42 KB free of 1,846 and no failed allocations; other spots weren't tried.
