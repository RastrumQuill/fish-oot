// The cart read back by the console (src/code/fishmod_debug_cartcheck.inc.c): Link standing at Lake Hylia while the
// whole ROM is read over the cart bus 30 times, each pass's sum on screen and over USB (FISHMOD-CART lines), then
// FISHMOD-DONE. Every pass the same, and the same as fishmod/tools/cartsum.py gives for the ROM file: the console reads
// the cart right. About 5 minutes.
// Build: fishmod/build.sh --script hw_cartcheck --hw --texpack --colpack --meshpack --gcc-all
#define FISHMOD_CARTCHECK 1
#define FISHMOD_PCPROF 1
#define FISHMOD_PCPROF_NOSAMPLE 1
#define FISHMOD_SCREEN_TEXT 1
#define FISHMOD_SCRIPT_ENTRANCE ENTR_LAKE_HYLIA_0
static Vec3f sScriptStartPos = { -649.0f, -1283.0f, 3121.0f };
static s16 sScriptStartYaw = 0;
static FishmodAutoplayStep sScriptSteps[] = {
    { 90, 0, 0, 0, true },
};
