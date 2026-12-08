// The showcase: Lake Hylia from fixed cameras (showcase_stops.h), a clear morning held still, the HUD off, each view
// frozen and marked for fishmod/tools/showcase_capture.py (the edge A/B's marker: both its modes are the same here),
// for before/after pictures against the unmodified game from the same cameras (vanilla/vbench.c's view mode).
#define FISHMOD_SCRIPT_ENTRANCE ENTR_LAKE_HYLIA_0
#define FISHMOD_SCRIPT_DAY 1        // a clear day
#define FISHMOD_SCRIPT_TIME 0x6000  // about 9 in the morning, held
#define FISHMOD_SHOWCASE 1
#define FISHMOD_TOUR
#define FISHMOD_TOUR_AUTO 260
#define FISHMOD_EDGE_AB 1
#define FISHMOD_EDGE_AB_FLAGS 0
// Link out of every view: by the Gerudo river inflow, behind the west cameras
static Vec3f sScriptStartPos = { -3300.0f, -800.0f, 4600.0f };
static s16 sScriptStartYaw = (s16)0x8000;
static FishmodAutoplayStep sScriptSteps[] = {
    { 1, 0, 0, 0, true },
};

#define SHOWCASE_STOP(ex, ey, ez, ax, ay, az, title) { { ex, ey, ez }, { ax, ay, az }, title, "", "", "" },
static FishmodTourStop sTourStops[] = {
#include "showcase_stops.h"
};
#undef SHOWCASE_STOP
