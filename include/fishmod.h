#ifndef FISHMOD_H
#define FISHMOD_H

#include "ultra64.h"
#include "libu64/pad.h"
#include "z_math.h"

struct GameState;
struct PlayState;
struct GfxPrint;

#ifndef FISHMOD_DEBUG
#define FISHMOD_DEBUG 0
#endif

#include "fishmod_species_ids.h"

/* Species data (generated from fishmod/data/species.json, see fishmod_species.c) */

typedef enum FishmodBaseModel {
    /* 0 */ FISHMOD_BASE_BASS,
    /* 1 */ FISHMOD_BASE_LOACH,
    /* 2 */ FISHMOD_BASE_JABU,
    /* 3 */ FISHMOD_BASE_SMALL // the generic fish from gameplay_keep (the one you can put in a bottle)
} FishmodBaseModel;

typedef enum FishmodDepth {
    /* 0 */ FISHMOD_DEPTH_SURFACE,
    /* 1 */ FISHMOD_DEPTH_MID,
    /* 2 */ FISHMOD_DEPTH_BOTTOM
} FishmodDepth;

// Bit index in FishmodSpecies.activeTimes
typedef enum FishmodTimeOfDay {
    /* 0 */ FISHMOD_TIME_DAWN,
    /* 1 */ FISHMOD_TIME_DAY,
    /* 2 */ FISHMOD_TIME_DUSK,
    /* 3 */ FISHMOD_TIME_NIGHT
} FishmodTimeOfDay;

typedef enum FishmodBait {
    /* 0 */ FISHMOD_BAIT_NONE,
    /* 1 */ FISHMOD_BAIT_BEE_LARVA,
    /* 2 */ FISHMOD_BAIT_BUG,
    /* 3 */ FISHMOD_BAIT_WORM,
    /* 4 */ FISHMOD_BAIT_CORAL_EARRING,
    /* 5 */ FISHMOD_BAIT_FISH,
    // the lures (vanilla's Fishing Pond's two): what's on the hook while one is the rig (FishmodRig)
    /* 6 */ FISHMOD_BAIT_LURE_POND,    // the pond's own lure: floats, dives as it's reeled
    /* 7 */ FISHMOD_BAIT_LURE_SINKING, // the sinking lure: down to the bed, worked along it
    /* 8 */ FISHMOD_BAIT_MAX // (the fish's learned baits are a byte of bits: 8 at most)
} FishmodBait;

typedef struct FishmodBehavior {
    /* 0x00 */ u8 curiosity;  // how far away it notices the bobber and how readily it comes over
    /* 0x01 */ u8 aggression; // chance to commit to a bite once it is inspecting
    /* 0x02 */ u8 wariness;   // how easily splashes, Link and reeling spook it
    /* 0x03 */ u8 strength;   // how hard it pulls when hooked
    /* 0x04 */ u8 stamina;    // how long it can keep pulling
    /* 0x05 */ u8 speed;      // swim speed
    /* 0x06 */ u8 jumpiness;  // chance to leap when hooked
    /* 0x07 */ u8 nibbles;    // nibbles before the real bite
    /* 0x08 */ u8 biteWindow; // frames the bobber stays under for the hookset
    /* 0x09 */ u8 nibbleGap;  // frames between its taps at the bait (give or take a third): bass quick, carp slow
    // the bait's action (as Sega Bass Fishing's and TP's fish): predators strike at a twitched, moving bait, bottom
    // feeders want it still (EnFishmod_BaitAppeal, the inspect state)
    /* 0x0A */ u8 action;     // how it takes to a twitched bait: 0 put off, 50 as most fish, 100 can't resist
    /* 0x0B */ u8 chase;      // how readily it follows a reeled bait and strikes when it stops (stop-and-go)
} FishmodBehavior; // size = 0x0C

typedef enum FishmodPart {
    /* 0 */ FISHMOD_PART_HEAD,
    /* 1 */ FISHMOD_PART_BODY_FRONT,
    /* 2 */ FISHMOD_PART_BODY_REAR,
    /* 3 */ FISHMOD_PART_TAIL,
    /* 4 */ FISHMOD_PART_FIN_DORSAL,
    /* 5 */ FISHMOD_PART_FIN_PECTORAL,
    /* 6 */ FISHMOD_PART_FIN_BELLY,
    /* 7 */ FISHMOD_PART_MAX,
    /* 0xFF */ FISHMOD_PART_NONE = 0xFF // joints without geometry: not tinted or scaled
} FishmodPart;

#define FISHMOD_LOOK_WHISKERS (1 << 0)
#define FISHMOD_LOOK_KOI (1 << 1)    // red and black blotches, placed by each fish's looks (its top two bits)
#define FISHMOD_LOOK_CURLS (1 << 2)  // all body: curls hard into its turns, and lies curled when it rests
// the base model's textures are 32x32 (the loach's), else 16x16
#define FISHMOD_BASE_TEX_SIZE(base) (((base) == FISHMOD_BASE_LOACH) ? 32 : 16)

typedef struct FishmodSpecies {
    /* 0x00 */ const char* name;
    /* 0x04 */ u8 base;        // FishmodBaseModel
    /* 0x05 */ u8 depth;       // FishmodDepth
    /* 0x06 */ u8 rarity;      // 1-5
    /* 0x08 */ u16 price;      // rupees for a typical-size fish
    /* 0x0A */ u8 activeTimes; // bitmask of 1 << FishmodTimeOfDay
    /* 0x0B */ u8 shape[3];    // model scale percent: length, height, width
    /* 0x0E */ u8 tint[3];     // RGB multiplied into the model
    /* 0x11 */ u8 lengthMin;   // inches
    /* 0x12 */ u8 lengthTypical;
    /* 0x13 */ u8 lengthMax;
    /* 0x14 */ u16 weightCoef; // weight (lbs) = weightCoef * length^3 / 1000000
    /* 0x16 */ FishmodBehavior behavior;
    /* 0x22 */ u8 bait[FISHMOD_BAIT_MAX]; // interest multiplier percent per bait
    /* 0x2A */ u8 partTint[FISHMOD_PART_MAX][3];  // RGB per part
    /* 0x3F */ u8 partScale[FISHMOD_PART_MAX][3]; // percent per part: length, height, width
    /* 0x54 */ u8 lookFlags;                       // FISHMOD_LOOK_*
    /* 0x55 */ u8 activity;    // 0-3 per FishmodTimeOfDay, 2 bits each (dawn in the low bits)
    /* 0x56 */ u8 depthTop;    // the band of the water column it keeps to: 0 = surface, 255 = floor
    /* 0x57 */ u8 depthBottom;
    /* 0x58 */ u8 rise;        // how far up the band moves when it's active and the light is low (feeding)
    /* 0x59 */ u8 lightShy;    // how much bright light pushes it deeper
    /* 0x5A */ u8 chronotype;  // each fish's clock is shifted by up to this many hours
    /* 0x5B */ u8 schoolMin;   // lives in schools of this many to schoolMax (0: on its own)
    /* 0x5C */ u8 schoolMax;
} FishmodSpecies;

#define FISHMOD_ACTIVITY(species, tod) (((species)->activity >> (2 * (tod))) & 3)

typedef struct FishmodSpawnEntry {
    /* 0x00 */ u8 species;
    /* 0x01 */ u8 weight;
} FishmodSpawnEntry; // size = 0x02

typedef struct FishmodSceneSpawns {
    /* 0x00 */ s16 sceneId;
    /* 0x02 */ s16 count;
    /* 0x04 */ const FishmodSpawnEntry* entries;
    /* 0x08 */ s16 fish; // how many fish live there (0: FISHMOD_FISH_COUNT); the most is FISHMOD_ROSTER_MAX
} FishmodSceneSpawns; // size = 0x0C

extern const FishmodSpecies gFishmodSpecies[FISHMOD_SPECIES_MAX];
extern const FishmodSceneSpawns gFishmodSceneSpawns[];
extern const s32 gFishmodSceneSpawnsCount;

/* Core hooks (fishmod.c) */

typedef enum FishmodActorType {
    /* 0 */ FISHMOD_TYPE_ROD, // one per scene: rod, line, bobber, camera (any scene, while the rod is out)
    /* 1 */ FISHMOD_TYPE_FISH,
    /* 2 */ FISHMOD_TYPE_COMB, // a chunk of a broken beehive with larvae in it, scooped up with a bottle
    /* 3 */ FISHMOD_TYPE_MANAGER, // one per scene: the fish roster, drawing all the fish
    /* 4 */ FISHMOD_TYPE_UNUSED   // (not a params value) one that couldn't start: killed in Init, nothing to undo
} FishmodActorType;

#define FISHMOD_PARAMS(type, species) (((type) << 8) | (species))
#define FISHMOD_GET_TYPE(params) (((params) >> 8) & 3)
// a fish from the scene's roster: its record index, in bits 10-14
#define FISHMOD_PARAMS_ROSTER(species, index) (FISHMOD_PARAMS(FISHMOD_TYPE_FISH, species) | (((index) + 1) << 10))
#define FISHMOD_GET_ROSTER(params) ((((params) >> 10) & 0x1F) - 1)
#define FISHMOD_GET_SPECIES(params) ((params) & 0xFF)

const FishmodSceneSpawns* Fishmod_GetSceneSpawns(s16 sceneId);
// Which of a scene's roster fish were kept today: they stay gone until the day changes.
s32 Fishmod_RosterIsCaught(s16 sceneId, s32 day, s32 index);
void Fishmod_RosterSetCaught(s16 sceneId, s32 day, s32 index);
void Fishmod_OnSceneLoad(struct PlayState* play);
void Fishmod_PlayUpdate(struct PlayState* play);
s32 Fishmod_CanUseRod(struct PlayState* play);
// how much faster Link pushes and pulls blocks with his strength upgrade (1 without one)
f32 Fishmod_PushSpeedScale(void);
// how far casts reach in a scene, against Lake Hylia's
f32 Fishmod_CastSceneScale(s16 sceneId);

extern struct Actor* gFishmodRod;

// Photo mode (debug renders for the wiki): fish hold still at their home position on a plain backdrop.
typedef struct FishmodPhoto {
    /* 0x00 */ u8 active;
    /* 0x01 */ u8 marker; // which photo is on screen, shown as a colored square for the capture script
    /* 0x02 */ s16 yaw;
    /* 0x04 */ s16 pitch;
    /* 0x08 */ Vec3f center; // set by the fish while drawing: middle of its limbs
    /* 0x14 */ f32 extent;   // and the distance between its farthest limbs
    /* 0x18 */ u32 backdropFrame; // frame the backdrop was last drawn, so only the first fish draws it
} FishmodPhoto; // size = 0x1C

extern FishmodPhoto gFishmodPhoto;

// Animation studio (debug, fishmod/scripts/anim.inc.c): fish posed in a row on the photo backdrop, moved by a
// script so their swimming can be recorded (fishmod/tools/anim_capture.sh). Used with gFishmodPhoto.active.
#define FISHMOD_STUDIO_MAX 4
typedef struct FishmodStudio {
    /* 0x00 */ u8 active;
    /* 0x01 */ s8 startle;      // one-shot: a startled flick this frame (sign: which way)
    /* 0x02 */ s16 yaw;
    /* 0x04 */ s16 pitch;
    /* 0x06 */ s16 roll;
    /* 0x08 */ s16 jawRot;
    /* 0x0C */ f32 swimMag;
    /* 0x10 */ f32 swimPhaseStep;
    /* 0x14 */ f32 spawnLength;  // size for the next fish spawned (inches), 0 = typical
    /* 0x18 */ struct Actor* fish[FISHMOD_STUDIO_MAX];
    /* 0x28 */ u8 rig[FISHMOD_STUDIO_MAX]; // per fish: 0 = as the game picks, 1 = full rig, 2 = reduced rig
    /* 0x2C */ u8 spawnLook;  // looks for the next fish spawned (FISHMOD_LOOK_NEUTRAL for the photos)
} FishmodStudio;

extern FishmodStudio gFishmodStudio;

// Whether the photo booth / animation studio is running, for the game's own code: in a release build always off, so
// what's under it is compiled out
#if FISHMOD_DEBUG
#define FISHMOD_PHOTO_ON (gFishmodPhoto.active)
#define FISHMOD_STUDIO_ON (gFishmodStudio.active)
#else
#define FISHMOD_PHOTO_ON 0
#define FISHMOD_STUDIO_ON 0
#endif

// The animation check (debug, fishmod/scripts/animcheck.inc.c; fishmod/docs/anim-verify.md): Link held still and posed
// by the harness, one case a frame, his drawing walked and hashed (fishmod_debug_animcheck.inc.c). Used with
// gFishmodPhoto.active (only Link is drawn).
typedef struct FishmodAnimCheck {
    /* 0x00 */ u8 active;
    /* 0x04 */ void* opaStart; // (Gfx*) where Link's commands start in this frame's lists
    /* 0x08 */ void* xluStart;
    /* 0x0C */ void* opaEnd; // (and where they end: for fishmod/tools/dlstat.py --start/--end on a RAM dump)
    /* 0x10 */ void* xluEnd;
    /* 0x14 */ struct Actor* target; // the actor checked (Link, or the one the animcheck_<object> scripts spawn): only it
                                     // drawn; its update skipped (Link's: Fishmod_AnimCheckPlayerUpdate)
} FishmodAnimCheck;

extern FishmodAnimCheck gFishmodAnimCheck;

#if FISHMOD_DEBUG
#define FISHMOD_ANIMCHECK_ON (gFishmodAnimCheck.active)
#else
#define FISHMOD_ANIMCHECK_ON 0
#endif
struct Player;
struct Actor;
s32 Fishmod_AnimCheckPlayerUpdate(struct Player* player, struct PlayState* play);
void Fishmod_AnimCheckDrawBegin(struct PlayState* play);
void Fishmod_AnimCheckDrawEnd(struct PlayState* play, struct Actor* actor);

// Rod status published every frame by the fishing controller (for the debug auto-angler and the HUD)
typedef struct FishmodRodInfo {
    /* 0x00 */ u8 state;  // FishmodRodState
    /* 0x01 */ u8 biting;
    /* 0x02 */ u8 nibbling;
    /* 0x04 */ f32 tension;
    /* 0x08 */ u16 caught; // fish landed this session
    /* 0x0A */ u16 lost;
    /* 0x0C */ f32 castPower;
    /* 0x10 */ u8 choice; // after a catch: 1 keep or release, 2 release only
    /* 0x14 */ const char* notice; // a one-line notice for the rod's banner, shown once
    /* 0x18 */ u8 bait;          // FishmodBait on the hook
    /* 0x19 */ u8 baitRequest;   // set by a bait bottle: put this on the hook
    /* 0x1A */ u8 landOpen;      // the landing window is open (A lands the fish)
    /* 0x1B */ u8 leaping;       // the hooked fish is in the air (the stick down drops the rod)
    /* 0x1C */ u8 spareBait;     // the bait that was on the hook when a lure went on: back on it when the lure comes off
    /* 0x1D */ u8 landing;       // the fish is at Link's feet: the landing's on (A only when its window shows)
} FishmodRodInfo;

extern FishmodRodInfo gFishmodRodInfo;

/*
 * Saved fishing data. The save file has scene flags for 124 scenes; this build has 101 scenes (the debug ROM's test
 * maps make 110), so the entries from 110 on are never used by anything: fishmod keeps its data at scene 110
 * (fixed, whatever the build has). Builds before that kept it at scene 101, where it's moved from once on load
 * (Fishmod_InitSaveExtras). A new file reads as all zeros, which means "nothing caught yet".
 */
#define FISHMOD_SAVE_SCENE 110
#define FISHMOD_SAVE_OLD_SCENE 101 // where builds before the move kept it
#define FISHMOD_SAVE_MAGIC 0x464D  // 'FM': the block has been set up (moved, or begun) by this build or a later one
#define FISHMOD_SAVE_VERSION 3 // 2: the D-pad's buttons; 3: the clear day
#define FISHMOD_SAVE_SPECIES_MAX 32

typedef struct FishmodSpeciesRecord {
    /* 0x00 */ u16 count;        // fish of this species landed
    /* 0x02 */ u16 bestTenths;   // longest, in tenths of an inch
} FishmodSpeciesRecord; // size = 0x4

// What's in a bottle with a fish in it (the item itself only says "fish")
typedef struct FishmodBottleFish {
    /* 0x00 */ u8 species;      // species + 1; 0 for a fish bottled some other way (a vanilla fish)
    /* 0x01 */ u8 look;         // its own looks (colour and pattern), so it's the same fish when it's let go
    /* 0x02 */ u16 lengthTenths;
} FishmodBottleFish; // size = 0x4

#define FISHMOD_BAIT_SLOTS 8 // the save's (unused) bait pouch; not tied to FISHMOD_BAIT_MAX

typedef struct FishmodSaveData {
    /* 0x00 */ u16 magic;   // FISHMOD_SAVE_MAGIC (zero in saves from before the move)
    /* 0x02 */ u8 version;  // FISHMOD_SAVE_VERSION it was last brought up to
    /* 0x03 */ u8 flags;    // (a u32 before: its low byte, so old flags read the same)
    /* 0x04 */ FishmodSpeciesRecord records[FISHMOD_SAVE_SPECIES_MAX];
    /* 0x84 */ u8 baitCount[FISHMOD_BAIT_SLOTS];  // the bait pouch
    /* 0x8C */ FishmodBottleFish bottleFish[6];    // per bottle (FISHMOD_BOTTLE_INDEX)
    /* 0xA4 */ u8 items[6];                         // the item page's slots past the vanilla 24 (INV_SLOT)
    /* 0xAA */ u8 dpad[2][4]; // the D-pad's buttons (up, down, left, right) for each age (LINK_AGE_ADULT, _CHILD, as
                              // the C buttons have one set each): a slot as the C buttons keep one, an equipment
                              // mark (FISHMOD_SLOT_EQUIP), or SLOT_NONE
    /* 0xB2 */ u16 clearDay;  // a day kept clear (the lake restored that morning, as vanilla has it): totalDays + 1,
                              // 0 for none (zeros in saves from before it)
} FishmodSaveData; // size = 0xB4

// FishmodSaveData.flags
#define FISHMOD_SAVE_FLAG_ITEMS (1 << 0) // items[] set up (a save from before has zeros there, the Deku Stick's id)
#define FISHMOD_SAVE_FLAG_DPAD (1 << 1)  // dpad[] set up (version 2)

#define FISHMOD_SAVE ((FishmodSaveData*)&gSaveContext.save.info.sceneFlags[FISHMOD_SAVE_SCENE])

/*
 * The item page (fishmod/docs/roadmap.md, mockup C): six columns and five rows. The vanilla 24 slots keep their
 * numbers and their place in the save; the six new ones live in FishmodSaveData.items. Every slot is read and
 * written through INV_SLOT(slot). The grid places slots by FISHMOD_ITEM_GRID (z_kaleido_item.c):
 *     stick     nut       bomb      bow       fire arrow  Din's
 *     slingshot ocarina   bombchu   hookshot  ice arrow   Farore's
 *     boomerang lens      beans     hammer    light arrow Nayru's
 *     ROD       LURE 1    LURE 2    LURE 3    adult trade child trade
 *     bottle 1  bottle 2  bottle 3  bottle 4  BOTTLE 5    BOTTLE 6
 */
// The debug timers' clock: the CPU's count register, read directly (osGetTime turns interrupts off and on and adds the
// 64-bit time to it every call: hundreds of calls a frame cost a few percent of the CPU in the bench builds). Only
// differences are taken, so its wrapping every 91 seconds doesn't matter: the same differences as osGetTime's.
#ifndef FISHMOD_NOTIMERS
#define FISHMOD_CLOCK() ((OSTime)osGetCount())
#define FISHMOD_SINCE(start) ((u32)(osGetCount() - (u32)(start)))
#else
// A build measured from outside (ares's exact profile; fishmod/build.sh --no-timers): the debug timers read nothing
// and add nothing, so the compiler drops them and the game's code runs as a release's does.
#define FISHMOD_CLOCK() ((OSTime)0)
#define FISHMOD_SINCE(start) ((u32)((start) & 0))
#endif

// A seed from the clock, except in scripted debug runs, which must replay exactly (fishmod/tools/state_hash.py)
#ifdef FISHMOD_SCRIPT
#define FISHMOD_TIME_SEED() ((u32)0x46495348)
#else
#define FISHMOD_TIME_SEED() ((u32)osGetTime())
#endif

/*
 * The mod's own random numbers (fishmod.c), so it never draws from or reseeds the game's: vanilla's randomness
 * doesn't depend on how many fish there are, and each fish of the roster is made from a stream of its own (its scene,
 * the day and its slot), so a change to one fish never reshuffles the others.
 */
typedef struct FishmodRng {
    u32 state;
} FishmodRng;

extern FishmodRng gFishmodRng;     // the fish's play: seeded as each scene loads (fixed in scripted debug runs)
extern FishmodRng* gFishmodRngNow; // the stream the mod draws from: gFishmodRng, or a roster fish's while it's made
void Fishmod_RandSeed(FishmodRng* rng, u32 seed);
u32 Fishmod_RandNext(FishmodRng* rng);
f32 Fishmod_RandZeroOne(FishmodRng* rng);
f32 Fishmod_RandZeroFloat(FishmodRng* rng, f32 f);
f32 Fishmod_RandCenteredFloat(FishmodRng* rng, f32 f);

#define SLOT_FISHING_ROD 24
#define SLOT_LURE_1 25
#define SLOT_LURE_2 26
#define SLOT_LURE_3 27
#define SLOT_BOTTLE_5 28
#define SLOT_BOTTLE_6 29
#define INVENTORY_SLOTS 30
#define INVENTORY_SLOTS_VANILLA 24

// Every item slot's byte, through Fishmod_InvSlot: a slot past the inventory (SLOT_NONE, or an equipment button's
// mark, FISHMOD_SLOT_EQUIP) gets a spare byte that reads as no item, so code that looks a button's slot up is safe
#define INV_SLOT(slot) (*Fishmod_InvSlot(slot))
u8* Fishmod_InvSlot(s32 slot);

// A C or D-pad button can hold a piece of equipment (a sword, shield, tunic or boots): its slot is this mark plus the
// equipment item's place after ITEM_SWORD_KOKIRI (fishmod_items.c: pressing it equips it)
// An equipment button (C or D-pad): FISHMOD_SLOT_EQUIP + type * 4 + value (EQUIP_TYPE_*, EQUIP_VALUE_* 1-3); its item
// is ITEM_SWORD_KOKIRI + type * 3 + value - 1
#define FISHMOD_SLOT_EQUIP 0x80
#define FISHMOD_IS_EQUIP_SLOT(slot) (((slot) >= FISHMOD_SLOT_EQUIP) && ((slot) < FISHMOD_SLOT_EQUIP + 16))
#define FISHMOD_EQUIP_SLOT(type, value) (FISHMOD_SLOT_EQUIP + (type) * 4 + (value))
// The bow with a fire, ice or light arrow set on it, on a D-pad button: FISHMOD_SLOT_BOW_ARROW + 0-2 (a C button keeps
// it the game's way: the bow's slot, and ITEM_BOW_FIRE.. as its item)
#define FISHMOD_SLOT_BOW_ARROW 0x90
#define FISHMOD_IS_BOW_ARROW_SLOT(slot) (((slot) >= FISHMOD_SLOT_BOW_ARROW) && ((slot) < FISHMOD_SLOT_BOW_ARROW + 3))

// Item buttons: 0 B, 1-3 the C buttons, 4-7 the D-pad (up, down, left, right)
#define FISHMOD_BUTTON_DPAD 4
#define FISHMOD_BUTTON_MAX 8
u8 Fishmod_ButtonSlot(s32 button);
u8 Fishmod_SlotItem(s32 slot);
s32 Fishmod_DpadItem(struct PlayState* play, s32 button);
s32 Fishmod_DpadHasItem(struct PlayState* play, s32 item);
s32 Fishmod_IsEquipItem(s32 item);
s32 Fishmod_EquipItem(struct PlayState* play, s32 item);
void Fishmod_EquipButtons(struct PlayState* play, struct Input* input); // every frame (z_player.c)
void Fishmod_DpadUpdateBottle(struct PlayState* play, u8 item, s32 button);
s32 Fishmod_DpadAssign(struct PlayState* play, u16 press, s32 slot);
void Fishmod_DpadTrade(s32 slot, s32 c);
void Fishmod_DpadDeleteSlot(s32 slot);
extern u8 gFishmodDpadStatus[4];
void Fishmod_DpadSetStatus(u8 status);
void Fishmod_DpadSaveStatus(s32 save);
void Fishmod_ButtonPut(struct PlayState* play, s32 b, s32 slot);
void Fishmod_DpadDraw(struct PlayState* play);
// The HUD clock under the overworld minimap (fishmod_items.c)
extern s16 gFishmodMinimapLift;
s32 Fishmod_ClockLift(s32 mapBottom);
void Fishmod_ClockDraw(struct PlayState* play, s32 centerX, s32 top, s16 alpha);

// Bottles: six, numbered 0-5 (bottles 1-4 are the vanilla slots, 5 and 6 the new ones)
#define FISHMOD_BOTTLES 6
#define FISHMOD_BOTTLE_SLOT(i) (((i) < 4) ? (SLOT_BOTTLE_1 + (i)) : (SLOT_BOTTLE_5 + (i) - 4))
#define FISHMOD_IS_BOTTLE_SLOT(slot) \
    ((((slot) >= SLOT_BOTTLE_1) && ((slot) <= SLOT_BOTTLE_4)) || (((slot) >= SLOT_BOTTLE_5) && ((slot) <= SLOT_BOTTLE_6)))
#define FISHMOD_BOTTLE_INDEX(slot) (((slot) >= SLOT_BOTTLE_5) ? ((slot) - SLOT_BOTTLE_5 + 4) : ((slot) - SLOT_BOTTLE_1))

// The tackle: items of their own (the item page's lure slots), used from a button with the rod in hand to change its
// rig (FishmodRig); used again, back to the bobber. (The same ids as the placeholder crankbait, frog and sinking lure
// they replaced, so a save's slots carry over.)
#define ITEM_LURE_POND ITEM_INVALID_4
#define ITEM_LURE_SINKING ITEM_INVALID_5
#define ITEM_SINKER ITEM_INVALID_6
#define FISHMOD_IS_LURE_ITEM(item) (((item) >= ITEM_LURE_POND) && ((item) <= ITEM_SINKER))

// What's on the end of the line (FishmodSaveData.flags bits 4-5, kept with the save)
typedef enum FishmodRig {
    /* 0 */ FISHMOD_RIG_BOBBER,       // a float, the bait hanging under it (the bait from a bottle)
    /* 1 */ FISHMOD_RIG_LURE_POND,    // the pond's lure: floats, dives and wobbles while reeled, rises when stopped
    /* 2 */ FISHMOD_RIG_LURE_SINKING, // the sinking lure: sinks to the bed, hops up off it as it's reeled
    /* 3 */ FISHMOD_RIG_SINKER        // a weight on the bed, the bait floating up from it on a leader
} FishmodRig;
void Fishmod_SetRig(struct PlayState* play, s32 rig); // (fishmod.c: the save's, and the sinker item's icon redrawn)
#define FISHMOD_SAVE_RIG_SHIFT 4
#define FISHMOD_RIG() ((FISHMOD_SAVE->flags >> FISHMOD_SAVE_RIG_SHIFT) & 3)
#define FISHMOD_SET_RIG(rig) \
    (FISHMOD_SAVE->flags = (FISHMOD_SAVE->flags & ~(3 << FISHMOD_SAVE_RIG_SHIFT)) | ((rig) << FISHMOD_SAVE_RIG_SHIFT))

// The mod's items (fishmod_items.c): what Link does with one from a button; whether an item is a bottle
s32 Fishmod_ItemAction(s32 item);
s32 Fishmod_IsBottleItem(s32 item);
// The item page's grid: the slot at each place, and each slot's place
extern u8 gFishmodItemGridSlot[];
extern u8 gFishmodItemSlotGrid[];

// Sets up the save block's new parts (a new file, or one saved before they existed)
void Fishmod_InitSaveExtras(void);
// The item page's own graphics (fishmod_item_page.h), loaded with the pause menu's: where to load them, and once
// loaded, the page's tiles in place of vanilla ones
struct FishmodItemPage;
extern u64 (*gFishmodItemPageTiles)[80 * 32 / 8]; // the item page's redrawn tiles while paused, or NULL
extern s32 gFishmodItemPageMargin;
u32 Fishmod_ItemPageSize(void);
void Fishmod_LoadItemPage(struct PlayState* play, void* dst);
// The item's icon in ROM (fishmod's items whose icons aren't in RAM), or 0
uintptr_t Fishmod_ItemIconVrom(s32 item);
// The item's icon texture while paused (the lures' are in the item page's graphics)
void* Fishmod_PauseItemIcon(s32 item);
// The item's name graphic in ROM if fishmod has one of its own, or 0
uintptr_t Fishmod_ItemNameVrom(s32 item);

// Bait bottles: new bottle contents in item IDs the game never uses. Using one from a C button while holding the
// rod baits the hook with one of what's in it.
#define ITEM_BOTTLE_LARVA_3 ITEM_INVALID_1 // three bee larvae
#define ITEM_BOTTLE_LARVA_2 ITEM_INVALID_2
#define ITEM_BOTTLE_LARVA_1 ITEM_INVALID_3
#define FISHMOD_IS_BAIT_ITEM(item) (((item) >= ITEM_BOTTLE_LARVA_3) && ((item) <= ITEM_BOTTLE_LARVA_1))
// A bottle of worms: three baits, counted in the bottle's FishmodBottleFish (lengthTenths: the worms left; a bottle
// of worms holds no fish), one item (the game has only two spare item numbers left, not three for its levels)
#define ITEM_BOTTLE_WORM ITEM_INVALID_7
#define FISHMOD_WORMS_PER_BOTTLE 3
extern u64 gFishmodBottleWormTex[];
extern u64 gFishmodBottleLarva3Tex[];
extern u64 gFishmodBottleLarva2Tex[];
extern u64 gFishmodBottleLarva1Tex[];
const char* Fishmod_BaitName(s32 bait);
// Player is about to use `item` from a button: returns true if fishmod used it (baiting the hook)
s32 Fishmod_UseItem(struct PlayState* play, s32 item, s32 button);
void Fishmod_ResetRodInfo(void);
s32 Fishmod_SceneHasFish(struct PlayState* play);
void Fishmod_SizeCollision(s16 sceneId, u32* memSize, Vec3i* subdivAmount);
struct GraphicsContext;
void Fishmod_ClaimDisplayLists(struct GraphicsContext* gfxCtx);
// The icon texture (in RAM) for fishmod's items, or NULL for a vanilla item
void* Fishmod_ItemIcon(s32 item);
// The item whose name the pause menu shows for `item`
s32 Fishmod_ItemNameIndex(s32 item);
// A bottle just caught `actor` into inventory slot `slot` (fish records, the larva message)
void Fishmod_OnBottleCatch(struct Actor* actor, s32 slot);
// A bottle in slot `slot` was emptied (the fish recorded in it is forgotten)
void Fishmod_OnBottleEmptied(s32 slot);

// Bottled fish: what went into a bottle, and letting it go again (returns true if fishmod handled the release)
void Fishmod_BottleFish(s32 species, f32 lengthInches, s32 look);
s32 Fishmod_ReleaseBottleFish(struct PlayState* play, s32 slot, Vec3f* pos, s16 yaw);
// A length for the next fish spawned (0 for a random one), used by Fishmod_ReleaseBottleFish
extern f32 gFishmodSpawnLength;
extern u8 gFishmodSpawnLook; // with gFishmodSpawnLength: the released fish's looks
extern Vec3f gFishmodHivePos;

/** Records a catch. Returns true if it is a new size record for its species. */
s32 Fishmod_RecordCatch(s32 species, f32 lengthInches);
// Adds the fishing journal to the records plaque in Link's house (called by the message system)
void Fishmod_ExtendMessage(u16 textId, u8* buf, u16* length, s32 size);
#if FISHMOD_TESTMODE
// A new file in a test-mode build skips the intro and starts with bottles, a slingshot, the Goron's Bracelet etc.
void Fishmod_InitTestSave(void);
// A small frames-per-second readout in the top right corner
void Fishmod_DrawFps(Gfx** gfxP);
void Fishmod_TestPlayInit(void);
// where a test file starts and goes back to on loading (FISHMOD_TEST_START: 0 Link's house, 1 Kokiri Forest, 2 Lake
// Hylia as adult, 3 Lake Hylia as child, 4 Lake Hylia drained (adult))
void Fishmod_TestStart(void);
#endif
#ifndef FISHMOD_TEST_START
#define FISHMOD_TEST_START 0
#endif
// The catch textbox: the reused vanilla text id it shows under, and the call that opens it
#define FISHMOD_CATCH_TEXT_ID 0x4083
void Fishmod_ShowCatchMessage(struct PlayState* play, const char* name, const char* size, s32 newRecord,
                              s32 canKeep);

#if FISHMOD_DEBUG
// CPU time spent per frame, for the debug timing line
typedef enum FishmodCpuTimer {
    FISHMOD_CPU_UPDATE, // all of Play_Update
    FISHMOD_CPU_DRAW,   // all of Play_Draw (building display lists)
    FISHMOD_CPU_FISH_UPDATE,
    FISHMOD_CPU_FISH_DRAW,
    FISHMOD_CPU_ROD_UPDATE,
    FISHMOD_CPU_ROD_DRAW,
    FISHMOD_CPU_MAX
} FishmodCpuTimer;
extern OSTime gFishmodCpuTime[FISHMOD_CPU_MAX];
// The update's steps, timed one by one (Play_Update, Actor_UpdateAll) for the area bench (FISHMOD_BENCH_AREA): summed
// over a frame, cleared by whoever reads them
typedef enum FishmodSect {
    FISHMOD_SECT_FM_PLAY,    // Fishmod_PlayUpdate (the mod's per-frame work outside its actors)
    FISHMOD_SECT_FM_DEBUG,   // Fishmod_DebugPlayUpdate (the debug harness and the benches themselves)
    FISHMOD_SECT_OBJECTS,    // Object_UpdateEntries
    FISHMOD_SECT_ROOMREQ,    // Room_ProcessRoomRequest
    FISHMOD_SECT_COL_AT,     // CollisionCheck_AT
    FISHMOD_SECT_COL_OC,     // CollisionCheck_OC
    FISHMOD_SECT_COL_DAMAGE, // CollisionCheck_Damage
    FISHMOD_SECT_COL_CLEAR,  // CollisionCheck_ClearContext
    FISHMOD_SECT_ACTORS,     // Actor_UpdateAll (all of it)
    FISHMOD_SECT_DYNAPOLY,   //   DynaPoly_UpdateContext (inside it)
    FISHMOD_SECT_CUTSCENE,   // Cutscene_UpdateManual + Scripted
    FISHMOD_SECT_EFFECTS,    // Effect_UpdateAll + EffectSs_UpdateAll
    FISHMOD_SECT_ROOMFX,     // the rooms' per-frame updates (func_80095AA0)
    FISHMOD_SECT_SKYBOX,     // Skybox_Update
    FISHMOD_SECT_MESSAGE,    // Message_Update (or the pause menu, or game over)
    FISHMOD_SECT_INTERFACE,  // Interface_Update
    FISHMOD_SECT_ANIMTASK,   // AnimTaskQueue_Update
    FISHMOD_SECT_SFXSRC,     // SfxSource_UpdateAll
    FISHMOD_SECT_CAMERA,     // Camera_Update (every camera)
    FISHMOD_SECT_ENV,        // Environment_Update
    FISHMOD_SECT_MAX
} FishmodSect;
#define FISHMOD_ACTOR_IDS 480 // (ACTOR_ID_MAX is 471)
#define FISHMOD_ACTOR_CATS 12
extern OSTime gFishmodSect[FISHMOD_SECT_MAX];
extern u32 gFishmodActorCycles[FISHMOD_ACTOR_IDS]; // each actor kind's updates this frame (CPU count cycles)
extern u8 gFishmodActorCount[FISHMOD_ACTOR_IDS];
extern u64 gFishmodBgCycles[FISHMOD_ACTOR_IDS]; // each actor kind's Actor_UpdateBgCheckInfo, the whole run (cycles)
extern u32 gFishmodBgCalls[FISHMOD_ACTOR_IDS];   // and how many of it updated
extern u32 gFishmodCatCycles[FISHMOD_ACTOR_CATS];
#define FISHMOD_SECT(slot, stmt)                          \
    {                                                     \
        OSTime sectStart_ = FISHMOD_CLOCK();                  \
        stmt;                                             \
        gFishmodSect[slot] += FISHMOD_SINCE(sectStart_);   \
    }

// Finer timers for the parts of a fish's update and draw (fishmod/tools/read_stats.py --prof). Nested slots are
// also counted in the slot around them.
typedef enum FishmodProfSlot {
    FISHMOD_PROF_CALIBRATE,  // an empty timed block: what one timer costs
    FISHMOD_PROF_U_ENGINE,   // the whole actor->update call for fish (includes everything below)
    FISHMOD_PROF_U_GLIDE,    // the cheap in-between frames of throttled fish
    FISHMOD_PROF_U_AI,       // EnFishmod_FishAI: deciding and moving
    FISHMOD_PROF_U_WATER,    //   water surface/floor queries (inside AI)
    FISHMOD_PROF_U_RAYCAST,  //     collision raycasts for the floor (inside water queries)
    FISHMOD_PROF_U_SWIM,     // the swim wave (body and fin angles)
    FISHMOD_PROF_U_DEBUG,    // the debug readout block (not in release builds)
    FISHMOD_PROF_D_ENGINE,   // the whole Actor_Draw for fish: lights, root matrix, then the draw function
    FISHMOD_PROF_D_SETUP,    //   render setup and texture segments
    FISHMOD_PROF_D_ROOT,     //   the fish's root matrix
    FISHMOD_PROF_D_POSE,     //   the skeleton: limb matrices and display lists (includes the callbacks)
    FISHMOD_PROF_D_LIMB_CB,  //     the limb callbacks (part scales, tints, head position)
    FISHMOD_PROF_D_WHISKERS, //   catfish whiskers
    FISHMOD_PROF_D_BILLBOARD,//   far fish drawn flat
    FISHMOD_PROF_U_STEER,    //   (in AI) steering toward a target, staying in the water
    FISHMOD_PROF_U_SPOOK,    //   (in AI) checking for splashes and Link
    FISHMOD_PROF_U_SEE,      //   (in AI) open water between it and a point (noticing the bobber, escapes)
    FISHMOD_PROF_U_UNSTICK,  //   (in AI) the stuck watchdog
    FISHMOD_PROF_D_SCATTER,  // the habitat props (drawn by the fish manager)
    FISHMOD_PROF_D_PARTICLES, // underwater bubbles and specks
    FISHMOD_PROF_D_RIG_BONES, //   (in pose) the rig's bone frames: the swim wave's angles, the body and fin bones
    FISHMOD_PROF_D_RIG_MTX,   //   (in pose) the bones' matrices converted for the RSP
    FISHMOD_PROF_D_RIG_LOOK,  //   (in pose) the fish's own colours (its tint table)
    FISHMOD_PROF_U_ATTN,      // (in update) how far it is from attention (the camera, the bobber)
    FISHMOD_PROF_U_FOLLOW,    // (in update) a far school member taking its place behind its leader
    FISHMOD_PROF_MAX
} FishmodProfSlot;
extern OSTime gFishmodProf[FISHMOD_PROF_MAX];
// The PC profile's samples tagged by what the game was doing when they were taken (fishmod/tools/pc_ram.py --tag):
// whatever ran then counts, a thread that took over included (the audio thread preempting a fish's update shows as
// audio under the fish's tag)
extern u32 gFishmodPcTag;
extern u32 gFishmodScatterDropped[4];
extern u8 gFishmodHudTest; // (a script: the rod's fight indicators drawn with made-up values while the bobber floats)
extern u32 gFishmodScatterHash[128];
// each set Scatter_Build made (the first FISHMOD_SET_TRACE), and Link every 8th frame of play
#define FISHMOD_SET_TRACE 1024
typedef struct FishmodSetTrace {
    u32 frame;
    u16 count;
    s16 eye[3];
    s16 look;  // the view's direction across the ground
    u32 props; // a hash of the set's props, tiers and hidden flags alone
} FishmodSetTrace;
extern FishmodSetTrace gFishmodSetTrace[FISHMOD_SET_TRACE];
#define FISHMOD_LINK_TRACE 1024
extern s16 gFishmodLinkTrace[FISHMOD_LINK_TRACE][4]; // (Scatter_Build's check: the running hash of every set it makes)
extern void* gFishmodScatterDbg[8]; // (the props' last set and what it was made from: fishmod/tools/popin_check.py)
// The prop sweep (fishmod_debug_bench.inc.c, FISHMOD_PROP_SWEEP): one prop kind drawn another way for a lap
typedef enum FishmodPropTestMode {
    FISHMOD_PROPTEST_NONE,
    FISHMOD_PROPTEST_OFF,   // not drawn at all
    FISHMOD_PROPTEST_WHOLE, // near, its whole cards (the far model) instead of the cut
    FISHMOD_PROPTEST_LOW    // near, the same cut split into low triangles
} FishmodPropTestMode;
typedef struct FishmodPropTest {
    s16 kind;
    u8 mode;
    u32 serial; // changes with each test (the props' set made again)
} FishmodPropTest;
extern FishmodPropTest gFishmodPropTest;
// The pop-in test (FISHMOD_POP_AB, fishmod/tools/pop_ab_capture.py): the props' distances taken `step` units nearer
// than they are (how far each is drawn, its tier, its dissolve, the bed cards), for every kind or one (kind < 0:
// all), with the camera where it is: against the same view without it, what differs is what pops in or changes
// tier over the next `step` units of travel, and nothing else.
typedef struct FishmodPopTest {
    f32 step;
    s32 kind;
    u32 serial; // (a change: the set is made again)
    f32 haze;   // the underwater haze held at this (the moment the camera crosses the surface is 0.5); < 0: as it is
    f32 under;  // the props' distances as this far into the haze (0 over the water, 1 under it); < 0: as it is
} FishmodPopTest;
extern FishmodPopTest gFishmodPop;
// The flat fish compared (fishmod_manager.c, LIT_DIST): set by a script (FISHMOD_FLAT_TEST_INIT), else normal
extern s32 gFishmodFlatTest;
#define FISHMOD_FLAT_TEST gFishmodFlatTest
#define FISHMOD_PCTAG_FISH_UPDATE 1 // a fish's update (Actor_UpdateAll)
extern OSTime gFishmodLastProf[FISHMOD_PROF_MAX]; // over the last frame
// the hardware bench (fishmod_debug.c, FISHMOD_HWBENCH) switches these off to time the rest without them
#define FISHMOD_BENCH_NOPROPS (1 << 0)
#define FISHMOD_BENCH_NOOCC (1 << 3)     // no occlusion plane (fishmod_occlusion.c)
#define FISHMOD_BENCH_NOBEDCARD (1 << 4) // no bed cards: distant clumps drawn plant by plant
#define FISHMOD_BENCH_NOFISH (1 << 1)
#define FISHMOD_BENCH_ALTEDGE (1 << 2)    // the props' old edge mode (anti-aliased in the RDP, reading the colour buffer)
#define FISHMOD_BENCH_TWOCYCLE (1 << 5)   // the props' old 2-cycle drawing (the light in the combiner's second cycle, fog in the blender's first)
#define FISHMOD_BENCH_NOIMP (1 << 12)      // no far single cards: the whole cards out to the cutoff
#define FISHMOD_BENCH_NOFARTEX (1 << 13)   // far props on their full-size textures
#define FISHMOD_BENCH_NODISSOLVE (1 << 14) // the single cards pop at the cutoff instead of dissolving
#define FISHMOD_BENCH_SKYUNDER (1 << 16)   // the skybox drawn with the camera under water too, as vanilla
#define FISHMOD_BENCH_NOFISHAI (1 << 20)   // the fish frozen: no thinking or swimming (still drawn)
#define FISHMOD_BENCH_OLDSKY_FILL (1 << 21) // frames11's sky A/B (sky_ab): the colour fill kept under the sky,
#define FISHMOD_BENCH_OLDSKY_Z (1 << 22)    //   the Z clear by the RDP at the frame's start,
#define FISHMOD_BENCH_OLDSKY_1CYC (1 << 23) //   the sky in 2-cycle always
#define FISHMOD_BENCH_OLDSKY (FISHMOD_BENCH_OLDSKY_FILL | FISHMOD_BENCH_OLDSKY_Z | FISHMOD_BENCH_OLDSKY_1CYC)
#define FISHMOD_BENCH_NOSKY (1 << 7)      // no skybox
#define FISHMOD_BENCH_NOROOMXLU (1 << 8)  // no room translucent geometry, nor Lake Hylia's water plane (the water surface)
// (the anatomy sweep: fishmod/scripts/anatomy_sweep.inc.c)
#define FISHMOD_BENCH_NOROOMOPA (1 << 9)   // no room opaque geometry (the terrain: the lake bed, banks and cliffs)
#define FISHMOD_BENCH_NOLINK (1 << 10)     // Link not drawn
#define FISHMOD_BENCH_NOACTORS (1 << 11)   // no actor drawn but Link and the fish
#define FISHMOD_BENCH_NOEFFECTS (1 << 15)  // no effects (Effect_DrawAll, EffectSs_DrawAll: splashes, dust, sparkles)
#define FISHMOD_BENCH_TERRAIN_AA (1 << 17) // the terrain anti-aliased reading the picture back, as vanilla (an A/B:
                                           // the game draws it without, Fishmod_TerrainRA)
#define FISHMOD_BENCH_NOWATERFOG (1 << 24)   // no water fog (Fishmod_WaterFog): the A/B of it
#define FISHMOD_BENCH_NODEPTHSHADE (1 << 19) // no depth darkening (Fishmod_DepthShade): the A/B of it
#define FISHMOD_BENCH_SKYLAST (1 << 18)     // the sky drawn after the opaque scene, only where nothing is (a test)
#define FISHMOD_BENCH_NOHUD (1 << 25)     // no HUD or minimap (the RDP sweep: fishmod/scripts/rdp_sweep.inc.c)
#define FISHMOD_BENCH_NOFOG (1 << 26)     // no scene fog at all (Play_SetFog): to look at the terrain as it is
#define FISHMOD_BENCH_SKIP(flag) ((gFishmodBench & (flag)) != 0)
extern s32 gFishmodBench;
extern s32 gFishmodTestCallFish; // debug: set from outside, as test mode's L + D-pad Right (fishmod_rod.c)
extern void* gFishmodDebugRod;    // debug: the rod's state (the overlay's gFishmodRodState), for the emulator
extern struct Actor* gFishmodDrawingActor; // debug builds: the actor Actor_Draw is drawing (the crash record says which)
// the benches and the profile: leave out debug-only work that the shipped game doesn't do
extern s32 gFishmodTimingAsShipped;
extern s32 gFishmodBenchDone;
s32 Fishmod_RdpBenchDraw(struct PlayState* play); // the RDP calibration bench's frame (debug builds) // the bench route's last lap is over (the profiler stops)
// the stress benches (fishmod_debug_stress.inc.c): 1 fish, 2 plants, 0 none; and the step's count of them
extern s32 gFishmodStress;
extern s32 gFishmodStressCount;
extern s32 gFishmodScatterDrawn; // props drawn in the last frame
extern u32 gFishmodScatterCacheUsed;
extern u32 gFishmodScatterCacheMismatch;
extern u32 gFishmodScatterCacheDiff[8];
extern u32 gFishmodScatterCmdTime[2];
extern u32 gFishmodProfCount[FISHMOD_PROF_MAX];
#define FISHMOD_PROF(slot, stmt)                        \
    {                                                   \
        OSTime profStart_ = FISHMOD_CLOCK();                \
        stmt;                                           \
        gFishmodProf[slot] += FISHMOD_SINCE(profStart_); \
        gFishmodProfCount[slot]++;                      \
    }
extern Vec3f gFishmodDebugFocus; // the fish nearest to Link, for the follow camera
extern s32 gFishmodDebugFocusSchool; // the follow camera follows school leaders only

// The LOD calibration (FISHMOD_LOD_CALIBRATE, fishmod_debug.c): props drawn out to 3000 units, each kind no further
// than dist[kind] (0: 3000), no fish or particles, while frames are compared.
#define FISHMOD_LOD_KINDS 48
typedef struct FishmodLodTest {
    /* 0x00 */ u8 active;
    /* 0x01 */ u8 under;     // the camera is under water (set by the scatter)
    /* 0x02 */ u8 kindCount; // FISHMOD_PROP_KIND_MAX (set by the scatter)
    /* 0x04 */ s16 dist[FISHMOD_LOD_KINDS];
    /* 0x64 */ u16 drawn[FISHMOD_LOD_KINDS]; // per kind, props drawn in the last frame (set by the scatter)
    /* 0xC4 */ u8 asGame; // the rotation check: the props as the game picks them (its distances, cone, caps)
    /* 0xC5 */ u8 wide;   // the rotation check's reference: a much wider cone, nothing cut by distance
    // the LOD tuning (FISHMOD_LOD_TUNE): from how far (at scale 1) each kind's far single card and half-size texture
    // are used (0: not at all; the reference uses neither, and nothing dissolves past the cutoff while testing)
    /* 0xC6 */ s16 imp[FISHMOD_LOD_KINDS];
    /* 0x126 */ s16 half[FISHMOD_LOD_KINDS];
    /* 0x188 */ u64 hasImp;  // the kinds that have a single card (set by the scatter)
    /* 0x190 */ u64 hasHalf; // and a half-size texture
} FishmodLodTest;
extern FishmodLodTest gFishmodLodTest;
extern s16 gFishmodDebugFocusYaw;
#else
#define FISHMOD_PROF(slot, stmt) \
    {                            \
        stmt;                    \
    }
#define FISHMOD_FLAT_TEST 0
#define FISHMOD_SECT(slot, stmt) \
    {                            \
        stmt;                    \
    }
#define FISHMOD_BENCH_SKIP(flag) 0
#define FISHMOD_ZBUFFER ((u16*)gZBuffer)
#endif
// debug: the fight's tests (fishmod/scripts/fight_*.inc.c). gFishmodFightTest: FIGHT_TEST_* bits, what the fish are made
// to do; gFishmodFT: what happened, counted, for the emulator to read (FT_*)
#define FIGHT_TEST_LEAP (1 << 0) // a hooked fish leaps as often as it can
#define FIGHT_TEST_DEEP (1 << 1) // a hooked fish holds at the bottom
#define FIGHT_TEST_FAR (1 << 2)  // the rush's reach a sixth of what it is: the swim up first, in water that isn't deep
typedef enum FishmodFightTally {
    FT_LEAPS,        // leaps begun (the rush up)
    FT_LEAP_DEPTH,   // the deepest one was begun from (units)
    FT_RISE_MAX,     // the most a rush rose in a frame (tenths)
    FT_RUSH_FRAMES,  // the longest rush (frames)
    FT_SURFACED,     // times a leaping fish broke the surface
    FT_REENTRIES,    // times it came down again still hooked
    FT_APEX,         // tops of leaps the rod judged
    FT_THROWN,       // hooks thrown
    FT_AIR_FALLS,    // fish free in the air that fell back in with a splash
    FT_FIGHTS,       // fights begun
    FT_FIGHTS_LURE,  // of them, on a lure
    FT_LOST,         // fish lost
    FT_MISSED,       // bites not answered
    FT_MISSED_LURE,  // of them, at a lure (still on the line)
    FT_STAMINA_MIN,  // the least stamina a hooked fish had (tenths)
    FT_GAVE_UP,      // leaps given up (too deep for too long)
    FT_SWIM_UP,      // frames a fish swam up for a leap before its rush
    FT_KEEP,         // FT_KEEP + n: the bait test's readings (fishmod_debug_angler.inc.c)
    FT_MAX = FT_KEEP + 16
} FishmodFightTally;
extern s32 gFishmodNoInterface; // no HUD drawn at all (the showcase pictures: fishmod/scripts/showcase.inc.c)
extern u8 gFishmodFightTest;
extern s32 gFishmodFT[FT_MAX];
#if FISHMOD_DEBUG
#define FT_ADD(i) (gFishmodFT[i]++)
#define FT_HIGH(i, v) (gFishmodFT[i] = MAX(gFishmodFT[i], (s32)(v)))
#define FT_LOW(i, v) (gFishmodFT[i] = MIN(gFishmodFT[i], (s32)(v)))
#else
#define FT_ADD(i) ((void)0)
#define FT_HIGH(i, v) ((void)0)
#define FT_LOW(i, v) ((void)0)
#endif
// With the camera under water (the haze full) the skybox can't be seen: not drawn, and the frame cleared to the
// fog's colour instead of black
#define FISHMOD_NO_SKY() ((gFishmodHaze >= 1.0f) && !FISHMOD_BENCH_SKIP(FISHMOD_BENCH_SKYUNDER))

/* Debug harness (fishmod_debug.c), only built with FISHMOD_DEBUG */

#define FISHMOD_DEBUG_LINES 12
#define FISHMOD_DEBUG_LINE_LEN 40

#define FISHMOD_FLAT_TEST_ALL_LIT 1  // every fish lit (the model's own material), as before the flat fish
#define FISHMOD_FLAT_TEST_ALL_FLAT 2 // every fish flat, even up close

typedef struct FishmodAutoplayStep {
    /* 0x00 */ u16 frames;
    /* 0x02 */ u16 button;
    /* 0x04 */ s8 stickX;
    /* 0x05 */ s8 stickY;
    /* 0x06 */ u8 inPlay; // count only frames of gameplay (not menus or loading), e.g. to wait for Link to be in
    // If set: instead of holding the button, press it every `frames` frames until the pause menu's state is
    // untilPause - 1 (e.g. PAUSE_STATE_MAIN + 1: until the pause menu is open and ready)
    /* 0x07 */ u8 untilPause;
} FishmodAutoplayStep; // size = 0x8

#include "fishmod_watermap.h"
// The scene's baked water floor map, loaded into the zelda arena (free it with ZeldaArena_Free), or NULL if it has
// none
FishmodWaterMapHeader* Fishmod_LoadWaterMap(s16 sceneId);
#include "fishmod_scatter.h"
// The scene's scattered habitat props (fishmod/tools/gen_scatter.py), or NULL
FishmodScatterHeader* Fishmod_LoadScatter(s16 sceneId);
// Adds the scene's habitat-prop collision (rocks) to its collision header, before BgCheck reads it
struct CollisionHeader;
void Fishmod_AddPropCollision(struct PlayState* play, struct CollisionHeader* colHeader);
#if FISHMOD_DEBUG
extern s32 gFishmodNoPropCol; // the debug harness can leave the props' collision out (FISHMOD_SCRIPT_NO_PROPCOL)
#endif

// Time: the 20 minute day and the hidden clock for places where time stands still (fishmod.c)
void Fishmod_AdvanceTime(struct PlayState* play);
void Fishmod_TimeUndoStep(void);
void Fishmod_TimeUpdate(struct PlayState* play);
void Fishmod_TimeOnSceneExit(void);

// Weather and light (fishmod.c)
typedef enum FishmodWeather {
    /* 0 */ FISHMOD_WEATHER_CLEAR,
    /* 1 */ FISHMOD_WEATHER_OVERCAST,
    /* 2 */ FISHMOD_WEATHER_RAIN
} FishmodWeather;
s32 Fishmod_WeatherRoll(s16 sceneId, s32 day);
void Fishmod_OnEnvironmentInit(struct PlayState* play);
s32 Fishmod_Weather(struct PlayState* play);
s32 Fishmod_WeatherRolled(void);
void Fishmod_WeatherRainSound(void);
void Fishmod_WeatherHandBack(struct PlayState* play);
s32 Fishmod_WeatherToday(struct PlayState* play, s16 skyboxId, s32 beforeEnvInit);
s32 Fishmod_WeatherDay(void);
s32 Fishmod_WeatherWholeScene(s16 sceneId, s32 tagType);
void Fishmod_WeatherSetScene(struct PlayState* play, s32 weather);
void Skybox_FishmodReload(struct PlayState* play);
void Fishmod_WeatherClearToday(void);
f32 Fishmod_Light(struct PlayState* play);
// Underwater haze, 0 (camera above water) to 1 (under)
extern f32 gFishmodHaze;
#if FISHMOD_UNDERWATER // (fishmod/build.sh --underwater: samples, not in the game)
// The water from inside it (fishmod_underwater.c): which parts are on. Samples: each to be looked at on its own
// (test mode: L + R steps through all / none / each alone)
#define FISHMOD_UW_GLOW (1 << 0)   // the surface's light from below
#define FISHMOD_UW_SHAFTS (1 << 1) // light shafts
#define FISHMOD_UW_SILT (1 << 2)   // puffs of silt off the bed
#define FISHMOD_UW_DEPTH (1 << 3)  // the haze darker with depth
#define FISHMOD_UW_LIFE (1 << 4)   // schools at the edge of the haze
#define FISHMOD_UW_SOUND (1 << 5)  // the bubbles' sound
#define FISHMOD_UW_ALL 0x3F
#ifndef FISHMOD_UW_DEFAULT
#define FISHMOD_UW_DEFAULT FISHMOD_UW_ALL
#endif
extern s32 gFishmodUW;
// the haze darker with depth: from this deep (the camera, under the surface) to this, down to this share of 256
#define FISHMOD_UW_DEPTH_FROM 60.0f
#define FISHMOD_UW_DEPTH_TO 650.0f
#define FISHMOD_UW_DEPTH_MIN 105
#endif
// the RDP's hardware counters over the last frame (Fishmod_SampleRdp; RDP clock cycles, 24 bits)
typedef struct FishmodRdpCounters {
    u32 clock;
    u32 buf;
    u32 pipe;
    u32 tmem;
} FishmodRdpCounters;
extern FishmodRdpCounters gFishmodRdp;
void Fishmod_SampleRdp(void);
// where the underwater fog is complete (of 1000; vanilla: 1000, the far plane)
#define FISHMOD_HAZE_FOG_FAR 990

#if FISHMOD_DEBUG
void Fishmod_DebugBoot(void);
// True if the autoplay script wants a normal boot (logo, title, file select) instead of going straight to Kokiri
s32 Fishmod_DebugNormalBoot(void);
s32 Fishmod_DebugWantsFish(void);
// Fish per scene roster wanted by the autoplay script (benchmarks), 0 = the game's own count
s32 Fishmod_DebugRosterCount(void);
void Fishmod_AutoplayInput(struct GameState* gameState, Input* inputs);
// The input recorder and its replay (fishmod_debug_inputrec.inc.c): the controller as the game read it this frame; a
// game state about to start; the save memory just read at power-on. The counts are the replay's report.
typedef struct FishmodReplay {
    u32 state;   // the game state's number (0xE1: no recording in the ROM; 0xE2: one for another build)
    u32 segs;    // game states started
    u32 frames;
    u32 early;   // states the replay left before the recording did
    u32 skipped; // the recording's frames those skipped
    u32 late;    // states the replay was still in when the recording left
    u32 forced;  // of those, left by force
    u32 snaps;   // times Link was put back where the recording had him
    u32 rng;     // times the random numbers differed from the recording's
    u32 syncs;   // times those two were checked
    u32 lost;    // (recording) words dropped: nobody listening on the USB
    u32 rom;
    u32 ended;   // 1 once the recording's last frame has played
} FishmodReplay;
extern FishmodReplay gFishmodReplay;
void Fishmod_InputRecInput(struct GameState* gameState, Input* inputs);
void Fishmod_InputRecState(struct GameState* gameState, void (*init)(struct GameState*));
void Fishmod_InputRecSram(u8* sram);
u32* Fishmod_RandState(void);
void Fishmod_DebugPlayUpdate(struct PlayState* play);
void Fishmod_DebugDrawText(struct GameState* gameState, Gfx** gfxP);
void Fishmod_DebugPrintf(s32 line, const char* fmt, ...);
void Fishmod_DebugColNodes(s32 sceneId, s32 used, s32 max);
// A crash or a hang, written to SRAM 0x7C00 ('FFLT') so the save says where it happened (fault_n64.c calls it)
void Fishmod_DebugFault(struct OSThread* thread, const char* exp1, const char* exp2);
#endif

struct Lights;
// the lake's terrain lit by the CPU (fishmod.c, meshpack builds): sets its vertex segment for this frame
Gfx* Fishmod_Relight(struct PlayState* play, struct Lights* lights, Gfx* gfx);
void Fishmod_TerrainRA(struct PlayState* play);
// depth darkening (fishmod.c): the share of the light left at a depth under the surface, of 256
#define FISHMOD_LAKE_SURFACE -1313.0f // (Lake Hylia's, full)
// (off: the bed and the props deep down went to black shapes in the haze; the water's fog shows depth instead)
#define FISHMOD_DEPTH_SHADE 0
#define FISHMOD_DEPTH_FROM 40.0f
#define FISHMOD_DEPTH_TO 500.0f
#define FISHMOD_DEPTH_MIN 0.12f
s32 Fishmod_DepthShade(f32 depth);
// the lake's water surface: tools/meshpack.py's (a 64x64 intensity texture of waves, the colours the frame's:
// z_bg_spot06_objects.c) in a meshpack build; its alpha vanilla's (160 on the lake, 102 on the outflow)
#ifndef FISHMOD_MESHPACK
#define FISHMOD_MESHPACK 0
#endif
#define FISHMOD_WATER_SURFACE FISHMOD_MESHPACK
#define FISHMOD_WATER_ALPHA 160
#define FISHMOD_WATER_ALPHA_OUT 102
// the water's numbers as the game reads them: in debug builds a table in memory (gFishmodWaterTune: the alphas, the
// fog's tint) that the render tools poke between pictures, so variants need no build; in others the numbers here
#define FISHMOD_WT_ALPHA 0
#define FISHMOD_WT_ALPHA_OUT 1
#define FISHMOD_WT_TINT 2
#if FISHMOD_DEBUG
extern s16 gFishmodWaterTune[3];
#define FISHMOD_WATER_TUNE(i, v) (gFishmodWaterTune[i])
#else
#define FISHMOD_WATER_TUNE(i, v) (v)
#endif
// water fog seen from above (fishmod.c Fishmod_WaterFogSetup): the camera-under-water fog by the share of the view's
// ray inside the water, as the RSP's own fog's two numbers scaled for each draw (the lake bed's bands: tools/meshpack.py)
#define FISHMOD_WATER_BANDS 8
typedef struct FishmodWaterFog {
    s32 on;       // the camera over the lake's water
    f32 zA;       // the projection's z / w at view depth d: zA - zB / d
    f32 fm, fo;   // the camera-under-water fog's (the RSP's: alpha = z / w * fm + fo)
    f32 h;        // the eye's height over the lake's surface
    u8 water[3];  // its colour
} FishmodWaterFog;
extern FishmodWaterFog gFishmodWaterFog;
void Fishmod_WaterFogSetup(struct PlayState* play);
// the water's fog colour (the underwater light setting's, seen from above or from under the surface) taken this far
// toward vanilla's water's own colour (its texture's average), of 256: FISHMOD_WATER_SURFACE builds only
#ifndef FISHMOD_WATER_TINT
#define FISHMOD_WATER_TINT 192
#endif
void Fishmod_WaterTint(u8* rgb, s32 amount);
void Fishmod_HazeTint(struct PlayState* play);
s32 Fishmod_WaterFogFactor(f32 depth, s16* fm, s16* fo);
Gfx* Fishmod_WaterFogOff(struct PlayState* play, Gfx* gfx);
void Fishmod_WaterFogBands(struct PlayState* play, Gfx* out);
s32 Fishmod_LakeDrained(struct PlayState* play);
#if FISHMOD_DEBUG
// a script's plant-touch test (FISHMOD_TOUCH_TEST, _SWEEP, _PERIOD): x, y, z, sweep, period (0: off)
extern f32 gFishmodTouchTest[5];
#endif
// The sky last (FISHMOD_BENCH_SKYLAST, a test): drawn after the opaque scene, depth-tested at a fixed depth beyond
// anything in the scene (the cleared depth buffer's is the only one further), so it fills only the pixels nothing
// covers: the same picture, without drawing the sky under the terrain first. The sun and moon the same.
extern s32 gFishmodSkyDepthTest; // (z_play.c sets it around the sky's draw)
#define FISHMOD_SKY_DEPTH_TEST(gfx)                              \
    if (gFishmodSkyDepthTest) {                                    \
        gDPSetDepthSource(gfx, G_ZS_PRIM);                         \
        gDPSetPrimDepth(gfx, 0x7FFE, 0);                           \
        gSPSetOtherMode(gfx, G_SETOTHERMODE_L, 4, 1, Z_CMP);       \
    }                                                              \
    (void)0

#endif
