// The exactness check's stages: enemies, other actors, effects and the weather (fishmod_debug_stages.inc.c says how
// they work).
#include "src/overlays/actors/ovl_En_Test/z_en_test.h"
#include "src/overlays/actors/ovl_En_Tite/z_en_tite.h"
#include "src/overlays/actors/ovl_En_Fz/z_en_fz.h"
#include "src/overlays/actors/ovl_En_Fd/z_en_fd.h"
#include "src/overlays/actors/ovl_En_Bom/z_en_bom.h"
#include "src/overlays/actors/ovl_Bg_Hidan_Dalm/z_bg_hidan_dalm.h"
#include "src/overlays/actors/ovl_Bg_Jya_Cobra/z_bg_jya_cobra.h"
#include "src/overlays/actors/ovl_Object_Kankyo/z_object_kankyo.h"
#include "effect.h"

static Color_RGBA8 sStageWhite = { 255, 255, 255, 255 };
static Color_RGBA8 sStageBlue = { 0, 100, 255, 255 };
static Color_RGBA8 sStageYellow = { 255, 255, 0, 255 };
static Color_RGBA8 sStageRed = { 255, 50, 0, 255 };

/** A point so far ahead of Link, to his right and up from his feet. */
static void StageActors_Point(Player* player, f32 ahead, f32 right, f32 up, Vec3f* pos) {
    s16 yaw = player->actor.shape.rot.y;

    pos->x = player->actor.world.pos.x + Math_SinS(yaw) * ahead - Math_CosS(yaw) * right;
    pos->y = player->actor.world.pos.y + up;
    pos->z = player->actor.world.pos.z + Math_CosS(yaw) * ahead + Math_SinS(yaw) * right;
}

/** Another room of the dungeon, with Link in it: asked for on one frame, entered some frames later. Call it every
 * frame. */
static void StageActors_Room(PlayState* play, Player* player, s32 frame, s32 room, f32 x, f32 y, f32 z, s16 yaw) {
    if (frame == 4) {
        Room_RequestNewRoom(play, &play->roomCtx, room);
    } else if (frame == 10) {
        Room_FinishRoomChange(play, &play->roomCtx);
    }
    if ((frame >= 4) && (frame <= 12)) {
        Stage_PutLink(player, x, y, z, yaw);
    }
}

// A Stalfos beside Link in Hyrule Field: it rises, circles and strikes; Link swings now and then.
static const FishmodAutoplayStep sStageStalfosPads[] = {
    { 30, 0, 0, 0 },
    { 1, BTN_B, 0, 0 },
    { 14, 0, 0, 0 },
    { 20, BTN_R, 0, 0 },
};

static void StageActors_Stalfos(PlayState* play, Player* player, s32 frame) {
    if (frame == 30) {
        Stage_Spawn(play, player, ACTOR_EN_TEST, OBJECT_SK2, 100.0f, 40.0f, 0.0f, STALFOS_TYPE_1);
    }
}

// Every effect in turn before Link, several at a time: splashes, footprints of fire, magma, explosions, dying enemies'
// flames, sparkles, lightning, dust, fuse sparks, hit marks, fire breath, hit sparks and shield particles.
static void StageActors_Effects(PlayState* play, Player* player, s32 frame) {
    static Vec3f sZero = { 0.0f, 0.0f, 0.0f };
    static Vec3f sUp = { 0.0f, 0.3f, 0.0f };
    Vec3f pos;
    Vec3f vel;
    s32 step = (frame - 20) / 2;

    if (frame == 5) {
        Stage_Object(play, OBJECT_KINGDODONGO);
        Stage_Object(play, OBJECT_DODONGO);
    }
    if ((frame < 20) || (frame >= 270) || (frame & 1)) {
        return;
    }
    StageActors_Point(player, 60.0f + (step % 5) * 25.0f, (step % 7) * 20.0f - 60.0f, 20.0f + (step % 3) * 15.0f, &pos);
    vel.x = (step % 5) - 2.0f;
    vel.y = 1.0f;
    vel.z = (step % 3) - 1.0f;
    switch (step % 18) {
        case 0:
            EffectSsGSplash_Spawn(play, &pos, NULL, NULL, (step / 18) % 3, 350);
            break;
        case 1:
            EffectSsGFire_Spawn(play, &pos);
            break;
        case 2:
            EffectSsGMagma_Spawn(play, &pos);
            break;
        case 3:
            EffectSsGMagma2_Spawn(play, &pos, &sStageYellow, &sStageRed, 10, (step / 18) & 1, 100);
            break;
        case 4:
            EffectSsBomb_Spawn(play, &pos, &sZero, &sUp);
            break;
        case 5:
            EffectSsBomb2_SpawnFade(play, &pos, &sZero, &sUp);
            break;
        case 6:
            EffectSsBomb2_SpawnLayered(play, &pos, &sZero, &sUp, 60, 12);
            break;
        case 7:
            EffectSsDeadDb_Spawn(play, &pos, &vel, &sZero, 100, 4, 255, 255, 255, 255, 0, 0, 255, 1, 9, true);
            break;
        case 8:
            EffectSsDeadDd_Spawn(play, &pos, &vel, &sZero, 100, -4, 255, 255, 100, 255, 255, 0, 0, 10, 16);
            EffectSsDeadDd_SpawnRandYellow(play, &pos, 120, -5, 30.0f, 4, 14);
            break;
        case 9:
            EffectSsKiraKira_SpawnDispersed(play, &pos, &vel, &sUp, &sStageWhite, &sStageBlue, 2000, 16);
            break;
        case 10:
            EffectSsKiraKira_SpawnFocused(play, &pos, &vel, &sUp, &sStageYellow, &sStageRed, 1500, 20);
            EffectSsKiraKira_SpawnSmallYellow(play, &pos, &sUp, &sZero);
            break;
        case 11:
            EffectSsLightning_Spawn(play, &pos, &sStageWhite, &sStageBlue, 80, (s16)(step * 0x1234), 16, 4);
            break;
        case 12:
            EffectSsDust_Spawn(play, step & 7, &pos, &vel, &sUp, &sStageWhite, &sStageRed, 150, 20, 16, (step / 18) & 1);
            func_8002857C(play, &pos, &vel, &sUp);
            break;
        case 13:
            EffectSsGSpk_SpawnFuse(play, &player->actor, &pos, &vel, &sUp);
            EffectSsGSpk_SpawnAccel(play, &player->actor, &pos, &vel, &sUp, &sStageYellow, &sStageRed, 100, 5);
            break;
        case 14:
            EffectSsHitMark_SpawnFixedScale(play, (step / 18) & 3, &pos);
            EffectSsHitMark_SpawnCustomScale(play, ((step / 18) + 1) & 3, 500, &pos);
            break;
        case 15:
            // (it takes its display list from whichever object is the segment's)
            gSegments[6] =
                OS_K0_TO_PHYSICAL(play->objectCtx.slots[Object_GetSlot(&play->objectCtx, OBJECT_DODONGO)].segment);
            EffectSsDFire_Spawn(play, &pos, &vel, &sUp, 100, 35, 255, 20, 16);
            break;
        case 16:
            CollisionCheck_SpawnWaterDroplets(play, &pos);
            CollisionCheck_SpawnRedBlood(play, &pos);
            break;
        case 17:
            CollisionCheck_SpawnShieldParticles(play, &pos);
            CollisionCheck_SpawnShieldParticlesWood(play, &pos, &player->actor.projectedPos);
            break;
    }
}

// A Dodongo breathes fire at Link, who strikes it; bombs burn down and blow it and a Tektite up.
static const FishmodAutoplayStep sStageBombsPads[] = {
    { 60, 0, 0, 0 }, { 1, BTN_B, 0, 60 }, { 14, 0, 0, 0 }, { 1, BTN_B, 0, 0 }, { 14, 0, 0, 0 },
};

static void StageActors_Bombs(PlayState* play, Player* player, s32 frame) {
    if (frame == 20) {
        Stage_Spawn(play, player, ACTOR_EN_DODONGO, OBJECT_DODONGO, 90.0f, 0.0f, 0.0f, 0);
    }
    if ((frame == 60) || (frame == 100) || (frame == 150)) {
        Stage_Spawn(play, player, ACTOR_EN_TITE, OBJECT_TITE, 150.0f, 90.0f, 0.0f, TEKTITE_RED);
        Stage_Spawn(play, player, ACTOR_EN_BOM, 0, 130.0f, 70.0f, 0.0f, BOMB_BODY);
        Stage_Spawn(play, player, ACTOR_EN_BOM, 0, 110.0f, -90.0f, 0.0f, BOMB_BODY);
    }
}

// Link with the bow and the hookshot before a wall, aiming about, then along it: the arrows' trails, and the lines and
// the camera against the walls.
static void StageActors_WallsSetup(void) {
    Stage_CItem(0, ITEM_BOW, SLOT_BOW);
    Stage_CItem(1, ITEM_HOOKSHOT, SLOT_HOOKSHOT);
}

static const FishmodAutoplayStep sStageWallsPads[] = {
    // the bow: drawn, then let go
    { 30, 0, 0, 0 },
    { 10, BTN_CLEFT, 0, 0 },
    { 6, 0, 30, 0 },
    { 10, BTN_CLEFT, 0, 0 },
    { 8, 0, 60, 20 },
    { 10, BTN_CLEFT, 0, 0 },
    { 8, 0, 60, -30 },
    { 10, BTN_CLEFT, 0, 0 },
    { 8, 0, 0, 40 },
    { 2, BTN_A, 0, 0 },
    { 10, 0, 0, 0 },
    // the hookshot
    { 10, BTN_CDOWN, 0, 0 },
    { 30, 0, 40, 0 },
    { 10, BTN_CDOWN, 0, 0 },
    { 30, 0, -60, 20 },
    { 2, BTN_A, 0, 0 },
    { 10, 0, 0, 0 },
    // along the walls, the camera behind them
    { 30, 0, 80, 0 },
    { 30, 0, 0, 80 },
    { 30, 0, -80, 0 },
    { 1, BTN_Z, 0, 0 },
    { 30, 0, 80, 40 },
    { 45, 0, -60, -60 },
};

// Rain over Hyrule Field: a storm comes and goes (the light blending to its own and back), the wind turning. From a
// quarter to six: the light also passes from one time of the day to the next.
static void StageActors_Rain(PlayState* play, Player* player, s32 frame) {
    EnvironmentContext* envCtx = &play->envCtx;

    if (frame == 2) {
        envCtx->precipitation[PRECIP_RAIN_MAX] = envCtx->precipitation[PRECIP_RAIN_CUR] = 20;
    } else if (frame == 40) {
        envCtx->precipitation[PRECIP_RAIN_MAX] = 40;
        envCtx->stormRequest = STORM_REQUEST_START;
    } else if (frame == 200) {
        envCtx->stormRequest = STORM_REQUEST_STOP;
    } else if (frame == 100) {
        envCtx->windDirection.x = -60;
        envCtx->windDirection.y = 20;
        envCtx->windDirection.z = 90;
    } else if (frame == 160) {
        envCtx->windDirection.x = envCtx->windDirection.z = 0; // (no wind: the drops fall straight)
    } else if (frame == 190) {
        envCtx->windDirection.x = 100;
        envCtx->windDirection.z = -40;
    }
}

static const FishmodAutoplayStep sStageRunPads[] = {
    { 40, 0, 0, 0 },
    { 50, 0, 0, 80 },
    { 30, 0, 70, 40 },
    { 30, 0, -70, 0 },
};

// Snow over the frozen Zora's Domain: 64 flakes, then fewer.
static void StageActors_Snow(PlayState* play, Player* player, s32 frame) {
    if (frame == 10) {
        play->envCtx.precipitation[PRECIP_SNOW_MAX] = play->envCtx.precipitation[PRECIP_SNOW_CUR] = 64;
    } else if (frame == 200) {
        play->envCtx.precipitation[PRECIP_SNOW_MAX] = 32;
    }
}

// Kokiri Forest's fairies: about the camera; round Link, who stands still (their patience is short here); then
// scattered, as he cuts signs up.
static void StageActors_ChildSetup(void) {
    gSaveContext.save.info.equips.buttonItems[0] = ITEM_SWORD_KOKIRI;
    Inventory_ChangeEquipment(EQUIP_TYPE_SWORD, EQUIP_VALUE_SWORD_KOKIRI);
}

static void StageActors_Kokiri(PlayState* play, Player* player, s32 frame) {
    ObjectKankyo* fairies = (ObjectKankyo*)Stage_FindParams(play, ACTOR_OBJECT_KANKYO, 0);
    s32 i;

    if ((frame == 60) && (fairies != NULL)) {
        for (i = 0; i < 32; i++) {
            fairies->effects[i].timer = 254 - i;
        }
    }
    if ((frame == 160) && (fairies != NULL)) {
        for (i = 0; i < 16; i++) {
            fairies->effects[i].timer = 1280 - i; // (enough of it: they scatter by themselves)
        }
    }
    if ((frame == 20) || (frame == 200) || (frame == 260) || (frame == 320)) {
        Stage_Spawn(play, player, ACTOR_EN_KANBAN, OBJECT_KANBAN, 40.0f, (frame == 260) ? 20.0f : 0.0f, 0.0f, 0x31F);
    }
}

static const FishmodAutoplayStep sStageSignPads[] = {
    { 215, 0, 0, 0 },
    { 1, BTN_B, 0, 0 }, // across
    { 25, 0, 0, 0 },
    { 1, BTN_B, 0, 60 }, // straight on
    { 32, 0, 0, 0 },
    { 1, BTN_B, 0, 0 }, // and a combo
    { 8, 0, 0, 0 },
    { 1, BTN_B, 0, 0 },
    { 8, 0, 0, 0 },
    { 1, BTN_B, 0, 0 },
    { 40, 0, 0, 0 },
    { 1, BTN_B, -60, 0 },
    { 66, 0, 0, 0 },
};

// The Great Fairy gives Link his magic: she's called at once, and her cutscene's waits are cut short.
static void StageActors_FairySetup(void) {
    gSaveContext.save.info.playerData.isMagicAcquired = false;
}

static void StageActors_Fairy(PlayState* play, Player* player, s32 frame) {
    if (frame == 10) {
        Flags_SetSwitch(play, 0x38);
    }
    if (play->csCtx.state != CS_STATE_IDLE) {
        if (play->csCtx.curFrame == 5) {
            play->csCtx.curFrame = 86;
        } else if (play->csCtx.curFrame == 200) {
            play->csCtx.curFrame = 405;
        }
    }
}

// The hammer totems of the Gerudo Training Ground: at rest, then two of them struck away (as if by a hammer's swing)
// and one moved.
static void StageActors_Totems(PlayState* play, Player* player, s32 frame) {
    BgHidanDalm* totem = (BgHidanDalm*)Stage_Find(play, ACTOR_BG_HIDAN_DALM, (frame == 80) ? 1 : 3);

    StageActors_Room(play, player, frame, 5, 1440.0f, -81.0f, -2985.0f, 0x8000);
    if (totem == NULL) {
        return;
    }
    if ((frame == 80) || (frame == 150)) {
        totem->collider.base.acFlags |= AC_HIT;
        player->meleeWeaponAnimation = PLAYER_MWA_HAMMER_FORWARD;
    } else if ((frame >= 110) && (frame < 120)) {
        totem->dyna.actor.world.pos.y += 1.0f;
    }
}

/** A mirror pushed round (as when Link leans on it) from one frame to another. */
static void StageActors_PushMirror(Actor* mirror, s32 frame, s32 from, s32 to) {
    if ((mirror != NULL) && (frame >= from) && (frame < to)) {
        ((BgJyaCobra*)mirror)->dyna.unk_150 = 1.0f;
    }
}

// The Spirit Temple's cobra mirror, alone: at rest, turned twice, at rest.
static void StageActors_Mirror(PlayState* play, Player* player, s32 frame) {
    if (frame == 20) {
        Stage_Object(play, OBJECT_MIR_RAY);
        Stage_Spawn(play, player, ACTOR_BG_JYA_COBRA, OBJECT_JYA_OBJ, 130.0f, 30.0f, 0.0f, 0x0F00);
    }
    StageActors_PushMirror(Stage_Find(play, ACTOR_BG_JYA_COBRA, 0), frame, 60, 150);
}

// Its two mirrors of the big mirror's puzzle, in their room.
static void StageActors_Mirrors(PlayState* play, Player* player, s32 frame) {
    StageActors_Room(play, player, frame, 26, 60.0f, 1743.0f, -190.0f, 0x8000);
    StageActors_PushMirror(Stage_FindParams(play, ACTOR_BG_JYA_COBRA, (s16)0xFF02), frame, 60, 130);
    StageActors_PushMirror(Stage_FindParams(play, ACTOR_BG_JYA_COBRA, (s16)0xFF01), frame, 110, 180);
}

// A Flare Dancer: it lands, runs round Link and spins; it's hit, its core runs out, and it comes back.
static void StageActors_FlareDancer(PlayState* play, Player* player, s32 frame) {
    EnFd* fd = (EnFd*)Stage_Find(play, ACTOR_EN_FD, 0);

    if (frame == 20) {
        Stage_Object(play, OBJECT_FW);
        Stage_Spawn(play, player, ACTOR_EN_FD, OBJECT_FD, 150.0f, 0.0f, 0.0f, 0);
    }
    if ((frame == 250) && (fd != NULL)) {
        fd->collider.base.acFlags |= AC_HIT;
    }
}

// Ice Cavern's Freezards: the ones that stand there, breathing and between breaths, and one that comes for Link; one
// is hit, then one melts.
static void StageActors_Freezards(PlayState* play, Player* player, s32 frame) {
    EnFz* fz = (EnFz*)Stage_Find(play, ACTOR_EN_FZ, 1);

    StageActors_Room(play, player, frame, 1, 0.0f, -10.0f, 1190.0f, 0x8000);
    if (fz != NULL) {
        if (frame == 270) {
            fz->collider1.base.acFlags |= AC_HIT;
            fz->actor.colChkInfo.damageReaction = 0xF;
            fz->actor.colChkInfo.damage = 2;
        } else if (frame == 290) {
            fz->collider1.base.acFlags |= AC_HIT;
            fz->actor.colChkInfo.damageReaction = 2;
            fz->actor.colChkInfo.damage = 8;
        }
    }
}

// The magic carpet, its salesman on it, in the Haunted Wasteland: alone, with Link on it too, then with two bombs.
static void StageActors_Carpet(PlayState* play, Player* player, s32 frame) {
    if (frame == 5) {
        Stage_PutLink(player, 1506.0f, Stage_FloorY(play, 1506.0f, -300.0f, 3400.0f), 3400.0f, 0);
    } else if (frame == 50) {
        Stage_PutLink(player, 1550.0f, Stage_FloorY(play, 1550.0f, -300.0f, 3600.0f), 3600.0f, 0x8000);
    } else if ((frame == 70) || (frame == 80)) {
        Stage_Spawn(play, player, ACTOR_EN_BOM, 0, 60.0f, (frame == 70) ? -10.0f : 40.0f, 0.0f, BOMB_BODY);
    }
}

// Link on Epona in Hyrule Field: a gallop, turns, a halt; then he gets off and she stands by.
static void StageActors_EponaSetup(void) {
    SET_EVENTCHKINF(EVENTCHKINF_EPONA_OBTAINED);
    R_EXITED_SCENE_RIDING_HORSE = true;
}

static void StageActors_Epona(PlayState* play, Player* player, s32 frame) {
    if (frame == 0) {
        R_EXITED_SCENE_RIDING_HORSE = false; // (it would last into the stages after this one)
    }
}

static const FishmodAutoplayStep sStageEponaPads[] = {
    { 30, 0, 0, 0 },
    { 30, 0, 0, 80 },
    { 1, BTN_A, 0, 80 }, // a spur
    { 60, 0, 30, 80 },
    { 40, 0, -50, 50 },
    { 45, 0, 0, 0 },
    { 1, BTN_A, 0, 0 }, // off
    { 60, 0, 0, 0 },
    { 40, 0, 0, 80 },
    { 70, 0, 0, 0 },
};

// Lon Lon Ranch by day: child Link among the horses.
static void StageActors_Ranch(PlayState* play, Player* player, s32 frame) {
    if (frame == 5) {
        Stage_PutLink(player, 820.0f, 0.0f, -950.0f, 0x8000);
    }
}

// Night in Hyrule Field: a ring of torches, more lights than an actor can take, and a crowd of cuccos inside it, which
// Link runs into. For a while the Lens of Truth is on, and shows two more Stalfos.
static void StageActors_CrowdSetup(void) {
    gSaveContext.save.info.playerData.isMagicAcquired = true;
    gSaveContext.save.info.playerData.magicLevel = 1;
    gSaveContext.save.info.playerData.magic = MAGIC_NORMAL_METER;
    Stage_CItem(2, ITEM_LENS_OF_TRUTH, SLOT_LENS_OF_TRUTH);
}

static void StageActors_Crowd(PlayState* play, Player* player, s32 frame) {
    s32 i;

    if (frame == 5) {
        Stage_KillActors(play, -1);
    } else if ((frame >= 10) && (frame < 26)) {
        i = frame - 10;
        Stage_Spawn(play, player, ACTOR_OBJ_SYOKUDAI, OBJECT_SYOKUDAI, Math_CosS(i * 0x1000) * 130.0f + 80.0f,
                    Math_SinS(i * 0x1000) * 130.0f, 0.0f, 0x1400);
    } else if ((frame >= 30) && (frame < 54)) {
        i = frame - 30;
        Stage_Spawn(play, player, ACTOR_EN_NIW, OBJECT_NIW, 40.0f + (i / 6) * 25.0f, (i % 6) * 22.0f - 55.0f, 0.0f, 0);
    } else if ((frame == 110) || (frame == 112)) {
        Stage_Spawn(play, player, ACTOR_EN_TEST, OBJECT_SK2, 150.0f, (frame - 111) * 60.0f, 0.0f,
                    STALFOS_TYPE_INVISIBLE);
    } else if (frame == 140) {
        gSaveContext.save.info.playerData.magic = MAGIC_NORMAL_METER;
        play->actorCtx.lensActive = true;
        gSaveContext.magicState = MAGIC_STATE_CONSUME_LENS;
        play->interfaceCtx.lensMagicConsumptionTimer = 80;
    } else if (frame == 200) {
        play->actorCtx.lensActive = false;
    }
}

// Twelve push blocks in the Fire Temple's hall: all still; one slides; still again; one's collision is switched off and
// on; one goes and another comes. Link walks into them.
static void StageActors_Platforms(PlayState* play, Player* player, s32 frame) {
    DynaPolyActor* first = (DynaPolyActor*)Stage_Find(play, ACTOR_OBJ_OSHIHIKI, 0);
    DynaPolyActor* third = (DynaPolyActor*)Stage_Find(play, ACTOR_OBJ_OSHIHIKI, 2);
    s32 i;

    if ((frame >= 20) && (frame < 32)) {
        i = frame - 20;
        Stage_Spawn(play, player, ACTOR_OBJ_OSHIHIKI, 0, 90.0f + (i / 4) * 70.0f, (i % 4) * 70.0f - 105.0f, 0.0f,
                    0xFF00);
    }
    if ((first == NULL) || (third == NULL)) {
        return;
    }
    if ((frame >= 110) && (frame < 140)) {
        first->actor.world.pos.x += 2.0f;
    } else if ((frame >= 140) && (frame < 150)) {
        first->actor.shape.rot.y += 0x400;
    } else if (frame == 190) {
        DynaPoly_DisableCollision(play, &play->colCtx.dyna, third->bgId);
    } else if (frame == 205) {
        DynaPoly_EnableCollision(play, &play->colCtx.dyna, third->bgId);
    } else if (frame == 220) {
        Actor_Kill(&third->actor);
    } else if (frame == 240) {
        Stage_Spawn(play, player, ACTOR_OBJ_OSHIHIKI, 0, 60.0f, 60.0f, 40.0f, 0xFF00);
    }
}

static const FishmodAutoplayStep sStageIntoPads[] = {
    { 60, 0, 0, 0 },
    { 30, 0, 0, 80 },
    { 20, 0, 60, 40 },
    { 20, 0, -60, 40 },
};

// Crows and butterflies about Link in Hyrule Field, and a Wolfos, which holds its guard's last frame.
static void StageActors_Birds(PlayState* play, Player* player, s32 frame) {
    s32 i;

    if ((frame >= 10) && (frame < 18)) {
        i = frame - 10;
        Stage_Spawn(play, player, ACTOR_EN_CROW, OBJECT_CROW, 150.0f + (i / 4) * 80.0f, (i % 4) * 80.0f - 120.0f,
                    90.0f, 0);
        Stage_Spawn(play, player, ACTOR_EN_BUTTE, 0, 60.0f + (i / 4) * 30.0f, (i % 4) * 30.0f - 45.0f, 40.0f, i & 1);
    } else if (frame == 30) {
        Stage_Spawn(play, player, ACTOR_EN_WF, OBJECT_WF, 120.0f, 30.0f, 0.0f, (s16)0xFF00);
    }
}

// Three Stalfos and three Tektites, and one of each struck dead: they come apart, the others don't.
static void StageActors_Breaking(PlayState* play, Player* player, s32 frame) {
    s32 i;

    if ((frame >= 20) && (frame < 23)) {
        i = frame - 20;
        Stage_Spawn(play, player, ACTOR_EN_TEST, OBJECT_SK2, 140.0f, i * 90.0f - 90.0f, 0.0f, STALFOS_TYPE_1);
        Stage_Spawn(play, player, ACTOR_EN_TITE, OBJECT_TITE, 220.0f, i * 90.0f - 90.0f, 0.0f,
                    (i == 1) ? TEKTITE_BLUE : TEKTITE_RED);
    } else if ((frame == 150) || (frame == 210)) {
        EnTest* test = (EnTest*)Stage_Find(play, ACTOR_EN_TEST, 1);
        EnTite* tite = (EnTite*)Stage_Find(play, ACTOR_EN_TITE, (frame == 150) ? 1 : 0);

        if (test != NULL) {
            test->bodyCollider.base.acFlags |= AC_HIT;
            test->actor.colChkInfo.damageReaction = 0;
            test->actor.colChkInfo.damage = 50;
        }
        if (tite != NULL) {
            tite->collider.base.acFlags |= AC_HIT;
            tite->actor.colChkInfo.damageReaction = 0;
            tite->actor.colChkInfo.damage = 50;
        }
    }
}

static const FishmodStage sStagesActors[] = {
    {
        .name = "actors_stalfos",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 300,
        .frame = StageActors_Stalfos,
        STAGE_PADS(sStageStalfosPads),
    },
    {
        .name = "actors_effects",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 290,
        .frame = StageActors_Effects,
    },
    {
        .name = "actors_bombs",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 280,
        .frame = StageActors_Bombs,
        STAGE_PADS(sStageBombsPads),
    },
    {
        .name = "actors_walls",
        .entrance = ENTR_FIRE_TEMPLE_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 370,
        .setup = StageActors_WallsSetup,
        STAGE_PADS(sStageWallsPads),
    },
    {
        .name = "actors_rain",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(5, 45),
        .frames = 340,
        .frame = StageActors_Rain,
        STAGE_PADS(sStageRunPads),
    },
    {
        .name = "actors_snow",
        .entrance = ENTR_ZORAS_DOMAIN_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 300,
        .frame = StageActors_Snow,
        STAGE_PADS(sStageRunPads),
    },
    {
        .name = "actors_kokiri",
        .entrance = ENTR_KOKIRI_FOREST_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .setup = StageActors_ChildSetup,
        .frame = StageActors_Kokiri,
        STAGE_PADS(sStageSignPads),
    },
    {
        // (the Lost Woods, whose sound has a reverb at half the rate)
        .name = "actors_lost_woods",
        .entrance = ENTR_LOST_WOODS_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 200,
        STAGE_PADS(sStageRunPads),
    },
    {
        .name = "actors_great_fairy",
        .entrance = ENTR_GREAT_FAIRYS_FOUNTAIN_MAGIC_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .setup = StageActors_FairySetup,
        .frame = StageActors_Fairy,
    },
    {
        .name = "actors_totems",
        .entrance = ENTR_GERUDO_TRAINING_GROUND_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 240,
        .frame = StageActors_Totems,
    },
    {
        .name = "actors_mirror",
        .entrance = ENTR_SPIRIT_TEMPLE_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 220,
        .frame = StageActors_Mirror,
    },
    {
        .name = "actors_mirrors",
        .entrance = ENTR_SPIRIT_TEMPLE_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 230,
        .frame = StageActors_Mirrors,
    },
    {
        .name = "actors_flare_dancer",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .frame = StageActors_FlareDancer,
    },
    {
        .name = "actors_freezards",
        .entrance = ENTR_ICE_CAVERN_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .frame = StageActors_Freezards,
    },
    {
        .name = "actors_carpet",
        .entrance = ENTR_HAUNTED_WASTELAND_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 170,
        .frame = StageActors_Carpet,
    },
    {
        .name = "actors_epona",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 370,
        .setup = StageActors_EponaSetup,
        .frame = StageActors_Epona,
        STAGE_PADS(sStageEponaPads),
    },
    {
        .name = "actors_ranch",
        .entrance = ENTR_LON_LON_RANCH_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 200,
        .frame = StageActors_Ranch,
        STAGE_PADS(sStageRunPads),
    },
    {
        .name = "actors_market",
        .entrance = ENTR_MARKET_DAY_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 200,
        STAGE_PADS(sStageRunPads),
    },
    {
        .name = "actors_crowd",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(22, 0),
        .frames = 240,
        .setup = StageActors_CrowdSetup,
        .frame = StageActors_Crowd,
        STAGE_PADS(sStageIntoPads),
    },
    {
        .name = "actors_platforms",
        .entrance = ENTR_FIRE_TEMPLE_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 300,
        .frame = StageActors_Platforms,
        STAGE_PADS(sStageIntoPads),
    },
    {
        .name = "actors_birds",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 240,
        .frame = StageActors_Birds,
        STAGE_PADS(sStageStalfosPads),
    },
    {
        .name = "actors_breaking",
        .entrance = ENTR_HYRULE_FIELD_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 300,
        .frame = StageActors_Breaking,
    },
};
