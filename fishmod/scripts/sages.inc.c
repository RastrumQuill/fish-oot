// The Chamber of Sages' floor, to look at (its Triforce emblem's edges): adult Link on the platform, walking a
// little so the camera moves. sages_aa is the same with the terrain's anti-aliasing reading the picture back, as
// vanilla (FISHMOD_BENCH_TERRAIN_AA): an A/B of the terrain's render modes on this floor.
#ifndef FISHMOD_SCRIPT_ENTRANCE
#define FISHMOD_SCRIPT_ENTRANCE ENTR_CHAMBER_OF_THE_SAGES_0
#endif
#define FISHMOD_SCRIPT_ADULT 1
#define FISHMOD_SCRIPT_NOTEXT 1
static Vec3f sScriptStartPos = { 0.0f, 0.0f, 80.0f };
static s16 sScriptStartYaw = (s16)0x8000;
static FishmodAutoplayStep sScriptSteps[] = {
    { 60, 0, 0, 0 },
    { 40, 0, 0, 30 },
    { 40, 0, 30, 0 },
    { 40, 0, 0, -30 },
    { 40, 0, -30, 0 },
    { 40, 0, 0, 30 },
    { 200, 0, 20, 20, true },
};
