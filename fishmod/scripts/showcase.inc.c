// The showcase: Lake Hylia from a fixed camera, the HUD off, a clear day at a set time, for before/after pictures
// against the unmodified game from the same camera (vanilla/vbench.c's view mode, VBENCH_VIEW; the views are in
// fishmod/tools/showcase.sh). Included by showcase_N.inc.c, which picks the view (SHOWCASE_EYE / SHOWCASE_AT).
#define FISHMOD_SCRIPT_ENTRANCE ENTR_LAKE_HYLIA_0
#define FISHMOD_SCRIPT_DAY 1        // a clear day
#define FISHMOD_SCRIPT_TIME 0x6000  // about 9 in the morning
#define FISHMOD_SCRIPT_BENCH FISHMOD_BENCH_NOHUD
#define FISHMOD_VIEW 1
static Vec3f sViewEye = SHOWCASE_EYE;
static Vec3f sViewAt = SHOWCASE_AT;
// Link out of every view: on the east shore, behind the cameras
static Vec3f sScriptStartPos = { 2150.0f, -1160.0f, 4750.0f };
static s16 sScriptStartYaw = (s16)0x4000;
static FishmodAutoplayStep sScriptSteps[] = {
    { 1, 0, 0, 0, true },
};
