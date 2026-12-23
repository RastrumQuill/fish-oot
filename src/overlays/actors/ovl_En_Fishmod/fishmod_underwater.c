/*
 * File: fishmod_underwater.c
 * Overlay: ovl_En_Fishmod
 * Description: the look of the water from inside it, each part switched by a bit of gFishmodUW (samples, to be judged
 * one by one):
 *   - the surface's light from below (FISHMOD_UW_GLOW): a bright, rippling disc on the surface over the camera, the
 *     size of the window the sky is seen through from under water (about 49 degrees from straight up), fading to
 *     nothing at its rim and dimmer the deeper the camera is;
 *   - light shafts (FISHMOD_UW_SHAFTS): a few faint beams down from the surface near the camera, by day in clear
 *     weather, each where a grid of the lake puts it (they stay put as the camera moves);
 *   - silt (FISHMOD_UW_SILT): puffs of mud off the bed (EnFishmod_SiltPuff: the sinker landing, a fish bolting off
 *     the bottom, Link walking the bed in the Iron Boots);
 *   - life in the distance (FISHMOD_UW_LIFE): small schools of dark shapes that keep to the edge of the haze, one or
 *     two of them flashing silver as the school turns;
 *   - sound (FISHMOD_UW_SOUND): the bubbles' own sound, heard while the camera is under and bubbles rise near it.
 * (The haze growing darker with depth, FISHMOD_UW_DEPTH, is with the haze: Fishmod_HazeTint.)
 *
 * None of it draws from the mod's random numbers (the fish stay as they were with it on or off).
 */

#include "z_en_fishmod.h"
#include "fishmod.h"

#include "gfx.h"
#include "gfx_setupdl.h"
#include "play_state.h"
#include "player.h"
#include "segmented_address.h"
#include "skin_matrix.h"
#include "sys_matrix.h"
#include "sys_math.h"
#include "sfx.h"
#include "z_lib.h"
#include "array_count.h"
#include "libc/math.h"
#include "ultra64.h"
#include "assets/objects/gameplay_keep/gameplay_keep_0x4D160.h"
#include "assets/objects/gameplay_keep/sun_textures.h"

extern u64 gFishmodProp_causticTex[]; // the lake bed's caustics as light (the props' data: fishmod_scatter.c)

// the surface's light
#define GLOW_SEGS 12
#define GLOW_WINDOW 1.15f     // the window's radius for each unit of depth (tan 49 degrees)
#define GLOW_MIN_RADIUS 90.0f
#define GLOW_INNER 0.55f      // the ring inside it that is still nearly full
#define GLOW_ALPHA 190        // at the surface, in full daylight
#define GLOW_DEPTH_FADE 900.0f // gone this deep (a quarter left at three quarters of it)
#define GLOW_TEXEL (1.0f / 4.0f) // the ripples: texels to a unit (the texture is 32 across: 128 units)

// light shafts
#define SHAFT_MAX 10
#define SHAFT_CELL 220.0f
#define SHAFT_REACH 2          // cells each way from the camera's
#define SHAFT_NEAR 70.0f       // none nearer the camera than this (it would fill the screen), fading in to
#define SHAFT_FULL 160.0f
#define SHAFT_FAR 520.0f       // and out to here
#define SHAFT_ALPHA 46
#define SHAFT_LIGHT_FROM 0.5f  // Fishmod_Light: none below this, full at 1

// silt
#define SILT_MAX 20
#define SILT_RANGE 800.0f

// life in the distance
#define SCHOOL_MAX 3
#define SCHOOL_FISH 9
#define SCHOOL_NEAR 430.0f // they turn away inside this
#define SCHOOL_FAR 860.0f  // and are put back ahead of the camera past this
#define SCHOOL_SPEED 1.6f

typedef struct UwSilt {
    Vec3f pos;
    Vec3f vel;
    u8 life;
    u8 lifeMax;
    u8 size; // units across when made
    u8 pad;
} UwSilt;

typedef struct UwSchool {
    Vec3f pos;
    s16 yaw;
    s16 turn;    // this frame's
    s16 wander;  // phase
    u8 alive;
    u8 flash;    // frames of flashing left
    u8 flashWho; // the first member to flash
    u8 checked;
    f32 depthTo; // the height it makes for
} UwSchool;

static UwSilt sSilt[SILT_MAX];
static UwSchool sSchools[SCHOOL_MAX];
static u32 sRand = 0x2F6B1D35;
static s32 sUnder;
static f32 sSurface; // over the camera
static f32 sDepth;   // the camera's
static f32 sLight;
static s32 sClear;
static u32 sFrames;
static Mtx sSiltMtx[2][SILT_MAX];
static s32 sMtxFrame;
static Vec3f sSfxPos;
static f32 sSfxVol = 0.45f;
static f32 sSfxFreq = 1.0f;
static s8 sSfxReverb = 0;

/** 0 to 1, from a stream of this file's own. */
static f32 Uw_Rand(void) {
    sRand = sRand * 1664525 + 1013904223;
    return (sRand >> 8) * (1.0f / 16777216.0f);
}

/** A fixed number for a place (a grid cell), 0 to 0xFFFF. */
static u32 Uw_Hash(s32 x, s32 z, u32 salt) {
    u32 h = (u32)x * 0x9E3779B1u + (u32)z * 0x85EBCA77u + salt * 0xC2B2AE3Du;

    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h & 0xFFFF;
}

void EnFishmod_SiltPuff(Vec3f* pos, f32 size, s32 count) {
    s32 i;

    if (!(gFishmodUW & FISHMOD_UW_SILT)) {
        return;
    }
    for (i = 0; (i < SILT_MAX) && (count > 0); i++) {
        UwSilt* s = &sSilt[i];

        if (s->life != 0) {
            continue;
        }
        s->pos.x = pos->x + (Uw_Rand() - 0.5f) * size;
        s->pos.y = pos->y + Uw_Rand() * size * 0.3f;
        s->pos.z = pos->z + (Uw_Rand() - 0.5f) * size;
        s->vel.x = (Uw_Rand() - 0.5f) * 0.5f;
        s->vel.y = 0.25f + Uw_Rand() * 0.35f;
        s->vel.z = (Uw_Rand() - 0.5f) * 0.5f;
        s->lifeMax = 70 + (s32)(Uw_Rand() * 50.0f);
        s->life = s->lifeMax;
        s->size = (u8)CLAMP(size * (0.7f + Uw_Rand() * 0.6f), 4.0f, 80.0f);
        count--;
    }
}

static void Uw_SchoolPlace(PlayState* play, UwSchool* sc, Vec3f* eye, s32 anywhere) {
    s32 tries;

    sc->alive = false;
    for (tries = 0; tries < 2; tries++) {
        // ahead of the camera (or anywhere round it, the first time), out in the haze
        s16 yaw = anywhere ? (s16)(Uw_Rand() * 65535.0f)
                           : (s16)(Math_Atan2S(play->view.at.z - eye->z, play->view.at.x - eye->x) +
                                   (s16)((Uw_Rand() - 0.5f) * 0x7000));
        f32 r = SCHOOL_NEAR + 180.0f + Uw_Rand() * (SCHOOL_FAR - SCHOOL_NEAR - 220.0f);
        f32 x = eye->x + Math_SinS(yaw) * r;
        f32 z = eye->z + Math_CosS(yaw) * r;
        f32 surface;
        f32 floor;

        if (EnFishmod_WaterFloor(play, x, z, &surface, &floor, false) && (surface - floor > 90.0f)) {
            sc->pos.x = x;
            sc->pos.z = z;
            sc->pos.y = floor + 30.0f + Uw_Rand() * (surface - floor - 70.0f);
            sc->depthTo = sc->pos.y;
            sc->yaw = yaw + 0x4000 + (s16)((Uw_Rand() - 0.5f) * 0x3000); // across the view, not at the camera
            sc->wander = (s16)(Uw_Rand() * 65535.0f);
            sc->turn = 0;
            sc->flash = 0;
            sc->alive = true;
            return;
        }
    }
}

static void Uw_SchoolsUpdate(PlayState* play, Vec3f* eye) {
    s32 i;

    for (i = 0; i < SCHOOL_MAX; i++) {
        UwSchool* sc = &sSchools[i];
        f32 dx;
        f32 dz;
        f32 dist;
        s16 want;
        s16 before;

        if (!sc->alive) {
            // one at a time, a few frames apart
            if (((sFrames + i * 7) % 20) == 0) {
                Uw_SchoolPlace(play, sc, eye, !sc->checked);
                sc->checked = true;
            }
            continue;
        }
        dx = sc->pos.x - eye->x;
        dz = sc->pos.z - eye->z;
        dist = sqrtf(SQ(dx) + SQ(dz));
        if (dist > SCHOOL_FAR) {
            sc->alive = false;
            continue;
        }
        // a slow wander; away from the camera when it comes close
        sc->wander += 0x90;
        want = sc->yaw + (s16)(Math_SinS(sc->wander) * 0x60);
        before = sc->yaw;
        if (dist < SCHOOL_NEAR) {
            Math_ScaledStepToS(&want, Math_Atan2S(dz, dx), 0x300);
        }
        sc->yaw = want;
        sc->turn = sc->yaw - before;
        if ((ABS(sc->turn) > 0x180) && (sc->flash == 0) && (Uw_Rand() < 0.25f)) {
            sc->flash = 5;
            sc->flashWho = (u8)(Uw_Rand() * SCHOOL_FISH);
        } else if ((sc->flash == 0) && (Uw_Rand() < 0.004f)) {
            // (and now and then one rolls on its own)
            sc->flash = 3;
            sc->flashWho = (u8)(Uw_Rand() * SCHOOL_FISH);
        }
        if (sc->flash > 0) {
            sc->flash--;
        }
        sc->pos.x += Math_SinS(sc->yaw) * SCHOOL_SPEED * ((dist < SCHOOL_NEAR) ? 2.2f : 1.0f);
        sc->pos.z += Math_CosS(sc->yaw) * SCHOOL_SPEED * ((dist < SCHOOL_NEAR) ? 2.2f : 1.0f);
        sc->pos.y += (sc->depthTo - sc->pos.y) * 0.02f;
        // the water it is over, now and then: gone where there's none, and kept off the bed and the surface
        if (((sFrames + i * 5) & 15) == 0) {
            f32 surface;
            f32 floor;

            if (!EnFishmod_WaterFloor(play, sc->pos.x, sc->pos.z, &surface, &floor, false) ||
                (surface - floor < 70.0f)) {
                sc->alive = false;
                continue;
            }
            sc->depthTo = CLAMP(sc->depthTo, floor + 30.0f, surface - 40.0f);
        }
    }
}

void EnFishmod_UnderwaterUpdate(PlayState* play) {
    Vec3f eye = play->view.eye;
    Player* player = GET_PLAYER(play);
    f32 floor;
    s32 i;

    sFrames++;
    sUnder = false;
    if (!(eye.x == eye.x) || !(eye.z == eye.z) || (fabsf(eye.x) > 30000.0f) || (fabsf(eye.z) > 30000.0f)) {
        return;
    }
    if ((gFishmodHaze >= 0.5f) && EnFishmod_WaterFloor(play, eye.x, eye.z, &sSurface, &floor, false) &&
        (eye.y < sSurface)) {
        sUnder = true;
        sDepth = sSurface - eye.y;
    }
    sLight = Fishmod_Light(play);
    sClear = (Fishmod_Weather(play) == FISHMOD_WEATHER_CLEAR);

    // silt: rising a little, spreading, slowing
    for (i = 0; i < SILT_MAX; i++) {
        UwSilt* s = &sSilt[i];

        if (s->life == 0) {
            continue;
        }
        s->life--;
        s->pos.x += s->vel.x;
        s->pos.y += s->vel.y;
        s->pos.z += s->vel.z;
        s->vel.x *= 0.96f;
        s->vel.y *= 0.95f;
        s->vel.z *= 0.96f;
    }
    // Link on the bed in the Iron Boots: a puff at his feet every few steps' worth of frames
    if ((gFishmodUW & FISHMOD_UW_SILT) && (player != NULL) && (player->currentBoots == PLAYER_BOOTS_IRON) &&
        (player->actor.bgCheckFlags & BGCHECKFLAG_GROUND) && (player->actor.depthInWater > 50.0f) &&
        (fabsf(player->actor.speed) > 1.5f) && ((sFrames % 9) == 0)) {
        Vec3f feet = player->actor.world.pos;

        feet.y += 2.0f;
        EnFishmod_SiltPuff(&feet, 16.0f, 1);
    }

    // the schools in the distance: only while the camera is under (they are gone when it comes back)
    if (sUnder && (gFishmodUW & FISHMOD_UW_LIFE)) {
        Uw_SchoolsUpdate(play, &eye);
    } else {
        for (i = 0; i < SCHOOL_MAX; i++) {
            sSchools[i].alive = false;
            sSchools[i].checked = false;
        }
    }

    // the bubbles' sound: while the camera is under and a bubble is rising near it, from where that bubble is
    if (sUnder && (gFishmodUW & FISHMOD_UW_SOUND)) {
        Vec3f at;

        if (EnFishmod_ParticlesNearestBubble(&eye, 350.0f, &at)) {
            SkinMatrix_Vec3fMtxFMultXYZ(&play->viewProjectionMtxF, &at, &sSfxPos);
            Audio_PlaySfxGeneral(NA_SE_EV_WATER_BUBBLE - SFX_FLAG, &sSfxPos, 4, &sSfxFreq, &sSfxVol, &sSfxReverb);
        }
    }
}

static Gfx sLightSetupDL[] = {
    gsDPPipeSync(),
    gsSPTexture(0, 0, 0, G_TX_RENDERTILE, G_OFF),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPSetAlphaCompare(G_AC_NONE),
    gsDPSetCombineLERP(0, 0, 0, PRIMITIVE, SHADE, 0, PRIMITIVE, 0, 0, 0, 0, PRIMITIVE, SHADE, 0, PRIMITIVE, 0),
    gsDPSetRenderMode(G_RM_ZB_XLU_SURF, G_RM_ZB_XLU_SURF2),
    gsSPLoadGeometryMode(G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH),
    gsSPEndDisplayList(),
};

static Gfx sGlowSetupDL[] = {
    gsDPPipeSync(),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPSetAlphaCompare(G_AC_NONE),
    gsDPSetTextureLUT(G_TT_NONE),
    gsDPSetTexturePersp(G_TP_PERSP),
    gsDPSetTextureFilter(G_TF_BILERP),
    gsDPLoadTextureBlock(gFishmodProp_causticTex, G_IM_FMT_I, G_IM_SIZ_8b, 32, 32, 0, G_TX_NOMIRROR | G_TX_WRAP,
                         G_TX_NOMIRROR | G_TX_WRAP, 5, 5, G_TX_NOLOD, G_TX_NOLOD),
    gsSPTexture(0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON),
    // the ripples' light between the two colours; the vertices' alpha the fade to the rim
    gsDPSetCombineLERP(ENVIRONMENT, PRIMITIVE, TEXEL0, PRIMITIVE, SHADE, 0, PRIMITIVE, 0, ENVIRONMENT, PRIMITIVE,
                       TEXEL0, PRIMITIVE, SHADE, 0, PRIMITIVE, 0),
    gsDPSetRenderMode(G_RM_ZB_XLU_SURF, G_RM_ZB_XLU_SURF2),
    gsSPLoadGeometryMode(G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH),
    gsSPEndDisplayList(),
};

static void Uw_Vtx(Vtx* v, f32 x, f32 y, f32 z, s32 s, s32 t, u8 r, u8 g, u8 b, u8 a) {
    v->v.ob[0] = (s16)x;
    v->v.ob[1] = (s16)y;
    v->v.ob[2] = (s16)z;
    v->v.flag = 0;
    v->v.tc[0] = (s16)s;
    v->v.tc[1] = (s16)t;
    v->v.cn[0] = r;
    v->v.cn[1] = g;
    v->v.cn[2] = b;
    v->v.cn[3] = a;
}

/** The surface's light over the camera. */
static Gfx* Uw_DrawGlow(PlayState* play, Gfx* gfx, Vec3f* eye) {
    Vtx* vtx = GRAPH_ALLOC(play->state.gfxCtx, (1 + 2 * GLOW_SEGS) * sizeof(Vtx));
    f32 radius = CLAMP_MIN(sDepth * GLOW_WINDOW, GLOW_MIN_RADIUS);
    f32 deep = CLAMP(1.0f - sDepth / GLOW_DEPTH_FADE, 0.0f, 1.0f);
    f32 bright = 0.22f + 0.78f * sLight;
    s32 alpha = (s32)(GLOW_ALPHA * deep * (0.35f + 0.65f * sLight) * gFishmodHaze);
    f32 y = sSurface - 1.5f;
    // the ripples keep their place on the water (and drift a little): the texture's coordinates from a corner near
    // the camera
    f32 ox = floorf(eye->x / 128.0f) * 128.0f - (sFrames % 512) * 0.25f;
    f32 oz = floorf(eye->z / 128.0f) * 128.0f + (sFrames % 1024) * 0.125f;
    s32 i;

    if (alpha < 4) {
        return gfx;
    }
    Uw_Vtx(&vtx[0], eye->x, y, eye->z, (eye->x - ox) * (GLOW_TEXEL * 32.0f), (eye->z - oz) * (GLOW_TEXEL * 32.0f),
           255, 255, 255, 255);
    for (i = 0; i < GLOW_SEGS; i++) {
        s16 ang = i * (0x10000 / GLOW_SEGS);
        f32 sx = Math_SinS(ang);
        f32 cz = Math_CosS(ang);
        f32 x1 = eye->x + sx * radius * GLOW_INNER;
        f32 z1 = eye->z + cz * radius * GLOW_INNER;
        f32 x2 = eye->x + sx * radius;
        f32 z2 = eye->z + cz * radius;

        Uw_Vtx(&vtx[1 + i], x1, y, z1, (x1 - ox) * (GLOW_TEXEL * 32.0f), (z1 - oz) * (GLOW_TEXEL * 32.0f), 255, 255,
               255, 200);
        Uw_Vtx(&vtx[1 + GLOW_SEGS + i], x2, y, z2, (x2 - ox) * (GLOW_TEXEL * 32.0f), (z2 - oz) * (GLOW_TEXEL * 32.0f),
               255, 255, 255, 0);
    }
    gSPDisplayList(gfx++, sGlowSetupDL);
    // (by day the sky's light, pale green-white; by night a dim blue)
    gDPSetPrimColor(gfx++, 0, 0, (u8)(120 * bright), (u8)(205 * bright), (u8)(200 * bright), alpha);
    gDPSetEnvColor(gfx++, (u8)(235 * bright), (u8)(255 * bright), (u8)(245 * bright), 255);
    gSPVertex(gfx++, vtx, 1 + 2 * GLOW_SEGS, 0);
    for (i = 0; i < GLOW_SEGS; i++) {
        s32 j = (i + 1) % GLOW_SEGS;

        gSP1Triangle(gfx++, 0, 1 + i, 1 + j, 0);
        gSP2Triangles(gfx++, 1 + i, 1 + GLOW_SEGS + i, 1 + GLOW_SEGS + j, 0, 1 + i, 1 + GLOW_SEGS + j, 1 + j, 0);
    }
    gSPTexture(gfx++, 0, 0, 0, G_TX_RENDERTILE, G_OFF);
    return gfx;
}

/** The light shafts near the camera. */
static Gfx* Uw_DrawShafts(PlayState* play, Gfx* gfx, Vec3f* eye) {
    f32 strength = (sLight - SHAFT_LIGHT_FROM) / (1.0f - SHAFT_LIGHT_FROM);
    s32 cx = (s32)floorf(eye->x / SHAFT_CELL);
    s32 cz = (s32)floorf(eye->z / SHAFT_CELL);
    Vtx* vtx;
    s32 used = 0;
    s32 ix;
    s32 iz;

    if (!sClear || (strength <= 0.05f)) {
        return gfx;
    }
    vtx = GRAPH_ALLOC(play->state.gfxCtx, SHAFT_MAX * 6 * sizeof(Vtx));
    gSPDisplayList(gfx++, sLightSetupDL);
    gDPSetPrimColor(gfx++, 0, 0, 225, 250, 235, 255);
    for (iz = cz - SHAFT_REACH; iz <= cz + SHAFT_REACH; iz++) {
        for (ix = cx - SHAFT_REACH; ix <= cx + SHAFT_REACH; ix++) {
            u32 h = Uw_Hash(ix, iz, 1);
            u32 h2;
            f32 x;
            f32 z;
            f32 dx;
            f32 dz;
            f32 dist;
            f32 fade;
            f32 len;
            f32 half;
            f32 rx;
            f32 rz;
            s32 a;
            Vtx* v;

            if (((h & 0xFF) > 110) || (used >= SHAFT_MAX)) {
                continue; // (about four cells in ten have one)
            }
            h2 = Uw_Hash(ix, iz, 2);
            x = (ix + ((h >> 8) & 0xFF) * (1.0f / 256.0f)) * SHAFT_CELL;
            z = (iz + (h2 & 0xFF) * (1.0f / 256.0f)) * SHAFT_CELL;
            dx = x - eye->x;
            dz = z - eye->z;
            dist = sqrtf(SQ(dx) + SQ(dz));
            if ((dist < SHAFT_NEAR) || (dist > SHAFT_FAR)) {
                continue;
            }
            fade = (dist < SHAFT_FULL) ? (dist - SHAFT_NEAR) / (SHAFT_FULL - SHAFT_NEAR)
                                       : CLAMP_MAX((SHAFT_FAR - dist) / (SHAFT_FAR * 0.35f), 1.0f);
            // each comes and goes slowly, on its own time
            fade *= 0.55f + 0.45f * Math_SinS((s16)(sFrames * (0x60 + (h2 >> 8 & 0x3F)) + h));
            a = (s32)(SHAFT_ALPHA * strength * fade * gFishmodHaze);
            if (a < 3) {
                continue;
            }
            len = 170.0f + ((h2 >> 8) & 0xFF) * 1.0f;
            half = 9.0f + (h & 0x1F) * 0.6f;
            // turned to face the camera about its length
            rx = dz / dist * half;
            rz = -dx / dist * half;
            v = &vtx[used * 6];
            Uw_Vtx(&v[0], x - rx, sSurface - 1.0f, z - rz, 0, 0, 255, 255, 255, 0);
            Uw_Vtx(&v[1], x, sSurface - 1.0f, z, 0, 0, 255, 255, 255, a);
            Uw_Vtx(&v[2], x + rx, sSurface - 1.0f, z + rz, 0, 0, 255, 255, 255, 0);
            // (leaning a little, all the same way: the sun's side; wider and gone at its foot)
            x += len * 0.22f;
            z += len * 0.09f;
            Uw_Vtx(&v[3], x - rx * 1.6f, sSurface - len, z - rz * 1.6f, 0, 0, 255, 255, 255, 0);
            Uw_Vtx(&v[4], x, sSurface - len, z, 0, 0, 255, 255, 255, 0);
            Uw_Vtx(&v[5], x + rx * 1.6f, sSurface - len, z + rz * 1.6f, 0, 0, 255, 255, 255, 0);
            used++;
        }
    }
    if (used > 0) {
        s32 i;

        // (at most five to a load: 30 vertices, what the F3DEX2 builds' vertex buffer holds)
        for (i = 0; i < used; i++) {
            s32 b = (i % 5) * 6;

            if (b == 0) {
                gSPVertex(gfx++, &vtx[i * 6], MIN(used - i, 5) * 6, 0);
            }
            gSP2Triangles(gfx++, b + 0, b + 3, b + 4, 0, b + 0, b + 4, b + 1, 0);
            gSP2Triangles(gfx++, b + 1, b + 4, b + 5, 0, b + 1, b + 5, b + 2, 0);
        }
    }
    return gfx;
}

/** A matrix placing a billboard `scale` big at `pos`. */
static void Uw_Billboard(Mtx* mtx, Vec3f* pos, f32 scale, MtxF* billboard) {
    s32 r;
    s32 c;

    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            f32 v = (r == 3) ? ((c == 0) ? pos->x : (c == 1) ? pos->y : (c == 2) ? pos->z : 1.0f)
                             : ((c == 3) ? 0.0f : billboard->mf[r][c] * scale);
            s32 f = (s32)(v * 65536.0f);

            mtx->intPart[r][c] = (u32)f >> 16;
            mtx->fracPart[r][c] = f & 0xFFFF;
        }
    }
}

/** The puffs of silt: vanilla's soft dot, big, the bed's brown, thinning as it spreads. */
static Gfx* Uw_DrawSilt(PlayState* play, Gfx* gfx, Vec3f* eye) {
    s32 set = false;
    s32 i;

    for (i = 0; i < SILT_MAX; i++) {
        UwSilt* s = &sSilt[i];
        f32 t;
        f32 size;
        s32 a;

        if ((s->life == 0) ||
            ((SQ(s->pos.x - eye->x) + SQ(s->pos.y - eye->y) + SQ(s->pos.z - eye->z)) > SQ(SILT_RANGE))) {
            continue;
        }
        if (!set) {
            set = true;
            gfx = Gfx_SetupDL(gfx, SETUPDL_20);
            gSPSegment(gfx++, 0x08, SEGMENTED_TO_VIRTUAL(gSun1Tex));
            gSPDisplayList(gfx++, gKokiriDustMoteMaterialDL);
        }
        t = 1.0f - (f32)s->life / s->lifeMax; // 0 new - 1 gone
        size = s->size * (1.0f + 2.2f * t);
        a = (s32)(120.0f * (1.0f - t) * CLAMP_MAX(t * 8.0f, 1.0f));
        gDPPipeSync(gfx++);
        gDPSetPrimColor(gfx++, 0, 0, 150, 128, 92, a);
        gDPSetEnvColor(gfx++, 92, 76, 52, a);
        Uw_Billboard(&sSiltMtx[sMtxFrame][i], &s->pos, size * (1.0f / 31.0f), &play->billboardMtxF);
        gSPMatrix(gfx++, &sSiltMtx[sMtxFrame][i], G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(gfx++, gKokiriDustMoteModelDL);
    }
    return gfx;
}

/**
 * The schools in the distance: each fish a flat shape of three triangles on its side, placed by the CPU (no matrix
 * each), dark, in the scene's fog (which is what makes them faint).
 */
static void Uw_DrawSchools(PlayState* play) {
    // nose, back, belly, tail's root, tail's two tips: along its length and up, in units
    static const f32 sShape[6][2] = { { 7.0f, 0.0f },  { 0.5f, 2.6f },  { 0.5f, -2.4f },
                                      { -5.5f, 0.0f }, { -9.0f, 2.8f }, { -9.0f, -2.8f } };
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    Vtx* vtx = NULL;
    s32 i;
    s32 k;
    s32 p;

    OPEN_DISPS(gfxCtx, "../fishmod_underwater.c", __LINE__);
    for (i = 0; i < SCHOOL_MAX; i++) {
        UwSchool* sc = &sSchools[i];
        f32 fx;
        f32 fz;

        if (!sc->alive) {
            continue;
        }
        if (vtx == NULL) {
            vtx = GRAPH_ALLOC(gfxCtx, SCHOOL_MAX * SCHOOL_FISH * 6 * sizeof(Vtx));
            Gfx_SetupDL_25Opa(gfxCtx);
            gSPTexture(POLY_OPA_DISP++, 0, 0, 0, G_TX_RENDERTILE, G_OFF);
            gDPSetCombineLERP(POLY_OPA_DISP++, 0, 0, 0, SHADE, 0, 0, 0, 1, 0, 0, 0, COMBINED, 0, 0, 0, COMBINED);
            gSPClearGeometryMode(POLY_OPA_DISP++, G_LIGHTING | G_CULL_BOTH | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR);
            gSPMatrix(POLY_OPA_DISP++, &gIdentityMtx, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        }
        fx = Math_SinS(sc->yaw);
        fz = Math_CosS(sc->yaw);
        for (k = 0; k < SCHOOL_FISH; k++) {
            Vtx* v = &vtx[(i * SCHOOL_FISH + k) * 6];
            u32 h = Uw_Hash(i, k, 7);
            // its place in the school (a loose oval, longer than wide), swaying a little, the ones behind turning late
            f32 along = ((s32)(h & 0xFF) - 128) * 0.5f;
            f32 side = ((s32)((h >> 8) & 0xFF) - 128) * 0.22f;
            f32 up = ((s32)(Uw_Hash(k, i, 9) & 0xFF) - 128) * 0.16f;
            f32 sway = Math_SinS((s16)(sFrames * 0x700 + h)) * 0.7f;
            f32 x = sc->pos.x + fx * along + fz * (side + sway);
            f32 y = sc->pos.y + up;
            f32 z = sc->pos.z + fz * along - fx * (side + sway);
            f32 scale = 1.5f + (h >> 12) * 0.08f;
            s32 flash = (sc->flash > 0) && ((k == sc->flashWho) || (k == (sc->flashWho + 4) % SCHOOL_FISH));
            u8 c = flash ? 225 : 34;

            for (p = 0; p < 6; p++) {
                f32 l = sShape[p][0] * scale;

                // (its tail swinging)
                Uw_Vtx(&v[p], x + fx * l + ((p >= 3) ? fz * sway * 1.5f : 0.0f), y + sShape[p][1] * scale,
                       z + fz * l - ((p >= 3) ? fx * sway * 1.5f : 0.0f), 0, 0, c, flash ? 235 : 48, flash ? 230 : 46,
                       255);
            }
            gSPVertex(POLY_OPA_DISP++, v, 6, 0);
            gSP2Triangles(POLY_OPA_DISP++, 0, 1, 2, 0, 1, 3, 2, 0);
            gSP1Triangle(POLY_OPA_DISP++, 3, 4, 5, 0);
        }
    }
    CLOSE_DISPS(gfxCtx, "../fishmod_underwater.c", __LINE__);
}

void EnFishmod_UnderwaterDraw(PlayState* play) {
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    Vec3f eye = play->view.eye;
    Gfx* gfx;

    sMtxFrame ^= 1;
    if (sUnder && (gFishmodUW & FISHMOD_UW_LIFE)) {
        Uw_DrawSchools(play);
    }

    OPEN_DISPS(gfxCtx, "../fishmod_underwater.c", __LINE__);
    gfx = POLY_XLU_DISP;
    if (gFishmodUW & FISHMOD_UW_SILT) {
        gfx = Uw_DrawSilt(play, gfx, &eye);
    }
    if (sUnder) {
        // (the light in front of the rest: the shafts and the surface don't write depth)
        gSPMatrix(gfx++, &gIdentityMtx, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        if (gFishmodUW & FISHMOD_UW_GLOW) {
            gfx = Uw_DrawGlow(play, gfx, &eye);
        }
        if (gFishmodUW & FISHMOD_UW_SHAFTS) {
            gfx = Uw_DrawShafts(play, gfx, &eye);
        }
    }
    POLY_XLU_DISP = gfx;
    CLOSE_DISPS(gfxCtx, "../fishmod_underwater.c", __LINE__);
}
