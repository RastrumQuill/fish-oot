// The water from inside it (fishmod_underwater.c): Lake Hylia from fixed cameras under the surface, a clear late
// morning held still, the HUD off, each view frozen and marked for fishmod/tools/showcase_capture.py.
// Build with --underwater: without it the parts aren't in the ROM and nothing here shows.
// uw_show_off: the same with every part off (gFishmodUW 0), for before/after pictures.
#define FISHMOD_SCRIPT_ENTRANCE ENTR_LAKE_HYLIA_0
#define FISHMOD_SCRIPT_DAY 1
#ifndef FISHMOD_SCRIPT_TIME
#define FISHMOD_SCRIPT_TIME 0x7000 // about half past ten, held
#endif
#define FISHMOD_SHOWCASE 1
#ifndef FISHMOD_SCRIPT_UW
#define FISHMOD_SCRIPT_UW FISHMOD_UW_ALL
#endif
#define FISHMOD_TOUR
#define FISHMOD_TOUR_AUTO 260
#define FISHMOD_EDGE_AB 1
#define FISHMOD_EDGE_AB_FLAGS 0
static Vec3f sScriptStartPos = { -3300.0f, -800.0f, 4600.0f };
static s16 sScriptStartYaw = (s16)0x8000;
static FishmodAutoplayStep sScriptSteps[] = {
    { 1, 0, 0, 0, true },
};

static FishmodTourStop sTourStops[] = {
    { { -1100, -1400, 4300 }, { -1000, -1300, 4650 }, "Up from the slope", "", "", "" },
    { { -1000, -1420, 4600 }, { -900, -1440, 5400 }, "Along the slope", "", "", "" },
    { { -3700, -1370, 5300 }, { -3950, -1372, 5700 }, "In the west weed flat", "", "", "" },
    { { -850, -1600, 6000 }, { -900, -1640, 6400 }, "In the pit by the lab", "", "", "" },
    { { -850, -1600, 6000 }, { -780, -1313, 6250 }, "Up from the pit", "", "", "" },
    { { 2000, -1380, 6300 }, { 2300, -1340, 6700 }, "In the east weed flats", "", "", "" },
};
