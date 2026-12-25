/*
 * File: fishmod_debug.c
 * Description: fishmod debug harness. Only compiled into FISHMOD_DEBUG builds.
 *  - Boots straight into a test scene with a debug save and the fishing rod on C-Left
 *  - Optionally plays a scripted input sequence (FISHMOD_SCRIPT), then hands control back to the controller
 *  - Draws debug text lines that any code can set with Fishmod_DebugPrintf
 */

#include "carthandle.h"
#include "dma.h"
#include "fishmod.h"
#include "fishmod_feel.h"

s32 gFishmodTestCallFish;
s32 gFishmodNoInterface;
u8 gFishmodFightTest;
s32 gFishmodFT[FT_MAX] = { [FT_STAMINA_MIN] = 0x7FFFFFFF };
void* gFishmodDebugRod;
#include "fishmod_sram.h"
#include "src/fishmod_data/fishmod_profile.h"

#if FISHMOD_DEBUG

#include "libc64/sprintf.h"
#include "array_count.h"
#include "scene.h"
#include "transition.h"
#include "ultra64/libc.h"
#include "libu64/gfxprint.h"
#include "stdarg.h"
#include "controller.h"
#include "gfx.h"
#include "item.h"
#include "play_state.h"
#include "pause.h"
#include "ss_sram.h"
#include "regs.h"
#include "player.h"
#include "save.h"
#include "environment.h"
#include "sequence.h"
#include "seqcmd.h"
#include "game.h"
#include "actor_profile.h"
#include "z_actor_dlftbls.h"
#include "camera.h"
#include "interface.h"
#include "z_lib.h"
#include "sys_math.h" // (Math_Atan2S: without its prototype its floats were passed as doubles)
#include "speed_meter.h"
#include "ultra64/convert.h"
#include "bgcheck.h"
#include "segmented_address.h"
#include "segment_symbols.h"
#include "fault.h"
#include "libc64/qrand.h"
#include "gfx_setupdl.h"
#include "sfx.h"
#include "libc/math.h"
#include "letterbox.h"
#include "actor.h"
#include "libc64/malloc.h"
#include "message.h"

void Sram_InitDebugSave(void);

// A stop on a camera tour (FISHMOD_TOUR in a script): where the camera is, what it looks at, and a caption
typedef struct FishmodTourStop {
    Vec3f eye;
    Vec3f at;
    const char* title;
    const char* lines[3];
} FishmodTourStop;

// A spot for the area bench (FISHMOD_BENCH_AREA): where Link walks, and from how high to look for the ground there
typedef struct FishmodAreaSpot {
    s16 x;
    s16 z;
    s16 probeY;
    const char* name;
} FishmodAreaSpot;

// A viewpoint for the LOD sweep (fishmod/tools/gen_lod_views.py)
typedef struct FishmodLodView {
    Vec3s eye;
    Vec3s at;
    u8 zone;
    u8 under;
} FishmodLodView;

f32 gFishmodTouchTest[5]; // (fishmod.h: a script's plant-touch test)

#ifdef FISHMOD_SCRIPT
#include FISHMOD_SCRIPT
#else
// No script: just place Link at the Kokiri test spot and hand over control.
static Vec3f sScriptStartPos = { 1033.0f, 0.0f, 172.0f };
static s16 sScriptStartYaw = 0x4000;
static FishmodAutoplayStep sScriptSteps[] = {
    { 1, 0, 0, 0 },
};
#endif

/*
 * The script as data: where Link starts, the save he starts from, what the harness does for him, and the input steps.
 * A script (fishmod/scripts/*.inc.c) sets these with FISHMOD_SCRIPT_* defines, so a variant can include a base and
 * change a few; the defines are read here only, everything else reads sScript. (The defines that pick a job, such as
 * FISHMOD_PHOTO or FISHMOD_HWBENCH, still choose which job's code is built.)
 */
typedef enum FishmodScriptFlag {
    FISHMOD_SCRIPT_F_ADULT = 1 << 0,       // adult, Iron Boots and Zora Tunic, the lake full
    FISHMOD_SCRIPT_F_BUGS = 1 << 1,        // the slingshot on C-Down, bugs in the C-Right bottle
    FISHMOD_SCRIPT_F_EMPTY_ITEMS = 1 << 2, // nothing on the item page
    FISHMOD_SCRIPT_F_OLD_SAVE = 1 << 3,    // the save block where old builds kept it
    FISHMOD_SCRIPT_F_NORMAL_BOOT = 1 << 4, // played from power-on (title, file select); Link isn't moved
    FISHMOD_SCRIPT_F_NOTEXT = 1 << 5,      // no debug text (clean screenshots)
    FISHMOD_SCRIPT_F_NO_PROPCOL = 1 << 6,  // the props' collision left out
    FISHMOD_SCRIPT_F_ALTEDGE = 1 << 7,     // the props' other edge mode from the start
    FISHMOD_SCRIPT_F_HIVE = 1 << 8,        // a beehive in front of Link
    FISHMOD_SCRIPT_F_WALK = 1 << 9,        // Link walks to walkTo (from frame 60)
    FISHMOD_SCRIPT_F_PROBE = 1 << 10,      // and reports his height near walkProbe
    FISHMOD_SCRIPT_F_RELEASE = 1 << 11     // a fish with known looks poured from a bottle at releaseAt
} FishmodScriptFlag;

typedef struct FishmodScript {
    Vec3f startPos;
    s16 startYaw;
    u16 entrance;
    u16 dayTime;
    s16 day;
    s16 roster; // fish in the scene's roster (0: the scene's own count)
    u16 flags;  // FishmodScriptFlag
    s32 bench;  // bench switches on from the start (FISHMOD_BENCH_*: e.g. one half of an A/B)
    Vec3f walkTo;
    Vec3f walkProbe;
    Vec3f releaseAt;
    FishmodAutoplayStep* steps;
    s32 numSteps;
} FishmodScript;

#ifndef FISHMOD_SCRIPT_ENTRANCE
#define FISHMOD_SCRIPT_ENTRANCE ENTR_KOKIRI_FOREST_0
#endif
#ifndef FISHMOD_SCRIPT_TIME
#define FISHMOD_SCRIPT_TIME CLOCK_TIME(10, 0)
#endif
#ifndef FISHMOD_SCRIPT_DAY
#define FISHMOD_SCRIPT_DAY 1 // a clear day at Kokiri Forest and Lake Hylia (the weather is rolled per spot per day)
#endif
#ifndef FISHMOD_SCRIPT_ROSTER
#define FISHMOD_SCRIPT_ROSTER 0
#endif
#ifndef FISHMOD_SCRIPT_BENCH
#define FISHMOD_SCRIPT_BENCH 0
#endif
#ifdef FISHMOD_SWEEP_SCENES
#include "carthandle.h"
u32 gFishmodSweepLeg; // the sweep leg being played (the profiler cuts its totals when this changes)
#include "fishmod_debug_sweep.inc.c"
#endif
#ifdef FISHMOD_SCRIPT_ADULT
#define SF_ADULT FISHMOD_SCRIPT_F_ADULT
#else
#define SF_ADULT 0
#endif
#ifdef FISHMOD_SCRIPT_BUGS
#define SF_BUGS FISHMOD_SCRIPT_F_BUGS
#else
#define SF_BUGS 0
#endif
#ifdef FISHMOD_SCRIPT_EMPTY_ITEMS
#define SF_EMPTY_ITEMS FISHMOD_SCRIPT_F_EMPTY_ITEMS
#else
#define SF_EMPTY_ITEMS 0
#endif
#ifdef FISHMOD_SCRIPT_OLD_SAVE
#define SF_OLD_SAVE FISHMOD_SCRIPT_F_OLD_SAVE
#else
#define SF_OLD_SAVE 0
#endif
#ifdef FISHMOD_SCRIPT_NORMAL_BOOT
#define SF_NORMAL_BOOT FISHMOD_SCRIPT_F_NORMAL_BOOT
#else
#define SF_NORMAL_BOOT 0
#endif
#ifdef FISHMOD_SCRIPT_NOTEXT
#define SF_NOTEXT FISHMOD_SCRIPT_F_NOTEXT
#else
#define SF_NOTEXT 0
#endif
#ifdef FISHMOD_SCRIPT_NO_PROPCOL
#define SF_NO_PROPCOL FISHMOD_SCRIPT_F_NO_PROPCOL
#else
#define SF_NO_PROPCOL 0
#endif
#ifdef FISHMOD_SCRIPT_ALTEDGE
#define SF_ALTEDGE FISHMOD_SCRIPT_F_ALTEDGE
#else
#define SF_ALTEDGE 0
#endif
#ifdef FISHMOD_SCRIPT_TEST_HIVE
#define SF_HIVE FISHMOD_SCRIPT_F_HIVE
#else
#define SF_HIVE 0
#endif
#ifdef FISHMOD_SCRIPT_WALK_TO
#define SF_WALK FISHMOD_SCRIPT_F_WALK
#else
#define SF_WALK 0
#define FISHMOD_SCRIPT_WALK_TO { 0.0f, 0.0f, 0.0f }
#endif
#ifdef FISHMOD_SCRIPT_WALK_PROBE
#define SF_PROBE FISHMOD_SCRIPT_F_PROBE
#else
#define SF_PROBE 0
#define FISHMOD_SCRIPT_WALK_PROBE { 0.0f, 0.0f, 0.0f }
#endif
#ifdef FISHMOD_SCRIPT_TEST_RELEASE
#define SF_RELEASE FISHMOD_SCRIPT_F_RELEASE
#else
#define SF_RELEASE 0
#define FISHMOD_SCRIPT_TEST_RELEASE { 0.0f, 0.0f, 0.0f }
#endif

static FishmodScript sScript = {
    { 0.0f, 0.0f, 0.0f }, // (sScriptStartPos: copied in at boot)
    0,
    FISHMOD_SCRIPT_ENTRANCE,
    FISHMOD_SCRIPT_TIME,
    FISHMOD_SCRIPT_DAY,
    FISHMOD_SCRIPT_ROSTER,
    SF_ADULT | SF_BUGS | SF_EMPTY_ITEMS | SF_OLD_SAVE | SF_NORMAL_BOOT | SF_NOTEXT | SF_NO_PROPCOL | SF_ALTEDGE |
        SF_HIVE | SF_WALK | SF_PROBE | SF_RELEASE,
    FISHMOD_SCRIPT_BENCH,
    FISHMOD_SCRIPT_WALK_TO,
    FISHMOD_SCRIPT_WALK_PROBE,
    FISHMOD_SCRIPT_TEST_RELEASE,
    sScriptSteps,
    ARRAY_COUNT(sScriptSteps),
};

#include "fishmod_debug_photo.inc.c" // the photo booth for the wiki renders (FISHMOD_PHOTO)

#include "fishmod_debug_studio.inc.c" // the animation studio (FISHMOD_ANIM_STUDIO)

/*
 * The controller as the game reads it, for whatever plays in its place (the scripts, the angler, the benches, the input
 * replay). The pad manager copies the real controller over the game's input every frame, its last frame's buttons too,
 * so what was put in last frame is kept here: a button held over several frames is pressed on the first of them only,
 * and let go once, as on a real controller. To press a button again, a script needs a frame without it in between.
 */
static OSContPad sPadPrev; // what the game read last frame
static OSContPad sPadRead; // and this frame

/** Puts a controller word in for this frame (press.stick is left to the caller). */
static void Fishmod_InjectPad(Input* input, u16 button, s8 stickX, s8 stickY) {
    u16 buttonDiff;

    input->prev = sPadPrev;
    input->cur.button = button;
    input->cur.stick_x = stickX;
    input->cur.stick_y = stickY;
    buttonDiff = input->prev.button ^ input->cur.button;
    input->press.button = input->cur.button & buttonDiff;
    input->rel.button = input->prev.button & buttonDiff;
    PadUtils_UpdateRelXY(input);
    sPadRead = input->cur;
}

Vec3f gFishmodDebugFocus;
FishmodLodTest gFishmodLodTest;
#ifdef FISHMOD_VIEW_SCHOOL
s32 gFishmodDebugFocusSchool = true;
#else
s32 gFishmodDebugFocusSchool = false;
#endif
s16 gFishmodDebugFocusYaw;

#ifdef FISHMOD_VIEW
// Fixed camera for watching the pond (FISHMOD_VIEW in a script defines sViewEye / sViewAt)
static s16 sViewCamId = SUB_CAM_ID_DONE;

static void Fishmod_ViewUpdate(PlayState* play) {
    if (sViewCamId == SUB_CAM_ID_DONE) {
        sViewCamId = Play_CreateSubCamera(play);
        Play_ChangeCameraStatus(play, CAM_ID_MAIN, CAM_STAT_WAIT);
        Play_ChangeCameraStatus(play, sViewCamId, CAM_STAT_ACTIVE);
    }
#ifdef FISHMOD_VIEW_FOLLOW
    // chase the nearest fish from behind and above
    {
        static Vec3f sEye;
        static Vec3f sAt;
        Vec3f eye;

        eye.x = gFishmodDebugFocus.x - Math_SinS(gFishmodDebugFocusYaw) * 45.0f;
        eye.y = gFishmodDebugFocus.y + 35.0f;
        eye.z = gFishmodDebugFocus.z - Math_CosS(gFishmodDebugFocusYaw) * 45.0f;
        Math_ApproachF(&sEye.x, eye.x, 0.1f, 10.0f);
        Math_ApproachF(&sEye.y, eye.y, 0.1f, 10.0f);
        Math_ApproachF(&sEye.z, eye.z, 0.1f, 10.0f);
        Math_ApproachF(&sAt.x, gFishmodDebugFocus.x, 0.2f, 10.0f);
        Math_ApproachF(&sAt.y, gFishmodDebugFocus.y, 0.2f, 10.0f);
        Math_ApproachF(&sAt.z, gFishmodDebugFocus.z, 0.2f, 10.0f);
        Play_SetCameraAtEye(play, sViewCamId, &sAt, &sEye);
        return;
    }
#endif
    Play_SetCameraAtEye(play, sViewCamId, &sViewAt, &sViewEye);
}
#endif

static s32 gFishmodAudioAbReport; // (the audio A/B: the lap that just ended, 1-based, for the profiler to report)
#ifdef FISHMOD_TOUR
/*
 * Camera tour: a free camera glides between the script's stops (sTourStops) and a Navi-style caption names each.
 * A: next stop, B: the one before, stick: turn and raise the camera about what it looks at, L: debug text.
 * The controller is kept from Link while the tour runs. FISHMOD_TOUR_AUTO: move on by itself (for screenshots).
 */
#define TOUR_GLIDE 110
#ifdef FISHMOD_POP_AB
// The pop-in test's turns at each stop: the view as it is, then with every kind's distances POP_AB_STEP_SET nearer
// (what one set's worth of travel changes), POP_AB_STEP nearer, then each kind alone POP_AB_STEP nearer
#ifndef POP_AB_STEP
#define POP_AB_STEP 150.0f
#endif
#define POP_AB_STEP_SET 24.0f
#define POP_AB_FRAMES 24
#define POP_AB_SETTLE 12
#define POP_AB_CONTROL (3 + 32)    // the view as it is again, for the test's own noise
#define POP_AB_VARIANTS (3 + 32 + 3) // (then the surface's crossing: the haze at its middle, the props' distances
                                    // as a frame before it and a frame after)
static s32 sPopAbVariant = -1; // the variant on screen and settled, -1: none
#endif
#ifdef FISHMOD_EDGE_AB
#ifndef FISHMOD_EDGE_AB_FLAGS
#define FISHMOD_EDGE_AB_FLAGS FISHMOD_BENCH_ALTEDGE // what the A/B switches (bench flags)
#endif
static s32 sEdgeAbPhase = -1; // -1 not ready, 0 the default edge mode on screen, 1 the other
#endif
#ifdef FISHMOD_VIEW_BENCH
/*
 * The view bench (fishmod/scripts/pcprof_views.inc.c): at each tour stop, once the camera has settled, the scene is
 * frozen and these take turns, VIEW_BENCH_FRAMES each, so what each part of the mod costs the RSP, the RDP and the CPU
 * is measured on the same picture. Every frame goes to the frame log tagged with its stop and variant
 * (fishmod_debug_pcprof.inc.c); fishmod/tools/viewbench.py reads it.
 */
#define VIEW_BENCH_FRAMES 60
#define VIEW_BENCH_SETTLE 20 // frames after each switch left out (the new setting's first frames)
#ifndef FISHMOD_VIEW_LAPS
#define FISHMOD_VIEW_LAPS 2
#endif
static const u32 sViewBenchFlags[] = {
    0,                                                // as shipped
    FISHMOD_BENCH_NOFISH,                             // no fish
    FISHMOD_BENCH_NOPROPS,                            // no props (or bed cards)
    FISHMOD_BENCH_NOBEDCARD,                          // bed cards off: those clumps drawn plant by plant
    FISHMOD_BENCH_NOROOMXLU,                          // no water surface (the room's translucent part)
    FISHMOD_BENCH_NOSKY,                              // no skybox
    FISHMOD_BENCH_NOFISH | FISHMOD_BENCH_NOPROPS,     // neither fish nor props
};
static u32 sViewTag;   // the frame log's tag: stop << 24 | lap << 16 | variant << 8 | 1 if counted
static s32 sViewLaps;
#endif
static s16 sTourCamId = SUB_CAM_ID_DONE;
static s32 sTourStop;
static s32 sTourFrame;
static Vec3f sTourFromEye;
static Vec3f sTourFromAt;
static Vec3f sTourEye;
static Vec3f sTourAt;
static f32 sTourYaw;
static f32 sTourRise;
static u16 sTourPress;
static s8 sTourStickX;
static s8 sTourStickY;
#if defined(FISHMOD_TOUR_START) || defined(FISHMOD_BENCH_SHOWTEXT)
static s32 sTourDebugText = true; // (held at one stop: for profiling, so the numbers show)
#else
static s32 sTourDebugText;
#endif

#ifdef FISHMOD_LOD_CALIBRATE
static void Fishmod_LodUpdate(PlayState* play);
#endif

static void Fishmod_TourGo(s32 stop) {
    s32 n = ARRAY_COUNT(sTourStops);

    sTourStop = ((stop % n) + n) % n;
    sTourFrame = 0;
    sTourFromEye = sTourEye;
    sTourFromAt = sTourAt;
    sTourYaw = 0.0f;
    sTourRise = 0.0f;
    Sfx_PlaySfxCentered(NA_SE_VO_NAVY_HELLO);
}

static void Fishmod_TourUpdate(PlayState* play) {
    FishmodTourStop* stop;
    f32 t;
    f32 s;
    f32 arc;
    f32 dx;
    f32 dz;
    f32 c;
    f32 sn;
    Vec3f eye;
    Vec3f at;

    if (sTourCamId == SUB_CAM_ID_DONE) {
        sTourCamId = Play_CreateSubCamera(play);
        Play_ChangeCameraStatus(play, CAM_ID_MAIN, CAM_STAT_WAIT);
        Play_ChangeCameraStatus(play, sTourCamId, CAM_STAT_ACTIVE);
        sTourEye = sTourStops[0].eye;
        sTourAt = sTourStops[0].at;
#ifdef FISHMOD_TOUR_START
        Fishmod_TourGo(FISHMOD_TOUR_START); // (straight to one stop, for looking at it)
        sTourEye = sTourStops[FISHMOD_TOUR_START].eye;
        sTourAt = sTourStops[FISHMOD_TOUR_START].at;
#else
        Fishmod_TourGo(0);
#endif
    }
    // something else in the scene can hand the view back to the main camera (or clear ours): take it back
    if (play->cameraPtrs[sTourCamId] == NULL) {
        sTourCamId = Play_CreateSubCamera(play);
    }
    // the owl talks to Link by the bench (and takes the camera): not on the tour
    {
        Actor* actor = play->actorCtx.actorLists[ACTORCAT_NPC].head;

        for (; actor != NULL; actor = actor->next) {
            if (actor->id == ACTOR_EN_OWL) {
                Actor_Kill(actor);
            }
        }
    }
    Letterbox_SetSizeTarget(0);
    if (play->activeCamId != sTourCamId) {
        Play_ChangeCameraStatus(play, CAM_ID_MAIN, CAM_STAT_WAIT);
        Play_ChangeCameraStatus(play, sTourCamId, CAM_STAT_ACTIVE);
    }
    Interface_ChangeHudVisibilityMode(HUD_VISIBILITY_NOTHING);

    if (sTourPress & BTN_A) {
        Fishmod_TourGo(sTourStop + 1);
    } else if (sTourPress & BTN_B) {
        Fishmod_TourGo(sTourStop - 1);
    }
    if (sTourPress & BTN_L) {
        sTourDebugText ^= 1;
    }
    sTourPress = 0;
#ifdef FISHMOD_TOUR_AUTO
    if (sTourFrame >= FISHMOD_TOUR_AUTO) {
        Fishmod_TourGo(sTourStop + 1);
    }
#endif
#ifdef FISHMOD_SHOWCASE
    // the showcase (fishmod/scripts/showcase.inc.c): the morning held, the HUD off
    gSaveContext.save.dayTime = FISHMOD_SCRIPT_TIME;
    gFishmodNoInterface = true;
#if FISHMOD_UNDERWATER && defined(FISHMOD_SCRIPT_UW)
    gFishmodUW = FISHMOD_SCRIPT_UW; // (uw_show: which of the underwater parts are on)
#endif
#endif
#ifdef FISHMOD_EDGE_AB
    {
        // An exact A/B of the props' two edge modes (fishmod/tools/edge_ab_capture.py): once the camera has
        // settled, everything that moves is frozen (sway, water, sky, actors) and the modes take turns
        static s32 sFrozenFrames;
        static s32 sFrozenTime;
        static s16 sFrozenSky;
        static s32 sFrozenState;
        s32 since = sTourFrame - (TOUR_GLIDE + 40);

        if (since == 0) {
            sFrozenFrames = play->gameplayFrames;
            sFrozenTime = gSaveContext.save.dayTime;
            sFrozenSky = play->skyboxCtx.rot.y;
            sFrozenState = play->state.frames;
        }
        if (since >= 0) {
            play->gameplayFrames = sFrozenFrames;
            gSaveContext.save.dayTime = sFrozenTime;
            play->skyboxCtx.rot.y = sFrozenSky;
            play->state.frames = sFrozenState;
            play->haltAllActors = true;
            gFishmodBench = ((since / 60) & 1) ? FISHMOD_EDGE_AB_FLAGS : 0;
            // the marker shows the mode once the new one has been on screen for a while
            sEdgeAbPhase = ((since % 60) >= 30) ? ((since / 60) & 1) : -1;
        } else {
            play->haltAllActors = false;
            gFishmodBench = 0;
            sEdgeAbPhase = -1;
        }
    }
#endif
#ifdef FISHMOD_POP_AB
    {
        static s32 sFrozenFrames;
        static s32 sFrozenTime;
        static s16 sFrozenSky;
        static s32 sFrozenState;
        s32 since = sTourFrame - (TOUR_GLIDE + 40);

        sPopAbVariant = -1;
#ifdef FISHMOD_POP_AB_STOPS
        // (only the stops asked for, a bit each from stop 1: the others passed at once)
        if (!((FISHMOD_POP_AB_STOPS >> sTourStop) & 1) && (sTourStop + 1 < (s32)ARRAY_COUNT(sTourStops))) {
            Fishmod_TourGo(sTourStop + 1);
            since = -1;
        }
#endif
        if (since >= 0) {
            s32 variant = since / POP_AB_FRAMES;
            f32 step = ((variant == 0) || (variant >= POP_AB_CONTROL)) ? 0.0f
                       : (variant == 1)                                ? POP_AB_STEP_SET
                                                                       : POP_AB_STEP;
            s32 kind = ((variant < 3) || (variant >= POP_AB_CONTROL)) ? -1 : (variant - 3);
            // (the crossing: the haze held at its middle, where the camera goes through the surface, and the props'
            // distances as a frame before and a frame after: the fog itself the same in both)
            f32 haze = (variant > POP_AB_CONTROL) ? 0.5f : -1.0f;
            f32 under = (variant == POP_AB_CONTROL + 1) ? 0.45f : (variant == POP_AB_CONTROL + 2) ? 0.55f : -1.0f;

            if (since == 0) {
                sFrozenFrames = play->gameplayFrames;
                sFrozenTime = gSaveContext.save.dayTime;
                sFrozenSky = play->skyboxCtx.rot.y;
                sFrozenState = play->state.frames;
            }
            play->gameplayFrames = sFrozenFrames;
            gSaveContext.save.dayTime = sFrozenTime;
            play->skyboxCtx.rot.y = sFrozenSky;
            play->state.frames = sFrozenState;
            play->haltAllActors = true;
            if (variant >= POP_AB_VARIANTS) {
                gFishmodPop.step = 0.0f;
                gFishmodPop.kind = -1;
                gFishmodPop.under = -1.0f;
                gFishmodPop.haze = -1.0f;
                gFishmodPop.serial++;
                play->haltAllActors = false;
                Fishmod_TourGo(sTourStop + 1);
            } else {
                if ((gFishmodPop.step != step) || (gFishmodPop.kind != kind) || (gFishmodPop.under != under)) {
                    gFishmodPop.step = step;
                    gFishmodPop.kind = kind;
                    gFishmodPop.under = under;
                    gFishmodPop.haze = haze;
                    gFishmodPop.serial++;
                }
                if ((since % POP_AB_FRAMES) >= POP_AB_SETTLE) {
                    sPopAbVariant = variant;
                }
            }
        } else {
            play->haltAllActors = false;
        }
    }
#endif
#ifdef FISHMOD_VIEW_BENCH
    {
        static s32 sFrozenFrames;
        static s32 sFrozenTime;
        static s16 sFrozenSky;
        static s32 sFrozenState;
        s32 since = sTourFrame - (TOUR_GLIDE + 40);
        s32 n = ARRAY_COUNT(sViewBenchFlags);

        sViewTag = 0;
        if (sViewLaps >= FISHMOD_VIEW_LAPS) {
            play->haltAllActors = false;
            gFishmodBench = 0;
            gFishmodBenchDone = true; // (the profiler sends its last counts and stops)
            Fishmod_DebugPrintf(2, "VIEW BENCH DONE: %d laps", sViewLaps);
        } else if (since >= 0) {
            s32 variant = since / VIEW_BENCH_FRAMES;

            if (since == 0) {
                sFrozenFrames = play->gameplayFrames;
                sFrozenTime = gSaveContext.save.dayTime;
                sFrozenSky = play->skyboxCtx.rot.y;
                sFrozenState = play->state.frames;
            }
            play->gameplayFrames = sFrozenFrames;
            gSaveContext.save.dayTime = sFrozenTime;
            play->skyboxCtx.rot.y = sFrozenSky;
            play->state.frames = sFrozenState;
            play->haltAllActors = true;
            if (variant >= n) {
                gFishmodBench = 0;
                play->haltAllActors = false;
                if (sTourStop + 1 >= (s32)ARRAY_COUNT(sTourStops)) {
                    sViewLaps++;
                }
                Fishmod_TourGo(sTourStop + 1);
            } else {
                gFishmodBench = sViewBenchFlags[variant];
                sViewTag = ((u32)sTourStop << 24) | ((u32)sViewLaps << 16) | ((u32)variant << 8) |
                           (((since % VIEW_BENCH_FRAMES) >= VIEW_BENCH_SETTLE) ? 1 : 0);
            }
        } else {
            play->haltAllActors = false;
            gFishmodBench = 0;
        }
    }
#endif
    sTourYaw += sTourStickX * 0.0006f;
    sTourRise = CLAMP(sTourRise + sTourStickY * 0.08f, -150.0f, 400.0f);

    // glide (eased), arcing up over long hops so the camera doesn't cut through the land
    stop = &sTourStops[sTourStop];
#ifdef FISHMOD_LOD_SWEEP
    {
        // the sweep's view, without gliding there
        static FishmodTourStop sSweepStop;
        extern Vec3f gFishmodLodSweepEye;
        extern Vec3f gFishmodLodSweepAt;

        sSweepStop.eye = gFishmodLodSweepEye;
        sSweepStop.at = gFishmodLodSweepAt;
        stop = &sSweepStop;
        sTourFromEye = sTourEye = stop->eye;
        sTourFromAt = sTourAt = stop->at;
        sTourYaw = sTourRise = 0.0f;
    }
#endif
    t = CLAMP_MAX(sTourFrame / (f32)TOUR_GLIDE, 1.0f);
    s = t * t * (3.0f - 2.0f * t);
    sTourFrame++;
    arc = sqrtf(SQ(stop->eye.x - sTourFromEye.x) + SQ(stop->eye.z - sTourFromEye.z)) * 0.25f;
    arc = CLAMP_MAX(arc, 700.0f) * sinf(s * M_PI);
    sTourEye.x = sTourFromEye.x + (stop->eye.x - sTourFromEye.x) * s;
    sTourEye.y = sTourFromEye.y + (stop->eye.y - sTourFromEye.y) * s;
    sTourEye.z = sTourFromEye.z + (stop->eye.z - sTourFromEye.z) * s;
    sTourAt.x = sTourFromAt.x + (stop->at.x - sTourFromAt.x) * s;
    sTourAt.y = sTourFromAt.y + (stop->at.y - sTourFromAt.y) * s;
    sTourAt.z = sTourFromAt.z + (stop->at.z - sTourFromAt.z) * s;

    // looking around: turned about the point looked at, and raised
    at = sTourAt;
    dx = sTourEye.x - at.x;
    dz = sTourEye.z - at.z;
    c = cosf(sTourYaw);
    sn = sinf(sTourYaw);
    eye.x = at.x + dx * c + dz * sn;
    eye.z = at.z - dx * sn + dz * c;
    eye.y = sTourEye.y + arc + sTourRise;
    Play_SetCameraAtEye(play, sTourCamId, &at, &eye);

    // under the surface: the water's own lights (its colour and fog), as when the main camera dives
    {
        static s32 sUnder;
        WaterBox* box;
        f32 surface;
        s32 under = BgCheck_GetWaterSurface(play, &play->colCtx, eye.x, eye.z, &surface, &box) && (eye.y < surface);

        if (under && !sUnder) {
            Environment_EnableUnderwaterLights(play, WaterBox_GetLightIndex(&play->colCtx, box));
        } else if (!under && sUnder) {
            Environment_DisableUnderwaterLights(play);
        }
        sUnder = under;
    }
#ifdef FISHMOD_LOD_CALIBRATE
    Fishmod_LodUpdate(play);
#endif
}

#include "fishmod_debug_lod.inc.c" // the LOD jobs: calibration, sweep, tuning, rotation check (FISHMOD_LOD_*)


#ifdef FISHMOD_HWBENCH
static u32 sLastCpu[FISHMOD_CPU_MAX];
#endif
#include "fishmod_debug_bench.inc.c" // the hardware benches: the play bench and the area bench (FISHMOD_HWBENCH)

static void Fishmod_TourDraw(Gfx** gfxP) {
    FishmodTourStop* stop = &sTourStops[sTourStop];
    GfxPrint printer;
    Gfx* gfx = *gfxP;
    s32 i;

#if defined(FISHMOD_LOD_CALIBRATE) || defined(FISHMOD_HWBENCH)
    return; // nothing over the frames being compared or timed
#endif

#ifdef FISHMOD_POP_AB
    // for fishmod/tools/pop_ab_capture.py: red = 8 * stop number; green = 8 * (the variant, mod 32); blue 248 while a
    // variant up to 31 is on screen and settled, 128 for one from 32 up, 0 otherwise; nothing else over the picture
    gfx = Gfx_SetupDL_57(gfx);
    gDPSetPrimColor(gfx++, 0, 0, (sTourStop + 1) * 8, (sPopAbVariant >= 0) ? (sPopAbVariant & 31) * 8 : 0,
                    (sPopAbVariant < 0) ? 0 : (sPopAbVariant >= 32) ? 128 : 248, 255);
    gDPFillRectangle(gfx++, 0, 0, 16, 16);
    gDPPipeSync(gfx++);
    *gfxP = gfx;
    return;
#endif

#ifdef FISHMOD_EDGE_AB
    // for fishmod/tools/edge_ab_capture.py: red = 8 * stop number, green 0 (default edge mode) or 248 (the other),
    // blue 248 while ready; nothing else drawn over the picture
    gfx = Gfx_SetupDL_57(gfx);
    gDPSetPrimColor(gfx++, 0, 0, (sTourStop + 1) * 8, (sEdgeAbPhase == 1) ? 248 : 0, (sEdgeAbPhase >= 0) ? 248 : 0,
                    255);
    gDPFillRectangle(gfx++, 0, 0, 16, 16);
    gDPPipeSync(gfx++);
    *gfxP = gfx;
    return;
#endif

    // a dark box at the bottom, like a textbox
    gfx = Gfx_SetupDL_57(gfx);
    gDPSetPrimColor(gfx++, 0, 0, 0, 10, 40, 170);
    gDPSetAlphaDither(gfx++, G_AD_DISABLE);
    gDPSetColorDither(gfx++, G_CD_DISABLE);
    gDPFillRectangle(gfx++, 18, 166, SCREEN_WIDTH - 18, 226);
    gDPPipeSync(gfx++);
#ifdef FISHMOD_TOUR_AUTO
    // for fishmod/tools/tour_capture.py: which stop has settled on screen (red = 10 * stop number), black while gliding
    gDPSetPrimColor(gfx++, 0, 0, (sTourFrame > TOUR_GLIDE + 10) ? (sTourStop + 1) * 8 : 0, 0, 0, 255);
    gDPFillRectangle(gfx++, 0, 0, 16, 16);
    gDPPipeSync(gfx++);
#endif

    GfxPrint_Init(&printer);
    GfxPrint_Open(&printer, gfx);
    GfxPrint_SetColor(&printer, 140, 200, 255, 255);
    GfxPrint_SetPos(&printer, 3, 21);
    GfxPrint_Printf(&printer, "%d/%d %s", sTourStop + 1, (s32)ARRAY_COUNT(sTourStops), stop->title);
    GfxPrint_SetColor(&printer, 255, 255, 255, 255);
    for (i = 0; i < 3; i++) {
        if (stop->lines[i] != NULL) {
            GfxPrint_SetPos(&printer, 3, 23 + i);
            GfxPrint_Printf(&printer, "%s", stop->lines[i]);
        }
    }
    GfxPrint_SetColor(&printer, 255, 255, 120, 255);
    GfxPrint_SetPos(&printer, 18, 27); // (ends at column 36: inside the box, which ends at x 302)
    GfxPrint_Printf(&printer, "A>  B<  stick:look");
    {
        // the frame rate, averaged over 20 frames (the time between graph updates)
        static u32 sSumUsec;
        static s32 sCount;
        static s32 sFpsTenths;

        sSumUsec += (u32)OS_CYCLES_TO_USEC(gGraphUpdatePeriod);
        if (++sCount >= 20) {
            sFpsTenths = (sSumUsec != 0) ? (s32)(20u * 10000000u / sSumUsec) : 0;
            sSumUsec = 0;
            sCount = 0;
        }
        GfxPrint_SetColor(&printer, 255, 255, 255, 220);
        GfxPrint_SetPos(&printer, 31, 2);
        GfxPrint_Printf(&printer, "%2d.%dfps", sFpsTenths / 10, sFpsTenths % 10);
    }
    *gfxP = GfxPrint_Close(&printer);
    GfxPrint_Destroy(&printer);
}
#endif

static s32 sScriptStepIndex;
static s32 sScriptStepFrame;
static s32 sScriptActive;
static s32 sPlayFrames;
static s32 sPlacedPlayer;
static char sDebugLines[FISHMOD_DEBUG_LINES][FISHMOD_DEBUG_LINE_LEN];

s32 gFishmodNoPropCol;


/*
 * The heaps' use over a run, for gdb at its end (x/9wx &gFishmodMem): the system heap's lowest free bytes, lowest
 * largest free block, highest bytes allocated; the same three for the play state's Zelda arena; the system heap's
 * size, the Zelda arena's (free + allocated), and the play frames sampled.
 */
u32 gFishmodMem[9] = { 0xFFFFFFFF, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0xFFFFFFFF, 0, 0, 0, 0 };
extern u32 gSystemHeapSize;
void SystemArena_GetSizes(u32* outMaxFree, u32* outFree, u32* outAlloc);
void ZeldaArena_GetSizes(u32* outMaxFree, u32* outFree, u32* outAlloc);

static void Fishmod_MemSample(void) {
    u32 maxFree, free, alloc;

    SystemArena_GetSizes(&maxFree, &free, &alloc);
    gFishmodMem[0] = MIN(gFishmodMem[0], free);
    gFishmodMem[1] = MIN(gFishmodMem[1], maxFree);
    gFishmodMem[2] = MAX(gFishmodMem[2], alloc);
    ZeldaArena_GetSizes(&maxFree, &free, &alloc);
    gFishmodMem[3] = MIN(gFishmodMem[3], free);
    gFishmodMem[4] = MIN(gFishmodMem[4], maxFree);
    gFishmodMem[5] = MAX(gFishmodMem[5], alloc);
    gFishmodMem[6] = gSystemHeapSize;
    gFishmodMem[7] = free + alloc;
    gFishmodMem[8]++;
}

void Fishmod_DebugBoot(void) {
    sScript.startPos = sScriptStartPos;
    sScript.startYaw = sScriptStartYaw;
    gFishmodNoPropCol = (sScript.flags & FISHMOD_SCRIPT_F_NO_PROPCOL) != 0;
    gSaveContext.save.linkAge = LINK_AGE_CHILD;
    gSaveContext.fileNum = 0xFF;
    Sram_InitDebugSave();
    SET_EVENTCHKINF(EVENTCHKINF_B1); // Lake Hylia's intro cutscene seen: it would take the camera from the tour

    gSaveContext.save.dayTime = sScript.dayTime;
    gSaveContext.save.totalDays = sScript.day;
#ifdef FISHMOD_SHOWCASE
    FISHMOD_SAVE->clearDay = (u16)(gSaveContext.save.totalDays + 1); // (a clear sky, as the vanilla side's)
#endif
    gSaveContext.save.cutsceneIndex = 0;

    // Rod on C-Left, two empty bottles on C-Down / C-Right slots; the lures, and bottles 5 and 6 (one with milk).
    gSaveContext.save.info.inventory.items[SLOT_BOTTLE_1] = ITEM_BOTTLE_EMPTY;
    gSaveContext.save.info.inventory.items[SLOT_BOTTLE_2] = ITEM_BOTTLE_EMPTY;
    INV_SLOT(SLOT_FISHING_ROD) = ITEM_FISHING_POLE;
    INV_SLOT(SLOT_LURE_1) = ITEM_LURE_POND;
    INV_SLOT(SLOT_LURE_2) = ITEM_LURE_SINKING;
    INV_SLOT(SLOT_LURE_3) = ITEM_SINKER;
    INV_SLOT(SLOT_BOTTLE_5) = ITEM_BOTTLE_EMPTY;
    INV_SLOT(SLOT_BOTTLE_6) = ITEM_BOTTLE_MILK_FULL;
    gSaveContext.save.info.equips.buttonItems[1] = ITEM_FISHING_POLE;
    gSaveContext.save.info.equips.cButtonSlots[0] = SLOT_FISHING_ROD;
    gSaveContext.save.info.equips.buttonItems[2] = ITEM_BOTTLE_EMPTY;
    gSaveContext.save.info.equips.cButtonSlots[1] = SLOT_BOTTLE_1;
    gSaveContext.save.info.equips.buttonItems[3] = ITEM_BOTTLE_EMPTY;
    gSaveContext.save.info.equips.cButtonSlots[2] = SLOT_BOTTLE_2;
#ifdef FISHMOD_SCRIPT_WORMS
    // a bottle of worms on C-Down (bottle 1), full
    INV_SLOT(SLOT_BOTTLE_1) = ITEM_BOTTLE_WORM;
    gSaveContext.save.info.equips.buttonItems[2] = ITEM_BOTTLE_WORM;
    FISHMOD_SAVE->bottleFish[0].lengthTenths = FISHMOD_WORMS_PER_BOTTLE;
#endif
    if (sScript.flags & FISHMOD_SCRIPT_F_BUGS) {
        // the slingshot on C-Down (switching to it puts the rod away), bugs in the C-Right bottle
        gSaveContext.save.info.inventory.items[SLOT_SLINGSHOT] = ITEM_SLINGSHOT;
        gSaveContext.save.info.equips.buttonItems[2] = ITEM_SLINGSHOT;
        gSaveContext.save.info.equips.cButtonSlots[1] = SLOT_SLINGSHOT;
        gSaveContext.save.info.inventory.items[SLOT_BOTTLE_2] = ITEM_BOTTLE_BUG;
        gSaveContext.save.info.equips.buttonItems[3] = ITEM_BOTTLE_BUG;
    }

    gSaveContext.buttonStatus[0] = gSaveContext.buttonStatus[1] = gSaveContext.buttonStatus[2] =
        gSaveContext.buttonStatus[3] = gSaveContext.buttonStatus[4] = BTN_ENABLED;
    gSaveContext.save.entranceIndex = sScript.entrance;
#ifdef FISHMOD_JOURNAL_TEST
    // a few catches for the journal pages
    FISHMOD_SAVE->records[FISHMOD_SPECIES_GREENGILL].count = 7;
    FISHMOD_SAVE->records[FISHMOD_SPECIES_GREENGILL].bestTenths = 94;
    FISHMOD_SAVE->records[FISHMOD_SPECIES_HYRULE_BASS].count = 2;
    FISHMOD_SAVE->records[FISHMOD_SPECIES_HYRULE_BASS].bestTenths = 168;
    FISHMOD_SAVE->records[FISHMOD_SPECIES_HYRULE_MINNOW].count = 12;
    FISHMOD_SAVE->records[FISHMOD_SPECIES_HYRULE_MINNOW].bestTenths = 41;
#endif
    if (sScript.flags & FISHMOD_SCRIPT_F_OLD_SAVE) {
        // a file from an old build: the save block at the old place, without the mark; loading it moves it
        {
            FishmodSaveData* old = (FishmodSaveData*)&gSaveContext.save.info.sceneFlags[FISHMOD_SAVE_OLD_SCENE];

            bcopy(FISHMOD_SAVE, old, sizeof(FishmodSaveData));
            bzero(FISHMOD_SAVE, sizeof(FishmodSaveData));
            old->magic = 0;
            old->version = 0;
            Fishmod_InitSaveExtras();
        }
    }
    if (sScript.flags & FISHMOD_SCRIPT_F_ADULT) {
        // adult Link with the Iron Boots and Zora Tunic on (the debug save owns them), for walking the bottom of deep water
        gSaveContext.save.linkAge = LINK_AGE_ADULT;
        gSaveContext.save.info.equips.buttonItems[0] = ITEM_SWORD_MASTER;
        Inventory_ChangeEquipment(EQUIP_TYPE_SWORD, EQUIP_VALUE_SWORD_MASTER);
        Inventory_ChangeEquipment(EQUIP_TYPE_BOOTS, EQUIP_VALUE_BOOTS_IRON);
        Inventory_ChangeEquipment(EQUIP_TYPE_TUNIC, EQUIP_VALUE_TUNIC_ZORA); // no drowning
        Inventory_ChangeEquipment(EQUIP_TYPE_SHIELD, EQUIP_VALUE_SHIELD_HYLIAN);
        SET_EVENTCHKINF(EVENTCHKINF_RESTORED_LAKE_HYLIA); // the lake full, as the test build has it
    }
#ifdef FISHMOD_SCRIPT_DRAINED
    // the lake drained: the Water Temple not beaten (and vanilla's rain over the lake with it)
    CLEAR_EVENTCHKINF(EVENTCHKINF_RESTORED_LAKE_HYLIA);
    CLEAR_EVENTCHKINF(EVENTCHKINF_4A);
#endif
    if (sScript.flags & FISHMOD_SCRIPT_F_EMPTY_ITEMS) {
        // nothing on the item page (the pause-menu mockups draw their own icons on it)
        memset(gSaveContext.save.info.inventory.items, ITEM_NONE, sizeof(gSaveContext.save.info.inventory.items));
        memset(FISHMOD_SAVE->items, ITEM_NONE, sizeof(FISHMOD_SAVE->items));
        gSaveContext.save.info.equips.buttonItems[1] = ITEM_NONE;
        gSaveContext.save.info.equips.cButtonSlots[0] = SLOT_NONE;
        gSaveContext.save.info.equips.buttonItems[2] = gSaveContext.save.info.equips.buttonItems[3] = ITEM_NONE;
        gSaveContext.save.info.equips.cButtonSlots[1] = gSaveContext.save.info.equips.cButtonSlots[2] = SLOT_NONE;
    }
    gSaveContext.respawnFlag = 0;
    gSaveContext.respawn[RESPAWN_MODE_DOWN].entranceIndex = ENTR_LOAD_OPENING;
    gSaveContext.seqId = (u8)NA_BGM_DISABLED;
    gSaveContext.natureAmbienceId = 0xFF;
    gSaveContext.showTitleCard = false;
    gSaveContext.gameMode = GAMEMODE_NORMAL;

    gFishmodBench |= sScript.bench;
#ifdef FISHMOD_TOUCH_TEST
    {
        static const f32 sAt[3] = FISHMOD_TOUCH_TEST;

        gFishmodTouchTest[0] = sAt[0];
        gFishmodTouchTest[1] = sAt[1];
        gFishmodTouchTest[2] = sAt[2];
        gFishmodTouchTest[3] = FISHMOD_TOUCH_SWEEP;
        gFishmodTouchTest[4] = FISHMOD_TOUCH_PERIOD;
    }
#endif
    if (sScript.flags & FISHMOD_SCRIPT_F_ALTEDGE) {
        gFishmodBench |= FISHMOD_BENCH_ALTEDGE; // the props' other edge mode from the start
    }
    sScriptStepIndex = 0;
    sScriptStepFrame = 0;
    sScriptActive = false;
    sPlayFrames = 0;
    sPlacedPlayer = false;
}

/** True if the script spawns its own fish, so the fish object is needed even in scenes without fishing. */
s32 Fishmod_DebugWantsFish(void) {
    return gFishmodStress == 1; // (the fish stress bench: fish in the lab's tank)
}

s32 Fishmod_DebugNormalBoot(void) {
    if (!(sScript.flags & FISHMOD_SCRIPT_F_NORMAL_BOOT)) {
        return false;
    }
    // the script plays from power-on: through the title and file select, and Link is never moved
    sScriptStepIndex = 0;
    sScriptStepFrame = 0;
    sScriptActive = true;
    sPlacedPlayer = true;
    return true;
}

OSTime gFishmodCpuTime[FISHMOD_CPU_MAX];
OSTime gFishmodSect[FISHMOD_SECT_MAX];
u32 gFishmodActorCycles[FISHMOD_ACTOR_IDS];
u8 gFishmodActorCount[FISHMOD_ACTOR_IDS];
u64 gFishmodBgCycles[FISHMOD_ACTOR_IDS];
u32 gFishmodBgCalls[FISHMOD_ACTOR_IDS];
u32 gFishmodCatCycles[FISHMOD_ACTOR_CATS];
#ifndef FISHMOD_HWBENCH
static u32 sLastCpu[FISHMOD_CPU_MAX];
#endif
OSTime gFishmodLastProf[FISHMOD_PROF_MAX]; // the profile timers over the last frame (before they're cleared)
s32 gFishmodBench;                         // FISHMOD_BENCH_* flags (the hardware bench switches things off)
s32 gFishmodScatterDrawn;                  // props drawn in the last frame
u32 gFishmodScatterCacheUsed;     // frames the prop commands were copied from the last (or checked: SCATTER_VERIFY)
u32 gFishmodScatterCacheMismatch; // SCATTER_VERIFY: frames the copy differed from the commands made afresh
u32 gFishmodRspCounters[4]; // sched.c: F3DEX3's counters for the last graphics task
u32 gFishmodPadReadCount;    // padmgr.c: the count register at the last controller read
u32 gFishmodFrameInputCount; // graph.c: the read this frame's input came from
u32 gFishmodLatency[4]; // sched.c, since the frame log's last record: press-to-picture sum (us), the most (us),
                        // pictures, and pictures that went up with another finished frame waiting behind them
u32 gFishmodShown[6]; // sched.c: pictures put on screen, the most refreshes one stayed, refreshes in all (since the
                      // frame log's last record); then the same as running totals: pictures, late ones (held 4+), refreshes
u32 gFishmodRspCountersSet; // sched.c: which set they are (F3DEX3_ALL: 0 plain, 1-3 profiling A-C)
// the memory between the frame buffers that the exact_scenes script's logs take (sys_cfb.c)
#ifdef FISHMOD_STATELOG
const u32 gFishmodExactLogSize = (COLLOG_FRAMES * 8 + FISHMOD_STATELOG * (9 + 4)) * sizeof(u32);
#else
const u32 gFishmodExactLogSize = 0;
#endif
u32* gFishmodGfxLog; // graph.c: each frame's graphics hashes, nine words (the collog script's builds)
u32 gFishmodGfxLogCount;
#ifdef FISHMOD_STATELOG
u32 gFishmodGfxLogMax = FISHMOD_STATELOG;
#else
u32 gFishmodGfxLogMax = 4000;
#endif
u32* gFishmodStateLog; // the state log (FISHMOD_STATELOG): four words a frame: hash, actors, the scene's leg, the frame
u32 gFishmodStateLogCount;
u32 gFishmodExactStop; // graph.c: the frame the exactness check stops the game at (0: none)
volatile u32* gFishmodExactLeg;
TwoHeadGfxArena* gFishmodExactArenas[4]; // that frame's display lists
u32 gFishmodGfxDumpAt = 5; // graph.c: the frame whose whole graphics pool is kept in gFishmodGfxDump
u8* gFishmodGfxDump;
u32 gFishmodScatterCmdTime[2];    // the prop draw's per-frame commands: time (OSTime, low word) and frames
u32 gFishmodScatterCacheDiff[8];  // SCATTER_VERIFY: the last difference (list, index, fresh w0 w1, copied w0 w1, lengths)
OSTime gFishmodProf[FISHMOD_PROF_MAX];
u32 gFishmodProfCount[FISHMOD_PROF_MAX];
u32 gFishmodPcTag; // the PC profile's tag for its samples now (FISHMOD_PCTAG_*)
u32 gFishmodScatterDropped[4];
void* gFishmodScatterDbg[8];
u32 gFishmodScatterHash[128];
#ifdef FISHMOD_HUD_TEST
u8 gFishmodHudTest = 1;
#else
u8 gFishmodHudTest = 0;
#endif
FishmodSetTrace gFishmodSetTrace[FISHMOD_SET_TRACE];
s16 gFishmodLinkTrace[FISHMOD_LINK_TRACE][4];
FishmodPopTest gFishmodPop = { 0.0f, -1, 0, -1.0f, -1.0f };
FishmodPropTest gFishmodPropTest; // props in view left out by the props' caps: budget, see-through, materials; and the most in view
#ifndef FISHMOD_FLAT_TEST_INIT
#define FISHMOD_FLAT_TEST_INIT 0
#endif
s32 gFishmodFlatTest = FISHMOD_FLAT_TEST_INIT;

/**
 * Averages over 60 frames, in tenths of a millisecond: RSP graphics and RDP time, the CPU time of Play_Update,
 * Play_Draw and the fishmod actors, and the whole frame.
 */
#ifndef FISHMOD_STATS_SKIP
#define FISHMOD_STATS_SKIP 600 // frames before the whole-run stats start (scene load, settling)
#endif
static s32 sStatsFrames;

/**
 * The fish profile timers (FISHMOD_PROF): whole-run totals per slot, written to SRAM at 0x7E00 next to the timing
 * stats, for fishmod/tools/read_stats.py --prof.
 */
static void Fishmod_DebugProfile(s32 record) {
    static struct {
        u32 magic; // 'FMPR'
        u32 frames;
        u32 usec[FISHMOD_PROF_MAX];  // microseconds over the run
        u32 calls[FISHMOD_PROF_MAX]; // timed blocks over the run
    } sProf ALIGNED(16); // (these records go to SRAM by DMA, which needs an 8-byte aligned address)
    static OSTime sTotal[FISHMOD_PROF_MAX];
    s32 i;

    // what a timer costs on its own, to subtract from slots that are timed many times a frame
    for (i = 0; i < 8; i++) {
        FISHMOD_PROF(FISHMOD_PROF_CALIBRATE, (void)0);
    }
    if (record) {
        sProf.magic = 0x464D5052;
        sProf.frames++;
        for (i = 0; i < FISHMOD_PROF_MAX; i++) {
            sTotal[i] += gFishmodProf[i];
            sProf.usec[i] = (u32)OS_CYCLES_TO_USEC(sTotal[i]);
            sProf.calls[i] += gFishmodProfCount[i];
        }
        if ((sProf.frames % 60) == 0) {
#ifndef FISHMOD_PLAYLOG // (the play log has the end of SRAM)
            SsSram_ReadWrite(FISHMOD_SRAM_ADDR(FISHMOD_SRAM_PROFILE), &sProf, sizeof(sProf), OS_WRITE);
#endif
        }
    }
    bcopy(gFishmodProf, gFishmodLastProf, sizeof(gFishmodLastProf));
    for (i = 0; i < FISHMOD_PROF_MAX; i++) {
        gFishmodProf[i] = 0;
        gFishmodProfCount[i] = 0;
    }
}

#ifdef FISHMOD_PCPROF
static void PcProf_FrameEnd(void); // (fishmod_debug_pcprof.inc.c: the frame's profile tag and its log record)
#endif
#ifdef FISHMOD_STRESS
// the stress bench's frame tag, for the frame log: bench (1 fish, 2 plants) << 24 | step << 16 | pass << 8 | bit 0:
// a measured frame (after the step settled)
static u32 sStressTag;
#endif

static void Fishmod_DebugTiming(void) {
    static s32 sStatsFull; // a total has reached 32 bits (over an hour): the averages stay as they were then
    static u32 sSum[2 + FISHMOD_CPU_MAX + 1];
    static u32 sShown[2 + FISHMOD_CPU_MAX + 1];
    static s32 sCount;
    s32 i;

    sSum[0] += (u32)OS_CYCLES_TO_USEC(gRSPGfxTimeTotal);
    sSum[1] += (u32)OS_CYCLES_TO_USEC(gRDPTimeTotal);
    for (i = 0; i < FISHMOD_CPU_MAX; i++) {
        sLastCpu[i] = (u32)OS_CYCLES_TO_USEC(gFishmodCpuTime[i]);
        sSum[2 + i] += sLastCpu[i];
        gFishmodCpuTime[i] = 0;
    }
    sSum[2 + FISHMOD_CPU_MAX] += (u32)OS_CYCLES_TO_USEC(gGraphUpdatePeriod);
    if (++sCount >= 60) {
        for (i = 0; i < ARRAY_COUNT(sSum); i++) {
            sShown[i] = sSum[i] / (sCount * 100);
            sSum[i] = 0;
        }
        sCount = 0;
    }
    Fishmod_DebugPrintf(9, "r%d up%d dr%d f%d/%d r%d/%d F%d", sShown[1], sShown[2], sShown[3], sShown[4],
                        sShown[5], sShown[6], sShown[7], sShown[8]);

    // Whole-run averages, written to the end of SRAM every second so the emulator's save file can be read
    // afterwards (fishmod/tools/read_stats.py): exact numbers to compare builds with.
    {
        static struct {
            u32 magic; // 'FMST'
            u32 frames;
            u32 sum[2 + FISHMOD_CPU_MAX + 2]; // microseconds, summed over `frames`
            u32 max[2 + FISHMOD_CPU_MAX + 2]; // worst single frame
        } sStats ALIGNED(16);
        u32 now[2 + FISHMOD_CPU_MAX + 2];

        now[0] = (u32)OS_CYCLES_TO_USEC(gRSPGfxTimeTotal);
        now[1] = (u32)OS_CYCLES_TO_USEC(gRDPTimeTotal);
        for (i = 0; i < FISHMOD_CPU_MAX; i++) {
            now[2 + i] = sLastCpu[i];
        }
        now[2 + FISHMOD_CPU_MAX] = (u32)OS_CYCLES_TO_USEC(gGraphUpdatePeriod);
        now[3 + FISHMOD_CPU_MAX] = (u32)OS_CYCLES_TO_USEC(gRSPAudioTimeTotal);
        for (i = 0; i < ARRAY_COUNT(now); i++) {
            sStatsFull |= (now[i] > 0xFFFFFFFF - sStats.sum[i]);
        }
        if ((sStatsFrames++ >= FISHMOD_STATS_SKIP) && !sStatsFull) {
            sStats.magic = 0x464D5354;
            sStats.frames++;
            for (i = 0; i < ARRAY_COUNT(now); i++) {
                sStats.sum[i] += now[i];
                if (now[i] > sStats.max[i]) {
                    sStats.max[i] = now[i];
                }
            }
            if ((sStats.frames % 60) == 0) {
#ifndef FISHMOD_PLAYLOG // (the play log has the end of SRAM)
                SsSram_ReadWrite(FISHMOD_SRAM_ADDR(FISHMOD_SRAM_STATS), &sStats, sizeof(sStats), OS_WRITE);
#endif
            }
        }
    }
    Fishmod_DebugProfile((sStatsFrames > FISHMOD_STATS_SKIP) && !sStatsFull);
#ifdef FISHMOD_BENCH_AREA
    AreaBench_Sample();
#endif
    {
        // (every 32nd frame: each walks both heaps' blocks, a chain of cache misses, and it's only the run's lowest
        // free memory for gdb; every frame it inflated the benches' CPU times)
        static u32 sMemFrame;

        if ((sMemFrame++ & 31) == 0) {
            Fishmod_MemSample();
        }
    }
#ifdef FISHMOD_PCPROF
    PcProf_FrameEnd(); // (before the frame's sections are cleared)
#endif
    bzero(gFishmodSect, sizeof(gFishmodSect));
    bzero(gFishmodActorCycles, sizeof(gFishmodActorCycles));
    bzero(gFishmodActorCount, sizeof(gFishmodActorCount));
    bzero(gFishmodCatCycles, sizeof(gFishmodCatCycles));
}

s32 Fishmod_DebugRosterCount(void) {
    return sScript.roster;
}

#include "fishmod_debug_playlog.inc.c" // the play log (FISHMOD_PLAYLOG)

#ifdef FISHMOD_RDP_BENCH
static u32 sRdpTag; // (fishmod_debug_rdpbench.inc.c: the frame log's tag)
#endif
#ifdef FISHMOD_INPUTREC
static s32 InputRec_Pump(void);
#endif
#include "fishmod_debug_pcprof.inc.c" // the PC-sampling profiler (FISHMOD_PCPROF)
#include "fishmod_debug_inputrec.inc.c" // the input recorder and its replay (FISHMOD_INPUTREC, FISHMOD_INPUTPLAY)
#include "fishmod_debug_cartcheck.inc.c" // the cart read back by the console (FISHMOD_CARTCHECK)
#include "fishmod_debug_rdpbench.inc.c" // the RDP calibration bench (FISHMOD_RDP_BENCH)

#include "fishmod_debug_vrtime.inc.c" // the VR4300 timing tests (FISHMOD_VRTIME)

#include "fishmod_debug_stress.inc.c" // the stress benches: fish and plants (FISHMOD_STRESS)

// the script's walk: Link is steered (by the camera, as the stick works) toward a point, from frame 60 until there
static s8 sWalkStickX;
static s8 sWalkStickY;
static s32 sWalking;
#ifdef FISHMOD_HWBENCH
static void Watchdog_Start(void);
static void CodeGuard_Update(void);
static volatile u32 sWatchdogBeat;
#endif

#ifdef FISHMOD_SCRIPT
/*
 * State fingerprints for refactoring: every 200 frames after the script starts, a hash of every actor (id, params,
 * position, rotation) to SRAM 0x7A00 ('FHSH', count, 14 hashes). A script run is deterministic in ares (fixed seed,
 * scripted input), so two builds that should behave the same must write the same hashes
 * (fishmod/tools/state_hash.py compares them).
 */
typedef struct FishmodStateHashes {
    u32 magic;
    u32 count;
    u32 hash[14];
} FishmodStateHashes;

static void StateHash_Update(PlayState* play) {
    static FishmodStateHashes sHashes ALIGNED(16);
    static s32 sFrames;
    u32 h = 2166136261u;
    s32 cat;

    if (!sScriptActive || (sHashes.count >= ARRAY_COUNT(sHashes.hash))) {
        return;
    }
    if ((++sFrames % 200) != 0) {
        return;
    }
    for (cat = 0; cat < ACTORCAT_MAX; cat++) {
        Actor* actor;

        for (actor = play->actorCtx.actorLists[cat].head; actor != NULL; actor = actor->next) {
            u32 w[6];
            s32 k;

            w[0] = ((u32)actor->id << 16) | (u16)actor->params;
            bcopy(&actor->world.pos.x, &w[1], sizeof(f32));
            bcopy(&actor->world.pos.y, &w[2], sizeof(f32));
            bcopy(&actor->world.pos.z, &w[3], sizeof(f32));
            w[4] = ((u32)(u16)actor->shape.rot.x << 16) | (u16)actor->shape.rot.y;
            w[5] = (u32)(u16)actor->shape.rot.z;
            for (k = 0; k < 6; k++) {
                h = (h ^ w[k]) * 16777619u;
            }
        }
    }
    sHashes.magic = 0x46485348; // 'FHSH'
    sHashes.hash[sHashes.count++] = h;
    SsSram_ReadWrite(FISHMOD_SRAM_ADDR(FISHMOD_SRAM_HASHES), &sHashes, sizeof(sHashes), OS_WRITE);
}
#endif

#include "fishmod_debug_animcheck.inc.c" // the animation check (FISHMOD_ANIMCHECK)

f32 gFishmodDebugCam[10]; // the last frame's view (eye, at), the active camera, the buttons held: for the emulator

void Fishmod_DebugPlayUpdate(PlayState* play) {
#ifdef FISHMOD_CARTCHECK
    CartCheck_Frame();
#endif
    Player* player = GET_PLAYER(play);

    sPlayFrames++;
    gFishmodDebugCam[0] = play->view.eye.x;
    gFishmodDebugCam[1] = play->view.eye.y;
    gFishmodDebugCam[2] = play->view.eye.z;
    gFishmodDebugCam[3] = play->view.at.x;
    gFishmodDebugCam[4] = play->view.at.y;
    gFishmodDebugCam[5] = play->view.at.z;
    gFishmodDebugCam[6] = play->activeCamId;
    gFishmodDebugCam[7] = play->state.input[0].cur.button;
    gFishmodDebugCam[8] = (player != NULL) ? player->unk_860 : 0;
    gFishmodDebugCam[9] = (player != NULL) ? (f32)(u32)player->actionFunc : 0;
#ifndef FISHMOD_NOTIMERS
    if (((sPlayFrames & 7) == 0) && ((sPlayFrames >> 3) < FISHMOD_LINK_TRACE) && (player != NULL)) {
        s16* t = gFishmodLinkTrace[sPlayFrames >> 3];

        t[0] = (s16)player->actor.world.pos.x;
        t[1] = (s16)player->actor.world.pos.y;
        t[2] = (s16)player->actor.world.pos.z;
        t[3] = player->actor.shape.rot.y;
    }
#endif
#ifdef FISHMOD_SCRIPT
    StateHash_Update(play);
#endif
#if defined(FISHMOD_SCRIPT) && !defined(FISHMOD_NO_RESEED)
    // The game's random numbers seeded again every frame from the frame's number (scripted runs, after Link is
    // placed): how many a frame draws depends on timing (an actor whose object loads a frame sooner or later draws its
    // numbers at another point), so without this one build's speed shifts every number after it, and the scene with
    // it (a Tektite meeting Link elsewhere: frames14's legs 3 and 4 drew another scene than frames13's). Each frame now
    // starts from the same numbers whatever happened before.
    if (sScriptActive) {
        Rand_Seed(0x46495348 ^ ((u32)sPlayFrames * 0x9E3779B1));
    }
#endif
#if defined(F3DEX3_ALL) && defined(FISHMOD_BENCH_PLAY)
    {
        // all four of F3DEX3's builds in one run: each leg drawn by the set (leg + lap) mod 4, so over four laps every
        // set measures every leg (the frame log tags each record with its set)
        void Fishmod_SetUcodeSet(s32 set);

        Fishmod_SetUcodeSet((sPbLeg + sBench.laps) & 3);
    }
#endif
#ifdef FISHMOD_AUDLOG_DELAY
    // the audio check's own test: this build runs slower (about 5 ms of busy work a frame) and must hear the same
    {
        volatile u32 spin;

        for (spin = 0; spin < 60000; spin++) {
        }
    }
#endif
#ifdef FISHMOD_COLLOG
    // the collision log (z_bgcheck.c): each frame's questions and answers as a hash, for comparing two builds
    {
        extern u32* gFishmodColLog;
        extern u32 gFishmodColLogMax;
        void Fishmod_ColLogFrame(u32 frame);

        if (gFishmodColLog == NULL) {
#ifdef FISHMOD_STATELOG
            // (this script's logs don't fit the heap together: these three go to the Expansion Pak's memory between the
            // frame buffers, and the audio driver's sample store gets what they leave: sys_cfb.c)
            gFishmodColLog = (u32*)0x80700000;
#else
            gFishmodColLog = SYSTEM_ARENA_MALLOC(COLLOG_FRAMES * 8 * sizeof(u32), "../fishmod_debug.c", __LINE__);
#endif
            gFishmodColLogMax = (gFishmodColLog != NULL) ? COLLOG_FRAMES : 0;
        }
        if (gFishmodGfxLog == NULL) {
            extern u32* gFishmodGfxLog;

#ifdef FISHMOD_STATELOG
            gFishmodGfxLog = gFishmodColLog + COLLOG_FRAMES * 8;
#else
            gFishmodGfxLog = SYSTEM_ARENA_MALLOC(gFishmodGfxLogMax * 9 * sizeof(u32), "../fishmod_debug.c", __LINE__);
            gFishmodGfxDump = SYSTEM_ARENA_MALLOC(sizeof(GfxPool), "../fishmod_debug.c", __LINE__);
#endif
        }
        Fishmod_ColLogFrame(sPlayFrames);
    }
#endif
#ifdef FISHMOD_STATELOG
    // the state log (the exact_scenes script): each frame's actors as a hash, for comparing two builds
    if (gFishmodStateLog == NULL) {
        gFishmodStateLog = gFishmodGfxLog + gFishmodGfxLogMax * 9;
        // (a frame to stop at, in the ROM's header: exact_check.py stop)
        gFishmodExactLeg = &gFishmodSweepLeg;
        {
            extern s32 gFishmodDmaSync;

            gFishmodDmaSync = true; // (loads don't depend on the time they take: z_std_dma.c)
        }
        osEPiReadIo(gCartHandle, 0x34, &gFishmodExactStop);
    }
    if ((gFishmodStateLog != NULL) && (gFishmodStateLogCount < FISHMOD_STATELOG)) {
        u32* rec = &gFishmodStateLog[gFishmodStateLogCount++ * 4];
        u32 h = 2166136261u;
        u32 n = 0;
        s32 cat;

        for (cat = 0; cat < ACTORCAT_MAX; cat++) {
            Actor* actor;

            for (actor = play->actorCtx.actorLists[cat].head; actor != NULL; actor = actor->next, n++) {
                u8* from[5];
                s32 len[5];
                s32 k;
                s32 i;

                // (no pointers: they move with the code's size)
#define STATELOG_SPAN(n, a, b) from[n] = (u8*)&actor->a, len[n] = (u8*)&actor->b - (u8*)&actor->a
                STATELOG_SPAN(0, id, prev);
                STATELOG_SPAN(1, home, wallPoly);
                STATELOG_SPAN(2, wallBgId, colChkInfo);
                STATELOG_SPAN(3, shape.rot, shape.yOffset);
                STATELOG_SPAN(4, projectedPos, parent);
                for (k = 0; k < 5; k++) {
                    for (i = 0; i < len[k]; i++) {
                        h = (h ^ from[k][i]) * 16777619u;
                    }
                }
            }
        }
        rec[0] = h;
        rec[1] = n;
        rec[2] = (u32)gFishmodSweepLeg;
        rec[3] = sPlayFrames;
    }
#endif
    if ((sScript.flags & FISHMOD_SCRIPT_F_WALK) && (player != NULL) && sPlacedPlayer && (sPlayFrames > 60)) {
        f32 dx = sScript.walkTo.x - player->actor.world.pos.x;
        f32 dz = sScript.walkTo.z - player->actor.world.pos.z;

        sWalking = (SQ(dx) + SQ(dz)) > SQ(30.0f);
        if (sScript.flags & FISHMOD_SCRIPT_F_PROBE) {
            // his highest point while near the probe (a rock's middle): does he step up onto it?
            Vec3f* probe = &sScript.walkProbe;
            static f32 sTop = -32000.0f;
            static f32 sLow = 32000.0f;

            if (SQ(player->actor.world.pos.x - probe->x) + SQ(player->actor.world.pos.z - probe->z) < SQ(30.0f)) {
                sTop = MAX(sTop, player->actor.world.pos.y);
            } else {
                sLow = MIN(sLow, player->actor.world.pos.y);
            }
            Fishmod_DebugPrintf(4, "walk probe: highest near %d, lowest off %d", (s32)sTop, (s32)sLow);
        }
        if (sWalking) {
            s16 rel = Math_Atan2S(dz, dx) - Camera_GetInputDirYaw(GET_ACTIVE_CAM(play));

            sWalkStickX = (s8)(-Math_SinS(rel) * 60);
            sWalkStickY = (s8)(Math_CosS(rel) * 60);
        }
    }
#ifdef FISHMOD_HWBENCH
    sWatchdogBeat = sPlayFrames;
    Watchdog_Start();
#ifdef FISHMOD_CODEGUARD
    // (only when asked: it read 8 KB of code a frame, 1.9% of the CPU in frames5, and pushed the whole data cache out
    // each time, a cost the benches measured as the game's)
    CodeGuard_Update();
#endif
#endif
    Fishmod_DebugTiming();
#ifdef FISHMOD_STRESS
    if (sPlacedPlayer) {
        Stress_Update(play);
    }
#endif
#ifdef FISHMOD_AUDWORLD
    // The audio check's tour of the game (the audlog_world script): the audio isn't the same driver everywhere (11
    // session settings by scene: other reverbs, one of them downsampled; other voice counts, fonts and music), so
    // the check walks one or two scenes of each. Every FISHMOD_AUDWORLD_FRAMES frames, the next entrance; the
    // script's steps (run, roll, swing) go round and round meanwhile.
#ifdef FISHMOD_SWEEP_SCENES
    // The audio sweep's scenes leg (fishmod/docs/audio-sweep.md; the sweep_scenes script): every scene in the
    // entrance table by its first entrance, in the table's order, so a scene added to the game is in the sweep
    // without being added here. FISHMOD_SWEEP_PART of FISHMOD_SWEEP_PARTS: this build's share of the scenes (the
    // parts run side by side in the emulator). gFishmodSweepLeg: the scene being played (0 the start, then the
    // entrance + 1), for the profiler's cut between legs (ARES_CPUPROF_MARK).
    if (sPlacedPlayer && (play->transitionTrigger == TRANS_TRIGGER_OFF) && (play->transitionMode == TRANS_MODE_OFF)) {
        static u8 sSweepSeen[(SCENE_ID_MAX + 7) / 8];
        static s32 sSweepEntrance;
        static s32 sSweepScenes;
        static s32 sAudWorldTimer;
        static u8 sSweepSound;
        static u8 sSweepChildNight;
        static u8 sSweepParts;
        static u8 sSweepPart;
        static u8 sSweepKind;
        static s32 sSweepOver;
        static s32 sSweepCsWait;

        if (!sSweepSound) {
            // The run's options, from the ROM's header (the word at 0x38, which nothing uses: fishmod/tools/
            // audio_sweep.sh writes it), so one build plays every variant and their code sits at the same addresses:
            // bits 0-1 the sound setting (0 stereo, 1 mono, 2 headphones, 3 surround), bit 4 child Link at night
            // (else adult by day), bits 8-15 how many parts the scenes are dealt into (0: one), bits 16-23 which.
            extern s32 gFishmodAudioLockstep;
            u32 opt = 0;

            osEPiReadIo(gCartHandle, 0x38, &opt);
            sSweepSound = true;
            sSweepChildNight = (opt >> 4) & 1;
            sSweepParts = (opt >> 8) & 0xFF;
            sSweepPart = (opt >> 16) & 0xFF;
            sSweepKind = (opt >> 24) & 0xF; // (0 the scenes; else fishmod_debug_sweep.inc.c's legs)
            if (sSweepParts == 0) {
                sSweepParts = 1;
            }
            gSaveContext.soundSetting = opt & 3;
            Audio_SetSoundOutputMode(gSaveContext.soundSetting);
            if (!gFishmodAudioLockstep) {
                // (a run in real time: the RSP's audio on, which the title screen the scripts skip turns on; the
                // lockstep does it at its first tick)
                R_AUDIOMGR_ACTIVITY_LEVEL = 0; /* AUDIOMGR_ACTIVITY_LEVEL_ALL */
            }
        }
        if (sSweepKind != 0) {
            if (sSweepOver || Sweep_Leg(sSweepKind, sSweepParts, sSweepPart)) {
                gFishmodSweepLeg = (++sSweepOver > 20) ? 0xFFFE : 0xFFFF; // (as the scenes' end below)
            }
        } else {
        // (A cutscene the scene opened with plays to its end first: leaving in the middle of one, which a player
        // can't, left the game's cutscene state armed for the next scene, which then loaded as another scene's
        // cutscene and looped on a script that wasn't one; the reference build did the same. One that hasn't ended
        // after two minutes is stopped as the game stops them.)
        if ((sAudWorldTimer >= FISHMOD_AUDWORLD_FRAMES - 1) &&
            ((play->csCtx.state != CS_STATE_IDLE) || (gSaveContext.cutsceneTrigger != 0) ||
             (gSaveContext.save.cutsceneIndex != 0))) {
            if (++sSweepCsWait < 2400) {
                sAudWorldTimer = FISHMOD_AUDWORLD_FRAMES - 2;
            } else {
                gSaveContext.cutsceneTrigger = 0;
                gSaveContext.save.cutsceneIndex = 0;
                play->csCtx.state = CS_STATE_IDLE;
            }
        }
        if (++sAudWorldTimer >= FISHMOD_AUDWORLD_FRAMES) {
            sSweepCsWait = 0;
            while (sSweepEntrance < ENTR_MAX) {
                s32 entrance = sSweepEntrance++;
                s32 scene = gEntranceTable[entrance].sceneId;

                if ((scene == SCENE_MARKET_RUINS) || (scene == -SCENE_MARKET_RUINS)) {
                    continue; // (Link placed through its entrances crashes the scene's load, in
                              // Scene_CommandPlayerEntryList: left out)
                }
#ifdef FISHMOD_SWEEP_FROM
                if (entrance < FISHMOD_SWEEP_FROM) {
                    continue; // (a run taking up where another stopped)
                }
#endif
#ifdef FISHMOD_SWEEP_ONLY
                {
                    // (only these entrances: a recheck of a few scenes)
                    static const s16 sOnly[] = { FISHMOD_SWEEP_ONLY };
                    u32 o;

                    for (o = 0; o < ARRAY_COUNT(sOnly); o++) {
                        if (sOnly[o] == entrance) {
                            break;
                        }
                    }
                    if (o == ARRAY_COUNT(sOnly)) {
                        continue;
                    }
                }
#endif
                if (scene < 0) {
                    scene = -scene;
                }
                if ((scene >= SCENE_ID_MAX) || (sSweepSeen[scene >> 3] & (1 << (scene & 7)))) {
                    continue;
                }
                sSweepSeen[scene >> 3] |= 1 << (scene & 7);
                if ((sSweepScenes++ % sSweepParts) != sSweepPart) {
                    continue;
                }
                sAudWorldTimer = 0;
                gFishmodSweepLeg = entrance + 1;
                if (sSweepChildNight) {
                    play->linkAgeOnLoad = LINK_AGE_CHILD;
                    gSaveContext.save.dayTime = gSaveContext.skyboxTime = CLOCK_TIME(22, 0);
                }
                // (A grotto's way out goes back to where Link dropped in, which the hole he dropped through wrote
                // down. The sweep puts him in a grotto with no hole, so its exit led to entrance 0 at the origin
                // with no start mode: no Navi, and the first Navi message spot he walked into wrote through a null
                // pointer. The return point a hole would have left: Hyrule Field, where the scripts start.)
                gSaveContext.respawn[RESPAWN_MODE_RETURN].entranceIndex = ENTR_HYRULE_FIELD_0;
                gSaveContext.respawn[RESPAWN_MODE_RETURN].roomIndex = 0;
                gSaveContext.respawn[RESPAWN_MODE_RETURN].pos = sScriptStartPos;
                gSaveContext.respawn[RESPAWN_MODE_RETURN].yaw = 0;
                gSaveContext.respawn[RESPAWN_MODE_RETURN].playerParams =
                    PLAYER_PARAMS(PLAYER_START_MODE_GROTTO, PLAYER_START_BG_CAM_DEFAULT); // (as Door_Ana sets it)
                gSaveContext.respawn[RESPAWN_MODE_RETURN].data = 0;
                play->nextEntranceIndex = entrance;
                play->transitionTrigger = TRANS_TRIGGER_START;
                play->transitionType = TRANS_TYPE_FADE_BLACK;
                break;
            }
            if ((sSweepEntrance >= ENTR_MAX) && (sAudWorldTimer >= FISHMOD_AUDWORLD_FRAMES + 20)) {
                gFishmodSweepLeg = 0xFFFE; // (and the profiler has saved a cut named 65535: the runner's sign to stop)
            } else if ((sSweepEntrance >= ENTR_MAX) && (sAudWorldTimer >= FISHMOD_AUDWORLD_FRAMES)) {
                gFishmodSweepLeg = 0xFFFF; // (the last scene's time is up: the sweep's end)
                {
                    extern s32 gFishmodBenchDone;

                    gFishmodBenchDone = true; // (on the console: the frame log's last counts, then FISHMOD-DONE)
                }
            }
        }
        }
    }
#else
    if (sPlacedPlayer && (play->transitionTrigger == TRANS_TRIGGER_OFF) && (play->transitionMode == TRANS_MODE_OFF)) {
        static const s16 sAudWorldEntrances[] = { FISHMOD_AUDWORLD_ENTRANCES };
        static s32 sAudWorldIndex;
        static s32 sAudWorldTimer;

        if ((++sAudWorldTimer >= FISHMOD_AUDWORLD_FRAMES) && (sAudWorldIndex < (s32)ARRAY_COUNT(sAudWorldEntrances))) {
            sAudWorldTimer = 0;
            play->nextEntranceIndex = sAudWorldEntrances[sAudWorldIndex++];
            play->transitionTrigger = TRANS_TRIGGER_START;
            play->transitionType = TRANS_TYPE_FADE_BLACK;
        }
    }
#endif
#endif
#ifdef FISHMOD_PCPROF
    PcProf_Update();
#endif
#ifdef FISHMOD_VRTIME
    Vrtime_Update();
#endif
#ifdef FISHMOD_PLAYLOG
    Fishmod_PlayLog(play);
#endif

    // Wait for the scene transition to finish, then place Link at the test spot and start the script.
    if (!sPlacedPlayer && (player != NULL) && (sPlayFrames > 20) && (play->transitionTrigger == TRANS_TRIGGER_OFF) &&
        (play->transitionMode == TRANS_MODE_OFF)) {
#ifndef FISHMOD_AUDWORLD // (the audio check's tour starts where each entrance puts him)
        player->actor.world.pos = player->actor.prevPos = player->actor.home.pos = sScript.startPos;
        player->actor.shape.rot.y = player->actor.world.rot.y = player->yaw = sScript.startYaw;
#endif
        sPlacedPlayer = true;
#ifdef FISHMOD_STRESS
        Stress_Place(play, player);
#endif
#ifdef FISHMOD_SCRIPT
        sScriptActive = true;
        // the same random numbers every run, so benchmark runs of different builds start alike
        Rand_Seed(0x46495348);
#endif
        if (sScript.flags & FISHMOD_SCRIPT_F_RELEASE) {
            // a fish with known looks in the first bottle, poured into the water ahead (the fish that appears
            // reports its looks: they must match)
            FISHMOD_SAVE->bottleFish[0].species = FISHMOD_SPECIES_SANKE_CARP + 1;
            FISHMOD_SAVE->bottleFish[0].lengthTenths = 180;
            FISHMOD_SAVE->bottleFish[0].look = 0xAB;
            gSaveContext.save.info.inventory.items[SLOT_BOTTLE_1] = ITEM_BOTTLE_FISH;
            Fishmod_ReleaseBottleFish(play, SLOT_BOTTLE_1, &sScript.releaseAt, player->actor.shape.rot.y);
        }
#ifdef FISHMOD_SCRIPT_DPAD
        {
            // the D-pad set up by the script (up, down, left, right; this age)
            static const u8 sDpad[4] = FISHMOD_SCRIPT_DPAD;

            bcopy(sDpad, FISHMOD_SAVE->dpad[gSaveContext.save.linkAge == LINK_AGE_CHILD], 4);
        }
#endif
        if (sScript.flags & FISHMOD_SCRIPT_F_HIVE) {
            // a beehive just in front of Link, low enough for the sword
            Actor_Spawn(&play->actorCtx, play, ACTOR_OBJ_COMB,
                        player->actor.world.pos.x + Math_SinS(player->actor.shape.rot.y) * 28.0f,
                        player->actor.world.pos.y + 18.0f,
                        player->actor.world.pos.z + Math_CosS(player->actor.shape.rot.y) * 28.0f, 0, 0, 0, 0xFF02);
        }
    }

#ifdef FISHMOD_VIEW
#ifndef FISHMOD_VIEW_START
#define FISHMOD_VIEW_START 40 // frames before the fixed camera takes over (Link can't act while it's on)
#endif
    if (sPlacedPlayer && (sPlayFrames > FISHMOD_VIEW_START)) {
        Fishmod_ViewUpdate(play);
    }
#endif
#if defined(FISHMOD_BENCH_AREA)
    if (sPlacedPlayer && (sPlayFrames > 40)) {
        Fishmod_AreaBenchUpdate(play);
    }
#elif defined(FISHMOD_BENCH_PLAY)
    if (sPlacedPlayer && (sPlayFrames > 40)) {
        Fishmod_PlayBenchUpdate(play);
    }
#elif defined(FISHMOD_TOUR)
    if (sPlacedPlayer && (sPlayFrames > 40)) {
        Fishmod_TourUpdate(play);
    }
#endif
#ifdef FISHMOD_PHOTO
    if (sPlacedPlayer && (sPlayFrames > 60)) {
        Fishmod_PhotoUpdate(play);
    }
#endif
#ifdef FISHMOD_ANIM_STUDIO
    if (sPlacedPlayer && (sPlayFrames > 60)) {
        Fishmod_StudioUpdate(play);
    }
#endif
#ifdef FISHMOD_ANIMCHECK
    if (sPlacedPlayer && (sPlayFrames > 80)) {
        // only the actor checked drawn, on a plain backdrop, the clock and the light held
        gFishmodPhoto.active = true;
#ifdef FISHMOD_ANIMCHECK_ACTOR
        gTimeSpeed = 0;
        Ac_ActorDrive(play, player);
#else
        gFishmodAnimCheck.active = true;
#endif
        play->envCtx.skyboxDisabled = true;
        play->envCtx.sunMoonDisabled = true;
        Interface_ChangeHudVisibilityMode(HUD_VISIBILITY_NOTHING);
    }
#endif

    Fishmod_DebugPrintf(0, "F%d S%d/%d c%d l%d t%02d:%02d s%d", sPlayFrames, sScriptStepIndex,
                        sScript.numSteps, gFishmodRodInfo.caught, gFishmodRodInfo.lost,
                        (s32)gSaveContext.save.dayTime * 24 / 0x10000,
                        (s32)gSaveContext.save.dayTime * 24 * 60 / 0x10000 % 60, gTimeSpeed);
    if (player != NULL) {
        Fishmod_DebugPrintf(1, "P %d %d %d y%04X ovl%08X", (s32)player->actor.world.pos.x,
                            (s32)player->actor.world.pos.y, (s32)player->actor.world.pos.z,
                            (u16)player->actor.shape.rot.y, (u32)gActorOverlayTable[ACTOR_EN_FISHMOD].loadedRamAddr);
    }
    if (0) {
        Fishmod_DebugPrintf(1, "P %d %d %d y%04X", (s32)player->actor.world.pos.x, (s32)player->actor.world.pos.y,
                            (s32)player->actor.world.pos.z, (u16)player->actor.shape.rot.y);
    }
}

void Fishmod_AutoplayInput(GameState* gameState, Input* inputs) {
    Input* input = &inputs[0];
    FishmodAutoplayStep* step;

    sPadPrev = sPadRead;
    sPadRead = input->cur;
    if (sWalking) {
        Fishmod_InjectPad(input, 0, sWalkStickX, sWalkStickY);
        input->press.stick_x = input->press.stick_y = 0;
        return;
    }
#ifdef FISHMOD_BENCH_PLAY
    if (PlayBench_Input(input)) {
        return;
    }
#endif
#ifdef FISHMOD_BENCH_AREA
    if (AreaBench_Input(input)) {
        return;
    }
#endif
#ifdef FISHMOD_TOUR
    // the tour has the controller: Link stands still
    if (sTourCamId != SUB_CAM_ID_DONE) {
        sTourPress |= input->press.button;
        sTourStickX = input->cur.stick_x;
        sTourStickY = input->cur.stick_y;
        input->cur.button = input->press.button = input->rel.button = 0;
        input->cur.stick_x = input->cur.stick_y = 0;
        input->rel.stick_x = input->rel.stick_y = 0;
        input->press.stick_x = input->press.stick_y = 0;
        sPadRead = input->cur;
        return;
    }
#endif

#include "fishmod_debug_angler.inc.c" // the auto-angler (FISHMOD_AUTO_ANGLER)

    if (!sScriptActive) {
        return;
    }

    if (sScriptStepIndex >= sScript.numSteps) {
#ifdef FISHMOD_AUDWORLD
        sScriptStepIndex = 0; // (the tour's steps go round)
        sScriptStepFrame = 0;
#else
        sScriptActive = false;
        return;
#endif
    }

    step = &sScript.steps[sScriptStepIndex];
    if (step->untilPause != 0) {
        if ((gameState->main == Play_Main) && (((PlayState*)gameState)->pauseCtx.state == step->untilPause - 1)) {
            sScriptStepFrame = 0;
            sScriptStepIndex++;
            return;
        }
        Fishmod_InjectPad(input, ((sScriptStepFrame++ % step->frames) == 0) ? step->button : 0, input->cur.stick_x,
                          input->cur.stick_y);
        return;
    }
    if (sScript.flags & FISHMOD_SCRIPT_F_NORMAL_BOOT) {
        // what the last scripted button press met: which step, and the pause menu's state then
        static u16 sLastButton;
        static s32 sLastStep;
        static s32 sLastPause;

        if (step->button != 0) {
            sLastButton = step->button;
            sLastStep = sScriptStepIndex;
            sLastPause = (gameState->main == Play_Main) ? ((PlayState*)gameState)->pauseCtx.state * 100 +
                                                              ((PlayState*)gameState)->pauseCtx.mainState
                                                        : -1;
        }
        Fishmod_DebugPrintf(3, "step %d/%d btn %04X@%d pause %d now %d", sScriptStepIndex,
                            sScript.numSteps, sLastButton, sLastStep, sLastPause,
                            (gameState->main == Play_Main) ? ((PlayState*)gameState)->pauseCtx.state * 100 +
                                                                 ((PlayState*)gameState)->pauseCtx.mainState
                                                           : -1);
    }

    Fishmod_InjectPad(input, step->button, step->stickX, step->stickY);
    input->press.stick_x = input->cur.stick_x - input->prev.stick_x;
    input->press.stick_y = input->cur.stick_y - input->prev.stick_y;

    if (step->inPlay) {
        // only frames where Play ran since the last call count
        static s32 sLastPlayFrames;

        if (sPlayFrames == sLastPlayFrames) {
            return;
        }
        sLastPlayFrames = sPlayFrames;
    }
    if (++sScriptStepFrame >= step->frames) {
        sScriptStepFrame = 0;
        sScriptStepIndex++;
    }
}


#ifdef FISHMOD_HWBENCH
/**
 * The watchdog: a thread of its own that wakes every 2 seconds and checks the game's frames are still going. If none
 * has passed for 10 seconds (a hang, an endless loop, the graphics waiting forever) it writes to SRAM 0x7B00 ('FSTL')
 * where the graphics thread is (its pc, ra, sp and the top of its stack) and what the bench was doing, once. A crash
 * is caught by the fault handler instead (Fishmod_DebugFault), but this also catches what never faults.
 */
extern OSThread sGraphThread;

static OSThread sWatchdogThread;
static u64 sWatchdogStack[0x400 / sizeof(u64)];
static OSMesgQueue sWatchdogQueue;
static OSMesg sWatchdogMsg;
static OSTimer sWatchdogTimer;
static volatile u32 sWatchdogBeat; // play frames, counted by Fishmod_DebugPlayUpdate

/**
 * The code guard (the four-way bench crashed on the console with the game's own code overwritten in RAM, at physical
 * 0x19EE0, and not in ares). Two checks:
 * - a CPU watchpoint on that address: a store there stops the game at once ("Watchpoint" on the crash screen, its
 *   PC the store);
 * - checksums of the code's text in 256-byte blocks, CODEGUARD_STEP bytes checked a frame (all of it every few
 *   seconds): a change made by anything else (the RSP's or the RDP's writes, a DMA) is caught the next time round.
 *   The changed block's contents, the frame and the bench's place go to SRAM ('FCOD', hwbench_report.py prints it),
 *   then the game stops with a message.
 */
#define CODEGUARD_BLOCK 256
#define CODEGUARD_STEP 0x2000
#define CODEGUARD_WATCH 0x19EE0 // (physical; WatchLo: the doubleword, W = stores)

extern u8 _codeSegmentDataStart[]; // (the text's end)

static u32 sCodeGuardSum[0x110000 / CODEGUARD_BLOCK];
static u32 sCodeGuardBlocks;
static u32 sCodeGuardNext;

static u32 CodeGuard_Sum(const u32* w) {
    u32 h = 0;
    s32 i;

    for (i = 0; i < CODEGUARD_BLOCK / 4; i++) {
        h = ((h << 5) | (h >> 27)) ^ w[i];
    }
    return h;
}

static void CodeGuard_Update(void) {
    static struct {
        u32 magic; // 'FCOD'
        u32 frame;
        u32 bench[6]; // as the fault record
        u32 addr;     // the block that changed
        u32 was;      // its checksum at the start
        u32 now;
        u32 words[CODEGUARD_BLOCK / 4];
    } sRec ALIGNED(16);
    u32 start = (u32)_codeSegmentStart; // (its text comes first)
    s32 n;

    if (sCodeGuardBlocks == 0) {
        u32 b;

        sCodeGuardBlocks = MIN(((u32)_codeSegmentDataStart - start) / CODEGUARD_BLOCK, ARRAY_COUNT(sCodeGuardSum));
        for (b = 0; b < sCodeGuardBlocks; b++) {
            sCodeGuardSum[b] = CodeGuard_Sum((const u32*)(start + b * CODEGUARD_BLOCK));
        }
        {
            u32 watch = (CODEGUARD_WATCH & ~7) | 1;

            // (WatchHi: the address's upper bits, 0; then WatchLo. setwatchlo.s isn't linked: mtc0 here)
            __asm__ volatile("mtc0 $0, $19\n\tmtc0 %0, $18\n\tnop\n\tnop" : : "r"(watch));
        }
        return;
    }
    for (n = 0; n < CODEGUARD_STEP / CODEGUARD_BLOCK; n++) {
        u32 b = sCodeGuardNext;
        u32 now = CodeGuard_Sum((const u32*)(start + b * CODEGUARD_BLOCK));

        sCodeGuardNext = (b + 1 < sCodeGuardBlocks) ? b + 1 : 0;
        if (now != sCodeGuardSum[b]) {
            static char sMsg[40];

            sRec.magic = 0x46434F44;
            sRec.frame = sPlayFrames;
#ifdef FISHMOD_BENCH_PLAY
            sRec.bench[0] = sBench.laps;
            sRec.bench[1] = sPbLeg;
            sRec.bench[2] = sPbBlock;
            sRec.bench[3] = sPbState;
            sRec.bench[4] = sPbFrame;
#endif
            sRec.bench[5] = sPlayFrames;
            sRec.addr = start + b * CODEGUARD_BLOCK;
            sRec.was = sCodeGuardSum[b];
            sRec.now = now;
            bcopy((void*)sRec.addr, sRec.words, CODEGUARD_BLOCK);
            SsSram_ReadWrite(FISHMOD_SRAM_ADDR(FISHMOD_SRAM_CODEGUARD), &sRec, sizeof(sRec), OS_WRITE);
#ifdef FISHMOD_PCPROF
            {
                // and over USB (the morning runner's debug log): the block as it is now, so what wrote it can be told
                // from its contents (samples, pixels, display list commands...)
                static char sLine[64 + CODEGUARD_BLOCK * 9 / 4];
                char* o = sLine;
                s32 k;

                o += sprintf(o, "FISHMOD-CODEGUARD %08X frame %u:", (u32)sRec.addr, sPlayFrames);
                for (k = 0; k < CODEGUARD_BLOCK / 4; k++) {
                    o += sprintf(o, " %08X", sRec.words[k]);
                }
                sprintf(o, "\n");
                Sc64_UsbText(sLine);
            }
#endif
            sprintf(sMsg, "code changed at %08X", (u32)sRec.addr);
            Fault_AddHungupAndCrashImpl(sMsg, "(code guard; SRAM FCOD)");
        }
    }
}

static void Watchdog_Entry(void* arg) {
    static struct {
        u32 magic; // 'FSTL'
        u32 beat;  // play frames when it stopped
        u32 pc;
        u32 ra;
        u32 sp;
        u32 sr;
        u32 bench[6]; // play bench: lap, leg, block, state, frame, play frames
        u32 stack[48];
    } sRec ALIGNED(16);
    u32 last = 0;
    s32 still = 0;
    s32 done = false;
    OSMesg msg;
    s32 i;

    while (true) {
        osRecvMesg(&sWatchdogQueue, &msg, OS_MESG_BLOCK);
        if (done) {
            continue;
        }
        if (sWatchdogBeat != last) {
            last = sWatchdogBeat;
            still = 0;
            continue;
        }
        if (++still < 5) {
            continue;
        }
        sRec.magic = 0x4653544C;
        sRec.beat = last;
        sRec.pc = sGraphThread.context.pc;
        sRec.ra = (u32)sGraphThread.context.ra;
        sRec.sp = (u32)sGraphThread.context.sp;
        sRec.sr = sGraphThread.context.sr;
#ifdef FISHMOD_BENCH_PLAY
        sRec.bench[0] = sBench.laps;
        sRec.bench[1] = sPbLeg;
        sRec.bench[2] = sPbBlock;
        sRec.bench[3] = sPbState;
        sRec.bench[4] = sPbFrame;
#elif defined(FISHMOD_BENCH_AREA)
        sRec.bench[0] = sArea.laps;
        sRec.bench[1] = sAreaSpot;
        sRec.bench[2] = sAreaVariant;
        sRec.bench[4] = sAreaFrame;
#endif
        sRec.bench[5] = last;
        for (i = 0; i < ARRAY_COUNT(sRec.stack); i++) {
            u32 addr = sRec.sp + i * 4;

            // the graphics thread's stack (it's in RDRAM; anything else is left out)
            sRec.stack[i] = ((addr >= 0x80000000) && (addr < 0x80800000)) ? *(u32*)addr : 0;
        }
        SsSram_ReadWrite(FISHMOD_SRAM_ADDR(FISHMOD_SRAM_STALL), &sRec, sizeof(sRec), OS_WRITE);
        done = true;
    }
}

static void Watchdog_Start(void) {
    static s32 sStarted;

    if (sStarted) {
        return;
    }
    sStarted = true;
    osCreateMesgQueue(&sWatchdogQueue, &sWatchdogMsg, 1);
    osCreateThread(&sWatchdogThread, 99, Watchdog_Entry, NULL, (u8*)sWatchdogStack + sizeof(sWatchdogStack), 120);
    osStartThread(&sWatchdogThread);
    osSetTimer(&sWatchdogTimer, OS_USEC_TO_CYCLES(2000000), OS_USEC_TO_CYCLES(2000000), &sWatchdogQueue, NULL);
}
#endif

/**
 * A crash or a hang, written to SRAM 0x7C00 for hwbench_report.py: the thread and where it stopped, what the bench
 * was doing, and a hang's message. The console shows the crash screen only after a button combination, so without
 * this a crash on the hardware is just a frozen picture.
 */
struct Actor* gFishmodDrawingActor;
u32 gFishmodRigCheck[16 * 4]; // fishmod_rig.c: (raw start, raw end, cleaned start, cleaned end) per rig list built
u32 gFishmodRigCheckCount;    // (in code, not the overlay: the checker finds them by the ELF's addresses)
s32 gFishmodBenchDone = false;

/*
 * The map of loaded overlays, for a profiler outside the game (ares's ARES_CPUPROF_OVL, fishmod/tools/sysprof.py): an
 * overlay's code runs wherever it was loaded this time, and the map says what's where, so its time is counted at the
 * addresses the ELF has for it. Kept by Overlay_Load: the newest load first out of any that overlap (an overlay freed
 * stays listed until something is loaded over it; its code isn't run meanwhile).
 */
#define OVLMAP_MAX 500
struct {
    u32 gen; // changes with the map
    u32 count;
    struct {
        u32 ram, size, vram;
    } e[OVLMAP_MAX];
} gFishmodOvlMap;

void Fishmod_OverlayLoaded(void* vramStart, void* ram, u32 size) {
    u32 lo = (u32)ram;
    u32 hi = lo + size;
    u32 i;
    u32 n = 0;

    for (i = 0; i < gFishmodOvlMap.count; i++) {
        if ((gFishmodOvlMap.e[i].ram < hi) && (gFishmodOvlMap.e[i].ram + gFishmodOvlMap.e[i].size > lo)) {
            continue; // (loaded over)
        }
        gFishmodOvlMap.e[n++] = gFishmodOvlMap.e[i];
    }
    if (n >= OVLMAP_MAX) {
        // (full of overlays long freed: the oldest goes)
        bcopy(&gFishmodOvlMap.e[1], &gFishmodOvlMap.e[0], (OVLMAP_MAX - 1) * sizeof(gFishmodOvlMap.e[0]));
        n = OVLMAP_MAX - 1;
    }
    gFishmodOvlMap.e[n].ram = lo;
    gFishmodOvlMap.e[n].size = size;
    gFishmodOvlMap.e[n].vram = (u32)vramStart;
    gFishmodOvlMap.count = n + 1;
    gFishmodOvlMap.gen++;
}
#ifdef FISHMOD_AUDLOG
s32 gFishmodAudioLockstep = true; // the audio check: from boot (audio_thread_manager.c)
#else
s32 gFishmodAudioLockstep = false;
#endif

/**
 * Before the audio thread starts (main.c). The audio sweep's runs in real time (fishmod/docs/audio-sweep.md): bit 5
 * of the run's options (the word at 0x38 of the ROM's header) leaves the audio at the game's own timing, as shipped,
 * so the code the lockstep goes around is played too (the retrace handlers, the audio interface's own length);
 * bit 6 then has the updates built ahead and bit 7 the RSP tasks sent early (--expak; audio/internal/thread.c).
 */
void Fishmod_SweepEarly(void) {
#ifdef FISHMOD_AUDLOG
    u32 opt = 0;

    osEPiReadIo(gCartHandle, 0x38, &opt);
    if (opt & 0x20) {
        extern u8 gFishmodAudioAhead;

        gFishmodAudioLockstep = false;
        gFishmodAudioAhead = (opt >> 6) & 1;
#if FISHMOD_EXPAK
        {
            extern u8 gFishmodAudioLazy;

            gFishmodAudioLazy = (opt >> 7) & 1;
        }
#endif
    }
#endif
}
#if defined(FISHMOD_HWBENCH) || defined(FISHMOD_PCPROF)
s32 gFishmodTimingAsShipped = true;
#else
s32 gFishmodTimingAsShipped = false;
#endif

void Fishmod_DebugFault(OSThread* thread, const char* exp1, const char* exp2) {
    static struct {
        u32 magic; // 'FFLT'
        u32 kind;  // 1: crash, 2: hang
        u32 thread;
        u32 pc;
        u32 cause;
        u32 badvaddr;
        u32 ra;
        u32 sp;
        u32 bench[6]; // play bench: lap, leg, block, state, frame, play frames
        char text[64]; // a hang's two messages
        s16 drawId;    // the actor last given to Actor_Draw (-1: none): its id, params and where it was
        s16 drawParams;
        s32 drawPos[3];
    } sRec ALIGNED(16);
    s32 i = 0;

    sRec.magic = 0x46464C54;
    sRec.kind = (thread != NULL) ? 1 : 2;
    sRec.thread = (thread != NULL) ? thread->id : osGetThreadId(NULL);
    if (thread != NULL) {
        sRec.pc = thread->context.pc;
        sRec.cause = thread->context.cause;
        sRec.badvaddr = thread->context.badvaddr;
        sRec.ra = (u32)thread->context.ra;
        sRec.sp = (u32)thread->context.sp;
    }
#ifdef FISHMOD_BENCH_PLAY
    sRec.bench[0] = sBench.laps;
    sRec.bench[1] = sPbLeg;
    sRec.bench[2] = sPbBlock;
    sRec.bench[3] = sPbState;
    sRec.bench[4] = sPbFrame;
#elif defined(FISHMOD_BENCH_AREA)
    sRec.bench[0] = sArea.laps;
    sRec.bench[1] = sAreaSpot;
    sRec.bench[2] = sAreaVariant;
    sRec.bench[4] = sAreaFrame;
#endif
    sRec.bench[5] = sPlayFrames;
    sRec.drawId = (gFishmodDrawingActor != NULL) ? gFishmodDrawingActor->id : -1;
    sRec.drawParams = (gFishmodDrawingActor != NULL) ? gFishmodDrawingActor->params : 0;
    if (gFishmodDrawingActor != NULL) {
        f32* p = &gFishmodDrawingActor->world.pos.x;
        s32 k;

        // (a float out of an int's range, or a NaN, would trap again here: those are written as 0x7FFFFFFF)
        for (k = 0; k < 3; k++) {
            sRec.drawPos[k] = ((p[k] > -1.0e9f) && (p[k] < 1.0e9f)) ? (s32)p[k] : 0x7FFFFFFF;
        }
    }
    {
        const char* parts[2];
        s32 p;

        parts[0] = exp1;
        parts[1] = exp2;
        for (p = 0; p < 2; p++) {
            const char* c = parts[p];

            while ((c != NULL) && (*c != '\0') && (i < (s32)sizeof(sRec.text) - 2)) {
                sRec.text[i++] = *c++;
            }
            sRec.text[i++] = '|';
        }
        sRec.text[MIN(i, (s32)sizeof(sRec.text) - 1)] = '\0';
    }
    SsSram_ReadWrite(FISHMOD_SRAM_ADDR(FISHMOD_SRAM_FAULT), &sRec, sizeof(sRec), OS_WRITE);
}

void Fishmod_DebugPrintf(s32 line, const char* fmt, ...) {
    va_list args;
    char buf[128];

    if ((line < 0) || (line >= FISHMOD_DEBUG_LINES)) {
        return;
    }
#ifndef FISHMOD_SCREEN_TEXT
    return; // (nothing is drawn: nothing formatted either)
#endif
#ifdef FISHMOD_PCPROF
    // the profile build: only the profiler's own line (the others' formatting every frame skews the profile)
    if (line != 5) {
        return;
    }
#endif

    va_start(args, fmt);
    vsprintf(buf, fmt, args);
    va_end(args);

    buf[FISHMOD_DEBUG_LINE_LEN - 1] = '\0';
    bcopy(buf, sDebugLines[line], FISHMOD_DEBUG_LINE_LEN);
}

void Fishmod_DebugDrawText(GameState* gameState, Gfx** gfxP) {
    GfxPrint printer;
    s32 i;

    if (gFishmodPhoto.active) {
        return;
    }
#ifdef FISHMOD_PLAYLOG
    return; // played as the test build: the frame counter only
#endif
    if (sScript.flags & FISHMOD_SCRIPT_F_NOTEXT) {
        return; // clean screenshots (the pause-menu mockups)
    }
#ifdef FISHMOD_COLLOG
    return; // the graphics log (graph.c) must not see the timings this text shows: they change with the code's speed
#endif
#if defined(FISHMOD_BENCH_PLAY) || defined(FISHMOD_BENCH_AREA)
    if (!sTourDebugText
#if defined(FISHMOD_PCPROF_NORING) || defined(FISHMOD_FRAMELOG_NOSEND) || defined(FISHMOD_FAKE_SC64)
        && false // (the console bisection's ROMs: their frame counter shows)
#endif
    ) {
        return; // the bench as played: nothing over the frames being timed until it's done
    }
#endif
#ifdef FISHMOD_TOUR
    if (sTourCamId != SUB_CAM_ID_DONE) {
        Fishmod_TourDraw(gfxP);
        if (!sTourDebugText) {
            return;
        }
    }
#endif

#ifndef FISHMOD_SCREEN_TEXT
    // Nothing over the picture: the debug lines are for a script that asks for them (FISHMOD_SCREEN_TEXT). What a run
    // has to say goes over the SummerCart64's USB as text, read on the PC (`sc64deployer debug`).
    (void)printer;
    (void)i;
    return;
#else
    GfxPrint_Init(&printer);
    GfxPrint_Open(&printer, *gfxP);
    GfxPrint_SetColor(&printer, 255, 255, 100, 255);

    for (i = 0; i < FISHMOD_DEBUG_LINES; i++) {
        if (sDebugLines[i][0] != '\0') {
            GfxPrint_SetPos(&printer, 2, 18 + i);
            GfxPrint_Printf(&printer, "%s", sDebugLines[i]);
        }
    }

    *gfxP = GfxPrint_Close(&printer);
    GfxPrint_Destroy(&printer);
#endif
}

#endif

#if FISHMOD_DEBUG
/**
 * How many of the static collision lookup's nodes a scene used, of how many it had (BgCheck_Allocate), written to
 * SRAM 0x7D00 ('FMCO', then scene, used, max) as each scene loads: the extra rock collision must leave room, since
 * running out has no check outside debug builds.
 */
void Fishmod_DebugColNodes(s32 sceneId, s32 used, s32 max) {
    static u32 sRec[4] ALIGNED(16);

    sRec[0] = 0x464D434F;
    sRec[1] = sceneId;
    sRec[2] = used;
    sRec[3] = max;
    SsSram_ReadWrite(FISHMOD_SRAM_ADDR(FISHMOD_SRAM_COLLISION), sRec, sizeof(sRec), OS_WRITE);
}
#endif
