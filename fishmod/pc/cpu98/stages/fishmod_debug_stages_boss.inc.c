// The exactness check's stages: the bosses (fishmod_debug_stages.inc.c says how they work).
//
// No fight is played well here: a boss's intro is cut short by its own timers, then its attacks, its wounds and its
// death are started by calling the overlay's functions or setting its state on fixed frames.
#include "src/overlays/actors/ovl_Bg_Sst_Floor/z_bg_sst_floor.h"
#include "src/overlays/actors/ovl_Boss_Dodongo/z_boss_dodongo.h"
#include "src/overlays/actors/ovl_Boss_Fd/z_boss_fd.h"
#include "src/overlays/actors/ovl_Boss_Fd2/z_boss_fd2.h"
#include "src/overlays/actors/ovl_Boss_Ganon/z_boss_ganon.h"
#include "src/overlays/actors/ovl_Boss_Ganon2/z_boss_ganon2.h"
#include "src/overlays/actors/ovl_Boss_Mo/z_boss_mo.h"
#include "src/overlays/actors/ovl_Boss_Sst/z_boss_sst.h"
#include "src/overlays/actors/ovl_Boss_Tw/z_boss_tw.h"
#include "src/overlays/actors/ovl_Boss_Va/z_boss_va.h"
#include "src/overlays/actors/ovl_En_Ganon_Mant/z_en_ganon_mant.h"

// The overlays' functions the stages start things with (reached by Stage_Ovl; those that take only the boss, or a flag
// too, are called through the same type: StageBoss_Call).
#define STAGE_BOSS_FUNC(name) extern void name()
STAGE_BOSS_FUNC(BossDodongo_SetupBlowFire);
STAGE_BOSS_FUNC(BossDodongo_SetupRoll);
STAGE_BOSS_FUNC(BossDodongo_SetupExplode);
STAGE_BOSS_FUNC(BossDodongo_SetupDamaged);
STAGE_BOSS_FUNC(BossFd2_SetupBreatheFire);
STAGE_BOSS_FUNC(BossFd2_SetupClawSwipe);
STAGE_BOSS_FUNC(BossFd2_SetupDeath);
STAGE_BOSS_FUNC(BossSst_HandSetupReadySlam);
STAGE_BOSS_FUNC(BossSst_HandSetupReadySweep);
STAGE_BOSS_FUNC(BossSst_HandSetupReadyPunch);
STAGE_BOSS_FUNC(BossSst_HandSetupReadyClap);
STAGE_BOSS_FUNC(BossSst_HandSetupFrozen);
STAGE_BOSS_FUNC(BossSst_HandSetupStunned);
STAGE_BOSS_FUNC(BossSst_HeadSetupReadyCharge);
STAGE_BOSS_FUNC(BossSst_HeadSetupStunned);
STAGE_BOSS_FUNC(BossSst_HeadSetupVulnerable);
STAGE_BOSS_FUNC(BossSst_HeadSetupDamage);
STAGE_BOSS_FUNC(BossSst_HeadSetupDeath);
STAGE_BOSS_FUNC(BossGanon_SetupPoundFloor);
STAGE_BOSS_FUNC(BossGanon_SetupChargeLightBall);
STAGE_BOSS_FUNC(BossGanon_SetupChargeBigMagic);
STAGE_BOSS_FUNC(BossGanon_SetupBlock);
STAGE_BOSS_FUNC(BossGanon_SetupHitByLightBall);
STAGE_BOSS_FUNC(BossGanon_SetupVulnerable);
STAGE_BOSS_FUNC(BossGanon_SetupDamaged);
STAGE_BOSS_FUNC(BossGanon_SetupDeathCutscene);
STAGE_BOSS_FUNC(func_80900580); // Ganon: swings his sword
STAGE_BOSS_FUNC(func_809000A0); // ... stunned
STAGE_BOSS_FUNC(func_80900210); // ... hit
STAGE_BOSS_FUNC(func_80901020); // ... dies
STAGE_BOSS_FUNC(BossTw_SetupShootBeam);
STAGE_BOSS_FUNC(BossTw_SetupWait);
STAGE_BOSS_FUNC(BossTw_TwinrovaSetupFly);
STAGE_BOSS_FUNC(BossTw_TwinrovaSetupChargeBlast);
STAGE_BOSS_FUNC(BossTw_TwinrovaDamage);
STAGE_BOSS_FUNC(BossTw_AddPlayerFreezeEffect);
STAGE_BOSS_FUNC(BossVa_SetupSupportCut);
STAGE_BOSS_FUNC(BossVa_KillBari);

static s32 sStageFight; // frames since the fight began (-1: not yet)

/** Frames since `on` was first true (0 then; -1 before). Once a frame, from a stage's first on. */
static s32 StageBoss_Fight(s32 frame, s32 on) {
    if (frame == 0) {
        sStageFight = -1;
    }
    if ((sStageFight >= 0) || on) {
        sStageFight++;
    }
    return sStageFight;
}

/** Calls an overlay's function on its boss as the boss's update would: its object (or another: objectId) in segment 6,
 * where its animations are. */
static void StageBoss_Call(PlayState* play, void* boss, s16 objectId, void* func, s32 arg) {
    Actor* actor = boss;
    void (*call)(void*, PlayState*, s32) = Stage_Ovl(actor->overlayEntry - gActorOverlayTable, func);
    s32 slot = (objectId != 0) ? Object_GetSlot(&play->objectCtx, objectId) : actor->objectSlot;

    if ((call != NULL) && (slot >= 0)) {
        gSegments[6] = OS_K0_TO_PHYSICAL(play->objectCtx.slots[slot].segment);
        call(boss, play, arg);
    }
}

/*
 * King Dodongo.
 */

/** (His profile bears the small Dodongos' id.) */
static BossDodongo* StageKd_Find(PlayState* play) {
    return (BossDodongo*)Stage_Find(play, ACTOR_EN_DODONGO, 0);
}

/** The intro cut to some 60 frames; the fight's frame. */
static s32 StageKd_Fight(PlayState* play, Player* player, BossDodongo* kd, s32 frame) {
    if (frame == 5) {
        Stage_PutLink(player, -890.0f, -1230.0f, -2804.0f, 0);
    }
    if (kd == NULL) {
        return StageBoss_Fight(frame, false);
    }
    if ((kd->csState == 2) && (kd->unk_198 > 101) && (kd->unk_198 < 155)) {
        kd->unk_198 = 101;
    } else if (kd->csState == 4) {
        if (kd->unk_198 > 91) {
            kd->unk_198 = 91; // (the music starts at 90)
        } else if ((kd->unk_198 > 30) && (kd->unk_198 < 88)) {
            kd->unk_198 = 30;
        }
    }
    return StageBoss_Fight(frame, (kd->csState == 4) && (kd->unk_198 == 0) && (play->csCtx.state == CS_STATE_IDLE));
}

// Fire breath at Link, a roll into the walls, and the lava at each of its five heights on the way.
static void StageKd_Fire(PlayState* play, Player* player, s32 frame) {
    static const f32 sLava[] = { 2.0f, 1.8f, 1.5f, 1.2f, 1.0f };
    BossDodongo* kd = (BossDodongo*)StageKd_Find(play);
    s32 t = StageKd_Fight(play, player, kd, frame);

    if ((kd == NULL) || (t < 0)) {
        return;
    }
    kd->unk_224 = sLava[(t / 40) % ARRAY_COUNT(sLava)];
    if (t == 5) {
        StageBoss_Call(play, kd, 0, BossDodongo_SetupBlowFire, 0);
    }
}

// A bomb swallowed, sword blows, then the death: the last roll, the lava turned to rock.
static void StageKd_Death(PlayState* play, Player* player, s32 frame) {
    BossDodongo* kd = (BossDodongo*)StageKd_Find(play);
    s32 t = StageKd_Fight(play, player, kd, frame);

    if ((kd == NULL) || (t < 0)) {
        return;
    }
    if (t == 5) {
        StageBoss_Call(play, kd, 0, BossDodongo_SetupExplode, 0);
    } else if (t == 60) {
        StageBoss_Call(play, kd, 0, BossDodongo_SetupDamaged, 0);
    } else if (t == 90) {
        kd->health = 0;
    }
}

/*
 * Volvagia.
 */

/** The intro cut short; the fight's frame, Link on the floor between the holes. */
static s32 StageFd_Fight(PlayState* play, Player* player, BossFd* fd, s32 frame) {
    s32 t;

    if (frame == 5) {
        Stage_PutLink(player, 340.0f, player->actor.world.pos.y, 0.0f, 0x4000);
    }
    if (fd == NULL) {
        return StageBoss_Fight(frame, false);
    }
    if (fd->introState == BFD_CS_EMERGE) {
        if (fd->timers[3] > 192) {
            fd->timers[3] = 192; // (the platform goes at 190, the music starts at 160)
        } else if ((fd->timers[3] < 158) && (fd->timers[2] > 10)) {
            fd->timers[2] = 10;
        }
    }
    t = StageBoss_Fight(frame, (frame > 30) && (fd->introState == BFD_CS_NONE));
    if (t == 1) {
        Stage_PutLink(player, 120.0f, 100.0f, 120.0f, -0x8000);
    }
    return t;
}

/** Volvagia sent out of the ground to fly: at Link (rocks false) or to the ceiling. */
static void StageFd_FlyOut(BossFd* fd, s32 rocks) {
    fd->handoffSignal = FD2_SIGNAL_FLY;
    fd->work[BFD_FLY_COUNT] = rocks ? 1 : 0;
}

// Flying after Link, breathing fire.
static void StageFd_Fly(PlayState* play, Player* player, s32 frame) {
    BossFd* fd = (BossFd*)Stage_Find(play, ACTOR_BOSS_FD, 0);
    s32 t = StageFd_Fight(play, player, fd, frame);

    if ((fd == NULL) || (t < 0)) {
        return;
    }
    if (t == 2) {
        StageFd_FlyOut(fd, false);
    } else if ((t > 60) && ((t % 60) == 0)) {
        fd->fireBreathTimer = 20;
    }
}

// Up to the ceiling, and the rocks it brings down.
static void StageFd_Rocks(PlayState* play, Player* player, s32 frame) {
    BossFd* fd = (BossFd*)Stage_Find(play, ACTOR_BOSS_FD, 0);
    s32 t = StageFd_Fight(play, player, fd, frame);

    if ((fd == NULL) || (t < 0)) {
        return;
    }
    if (t == 2) {
        StageFd_FlyOut(fd, true);
    }
}

// In its hole: fire breath, a swipe, then the hammer's blow on its face and the sword's.
static void StageFd_Hole(PlayState* play, Player* player, s32 frame) {
    static ColliderElement sBlow;
    BossFd* fd = (BossFd*)Stage_Find(play, ACTOR_BOSS_FD, 0);
    BossFd2* fd2 = (BossFd2*)Stage_Find(play, ACTOR_BOSS_FD2, 0);
    s32 t = StageFd_Fight(play, player, fd, frame);

    if ((fd2 == NULL) || (t < 0)) {
        return;
    }
    if (t == 70) {
        StageBoss_Call(play, fd2, 0, BossFd2_SetupBreatheFire, 0);
    } else if (t == 150) {
        StageBoss_Call(play, fd2, 0, BossFd2_SetupClawSwipe, 0);
    } else if ((t == 180) || (t == 220)) {
        fd2->work[FD2_INVINC_TIMER] = 0;
        sBlow.atDmgInfo.dmgFlags = (t == 180) ? DMG_HAMMER_SWING : DMG_SLASH_MASTER;
        fd2->collider.elements[0].base.acElemFlags |= ACELEM_HIT;
        fd2->collider.elements[0].base.acHitElem = &sBlow;
    }
}

// The death: back into the hole, up again burning, the bones falling, the skull breaking.
static void StageFd_Death(PlayState* play, Player* player, s32 frame) {
    BossFd* fd = (BossFd*)Stage_Find(play, ACTOR_BOSS_FD, 0);
    BossFd2* fd2 = (BossFd2*)Stage_Find(play, ACTOR_BOSS_FD2, 0);
    s32 t = StageFd_Fight(play, player, fd, frame);

    if ((fd == NULL) || (fd2 == NULL) || (t < 0)) {
        return;
    }
    if (t == 60) {
        fd->actor.colChkInfo.health = 0;
        StageBoss_Call(play, fd2, 0, BossFd2_SetupDeath, 0);
    } else if (t == 80) {
        fd2->work[FD2_HOLE_COUNTER] = 90;
    }
}

/*
 * Bongo Bongo.
 */

/** The intro cut to some 120 frames; the fight's frame. */
static s32 StageSst_Fight(PlayState* play, Player* player, BossSst* head, s32 frame) {
    if (frame == 5) {
        Stage_PutLink(player, -50.0f, 900.0f, 0.0f, -0x8000);
    }
    if (head == NULL) {
        return StageBoss_Fight(frame, false);
    }
    if ((sStageFight < 0) && (frame > 10) && (head->timer > 22) && (head->timer <= 178)) {
        head->timer = 22;
    }
    return StageBoss_Fight(frame, (frame > 30) && (play->csCtx.state == CS_STATE_IDLE));
}

// The hands' attacks, one after another, and the drum struck.
static void StageSst_Hands(PlayState* play, Player* player, s32 frame) {
    Actor* head = Stage_FindParams(play, ACTOR_BOSS_SST, BONGO_HEAD);
    Actor* left = Stage_FindParams(play, ACTOR_BOSS_SST, BONGO_LEFT_HAND);
    Actor* right = Stage_FindParams(play, ACTOR_BOSS_SST, BONGO_RIGHT_HAND);
    BgSstFloor* drum = (BgSstFloor*)Stage_Find(play, ACTOR_BG_SST_FLOOR, 0);
    s32 t = StageSst_Fight(play, player, (BossSst*)head, frame);

    if ((left == NULL) || (right == NULL) || (t < 0)) {
        return;
    }
    if (t == 5) {
        StageBoss_Call(play, left, 0, BossSst_HandSetupReadySlam, 0);
    } else if (t == 70) {
        StageBoss_Call(play, right, 0, BossSst_HandSetupReadySweep, 0);
    } else if (t == 140) {
        StageBoss_Call(play, left, 0, BossSst_HandSetupReadyPunch, 0);
    } else if (t == 200) {
        StageBoss_Call(play, left, 0, BossSst_HandSetupReadyClap, 0);
    } else if ((t == 170) && (drum != NULL)) {
        drum->dyna.actor.params = BONGOFLOOR_HIT;
    }
}

// The hands frozen and stunned, the head's charge, then the head down and struck.
static void StageSst_Head(PlayState* play, Player* player, s32 frame) {
    Actor* head = Stage_FindParams(play, ACTOR_BOSS_SST, BONGO_HEAD);
    Actor* left = Stage_FindParams(play, ACTOR_BOSS_SST, BONGO_LEFT_HAND);
    Actor* right = Stage_FindParams(play, ACTOR_BOSS_SST, BONGO_RIGHT_HAND);
    s32 t = StageSst_Fight(play, player, (BossSst*)head, frame);

    if ((head == NULL) || (left == NULL) || (right == NULL) || (t < 0)) {
        return;
    }
    if (t == 5) {
        StageBoss_Call(play, left, 0, BossSst_HandSetupFrozen, 0);
    } else if (t == 15) {
        StageBoss_Call(play, right, 0, BossSst_HandSetupStunned, 0);
    } else if (t == 60) {
        StageBoss_Call(play, head, 0, BossSst_HeadSetupReadyCharge, 0);
    } else if (t == 140) {
        StageBoss_Call(play, head, 0, BossSst_HeadSetupStunned, 0);
    } else if (t == 180) {
        StageBoss_Call(play, head, 0, BossSst_HeadSetupVulnerable, 0);
    } else if (t == 210) {
        StageBoss_Call(play, head, 0, BossSst_HeadSetupDamage, 0);
    }
}

static void StageSst_Death(PlayState* play, Player* player, s32 frame) {
    Actor* head = Stage_FindParams(play, ACTOR_BOSS_SST, BONGO_HEAD);
    s32 t = StageSst_Fight(play, player, (BossSst*)head, frame);

    if ((head != NULL) && (t == 5)) {
        StageBoss_Call(play, head, 0, BossSst_HeadSetupDeath, 0);
    }
}

/*
 * Ganondorf.
 */

/** The intro cut to its end (some 80 frames); the fight's frame. */
static s32 StageGanon_Fight(PlayState* play, BossGanon* ganon, s32 frame) {
    if (ganon == NULL) {
        return StageBoss_Fight(frame, false);
    }
    if (sStageFight < 0) {
        if ((ganon->csState == 17) && (ganon->csTimer >= 3)) {
            ganon->csState = 22;
            ganon->csTimer = 10;
        } else if ((ganon->csState == 22) && (ganon->csTimer > 55) && (ganon->csTimer < 100)) {
            ganon->csTimer = 100;
        }
    }
    return StageBoss_Fight(frame, (frame > 30) && (play->csCtx.state == CS_STATE_IDLE));
}

// His attacks.
static void StageGanon_Attacks(PlayState* play, Player* player, s32 frame) {
    BossGanon* ganon = (BossGanon*)Stage_Find(play, ACTOR_BOSS_GANON, 0);
    s32 t = StageGanon_Fight(play, ganon, frame);

    if (t == 5) {
        StageBoss_Call(play, ganon, OBJECT_GANON_ANIME1, BossGanon_SetupPoundFloor, 0);
    } else if (t == 90) {
        StageBoss_Call(play, ganon, OBJECT_GANON_ANIME1, BossGanon_SetupChargeLightBall, 0);
    } else if (t == 180) {
        StageBoss_Call(play, ganon, OBJECT_GANON_ANIME1, BossGanon_SetupBlock, 0);
    } else if (t == 210) {
        StageBoss_Call(play, ganon, OBJECT_GANON_ANIME1, BossGanon_SetupChargeBigMagic, 0);
    }
}

// Struck down and beaten, and the cape: held by each arm and by the shoulders, blown about, thrown far out of the
// shadow's picture, torn.
static void StageGanon_Cape(PlayState* play, Player* player, s32 frame) {
    BossGanon* ganon = (BossGanon*)Stage_Find(play, ACTOR_BOSS_GANON, 0);
    EnGanonMant* cape = (EnGanonMant*)Stage_Find(play, ACTOR_EN_GANON_MANT, 0);
    s32 t = StageGanon_Fight(play, ganon, frame);

    if ((ganon == NULL) || (cape == NULL) || (t < 0)) {
        return;
    }
    if (t == 5) {
        cape->attachRightArmTimer = 20.0f;
    } else if (t == 30) {
        cape->attachLeftArmTimer = 20.0f;
    } else if (t == 55) {
        cape->attachShouldersTimer = 20.0f;
    } else if (t == 80) {
        StageBoss_Call(play, ganon, OBJECT_GANON_ANIME1, BossGanon_SetupHitByLightBall, 0);
    } else if (t == 130) {
        StageBoss_Call(play, ganon, OBJECT_GANON_ANIME1, BossGanon_SetupVulnerable, 0);
    } else if (t == 170) {
        StageBoss_Call(play, ganon, OBJECT_GANON_ANIME1, BossGanon_SetupDamaged, 0);
    } else if (t == 200) {
        cape->tearTimer = 20;
    } else if ((t >= 220) && (t < 260)) {
        s32 i;
        s32 j;

        for (i = 0; i < GANON_MANT_NUM_STRANDS; i++) {
            for (j = 1; j < GANON_MANT_NUM_JOINTS; j++) {
                cape->strands[i].velocities[j].x += (i - 5) * 4.0f;
                cape->strands[i].velocities[j].z += ((t & 16) ? 12.0f : -12.0f);
            }
        }
    }
}

// His death, up to the castle shaking (the scene it leaves for isn't the stage's).
static void StageGanon_Death(PlayState* play, Player* player, s32 frame) {
    BossGanon* ganon = (BossGanon*)Stage_Find(play, ACTOR_BOSS_GANON, 0);
    s32 t = StageGanon_Fight(play, ganon, frame);

    if ((ganon == NULL) || (t < 0)) {
        return;
    }
    if (t == 0) {
        Stage_Object(play, OBJECT_GANON_ANIME2);
    } else if (t == 10) {
        StageBoss_Call(play, ganon, OBJECT_GANON_ANIME2, BossGanon_SetupDeathCutscene, 0);
    } else if (t > 10) {
        // (his words shut as they come, and each wait cut)
        if (((ganon->csState == 3) || (ganon->csState == 5)) && (ganon->csTimer == 20)) {
            Message_CloseTextbox(play);
        } else if ((ganon->csState == 3) && (ganon->csTimer == 40)) {
            ganon->csTimer = 100;
        } else if ((ganon->csState == 8) && (ganon->csTimer > 60)) {
            ganon->csTimer = 5;
        }
    }
}

/*
 * Ganon.
 */

// (the tower's fall seen already)
static void StageGanon2_Setup(void) {
    Stage_BossesMet();
    Flags_SetEventChkInf(EVENTCHKINF_GERUDO_CAUGHT_TOWER_FALL);
}

/** The intro cut to the change of shape, the drop and the roar; the fight's frame. */
static s32 StageGanon2_Fight(PlayState* play, BossGanon2* ganon, s32 frame) {
    if (ganon == NULL) {
        return StageBoss_Fight(frame, false);
    }
    if (sStageFight < 0) {
        s32 counter = ganon->unk_398;

        switch (ganon->unk_39C) {
            case 1:
                if (counter >= 3) {
                    ganon->unk_39C = 16;
                    ganon->unk_398 = 55;
                    ganon->actor.world.pos.x = ganon->actor.world.pos.z = -200.0f;
                    ganon->actor.world.pos.y = 1289.0f;
                    ganon->actor.shape.yOffset = 7000.0f;
                }
                break;
            case 18:
                if ((counter > 31) && (counter < 60)) {
                    ganon->unk_398 = 60;
                }
                break;
            case 22:
                if (counter > 82) {
                    ganon->unk_39C = 27; // (past what Zelda and Link do meanwhile)
                    ganon->unk_398 = 24;
                }
                break;
            case 28:
                if (counter == 15) {
                    Message_CloseTextbox(play);
                } else if (counter == 25) {
                    ganon->unk_398 = 40;
                }
                break;
        }
    }
    return StageBoss_Fight(frame, (ganon->unk_337 == 1) && (play->csCtx.state == CS_STATE_IDLE));
}

// The intro, then his swords, the light arrow's stun and a blow.
static void StageGanon2_Attacks(PlayState* play, Player* player, s32 frame) {
    BossGanon2* ganon = (BossGanon2*)Stage_Find(play, ACTOR_BOSS_GANON2, 0);
    s32 t = StageGanon2_Fight(play, ganon, frame);

    if ((t == 50) || (t == 110)) {
        StageBoss_Call(play, ganon, OBJECT_GANON2, func_80900580, 0);
    } else if (t == 160) {
        StageBoss_Call(play, ganon, OBJECT_GANON2, func_809000A0, 0);
    } else if (t == 200) {
        StageBoss_Call(play, ganon, OBJECT_GANON2, func_80900210, 0);
    }
}

// His death, to where he lies dead.
static void StageGanon2_Death(PlayState* play, Player* player, s32 frame) {
    BossGanon2* ganon = (BossGanon2*)Stage_Find(play, ACTOR_BOSS_GANON2, 0);
    s32 t = StageGanon2_Fight(play, ganon, frame);

    if ((ganon == NULL) || (t < 5)) {
        return;
    }
    if (t == 5) {
        StageBoss_Call(play, ganon, OBJECT_GANON2, func_80901020, 0);
    } else if ((ganon->unk_39C == 3) && (ganon->unk_398 == 20)) {
        Message_CloseTextbox(play);
        ganon->unk_398 = 70;
    } else if ((ganon->unk_39C == 5) && (ganon->unk_398 == 120)) {
        ganon->unk_39C = 7; // (the last blow, which Link would strike)
        ganon->unk_398 = 0;
    }
}

/*
 * Morpha.
 */

// The core and its arm: Link grasped at, the arm cut and melting, the core out on the platform.
static void StageMo_Fight(PlayState* play, Player* player, s32 frame) {
    BossMo* arm = (BossMo*)Stage_FindParams(play, ACTOR_BOSS_MO, BOSSMO_TENTACLE);
    BossMo* core = (BossMo*)Stage_FindParams(play, ACTOR_BOSS_MO, 0);

    if (frame == 5) {
        Stage_PutLink(player, 180.0f, 20.0f, -180.0f, -0x2000);
    }
    if ((arm == NULL) || (core == NULL)) {
        return;
    }
    if (frame == 260) {
        arm->cutIndex = 15; // (as BossMo_CoreCollisionCheck does for the hookshot)
        arm->meltIndex = 16;
        arm->cutScale = 1.0f;
        arm->work[MO_TENT_ACTION_STATE] = 100; // MO_TENT_CUT
        arm->timers[0] = 40;
    } else if (frame == 300) {
        core->work[MO_CORE_ACTION_STATE] = 5; // MO_CORE_STUNNED
        core->timers[0] = 60;
        core->actor.world.pos.x = 180.0f;
        core->actor.world.pos.y = 120.0f;
        core->actor.world.pos.z = -180.0f;
        core->actor.speed = 0.0f;
        core->actor.velocity.y = 0.0f;
    }
}

// The whole death: the core bursts, the water drains to the ceiling and the last drop falls.
static void StageMo_Death(PlayState* play, Player* player, s32 frame) {
    BossMo* arm = (BossMo*)Stage_FindParams(play, ACTOR_BOSS_MO, BOSSMO_TENTACLE);
    BossMo* core = (BossMo*)Stage_FindParams(play, ACTOR_BOSS_MO, 0);

    if (frame == 5) {
        Stage_PutLink(player, 180.0f, 20.0f, -180.0f, -0x2000);
    }
    if ((frame == 30) && (arm != NULL) && (core != NULL)) {
        core->csState = 100; // MO_DEATH_START (as BossMo_CoreCollisionCheck does at the last blow)
        core->actor.colChkInfo.health = 0;
        core->actor.world.pos.x = 100.0f;
        core->actor.world.pos.y = 50.0f;
        core->actor.world.pos.z = -100.0f;
        arm->drawActor = false;
        arm->work[MO_TENT_ACTION_STATE] = 200; // MO_TENT_DEATH_START
        arm->baseAlpha = 0.0f;
    }
}

/*
 * Twinrova.
 */
#define STAGE_TW_KOTAKE 0 // (TW_KOTAKE, TW_KOUME, TW_TWINROVA: z_boss_tw.c)
#define STAGE_TW_KOUME 1
#define STAGE_TW_TWINROVA 2

static void StageTw_SetupMirror(void) {
    Stage_BossesMet();
    Inventory_ChangeEquipment(EQUIP_TYPE_SHIELD, EQUIP_VALUE_SHIELD_MIRROR);
}

/** A sister put up in front of Link, about to shoot, the other out of the way; Link on the middle of the floor. */
static void StageTw_Beam(PlayState* play, Player* player, s16 shooter, f32 otherX, f32 otherZ) {
    Actor* tw = Stage_FindParams(play, ACTOR_BOSS_TW, shooter);
    Actor* other = Stage_FindParams(play, ACTOR_BOSS_TW, !shooter);

    if ((tw == NULL) || (other == NULL)) {
        return;
    }
    Stage_PutLink(player, 0.0f, 240.0f, 0.0f, 0);
    tw->world.pos.x = 0.0f;
    tw->world.pos.y = 400.0f;
    tw->world.pos.z = 600.0f;
    tw->shape.rot.x = tw->world.rot.x = 0;
    tw->shape.rot.y = tw->world.rot.y = -0x8000;
    other->world.pos.x = otherX;
    other->world.pos.y = 400.0f;
    other->world.pos.z = otherZ;
    StageBoss_Call(play, tw, 0, BossTw_SetupShootBeam, 0);
}

// Each sister's beam sent back off the Mirror Shield, tilted about: at her sister, the walls and the floor.
static void StageTw_Reflect(PlayState* play, Player* player, s32 frame) {
    s32 t = frame % 190;

    if (frame == 20) {
        StageTw_Beam(play, player, STAGE_TW_KOTAKE, 60.0f, 750.0f);
    } else if (frame == 210) {
        StageTw_Beam(play, player, STAGE_TW_KOUME, -600.0f, 0.0f);
    }
    if (t > 40) {
        // (the shield up, then to the left, the right and down)
        Stage_Pad(BTN_R, (t < 125) ? 0 : (t < 138) ? -40 : (t < 150) ? 40 : 0, (t < 150) ? 0 : 50);
    }
}

// Kotake's beam taken: Link frozen.
static void StageTw_Frozen(PlayState* play, Player* player, s32 frame) {
    if (frame == 20) {
        StageTw_Beam(play, player, STAGE_TW_KOTAKE, -600.0f, 0.0f);
    }
}

// Enough hits on both: the sisters fly together and merge (some 280 frames).
static void StageTw_Merge(PlayState* play, Player* player, s32 frame) {
    Actor* kotake = Stage_FindParams(play, ACTOR_BOSS_TW, STAGE_TW_KOTAKE);
    Actor* koume = Stage_FindParams(play, ACTOR_BOSS_TW, STAGE_TW_KOUME);

    if ((frame == 10) && (kotake != NULL) && (koume != NULL)) {
        Stage_PutLink(player, 0.0f, 240.0f, 0.0f, 0);
        kotake->colChkInfo.health = koume->colChkInfo.health = 2;
    }
}

/** Twinrova merged without the scene, on frame 10, in front of Link; NULL before. */
static BossTw* StageTw_Merged(PlayState* play, Player* player, s32 frame) {
    BossTw* tw = (BossTw*)Stage_FindParams(play, ACTOR_BOSS_TW, STAGE_TW_TWINROVA);

    if ((tw == NULL) || (frame < 10)) {
        return NULL;
    }
    if (frame == 10) {
        Actor* kotake = Stage_FindParams(play, ACTOR_BOSS_TW, STAGE_TW_KOTAKE);
        Actor* koume = Stage_FindParams(play, ACTOR_BOSS_TW, STAGE_TW_KOUME);

        Stage_PutLink(player, 0.0f, 240.0f, 0.0f, 0);
        if ((kotake == NULL) || (koume == NULL)) {
            return NULL;
        }
        StageBoss_Call(play, kotake, 0, BossTw_SetupWait, 0);
        StageBoss_Call(play, koume, 0, BossTw_SetupWait, 0);
        tw->visible = true;
        tw->actor.flags |= ACTOR_FLAG_ATTENTION_ENABLED;
        tw->actor.world.pos.x = 0.0f;
        tw->actor.world.pos.y = 380.0f;
        tw->actor.world.pos.z = 580.0f;
        tw->actor.shape.rot.y = -0x8000;
        Actor_SetScale(&tw->actor, 0.007f);
        StageBoss_Call(play, tw, 0, BossTw_TwinrovaSetupFly, 0);
    }
    return tw;
}

// The combined form's blasts, soaked up by the shield, sent back after the third, and her stunned.
static void StageTw_Blasts(PlayState* play, Player* player, s32 frame) {
    BossTw* tw = StageTw_Merged(play, player, frame);

    if (tw == NULL) {
        return;
    }
    if ((frame == 12) || (frame == 112) || (frame == 212)) {
        Stage_PutLink(player, 0.0f, 240.0f, 0.0f, 0);
        tw->actor.world.pos.x = tw->targetPos.x = 0.0f;
        tw->actor.world.pos.y = tw->targetPos.y = 380.0f;
        tw->actor.world.pos.z = tw->targetPos.z = 580.0f;
        StageBoss_Call(play, tw, 0, BossTw_TwinrovaSetupChargeBlast, 0);
    } else if (frame == 400) {
        // (ice on her, as her own ice sent back leaves)
        void (*freeze)(PlayState*, Actor*) = Stage_Ovl(ACTOR_BOSS_TW, BossTw_AddPlayerFreezeEffect);

        freeze(play, &tw->actor);
    }
    if (frame > 20) {
        Stage_Pad(BTN_R, 0, 0);
    }
}

// Stunned, then the last blow and the death: the two spirits' talk cut to its start, its middle and its end.
static void StageTw_Death(PlayState* play, Player* player, s32 frame) {
    BossTw* tw = StageTw_Merged(play, player, frame);

    if (tw == NULL) {
        return;
    }
    if (frame == 20) {
        StageBoss_Call(play, tw, 0, BossTw_TwinrovaDamage, 0);
    } else if (frame == 80) {
        tw->actor.colChkInfo.health = 1;
        StageBoss_Call(play, tw, 0, BossTw_TwinrovaDamage, 2);
    } else if ((frame > 80) && (tw->csState2 == 3)) {
        if (tw->work[CS_TIMER_2] == 180) {
            tw->work[CS_TIMER_2] = 425;
        } else if (tw->work[CS_TIMER_2] == 460) {
            tw->work[CS_TIMER_2] = 850;
        } else if (tw->work[CS_TIMER_2] == 960) {
            tw->work[CS_TIMER_2] = 1010;
        }
    }
}

/*
 * Barinade.
 */
static const FishmodAutoplayStep sStageBossFightPads[] = {
    { 25, 0, 0, 80 }, { 1, BTN_B, 0, 0 },  { 12, 0, 0, 0 },    { 25, 0, 80, 0 }, { 1, BTN_A, 80, 0 },
    { 15, 0, 80, 0 }, { 10, BTN_R, 0, 0 }, { 20, 0, 0, -80 }, { 1, BTN_B, 0, 0 }, { 12, 0, 0, 0 },
};

/** The intro cut to some 100 frames; the fight's frame. */
static s32 StageVa_Fight(PlayState* play, BossVa* body, s32 frame) {
    if (body == NULL) {
        return StageBoss_Fight(frame, false);
    }
    if ((sStageFight < 0) && (play->csCtx.state != CS_STATE_IDLE)) {
        if ((body->timer > 20000) && (body->timer < 44000)) {
            body->timer = 44000; // (the camera's turn round it)
        } else if ((body->timer > 20) && (body->timer <= 45)) {
            body->timer = 12;
        }
    }
    return StageBoss_Fight(frame, (frame > 30) && (play->csCtx.state == CS_STATE_IDLE));
}

/** The first of the Bari there still are, up to a number, killed. */
static void StageVa_KillBari(PlayState* play, s32 last) {
    s32 i;

    for (i = BOSSVA_BARI_UPPER_1; i <= last; i++) {
        BossVa* bari = (BossVa*)Stage_FindParams(play, ACTOR_BOSS_VA, i);

        if ((bari != NULL) && !bari->isDead) {
            StageBoss_Call(play, bari, 0, BossVa_KillBari, 0);
            return;
        }
    }
}

/** The three arms it hangs by cut, `gap` frames apart from frame `from`; then its Bari killed one by one, the
 * high ones from frame `high` on, the low ones from `low` on. */
static void StageVa_Advance(PlayState* play, s32 t, s32 from, s32 gap, s32 high, s32 low) {
    if ((t >= from) && (t < from + gap * 3) && (((t - from) % gap) == 0)) {
        Actor* arm = Stage_FindParams(play, ACTOR_BOSS_VA, BOSSVA_SUPPORT_1 + (t - from) / gap);

        if (arm != NULL) {
            StageBoss_Call(play, arm, 0, BossVa_SetupSupportCut, 0);
        }
    } else if ((t >= high) && (((t - high) % 12) == 0)) {
        StageVa_KillBari(play, (t >= low) ? BOSSVA_BARI_LOWER_5 : BOSSVA_BARI_UPPER_5);
    }
}

// Link standing where the zappers reach him, the arms cut, then the Bari circling on their sparks, high and low.
static void StageVa_Bari(PlayState* play, Player* player, s32 frame) {
    BossVa* body = (BossVa*)Stage_FindParams(play, ACTOR_BOSS_VA, BOSSVA_BODY);
    s32 t = StageVa_Fight(play, body, frame);

    if (t == 0) {
        Stage_PutLink(player, 0.0f, 0.0f, 200.0f, -0x8000);
    }
    if (t >= 0) {
        StageVa_Advance(play, t, 75, 10, 230, 430);
    }
}

// All of it hurried to the bare body, that struck three times, and the death: the zappers, the shell, the core.
static void StageVa_Death(PlayState* play, Player* player, s32 frame) {
    BossVa* body = (BossVa*)Stage_FindParams(play, ACTOR_BOSS_VA, BOSSVA_BODY);
    s32 t = StageVa_Fight(play, body, frame);

    if ((body == NULL) || (t < 0)) {
        return;
    }
    if (t < 220) {
        StageVa_Advance(play, t, 5, 5, 60, 60);
    } else if ((t == 230) || (t == 260) || (t == 290)) {
        body->timer = 5; // (open to a blow, as the boomerang leaves it; and the blow)
        body->invincibilityTimer = 0;
        body->bodyCollider.base.acFlags |= AC_HIT;
        body->bodyCollider.base.ac = &player->actor;
        body->actor.colChkInfo.damageReaction = 0;
        body->actor.colChkInfo.damage = 4;
    }
}

static const FishmodStage sStagesBoss[] = {
    // Barinade: the intro's short form (about 220 frames), then the fight with its arms, Link running round and
    // swinging.
    {
        .name = "boss_barinade_phase1",
        .entrance = ENTR_JABU_JABU_BOSS_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 500,
        .setup = Stage_BossesMet,
        STAGE_PADS(sStageBossFightPads),
    },
    {
        .name = "boss_kingdodongo_fire",
        .entrance = ENTR_DODONGOS_CAVERN_BOSS_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 340,
        .setup = Stage_BossesMet,
        .frame = StageKd_Fire,
    },
    {
        .name = "boss_kingdodongo_death",
        .entrance = ENTR_DODONGOS_CAVERN_BOSS_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 640,
        .setup = Stage_BossesMet,
        .frame = StageKd_Death,
    },
    {
        .name = "boss_volvagia_fly",
        .entrance = ENTR_FIRE_TEMPLE_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 350,
        .setup = Stage_BossesMet,
        .frame = StageFd_Fly,
    },
    {
        .name = "boss_volvagia_rocks",
        .entrance = ENTR_FIRE_TEMPLE_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 350,
        .setup = Stage_BossesMet,
        .frame = StageFd_Rocks,
    },
    {
        .name = "boss_volvagia_hole",
        .entrance = ENTR_FIRE_TEMPLE_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 360,
        .setup = Stage_BossesMet,
        .frame = StageFd_Hole,
    },
    {
        .name = "boss_volvagia_death",
        .entrance = ENTR_FIRE_TEMPLE_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 790,
        .setup = Stage_BossesMet,
        .frame = StageFd_Death,
    },
    {
        .name = "boss_bongo_hands",
        .entrance = ENTR_SHADOW_TEMPLE_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 420,
        .setup = Stage_BossesMet,
        .frame = StageSst_Hands,
    },
    {
        .name = "boss_bongo_head",
        .entrance = ENTR_SHADOW_TEMPLE_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .setup = Stage_BossesMet,
        .frame = StageSst_Head,
    },
    {
        .name = "boss_bongo_death",
        .entrance = ENTR_SHADOW_TEMPLE_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 590,
        .setup = Stage_BossesMet,
        .frame = StageSst_Death,
    },
    {
        .name = "boss_ganondorf_attacks",
        .entrance = ENTR_GANONDORF_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .setup = Stage_BossesMet,
        .frame = StageGanon_Attacks,
    },
    {
        .name = "boss_ganondorf_cape",
        .entrance = ENTR_GANONDORF_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .setup = Stage_BossesMet,
        .frame = StageGanon_Cape,
    },
    {
        .name = "boss_ganondorf_death",
        .entrance = ENTR_GANONDORF_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 500,
        .setup = Stage_BossesMet,
        .frame = StageGanon_Death,
    },
    {
        .name = "boss_ganon_attacks",
        .entrance = ENTR_GANON_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 560,
        .setup = StageGanon2_Setup,
        .frame = StageGanon2_Attacks,
    },
    {
        .name = "boss_ganon_death",
        .entrance = ENTR_GANON_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 860,
        .setup = StageGanon2_Setup,
        .frame = StageGanon2_Death,
    },
    {
        .name = "boss_morpha_fight",
        .entrance = ENTR_WATER_TEMPLE_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 420,
        .setup = Stage_BossesMet,
        .frame = StageMo_Fight,
    },
    {
        .name = "boss_morpha_death",
        .entrance = ENTR_WATER_TEMPLE_BOSS_0,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 720,
        .setup = Stage_BossesMet,
        .frame = StageMo_Death,
    },
    {
        .name = "boss_twinrova_reflect",
        .entrance = ENTR_SPIRIT_TEMPLE_BOSS_2,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 400,
        .setup = StageTw_SetupMirror,
        .frame = StageTw_Reflect,
    },
    {
        .name = "boss_twinrova_frozen",
        .entrance = ENTR_SPIRIT_TEMPLE_BOSS_2,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 240,
        .setup = Stage_BossesMet,
        .frame = StageTw_Frozen,
    },
    {
        .name = "boss_twinrova_merge",
        .entrance = ENTR_SPIRIT_TEMPLE_BOSS_2,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 380,
        .setup = Stage_BossesMet,
        .frame = StageTw_Merge,
    },
    {
        .name = "boss_twinrova_blasts",
        .entrance = ENTR_SPIRIT_TEMPLE_BOSS_2,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 460,
        .setup = StageTw_SetupMirror,
        .frame = StageTw_Blasts,
    },
    {
        .name = "boss_twinrova_death",
        .entrance = ENTR_SPIRIT_TEMPLE_BOSS_2,
        .age = LINK_AGE_ADULT,
        .time = CLOCK_TIME(12, 0),
        .frames = 620,
        .setup = Stage_BossesMet,
        .frame = StageTw_Death,
    },
    {
        .name = "boss_barinade_bari",
        .entrance = ENTR_JABU_JABU_BOSS_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 560,
        .setup = Stage_BossesMet,
        .frame = StageVa_Bari,
    },
    {
        .name = "boss_barinade_death",
        .entrance = ENTR_JABU_JABU_BOSS_0,
        .age = LINK_AGE_CHILD,
        .time = CLOCK_TIME(12, 0),
        .frames = 800,
        .setup = Stage_BossesMet,
        .frame = StageVa_Death,
    },
};
