// The exactness check's stages: the fish, the lake, the Fishing Pond, the pause menu, text, the title screen and the file
// select (fishmod_debug_stages.inc.c says how they work).
#include "src/overlays/actors/ovl_En_Fishmod/z_en_fishmod.h"
#include "src/overlays/actors/ovl_Fishing/z_fishing.h"

// Lake Hylia with 300 fish, seen from the shore: Link stands at the water, then walks along it. The lake's own actors
// go first: with them the heap is full at a few fish, and how many come depends on the build.
static void StageFish_Lake300(PlayState* play, Player* player, s32 frame) {
    if (frame == 0) {
        Stage_PutLink(player, -649.0f, Stage_FloorY(play, -649.0f, -1283.0f, 3121.0f), 3121.0f, 0);
    }
    if (frame == 5) {
        Stage_KillActors(play, ACTOR_EN_FISHMOD);
    }
    if (frame > 200) {
        Stage_WalkTo(play, player, -649.0f, 3700.0f, 40.0f, 0);
    }
}

/*
 * Lake Hylia.
 */

/** A lake stage's start: Link on the north beach, and the lake's own actors gone (as in fish_lake300). */
static void StageFish_LakeStart(PlayState* play, Player* player, s32 frame) {
    if (frame == 0) {
        Stage_PutLink(player, -649.0f, Stage_FloorY(play, -649.0f, -1283.0f, 3121.0f), 3121.0f, 0);
    }
    if (frame == 5) {
        Stage_KillActors(play, ACTOR_EN_FISHMOD);
    }
}

// The camera swung round over the weed beds, down through the surface and up again every second or two: fish near and
// far, the scenery's set made again every frame, the specks under the water begun and cleared.
static void StageFish_Dive(PlayState* play, Player* player, s32 frame) {
    s16 turn = frame * 0x240;
    f32 x = -700.0f + Math_SinS(turn) * 250.0f;
    f32 z = 6500.0f + Math_CosS(turn) * 250.0f;
    f32 y = -1340.0f + Math_CosS(frame * 0x500) * 130.0f;

    StageFish_LakeStart(play, player, frame);
    Stage_HoldCamera(play, x, y, z, x + Math_CosS(turn) * 100.0f, y - 15.0f, z - Math_SinS(turn) * 100.0f);
}

// The camera still to the bit, for longer than the scenery's set is kept: over the water, then under it.
static void StageFish_Still(PlayState* play, Player* player, s32 frame) {
    StageFish_LakeStart(play, player, frame);
    if (frame < 150) {
        Stage_HoldCamera(play, -649.0f, -1190.0f, 3000.0f, -600.0f, -1330.0f, 3600.0f);
    } else {
        Stage_HoldCamera(play, -600.0f, -1400.0f, 3950.0f, -600.0f, -1430.0f, 4400.0f);
    }
}

// The light on the lake: a day's worth of sun in a few seconds from before dawn, lightning, and the hour changed at once.
static void StageFish_Light(PlayState* play, Player* player, s32 frame) {
    StageFish_LakeStart(play, player, frame);
    Stage_HoldCamera(play, -649.0f, -1150.0f, 2950.0f, -500.0f, -1330.0f, 3700.0f);
    if (frame == 210) {
        gSaveContext.save.dayTime = CLOCK_TIME(22, 0);
    } else if (frame > 20) {
        gSaveContext.save.dayTime += 0x80;
    }
    if (frame == 100) {
        play->envCtx.lightningState = LIGHTNING_ON;
    }
    if ((frame >= 100) && ((frame % 40) == 20)) {
        gLightningStrike.delayTimer = 600.0f; // (a strike now)
    }
}

// Link through each kind of plant that bends or drifts out of his way: put to one side of it and moved across, the
// camera held by it. Adult with the Iron Boots, for the deep ones.
static const Vec3s sStagePlantSpots[] = {
    { -3674, -1524, 5765 }, // ribbon weed, broadleaf, grass
    { -3906, -1479, 5925 }, // big pondweed, bush weed, vines
    { -247, -1640, 6879 },  // kelp, tall weed
    { 453, -1316, 8835 },   // the reeds, the pond's and the clump
    { 1218, -1323, 8604 },  // rushes, lily pads
    { -1029, -2401, 6206 }, // fan weed
    { 2965, -1322, 5963 },  // cattails
    { 832, -1320, 2682 },   // irises, floating leaves
};
#define STAGE_PLANT_FRAMES 26

static void StageFish_PlantsSetup(void) {
    Inventory_ChangeEquipment(EQUIP_TYPE_BOOTS, EQUIP_VALUE_BOOTS_IRON);
    Inventory_ChangeEquipment(EQUIP_TYPE_TUNIC, EQUIP_VALUE_TUNIC_ZORA);
}

static void StageFish_Plants(PlayState* play, Player* player, s32 frame) {
    s32 n = (frame - 10) / STAGE_PLANT_FRAMES;
    s32 t = (frame - 10) % STAGE_PLANT_FRAMES;

    StageFish_LakeStart(play, player, frame);
    if ((frame >= 10) && (n < ARRAY_COUNT(sStagePlantSpots))) {
        const Vec3s* at = &sStagePlantSpots[n];

        Stage_PutLink(player, at->x - 45.0f + t * 4.0f, at->y, at->z + 4.0f, 0x4000);
        Stage_HoldCamera(play, at->x + 30.0f, at->y + 70.0f, at->z - 140.0f, at->x, at->y + 30.0f, at->z);
    }
}

// Link swimming over the weed, turning hard, diving now and then, with the game's own camera behind him.
static const FishmodAutoplayStep sStageSwimPads[] = {
    { 20, 0, 0, 80 }, { 1, BTN_A, 0, 80 },  { 12, 0, 0, 80 },  { 15, 0, 80, 0 }, { 25, BTN_A, 0, 0 },
    { 10, 0, 0, 0 },  { 15, 0, -80, 20 }, { 12, 0, 0, -80 }, { 1, BTN_A, 80, 40 }, { 15, 0, 80, 40 },
};

static void StageFish_Swim(PlayState* play, Player* player, s32 frame) {
    StageFish_LakeStart(play, player, frame);
    if (frame == 6) {
        Stage_PutLink(player, -640.0f, -1330.0f, 3900.0f, 0);
    }
}

/*
 * The rod (gFishmodRodInfo.state is its FishmodRodState).
 */

/** Takes the rod out, casts it once it's in hand, and leaves the controller alone from then on. */
static void StageFish_Cast(s32 frame, f32 power) {
    s32 press = false;

    switch (gFishmodRodInfo.state) {
        case ROD_STATE_NONE:
        case ROD_STATE_HELD:
            press = (frame >= 40) && ((frame % 16) < 2);
            break;
        case ROD_STATE_WINDUP: // (held to charge it)
            press = gFishmodRodInfo.castPower < power;
            break;
    }
    Stage_Pad(press ? BTN_CLEFT : 0, 0, 0);
}

/** The nearest fish to the tackle put on the hook's end and made to bite. */
static void StageFish_Bite(PlayState* play) {
    FishmodRod* rod = gFishmodDebugRod;
    void (*setState)(EnFishmod*, s32) = Stage_Ovl(ACTOR_EN_FISHMOD, EnFishmod_FishSetState);
    void (*bite)(EnFishmod*) = Stage_Ovl(ACTOR_EN_FISHMOD, EnFishmod_RodBite);
    EnFishmod* best = NULL;
    f32 bestDist = 1e9f;
    Actor* actor;

    if ((rod == NULL) || (setState == NULL) || (rod->fish != NULL)) {
        return;
    }
    for (actor = play->actorCtx.actorLists[ACTORCAT_FISH].head; actor != NULL; actor = actor->next) {
        EnFishmod* fish = (EnFishmod*)actor;
        f32 dist;

        if ((actor->id != ACTOR_EN_FISHMOD) || (fish->species == NULL) || (fish->fishState != FISH_STATE_WANDER)) {
            continue;
        }
        dist = Math_Vec3f_DistXYZ(&actor->world.pos, &rod->bobberPos);
        if (dist < bestDist) {
            bestDist = dist;
            best = fish;
        }
    }
    if (best == NULL) {
        return;
    }
    best->actor.world.pos.x = rod->bobberPos.x;
    best->actor.world.pos.y = FISHMOD_ROD_BAIT_Y(rod) - 4.0f;
    best->actor.world.pos.z = rod->bobberPos.z + 6.0f;
    best->actor.prevPos = best->actor.world.pos;
    setState(best, FISH_STATE_BITE);
    best->stateTimer = 10;
    best->biteStruck = true;
    bite(best);
}

// The bobber: cast, left to float among the fish, then a fish on it that runs and rolls, the camera by it; reeled as
// the line lets it.
static void StageFish_RodBobber(PlayState* play, Player* player, s32 frame) {
    StageFish_LakeStart(play, player, frame);
    if (gFishmodRodInfo.state < ROD_STATE_FLYING) {
        StageFish_Cast(frame, 0.6f);
    } else if (gFishmodRodInfo.state == ROD_STATE_FLOAT) {
        if (gFishmodRodInfo.biting) {
            Stage_Pad(((frame & 3) == 0) ? BTN_B : 0, 0, 0);
        } else if (frame >= 170) {
            StageFish_Bite(play);
        } else if ((frame % 30) == 0) {
            Stage_Pad(0, 70, 0); // (a twitch)
        }
    } else if (gFishmodRodInfo.state == ROD_STATE_FIGHT) {
        if ((gFishmodDebugRod != NULL) && (((FishmodRod*)gFishmodDebugRod)->fish != NULL)) {
            Vec3f* pos = &((FishmodRod*)gFishmodDebugRod)->fish->actor.world.pos;

            Stage_HoldCamera(play, pos->x + 90.0f, pos->y + 20.0f, pos->z - 60.0f, pos->x, pos->y, pos->z);
        }
        Stage_Pad((gFishmodRodInfo.tension < 40.0f) ? BTN_A : 0, 0, gFishmodRodInfo.leaping ? -70 : 0);
    }
}

static void StageFish_SinkSetup(void) {
    FISHMOD_SET_RIG(FISHMOD_RIG_LURE_SINKING);
}

// The sinking lure: through the air, down to the bed with the camera after it, hopped along it, and drawn in.
static void StageFish_RodSink(PlayState* play, Player* player, s32 frame) {
    StageFish_LakeStart(play, player, frame);
    if (gFishmodRodInfo.state < ROD_STATE_FLYING) {
        StageFish_Cast(frame, 0.9f);
    } else if (gFishmodRodInfo.state >= ROD_STATE_FLOAT) {
        Stage_Pad((frame > 280) ? (BTN_A | BTN_R) : ((frame > 200) && ((frame % 40) < 15)) ? BTN_A : 0, 0, 0);
    }
}

/*
 * The lake drained, as adult finds it before the Water Temple is cleared, then full again.
 */
static void StageFish_DrainedSetup(void) {
    CLEAR_EVENTCHKINF(EVENTCHKINF_RESTORED_LAKE_HYLIA);
    CLEAR_EVENTCHKINF(EVENTCHKINF_4A);
}

/** The way to open water asked for in both halves of the lake, as a fish by a bank does: made again if the level has
 * changed. */
static void StageFish_AskOpenWater(PlayState* play) {
    s32 (*dir)(PlayState*, f32, f32, s16*) = Stage_Ovl(ACTOR_EN_FISHMOD, EnFishmod_OpenWaterDir);
    s16 yaw;

    if (dir != NULL) {
        dir(play, -649.0f, 3400.0f, &yaw);
        dir(play, -900.0f, 6200.0f, &yaw);
    }
}

static void StageFish_Drained(PlayState* play, Player* player, s32 frame) {
    StageFish_LakeStart(play, player, frame);
    Stage_HoldCamera(play, -900.0f + frame, -1850.0f, 6200.0f, -1000.0f, -2100.0f, 6500.0f);
    if (frame == 130) {
        WaterBox* boxes = SEGMENTED_TO_VIRTUAL(play->colCtx.colHeader->waterBoxes);

        boxes[2].ySurface = boxes[3].ySurface = -1313; // (WATER_LEVEL_RAISED: the lake's own actor has gone)
        SET_EVENTCHKINF(EVENTCHKINF_RESTORED_LAKE_HYLIA);
    }
    if ((frame == 20) || (frame == 132)) {
        StageFish_AskOpenWater(play);
    }
}

/*
 * The other water with fish (Kokiri Forest's): the camera kept by one of them.
 */
static void StageFish_Follow(PlayState* play, Player* player, s32 frame) {
    Actor* actor = play->actorCtx.actorLists[ACTORCAT_FISH].head;

    while ((actor != NULL) && !((actor->id == ACTOR_EN_FISHMOD) && (((EnFishmod*)actor)->species != NULL))) {
        actor = actor->next;
    }
    if ((actor != NULL) && (frame >= 20)) {
        Vec3f* pos = &actor->world.pos;

        Stage_HoldCamera(play, pos->x + Math_SinS(frame * 0x180) * 120.0f, pos->y + 70.0f,
                         pos->z + Math_CosS(frame * 0x180) * 120.0f, pos->x, pos->y, pos->z);
    }
}

/*
 * The Fishing Pond.
 */

/** Through what's being said, B (the page out at once) and A (the next) in turn; false once no text is up. */
static s32 StageFish_PressOn(PlayState* play, s32 frame) {
    if (Message_GetState(&play->msgCtx) == TEXT_STATE_NONE) {
        return false;
    }
    Stage_Pad(((frame % 4) == 0) ? BTN_A : ((frame % 4) == 2) ? BTN_B : 0, 0, 0);
    return true;
}

/** Begins to fish as the owner does at the end of his talk (all but the last thing he says left out). */
static void StageFish_PondBegin(PlayState* play) {
    Fishing* owner = (Fishing*)Stage_FindParams(play, ACTOR_FISHING, EN_FISH_OWNER);

    if (owner != NULL) {
        owner->stateAndTimer = 5;
        Message_StartTextbox(play, 0x4080, &owner->actor);
    }
}

/** The pond's cast (B), held out, then the line drawn in until the next. */
static void StageFish_PondCast(s32 frame, s32 castAt, s32 reelAt) {
    u16 button = 0;

    if ((frame >= castAt) && (frame < castAt + 3)) {
        button = BTN_B;
    } else if (frame >= reelAt) {
        button = BTN_A | (((frame % 60) < 40) ? BTN_R : 0);
    }
    Stage_Pad(button, 0, 0);
}

// The owner's whole talk (paid, how it's done), then the rod in hand, a long cast, and the line drawn in.
static void StageFish_PondTalk(PlayState* play, Player* player, s32 frame) {
    Actor* owner = Stage_FindParams(play, ACTOR_FISHING, EN_FISH_OWNER);
    static s16 sSince; // frames since he stopped talking

    if (frame == 0) {
        sSince = 0;
        gSaveContext.save.info.playerData.rupees = 50;
    }
    if ((frame == 20) && (owner != NULL)) {
        // (in front of the counter, facing him)
        Stage_PutLink(player, owner->world.pos.x - 50.0f, Stage_FloorY(play, 110.0f, 20.0f, 1178.0f), 1178.0f,
                      Math_Atan2S(owner->world.pos.z - 1178.0f, 50.0f));
    }
    if (play->interfaceCtx.unk_260 == 0) {
        // (until he has given the rod)
        if (!StageFish_PressOn(play, frame)) {
            Stage_Pad(((frame > 40) && ((frame % 4) == 0)) ? BTN_A : 0, 0, 0);
        }
        return;
    }
    if (sSince++ == 0) {
        Stage_PutLink(player, 0.0f, Stage_FloorY(play, 0.0f, 20.0f, 980.0f), 980.0f, 0x8000);
    }
    StageFish_PondCast(sSince, 30, 140);
}

// The line uncast for a while, then cast, with the child's rod.
static void StageFish_PondChild(PlayState* play, Player* player, s32 frame) {
    if (frame == 20) {
        Stage_PutLink(player, 0.0f, Stage_FloorY(play, 0.0f, 20.0f, 980.0f), 980.0f, 0x8000);
        StageFish_PondBegin(play);
    }
    if ((frame > 20) && StageFish_PressOn(play, frame)) {
        return;
    }
    StageFish_PondCast(frame, 130, 230);
}

// The sinking lure: a prize won before, so it lies in one of four places; Link looks in each, finds it, puts it on and
// casts it.
static void StageFish_PondSinkSetup(void) {
    HIGH_SCORE(HS_FISHING) |= HS_FISH_PRIZE_ADULT;
}

static void StageFish_PondSink(PlayState* play, Player* player, s32 frame) {
    static const Vec3s sPlaces[] = { { -364, -30, -269 }, { 1129, 3, -855 }, { -480, 0, -1055 }, { 553, -48, -508 } };
    static s16 sSince; // frames since he put it on (-1 until he finds it)

    if (frame == 0) {
        sSince = -1;
    }
    if (frame == 20) {
        StageFish_PondBegin(play);
    }
    if (play->msgCtx.textId == 0x409A) {
        sSince = 0; // (what's said when he finds it)
    }
    if ((frame <= 20) || StageFish_PressOn(play, frame)) {
        return;
    }
    if (sSince < 0) {
        const Vec3s* at = &sPlaces[(frame / 3) % ARRAY_COUNT(sPlaces)];

        Stage_PutLink(player, at->x, at->y, at->z, 0);
        Stage_Pad(0, 0, 0);
        return;
    }
    if (play->csCtx.state != CS_STATE_IDLE) {
        // (held up: put on with A)
        Stage_Pad(((frame % 4) == 0) ? BTN_A : 0, 0, 0);
        return;
    }
    if (++sSince == 20) {
        Stage_PutLink(player, 0.0f, Stage_FloorY(play, 0.0f, 20.0f, 980.0f), 980.0f, 0x8000);
    }
    StageFish_PondCast(sSince, 40, 170);
}

// The reeds and the lily pads: Link through both corners of them, some of the pond's fish among them, and the owner
// brought there too.
static void StageFish_PondReeds(PlayState* play, Player* player, s32 frame) {
    static const Vec3s sCorner[] = { { 740, -22, 260 }, { -620, -22, -470 } };
    const Vec3s* at = &sCorner[frame / 100];
    s32 t = frame % 100;
    f32 x = at->x - 90.0f + t * 1.8f;
    f32 z = at->z + Math_SinS(t * 0x600) * 90.0f;
    s32 i;

    if (frame < 10) {
        return;
    }
    Stage_HoldCamera(play, at->x * 0.55f, 90.0f, at->z * 0.55f, at->x, -20.0f, at->z);
    Stage_PutLink(player, x, Stage_FloorY(play, x, 20.0f, z), z, 0x4000);
    if ((t % 25) == 10) {
        Actor* owner = Stage_FindParams(play, ACTOR_FISHING, EN_FISH_OWNER);

        if (owner != NULL) {
            owner->world.pos.x = at->x + 40.0f;
            owner->world.pos.y = 0.0f;
            owner->world.pos.z = at->z + 40.0f;
        }
        for (i = 0; i < 6; i++) {
            Actor* fish = Stage_FindParams(play, ACTOR_FISHING, EN_FISH_PARAM + i);

            if (fish != NULL) {
                fish->world.pos.x = at->x - 75.0f + i * 30.0f;
                fish->world.pos.y = -35.0f;
                fish->world.pos.z = at->z + ((i & 1) ? 30.0f : -30.0f);
                ((Fishing*)fish)->lilyTimer = 10 + i * 5;
            }
        }
    }
}

/*
 * The pause menu: opened twice, the equipment page (Link's portrait) with things put on and taken off, closed.
 */
static void StageFish_Pause(PlayState* play, Player* player, s32 frame) {
    static const struct {
        s16 frame;
        u16 button;
        s8 x;
        s8 y;
    } sSteps[] = {
        { 60, BTN_START }, { 100, BTN_Z },    { 135, 0, 80, 0 },  { 142, BTN_A },     { 155, 0, 0, -80 },
        { 162, BTN_A },    { 175, 0, 80, 0 }, { 182, BTN_A },     { 195, BTN_START }, { 235, BTN_START },
        { 280, BTN_R },    { 315, BTN_START },
    };
    s32 i;

    Stage_Pad(0, 0, 0);
    for (i = 0; i < ARRAY_COUNT(sSteps); i++) {
        if ((frame >= sSteps[i].frame) && (frame < sSteps[i].frame + 3)) {
            Stage_Pad(sSteps[i].button, sSteps[i].x, sSteps[i].y);
        }
    }
}

/*
 * Text: boxes opened and gone on with (Message_ContinueTextbox, as the shopkeepers do), then the ocarina taken out twice.
 */
static const u16 sStageTextIds[] = { 0x407B, 0x407C, 0x407F, 0x4080, 0x4084, 0x4088, 0x408D, 0x2D };

/** The texts one after another from a frame on; true while they last. */
static s32 StageFish_Texts(PlayState* play, s32 frame, s32 start) {
    static s16 sText;

    if (frame < start) {
        return true;
    }
    if (frame == start) {
        sText = 0;
        Message_StartTextbox(play, sStageTextIds[0], NULL);
        return true;
    }
    switch (Message_GetState(&play->msgCtx)) {
        case TEXT_STATE_NONE:
            return false;
        case TEXT_STATE_CHOICE:
        case TEXT_STATE_EVENT:
        case TEXT_STATE_DONE:
            if (sText < ARRAY_COUNT(sStageTextIds) - 1) {
                Message_CloseTextbox(play);
                Message_ContinueTextbox(play, sStageTextIds[++sText]);
                Stage_Pad(0, 0, 0);
                return true;
            }
            if (Message_GetState(&play->msgCtx) != TEXT_STATE_DONE) {
                Message_CloseTextbox(play);
            }
            break;
    }
    // (the first text at its own pace, the rest put out at once with B)
    Stage_Pad(((frame % 4) == 0) ? BTN_A : ((frame % 4) == 2) && (sText != 0) ? BTN_B : 0, 0, 0);
    return true;
}

static void StageFish_TextSetup(void) {
    Stage_CItem(1, ITEM_OCARINA_FAIRY, SLOT_OCARINA);
}

static void StageFish_Text(PlayState* play, Player* player, s32 frame) {
    static s16 sSince;
    s32 t;

    if (frame == 0) {
        sSince = 0;
    }
    if ((sSince == 0) && StageFish_Texts(play, frame, 40)) {
        return;
    }
    // (the ocarina out, three notes, away; again)
    t = sSince++ % 70;
    Stage_Pad((t == 20) ? BTN_CDOWN
              : (t == 40) ? BTN_CLEFT
              : (t == 45) ? BTN_CUP
              : (t == 50) ? BTN_CRIGHT
              : (t == 58) ? BTN_B
                          : 0,
              0, 0);
}

// The same texts in Japanese, whose glyphs are read by the wide loader. (The next stage's save is back in English.)
static void StageFish_TextJpnSetup(void) {
    gSaveContext.language = LANGUAGE_JPN;
}

static void StageFish_TextJpn(PlayState* play, Player* player, s32 frame) {
    StageFish_Texts(play, frame, 30);
}

/*
 * The title screen, and the file select with a file in it (the last ones: they leave play).
 */
static void StageFish_TitleSetup(void) {
    gSaveContext.gameMode = GAMEMODE_TITLE_SCREEN;
}

// The logo, then START to the file select.
static void StageFish_Title(PlayState* play, Player* player, s32 frame) {
    Stage_Pad(((frame > 200) && ((frame % 20) < 2)) ? BTN_START : 0, 0, 0);
}

static void StageFish_File(PlayState* play, Player* player, s32 frame) {
    if (frame == 10) {
        gSaveContext.fileNum = 0;
        Sram_WriteSave(&play->sramCtx);
    }
    if (frame == 15) {
        play->state.running = false;
        SET_NEXT_GAMESTATE(&play->state, FileSelect_Init, FileSelectState);
    }
}

// (from the 15th frame on: the menu comes in, down over its files and buttons, the copy and erase menus, a file opened
// and closed, and a name begun)
static void StageFish_FileMenu(GameState* gameState, s32 frame) {
    static const struct {
        s16 frame;
        u16 button;
        s8 y;
    } sSteps[] = {
        { 80, BTN_A },      // the file: opened
        { 120, BTN_B },     // and back
        { 150, 0, -80 },    { 160, 0, -80 }, { 170, 0, -80 }, // to the copy button
        { 180, BTN_A },     { 220, BTN_A },  // a file to copy
        { 250, BTN_B },     { 280, BTN_B },  // back out
        { 310, 0, -80 },    { 320, BTN_A },  // to erase
        { 350, BTN_B },     { 380, 0, 80 },  { 390, 0, 80 }, { 400, 0, 80 }, // up to an empty file
        { 410, BTN_A },     // a name for it
    };
    s32 i;

    Stage_Pad(0, 0, 0);
    for (i = 0; i < ARRAY_COUNT(sSteps); i++) {
        if ((frame >= sSteps[i].frame) && (frame < sSteps[i].frame + 3)) {
            Stage_Pad(sSteps[i].button, 0, sSteps[i].y);
        }
    }
}

static const FishmodStage sStagesFish[] = {
    {
        .name = "fish_lake300",
        .entrance = ENTR_LAKE_HYLIA_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 300,
        .fish = 300,
        .frame = StageFish_Lake300,
    },
    {
        .name = "fish_dive",
        .entrance = ENTR_LAKE_HYLIA_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 220,
        .fish = 300,
        .frame = StageFish_Dive,
    },
    {
        .name = "fish_still",
        .entrance = ENTR_LAKE_HYLIA_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 290,
        .fish = 300,
        .frame = StageFish_Still,
    },
    {
        .name = "fish_light",
        .entrance = ENTR_LAKE_HYLIA_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(4, 0),
        .frames = 280,
        .fish = 100,
        .frame = StageFish_Light,
    },
    {
        .name = "fish_plants",
        .entrance = ENTR_LAKE_HYLIA_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 230,
        .fish = 100,
        .setup = StageFish_PlantsSetup,
        .frame = StageFish_Plants,
    },
    {
        .name = "fish_swim",
        .entrance = ENTR_LAKE_HYLIA_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(9, 0),
        .frames = 260,
        .fish = 300,
        .frame = StageFish_Swim,
        STAGE_PADS(sStageSwimPads),
    },
    {
        .name = "fish_rod_bobber",
        .entrance = ENTR_LAKE_HYLIA_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .fish = 300,
        .frame = StageFish_RodBobber,
    },
    {
        .name = "fish_rod_sink",
        .entrance = ENTR_LAKE_HYLIA_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 360,
        .fish = 300,
        .setup = StageFish_SinkSetup,
        .frame = StageFish_RodSink,
    },
    {
        .name = "fish_drained",
        .entrance = ENTR_LAKE_HYLIA_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 240,
        .fish = 300,
        .setup = StageFish_DrainedSetup,
        .frame = StageFish_Drained,
    },
    {
        .name = "fish_kokiri",
        .entrance = ENTR_KOKIRI_FOREST_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 110,
        .frame = StageFish_Follow,
    },
    {
        .name = "pond_talk",
        .entrance = ENTR_FISHING_POND_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .frame = StageFish_PondTalk,
    },
    {
        .name = "pond_child",
        .entrance = ENTR_FISHING_POND_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 300,
        .frame = StageFish_PondChild,
    },
    {
        .name = "pond_sink",
        .entrance = ENTR_FISHING_POND_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .setup = StageFish_PondSinkSetup,
        .frame = StageFish_PondSink,
    },
    {
        .name = "pond_reeds",
        .entrance = ENTR_FISHING_POND_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 200,
        .frame = StageFish_PondReeds,
    },
    {
        .name = "pause_kakariko",
        .entrance = ENTR_KAKARIKO_VILLAGE_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 350,
        .frame = StageFish_Pause,
    },
    {
        .name = "pause_kokiri",
        .entrance = ENTR_KOKIRI_FOREST_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 350,
        .frame = StageFish_Pause,
    },
    {
        .name = "text",
        .entrance = ENTR_KOKIRI_FOREST_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .setup = StageFish_TextSetup,
        .frame = StageFish_Text,
    },
    {
        .name = "text_jpn",
        .entrance = ENTR_KOKIRI_FOREST_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 250,
        .setup = StageFish_TextJpnSetup,
        .frame = StageFish_TextJpn,
    },
    {
        .name = "title",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 320,
        .cutscene = CS_INDEX_3,
        .setup = StageFish_TitleSetup,
        .frame = StageFish_Title,
    },
    {
        .name = "file_select",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 460,
        .frame = StageFish_File,
        .other = StageFish_FileMenu,
    },
};
