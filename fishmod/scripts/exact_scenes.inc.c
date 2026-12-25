// The exactness check over the whole game, for changes that must not alter anything (CPU work): the audio sweep's
// scenes leg (sweep_scenes: every scene by its first entrance, the audio in lockstep and its samples hashed) with,
// every frame, what the RSP is handed (graph.c's graphics log), every collision question and answer (z_bgcheck.c's
// collision log) and every actor's place, speed and draw state (gFishmodStateLog) hashed as well.
// Run and compare: fishmod/tools/exact_check.py. For timing use sweep_scenes: the hashing here costs CPU.
// Build: fishmod/build.sh --script exact_scenes --hw --texpack --colpack --meshpack --gcc-all
#define FISHMOD_COLLOG 1
#define COLLOG_FRAMES 7200
#define FISHMOD_STATELOG 7200
#include "sweep_scenes.inc.c"
