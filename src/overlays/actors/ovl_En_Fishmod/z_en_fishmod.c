/*
 * File: z_en_fishmod.c
 * Overlay: ovl_En_Fishmod
 * Description: fishmod overworld fishing. Type FISHMOD_TYPE_FISH is one fish of a species from
 * fishmod/data/species.json, drawn by reshaping and recoloring the Fishing Pond bass and loach models.
 * Type FISHMOD_TYPE_ROD is the per-scene fishing controller (rod, line, bobber, camera, spawning).
 */

#include "z_en_fishmod.h"
#include "fishmod_feel.h"
#include "sys_math.h"
#include "assets/objects/gameplay_field_keep/gameplay_field_keep.h"

#include "assets/objects/object_fish/object_fish.h"
#include "assets/objects/gameplay_keep/gameplay_keep_0x18610.h"
#include "assets/objects/gameplay_keep/gFishInWaterAnim.h"
#include "array_count.h"
#include "libc64/math64.h"
#include "gfx.h"
#include "ultra64/libc.h"
#include "gfx_setupdl.h"
#include "ichain.h"
#include "rand.h"
#include "segmented_address.h"
#include "sys_matrix.h"
#include "z_lib.h"
#include "play_state.h"
#include "player.h"
#include "effect.h"
#include "save.h"
#include "sfx.h"
#include "bgcheck.h"

#define FLAGS (ACTOR_FLAG_UPDATE_CULLING_DISABLED | ACTOR_FLAG_DRAW_CULLING_DISABLED)

void EnFishmod_Init(Actor* thisx, PlayState* play);
void EnFishmod_Destroy(Actor* thisx, PlayState* play);
void EnFishmod_Update(Actor* thisx, PlayState* play);
void EnFishmod_Draw(Actor* thisx, PlayState* play);

void EnFishmod_RodIdle(EnFishmod* this, PlayState* play);
void EnFishmod_FishHover(EnFishmod* this, PlayState* play) {
}

ActorProfile En_Fishmod_Profile = {
    /**/ ACTOR_EN_FISHMOD,
    /**/ ACTORCAT_NPC,
    /**/ FLAGS,
    /**/ OBJECT_GAMEPLAY_KEEP, // the fish and the manager take object_fish themselves (EnFishmod_Init)
    /**/ FISHMOD_INSTANCE_SIZE,
    /**/ EnFishmod_Init,
    /**/ EnFishmod_Destroy,
    /**/ EnFishmod_Update,
    /**/ EnFishmod_Draw,
};

// a fish's mood as 0-1
#define MOOD_HUNGER(this) ((this)->mood.hunger * (1.0f / 255.0f))
#define MOOD_FEAR(this) ((this)->mood.fear * (1.0f / 255.0f))

/*
 * Which part of the fish each limb is (0-based limb index). Found with fishmod/tools/model_preview.py
 * and confirmed in game. FISHMOD_PART_NONE limbs are joints with little or no geometry.
 */
static u8 sBassLimbParts[] = {
    FISHMOD_PART_HEAD,         // 0
    FISHMOD_PART_NONE,         // 1  front body joint
    FISHMOD_PART_NONE,         // 2  rear body joint
    FISHMOD_PART_NONE,         // 3  tail joint
    FISHMOD_PART_TAIL,         // 4  tail fin
    FISHMOD_PART_TAIL,         // 5  tail fin center
    FISHMOD_PART_BODY_REAR,    // 6
    FISHMOD_PART_FIN_BELLY,    // 7  anal fin
    FISHMOD_PART_FIN_DORSAL,   // 8  soft dorsal fin
    FISHMOD_PART_BODY_FRONT,   // 9
    FISHMOD_PART_FIN_BELLY,    // 10 pelvic fin
    FISHMOD_PART_FIN_DORSAL,   // 11
    FISHMOD_PART_FIN_DORSAL,   // 12 spiny dorsal fin
    FISHMOD_PART_FIN_PECTORAL, // 13
    FISHMOD_PART_FIN_PECTORAL, // 14
};

static u8 sLoachLimbParts[] = {
    FISHMOD_PART_HEAD,         // 0
    FISHMOD_PART_BODY_FRONT,   // 1
    FISHMOD_PART_BODY_FRONT,   // 2
    FISHMOD_PART_FIN_DORSAL,   // 3
    FISHMOD_PART_TAIL,         // 4  tail fin
    FISHMOD_PART_BODY_REAR,    // 5  tail stalk
    FISHMOD_PART_BODY_REAR,    // 6
    FISHMOD_PART_BODY_FRONT,   // 7
    FISHMOD_PART_FIN_PECTORAL, // 8
    FISHMOD_PART_FIN_PECTORAL, // 9
    FISHMOD_PART_FIN_DORSAL,   // 10
};

static u8 sSmallLimbParts[] = {
    FISHMOD_PART_NONE,      // 0 root
    FISHMOD_PART_NONE,      // 1
    FISHMOD_PART_HEAD,      // 2 head and front body
    FISHMOD_PART_NONE,      // 3
    FISHMOD_PART_BODY_REAR, // 4
    FISHMOD_PART_TAIL,      // 5 tail fin
};

#include "src/fishmod_data/fishmod_textures.inc.c" // (generated at build: gen_textures.py)

// Pond textures for each role (back, belly, head, side, fin); must match BASE_TEXTURES in gen_textures.py
static void* sTextureRoles[3][FISHMOD_TEX_ROLE_MAX] = {
    // the bass has no side texture, so its "side" slot is the tail fin
    { gFishingFishTex_0016D0, gFishingFishTex_0018D0, gFishingFishTex_001AD0, gFishingFishTex_0014D0,
      gFishingFishTex_0022D0 },
    { gFishingLoachTex_00ED28, gFishingLoachTex_00F528, gFishingLoachTex_010528, gFishingLoachTex_00FD28,
      gFishingLoachTex_010DA8 },
    // small fish: body and tail fin
    { gFishBodyTex, NULL, NULL, gFishTailTex, NULL },
};

#define TEXSET_BASS 0
#define TEXSET_LOACH 1
#define TEXSET_SMALL 2

static s32 EnFishmod_TexSet(const FishmodSpecies* species) {
    if (species->base == FISHMOD_BASE_LOACH) {
        return TEXSET_LOACH;
    }
    if (species->base == FISHMOD_BASE_SMALL) {
        return TEXSET_SMALL;
    }
    return TEXSET_BASS;
}

u8* EnFishmod_PartMap(const FishmodSpecies* species) {
    if (species->base == FISHMOD_BASE_LOACH) {
        return sLoachLimbParts;
    }
    if (species->base == FISHMOD_BASE_SMALL) {
        return sSmallLimbParts;
    }
    return sBassLimbParts;
}

/**
 * The pond models set their own primitive color (the tint) in every limb display list. Remove those
 * commands from the copy of object_fish in RAM so each fish can set its own tint per limb.
 * Idempotent, so it is safe to run for every fish.
 */
/**
 * Turns the RGBA16 texture load starting at `g` (gsDPLoadTextureBlock: SETTIMG, SETTILE, LOADSYNC, LOADBLOCK,
 * PIPESYNC, SETTILE, SETTILESIZE) into a CI8 load with palette 0, and the palette mode set just before it
 * (gsDPSetTextureLUT) to RGBA16 palettes. The species' palette is loaded before each fish is drawn.
 */
static void EnFishmod_LoadToCI8(Gfx* g, Gfx* dlStart) {
    u32 w;
    u32 h;
    u32 words;

    if (((g[1].words.w0 >> 24) != G_SETTILE) || ((g[3].words.w0 >> 24) != G_LOADBLOCK) ||
        ((g[5].words.w0 >> 24) != G_SETTILE) || ((g[6].words.w0 >> 24) != G_SETTILESIZE)) {
        return;
    }
    w = ((g[6].words.w1 >> 12) & 0xFFF) / 4 + 1;
    h = (g[6].words.w1 & 0xFFF) / 4 + 1;
    words = (w + 7) / 8; // 64-bit words per row at 8 bits per texel
    if (words == 0) {
        words = 1;
    }

    g[0].words.w0 = (g[0].words.w0 & ~(7 << 21)) | (G_IM_FMT_CI << 21);
    g[1].words.w0 = (g[1].words.w0 & ~(7 << 21)) | (G_IM_FMT_CI << 21);
    g[3].words.w1 = (g[3].words.w1 & 0xFF000000) | (((((w * h) + 1) >> 1) - 1) << 12) |
                    (((1 << G_TX_DXT_FRAC) + words - 1) / words);
    g[5].words.w0 = (G_SETTILE << 24) | (G_IM_FMT_CI << 21) | (G_IM_SIZ_8b << 19) | (((w + 7) >> 3) << 9) |
                    (g[5].words.w0 & 0x1FF);
    g[5].words.w1 &= ~(0xF << 20);

    // gsDPSetTextureLUT(G_TT_NONE) just before the load
    if ((g > dlStart) && ((g[-1].words.w0 >> 24) == G_SETOTHERMODE_H) &&
        (((g[-1].words.w0 >> 8) & 0xFF) == (32 - G_MDSFT_TEXTLUT - 2))) {
        g[-1].words.w1 = G_TT_RGBA16;
    }
}

// the render tile set after each role's texture load, as the model had it (EnFishmod_LookTable mirrors it)
static Gfx sRoleTile[3][FISHMOD_TEX_ROLE_MAX];

/**
 * A fish's own looks, from its look byte (saved with it in a bottle, so a fish let go is the fish that was caught):
 * brightness (bits 0-2) and warmth (bits 3-5) shift its species' colours a little, and bit 6 mirrors its pattern
 * along the body (every other repeat of it). Built per fish while drawing and pointed at by segment
 * FISHMOD_SEG_LOOK: the part colours (the rig's tint branches), then each texture role's render tile.
 */
static void EnFishmod_LookColor(EnFishmod* this, const u8* tint, u8* out) {
    s32 bright = 226 + (this->look & 7) * 9; // 0.88 to 1.13
    s32 warm = (((this->look >> 3) & 7) - 3) * 5;

    out[0] = CLAMP_MAX((tint[0] * (bright + warm)) >> 8, 255);
    out[1] = CLAMP_MAX((tint[1] * bright) >> 8, 255);
    out[2] = CLAMP_MAX((tint[2] * (bright - warm)) >> 8, 255);
}

/*
 * Koi (FISHMOD_LOOK_KOI): each one's red and black blotches sit in one of four places along and round its body (its
 * look's top two bits): the species' own side and back patterns, and three copies shifted round (patterns repeat along
 * the body), made once for the species.
 */
#define KOI_ROLES 2
static const u8 sKoiRoles[KOI_ROLES] = { FISHMOD_TEX_ROLE_SIDE, FISHMOD_TEX_ROLE_BACK };
static u8 sKoiPatterns[3][KOI_ROLES][16 * 16] ALIGNED(8);
static s16 sKoiSpecies = -1; // the species the copies were made from

static u8* EnFishmod_KoiPattern(s32 speciesIndex, s32 variant, s32 r) {
    u8* src = sSpeciesTexturesCI[speciesIndex][sKoiRoles[r]];

    if (variant == 0) {
        return src;
    }
    if (sKoiSpecies != speciesIndex) {
        static const u8 sShift[3][2] = { { 5, 9 }, { 10, 3 }, { 13, 12 } };
        s32 v;
        s32 k;
        s32 x;
        s32 y;

        for (v = 0; v < 3; v++) {
            for (k = 0; k < KOI_ROLES; k++) {
                u8* from = sSpeciesTexturesCI[speciesIndex][sKoiRoles[k]];

                for (y = 0; y < 16; y++) {
                    for (x = 0; x < 16; x++) {
                        sKoiPatterns[v][k][y * 16 + x] = from[((y + sShift[v][1]) & 15) * 16 + ((x + sShift[v][0]) & 15)];
                    }
                }
            }
        }
        sKoiSpecies = speciesIndex;
    }
    return sKoiPatterns[variant - 1][r];
}

void EnFishmod_LookTable(EnFishmod* this, PlayState* play) {
    // (the table depends only on its species and looks: made once in the fish's own memory, not every frame (it cost
    // about 48 us a fish a frame); made again if a fish is given other looks. The key's 0x10000 bit: a zeroed field
    // never matches)
    Gfx* table = this->lookGfx;
    Gfx* g = table;
    s32 texSet = EnFishmod_TexSet(this->species);
    s32 key = ((this->species - gFishmodSpecies) << 8) | this->look | 0x10000;
    s32 i;

    if (this->species->lookFlags & FISHMOD_LOOK_KOI) {
        OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
        for (i = 0; i < KOI_ROLES; i++) {
            gSPSegment(POLY_OPA_DISP++, 0x08 + sKoiRoles[i], EnFishmod_KoiPattern(this->species - gFishmodSpecies, this->look >> 6, i));
        }
        CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
    }

    if (this->lookKey == key) {
        goto made;
    }
    this->lookKey = key;
    for (i = 0; i < FISHMOD_PART_MAX; i++) {
        u8 c[3];

        EnFishmod_LookColor(this, this->species->partTint[i], c);
        gDPSetPrimColor(g++, 0, 0x80, c[0], c[1], c[2], 255);
        gSPEndDisplayList(g++);
    }
    for (i = 0; i < FISHMOD_TEX_ROLE_MAX; i++) {
        *g = sRoleTile[texSet][i];
        if ((this->look & 0x40) && (g->words.w0 != 0)) {
            g->words.w1 |= G_TX_MIRROR << 8; // mirrored along s (the length of the body)
        }
        g++;
        gSPEndDisplayList(g++);
    }
made:
    OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
    gSPSegment(POLY_OPA_DISP++, FISHMOD_SEG_LOOK, table);
    CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
}

static void EnFishmod_PatchSkeleton(FlexSkeletonHeader* skelHeader, s32 texSet) {
    void** limbs = SEGMENTED_TO_VIRTUAL(skelHeader->sh.segment);
    s32 i;
    s32 role;

    for (i = 0; i < skelHeader->sh.limbCount; i++) {
        StandardLimb* limb = SEGMENTED_TO_VIRTUAL(limbs[i]);
        Gfx* gfx;
        s32 n;

        if (limb->dList == NULL) {
            continue;
        }

        gfx = SEGMENTED_TO_VIRTUAL(limb->dList);
        for (n = 0; n < 200; n++, gfx++) {
            u8 opcode = gfx->words.w0 >> 24;

            if (opcode == G_ENDDL) {
                break;
            }
            if (opcode == G_SETPRIMCOLOR) {
                gfx->words.w0 = G_NOOP << 24;
                gfx->words.w1 = 0;
            } else if ((texSet == TEXSET_BASS) && (opcode == G_GEOMETRYMODE) && (gfx->words.w1 == G_CULL_BACK) &&
                       ((gfx->words.w0 & 0xFFFFFF) == 0xFFFFFF)) {
                // culling is set per fish instead (EnFishmod_Draw, EnFishmod_RigDraw): off while the mouth is
                // open, when you see the inside of the head and body through it
                gfx->words.w0 = G_NOOP << 24;
                gfx->words.w1 = 0;
            } else if (opcode == G_SETTIMG) {
                // load role textures from their segments instead
                for (role = 0; role < FISHMOD_TEX_ROLE_MAX; role++) {
                    if ((sTextureRoles[texSet][role] != NULL) &&
                        (gfx->words.w1 == (uintptr_t)sTextureRoles[texSet][role])) {
                        gfx->words.w1 = (u32)(0x08 + role) << 24;
                        EnFishmod_LoadToCI8(gfx, SEGMENTED_TO_VIRTUAL(limb->dList));
                        // the render tile's settings come from the fish's own table (EnFishmod_LookTable), so each
                        // fish can mirror its pattern
                        if (((gfx[5].words.w0 >> 24) == G_SETTILE) && (((gfx[5].words.w1 >> 24) & 7) == 0)) {
                            sRoleTile[texSet][role] = gfx[5];
                            gfx[5].words.w0 = G_DL << 24;
                            gfx[5].words.w1 =
                                SEGMENT_ADDR(FISHMOD_SEG_LOOK, (FISHMOD_PART_MAX * 2 + role * 2) * sizeof(Gfx));
                        }
                        break;
                    }
                }
            }
        }
    }
}

/*
 * The small fish lives in gameplay_keep, which is shared with the regular bottle fish, so its display lists
 * are copied into the overlay and only the copies are patched (tint removed, textures moved to segments).
 */
#define SMALL_DL_MAX 40
static Gfx sSmallDLs[3][SMALL_DL_MAX];
static Gfx* sSmallDLSources[3] = { gameplay_keep_018A68_DL, gameplay_keep_018950_DL, gameplay_keep_0188B0_DL };
static u8 sSmallDLsReady = false;

static void EnFishmod_PrepareSmallDLs(void) {
    s32 i;
    s32 n;
    s32 role;

    if (sSmallDLsReady) {
        return;
    }
    for (i = 0; i < 3; i++) {
        Gfx* src = SEGMENTED_TO_VIRTUAL(sSmallDLSources[i]);
        Gfx* dst = sSmallDLs[i];

        for (n = 0; n < SMALL_DL_MAX; n++) {
            u8 opcode = src[n].words.w0 >> 24;

            dst[n] = src[n];
            if (opcode == G_ENDDL) {
                break;
            }
            if (opcode == G_SETPRIMCOLOR) {
                dst[n].words.w0 = G_NOOP << 24;
                dst[n].words.w1 = 0;
            } else if (opcode == G_SETTIMG) {
                for (role = 0; role < FISHMOD_TEX_ROLE_MAX; role++) {
                    if ((sTextureRoles[TEXSET_SMALL][role] != NULL) &&
                        (dst[n].words.w1 == (uintptr_t)sTextureRoles[TEXSET_SMALL][role])) {
                        dst[n].words.w1 = (u32)(0x08 + role) << 24;
                        // the rest of the load block hasn't been copied yet
                        {
                            s32 k;

                            for (k = 1; k <= 6; k++) {
                                dst[n + k] = src[n + k];
                            }
                            EnFishmod_LoadToCI8(&dst[n], dst);
                            n += 6; // keep the converted commands
                        }
                        break;
                    }
                }
            }
        }
    }
    sSmallDLsReady = true;
}

/** The overlay's patched copy of one of the small fish's display lists (the original if it isn't one of them). */
Gfx* EnFishmod_SmallDL(Gfx* src) {
    s32 k;

    for (k = 0; k < 3; k++) {
        if (src == sSmallDLSources[k]) {
            return sSmallDLs[k];
        }
    }
    return SEGMENTED_TO_VIRTUAL(src);
}

typedef enum EnFishmodLimbMode {
    LIMB_MODE_PLAIN,       // no part scaling to apply here
    LIMB_MODE_OWN_SCALE,   // scaled, parent isn't: translate/rotate, then scale
    LIMB_MODE_UNDO_PARENT, // not scaled, parent is: undo the parent's scale, let the skeleton translate/rotate
    LIMB_MODE_FULL         // both
} EnFishmodLimbMode;

static void EnFishmod_InitLimbData(EnFishmod* this, FlexSkeletonHeader* skelHeader) {
    void** limbs = SEGMENTED_TO_VIRTUAL(skelHeader->sh.segment);
    u8* partMap = EnFishmod_PartMap(this->species);
    s32 i;

    this->limbCount = skelHeader->sh.limbCount;
    if (this->limbCount > EN_FISHMOD_MAX_LIMBS) {
        this->limbCount = EN_FISHMOD_MAX_LIMBS;
    }

    for (i = 0; i < this->limbCount; i++) {
        this->limbParent[i] = 0xFF;
    }

    for (i = 0; i < this->limbCount; i++) {
        StandardLimb* limb = SEGMENTED_TO_VIRTUAL(limbs[i]);
        s32 child = limb->child;

        // every limb in the child's sibling chain has this limb as its parent
        while ((child != LIMB_DONE) && (child < this->limbCount)) {
            this->limbParent[child] = i;
            child = ((StandardLimb*)SEGMENTED_TO_VIRTUAL(limbs[child]))->sibling;
        }
    }

    for (i = 0; i < this->limbCount; i++) {
        u8 part = partMap[i];

        if (part == FISHMOD_PART_NONE) {
            this->limbScale[i].x = this->limbScale[i].y = this->limbScale[i].z = 1.0f;
        } else {
            this->limbScale[i].x = this->species->partScale[part][0] * 0.01f;
            this->limbScale[i].y = this->species->partScale[part][1] * 0.01f;
            this->limbScale[i].z = this->species->partScale[part][2] * 0.01f;
        }
    }

    for (i = 0; i < this->limbCount; i++) {
        Vec3f* s = &this->limbScale[i];
        Vec3f one = { 1.0f, 1.0f, 1.0f };
        Vec3f* p = (this->limbParent[i] != 0xFF) ? &this->limbScale[this->limbParent[i]] : &one;
        s32 ownScaled = (s->x != 1.0f) || (s->y != 1.0f) || (s->z != 1.0f);
        s32 parentScaled = (p->x != 1.0f) || (p->y != 1.0f) || (p->z != 1.0f);

        if (!ownScaled && !parentScaled) {
            this->limbMode[i] = LIMB_MODE_PLAIN;
        } else if ((s->x == p->x) && (s->y == p->y) && (s->z == p->z) && (s->x == s->y) && (s->y == s->z)) {
            // the same uniform scale as the parent: the plain path already gives the same matrix
            this->limbMode[i] = LIMB_MODE_PLAIN;
        } else if (!parentScaled) {
            this->limbMode[i] = LIMB_MODE_OWN_SCALE;
        } else if (!ownScaled) {
            this->limbMode[i] = LIMB_MODE_UNDO_PARENT;
        } else {
            this->limbMode[i] = LIMB_MODE_FULL;
        }
    }
}

void EnFishmod_SetLength(EnFishmod* this, f32 lengthInches) {
    f32 cm = lengthInches * 2.54f;

    this->lengthInches = lengthInches;
    if (this->species->base == FISHMOD_BASE_LOACH) {
        Actor_SetScale(&this->actor, cm * 65.0f * 0.000001f);
        this->actor.scale.x = this->actor.scale.y = this->actor.scale.z * 1.1f;
    } else if (this->species->base == FISHMOD_BASE_SMALL) {
        // the small model is about 1300 units long; match the bass at about 1.6 world units per inch
        Actor_SetScale(&this->actor, lengthInches * 1.64f / 1300.0f);
    } else {
        Actor_SetScale(&this->actor, cm * 15.0f * 0.00001f);
    }

    // all the models come out at about 1.6 world units per inch; bodies are about a quarter as deep as long
    // (the loach is a slim eel)
    this->halfLength = lengthInches * 0.85f;
    this->halfHeight = lengthInches * ((this->species->base == FISHMOD_BASE_LOACH) ? 0.12f : 0.22f);
    this->halfHeight = CLAMP_MIN(this->halfHeight, 1.5f);
}

void EnFishmod_Init(Actor* thisx, PlayState* play) {
    EnFishmod* this = (EnFishmod*)thisx;
    FlexSkeletonHeader* skel;
    AnimationHeader* anim;
    s32 species;

    this->type = FISHMOD_GET_TYPE(thisx->params);

    // The rod and the beehive chunk work in any scene; the fish and their manager draw from object_fish, which only
    // scenes with fish load.
    if ((this->type == FISHMOD_TYPE_FISH) || (this->type == FISHMOD_TYPE_MANAGER)) {
        s32 slot = Object_GetSlot(&play->objectCtx, OBJECT_FISH);

        if (slot < 0) {
            this->type = FISHMOD_TYPE_UNUSED;
            Actor_Kill(thisx);
            return;
        }
        thisx->objectSlot = slot;
        Actor_SetObjectDependency(play, thisx); // segment 6 is object_fish from here on (Init runs with the profile's)
        if (this->type == FISHMOD_TYPE_FISH) {
            // (frames12: a list of their own, which the Z-target search doesn't walk: see ACTORCAT_FISH)
            Actor_ChangeCategory(play, &play->actorCtx, thisx, ACTORCAT_FISH);
        }
    }

    if (this->type == FISHMOD_TYPE_MANAGER) {
        EnFishmod_ManagerInit(this, play);
        return;
    }
    if (this->type == FISHMOD_TYPE_ROD) {
        this->actionFunc = EnFishmod_RodIdle;
        EnFishmod_RodInit(this, play);
        return;
    }
    if (this->type == FISHMOD_TYPE_COMB) {
        // a chunk of broken beehive: pops out, falls, and lies there for a while to be scooped up
        Actor_SetScale(&this->actor, 0.05f); // half a hive: big enough to spot beside Link
        this->actor.gravity = -1.0f;
        this->actor.velocity.y = 3.0f;
        this->actor.speed = 1.5f;
        this->actor.world.rot.y = this->actor.shape.rot.y;
        this->stateTimer = 30 * 20;
        return;
    }

    species = FISHMOD_GET_SPECIES(thisx->params);
    if (species >= FISHMOD_SPECIES_MAX) {
        species = FISHMOD_SPECIES_GREENGILL;
    }
    this->species = &gFishmodSpecies[species];

    if (this->species->base == FISHMOD_BASE_LOACH) {
        skel = &gFishingLoachSkel;
        anim = &gFishingLoachAnim;
    } else if (this->species->base == FISHMOD_BASE_SMALL) {
        skel = &gFishSkel;
        anim = &gFishInWaterAnim;
    } else {
        skel = &gFishingFishSkel;
        anim = &gFishingFishAnim;
    }

    SkelAnime_InitFlex(play, &this->skelAnime, skel, anim, this->jointTable, this->morphTable,
                       EN_FISHMOD_MAX_LIMBS + 1);
    Animation_MorphToLoop(&this->skelAnime, anim, 0.0f);

    if (this->species->base == FISHMOD_BASE_SMALL) {
        EnFishmod_PrepareSmallDLs();
    } else {
        EnFishmod_PatchSkeleton(SEGMENTED_TO_VIRTUAL(skel), EnFishmod_TexSet(this->species));
    }
    EnFishmod_InitLimbData(this, SEGMENTED_TO_VIRTUAL(skel));

    if (FISHMOD_PHOTO_ON) {
        EnFishmod_SetLength(this, (FISHMOD_STUDIO_ON && (gFishmodStudio.spawnLength > 0.0f))
                                      ? gFishmodStudio.spawnLength
                                      : this->species->lengthTypical);
        this->fishState = FISH_STATE_PHOTO;
        this->look = FISHMOD_STUDIO_ON ? gFishmodStudio.spawnLook : FISHMOD_LOOK_NEUTRAL;
    } else {
        // length: triangular distribution between min and max, peaking at the typical size
        f32 lo = this->species->lengthMin;
        f32 hi = this->species->lengthMax;
        f32 mode = (this->species->lengthTypical - lo) / (hi - lo);
        f32 u = Fishmod_RandZeroOne(gFishmodRngNow);
        f32 f = (u < mode) ? sqrtf(u * mode) : 1.0f - sqrtf((1.0f - u) * (1.0f - mode));

        EnFishmod_SetLength(this, lo + (hi - lo) * f);
        this->fishState = FISH_STATE_WANDER;
        this->stateTimer = 0;
        // its looks (a roster fish gets its own from the manager)
        this->look = (u8)Fishmod_RandZeroFloat(gFishmodRngNow, 256.0f);
        if (gFishmodSpawnLength > 0.0f) {
            // poured back from a bottle: its own size and looks, and off it goes
            EnFishmod_SetLength(this, gFishmodSpawnLength);
            this->look = gFishmodSpawnLook;
#if FISHMOD_DEBUG
            Fishmod_DebugPrintf(4, "released %s %d.%d in, look %02X", this->species->name, (s32)gFishmodSpawnLength,
                                (s32)(gFishmodSpawnLength * 10.0f) % 10, this->look);
#endif
            this->fishState = FISH_STATE_FLEE;
            this->stateTimer = 50;
            this->cooldown = 600;
        }
        // don't draw fish that are off screen or far away (they still swim)
        this->actor.flags &= ~ACTOR_FLAG_DRAW_CULLING_DISABLED;
        this->actor.cullingVolumeDistance = FISHMOD_CULL_DIST;
    }
    // middling: a roster fish gets its own from its record when the manager spawns it
    this->mood.hunger = 128;
    this->mood.fear = 0;
    this->mood.shy = 0;
    this->scentFrame = play->gameplayFrames - 1000;
    this->leaderIndex = FISHMOD_NO_ROSTER;
    this->rosterIndex = FISHMOD_NO_ROSTER;
    {
        // the manager passes the record's index in the spawn roll
        s32 index = thisx->world.rot.z - 1;

        thisx->world.rot.z = thisx->shape.rot.z = 0;

        if (!FISHMOD_PHOTO_ON && (index >= 0) && (EnFishmod_RosterLength(index) > 0.0f)) {
            // one of the scene's roster fish: its own size, every time it appears
            this->rosterIndex = index;
            EnFishmod_SetLength(this, EnFishmod_RosterLength(this->rosterIndex));
        }
    }
    // (once its length is final: a long fish is cut off at the screen's edge if this is too small)
    this->actor.cullingVolumeScale = this->halfLength * 2.0f + 20.0f;
    this->actor.cullingVolumeDownward = this->halfLength * 2.0f + 20.0f;
    // the fish manager draws every fish (if this species' rig couldn't be made, it draws itself the old way)
    this->rigReady = EnFishmod_RigPrepare(this);
    if (this->rigReady) {
        this->actor.draw = NULL;
    }
    EnFishmod_ManagerEnsure(play);
    this->staminaMax = 60.0f + this->species->behavior.stamina * 3.0f + this->lengthInches * 4.0f;
    this->stamina = this->staminaMax;
    this->swimPhaseStep = 0.25f;
    this->swimMag = 1500.0f;
    this->swimPhase = Fishmod_RandZeroFloat(gFishmodRngNow, 6.28f);
    this->swimGain = 1.0f;
    this->depthPref = (u8)Fishmod_RandZeroFloat(gFishmodRngNow, 255.9f);
    this->waterCell = -2;
    EnFishmod_WaterGridAcquire(play);
    this->actor.world.rot.y = this->actor.shape.rot.y;
    this->actionFunc = EnFishmod_FishHover;
}

void EnFishmod_Destroy(Actor* thisx, PlayState* play) {
    EnFishmod* this = (EnFishmod*)thisx;

    if ((this->type == FISHMOD_TYPE_COMB) || (this->type == FISHMOD_TYPE_UNUSED)) {
        return;
    }
    if (this->type == FISHMOD_TYPE_MANAGER) {
        EnFishmod_ManagerDestroy(this, play);
        return;
    }
    if (this->type == FISHMOD_TYPE_FISH) {
        EnFishmod_RosterForget(this);
    }
    if (this->type == FISHMOD_TYPE_ROD) {
        EnFishmod_RodDestroy(this, play);
        if (gFishmodRod == thisx) {
            gFishmodRod = NULL;
        }
    } else {
        EnFishmod_RodRelease(this);
        SkelAnime_Free(&this->skelAnime, play);
        EnFishmod_WaterGridRelease(play);
    }
}

void EnFishmod_RodIdle(EnFishmod* this, PlayState* play) {
}

/* ---------------------------------------------------------------------------------------------------------------
 * Fish AI
 */

s32 EnFishmod_FindWaterPoint(PlayState* play, Vec3f* center, f32 radius, f32 minDepth, Vec3f* out, f32* outSurface,
                             f32* outFloor) {
    s32 tries;

    for (tries = 0; tries < 16; tries++) {
        Vec3f probe;
        f32 surface;
        f32 floor;

        probe.x = center->x + Fishmod_RandCenteredFloat(gFishmodRngNow, 2.0f * radius);
        probe.z = center->z + Fishmod_RandCenteredFloat(gFishmodRngNow, 2.0f * radius);
        if (!EnFishmod_WaterFloor(play, probe.x, probe.z, &surface, &floor, true)) {
            continue;
        }
        if ((floor <= BGCHECK_Y_MIN) || ((surface - floor) < minDepth)) {
            continue;
        }
        out->x = probe.x;
        out->z = probe.z;
        out->y = floor + (surface - floor) * (0.3f + Fishmod_RandZeroFloat(gFishmodRngNow, 0.4f));
        *outSurface = surface;
        *outFloor = floor;
        return true;
    }
    return false;
}

/** Water surface and floor at a point (from the cache, erring high). Returns false if there's no water there. */
static s32 EnFishmod_WaterAt(PlayState* play, f32 x, f32 z, f32* surface, f32* floor) {
    return EnFishmod_WaterFloor(play, x, z, surface, floor, true);
}

/** Water depth the whole body needs: its height, more when it is pitched up or down. */
static f32 EnFishmod_BodyClearance(EnFishmod* this) {
    return this->halfHeight + ABS(Math_SinS(this->actor.shape.rot.x)) * this->halfLength + 1.0f;
}

/**
 * Updates waterY/floorY for a fish centered at pos and facing yaw: the floor is the highest under its center
 * and its nose, so it turns away from a bank before its head goes in. Returns false if it doesn't fit there.
 */
static s32 EnFishmod_ProbeWater(EnFishmod* this, PlayState* play, Vec3f* pos, s16 yaw) {
    f32 surface;
    f32 floor;
    f32 noseSurface;
    f32 noseFloor;

    if (!EnFishmod_WaterAt(play, pos->x, pos->z, &surface, &floor) ||
        !EnFishmod_WaterAt(play, pos->x + Math_SinS(yaw) * this->halfLength,
                           pos->z + Math_CosS(yaw) * this->halfLength, &noseSurface, &noseFloor)) {
        return false;
    }
    this->waterY = CLAMP_MAX(surface, noseSurface);
    this->floorY = CLAMP_MIN(floor, noseFloor);
    this->waterCell = -2; // not the steering's cell answer any more
    return (this->waterY - this->floorY) > (this->halfHeight * 2.0f + 2.0f);
}

/**
 * Water depth where the fish is now, if that is too shallow for it (stranded), or a depth no probe will beat if
 * it is swimming freely.
 */
static f32 EnFishmod_ShallowDepth(EnFishmod* this, PlayState* play) {
    f32 surface;
    f32 floor;

    if (EnFishmod_WaterAt(play, this->actor.world.pos.x, this->actor.world.pos.z, &surface, &floor) &&
        ((surface - floor) < this->halfHeight * 2.0f + 2.0f)) {
        return (surface - floor) + 0.5f;
    }
    return 100000.0f;
}

/** Keeps the body between the floor and the surface. */
static f32 EnFishmod_ClampY(EnFishmod* this, f32 y) {
    f32 clearance = EnFishmod_BodyClearance(this);
    f32 lo = this->floorY + clearance;
    f32 hi = this->waterY - clearance;

    if (lo > hi) {
        return (this->floorY + this->waterY) * 0.5f;
    }
    return CLAMP(y, lo, hi);
}

/** The time of day on this fish's own clock (carp differ by individual: FishmodSpecies.chronotype). */
static s32 EnFishmod_TimeOfDay(EnFishmod* this) {
    s32 shift = 0;
    s32 time;

    if (this->species->chronotype != 0) {
        s32 spread = this->species->chronotype * 2 + 1;

        shift = (this->depthPref % spread) - this->species->chronotype;
    }
    time = (u16)(gSaveContext.save.dayTime + shift * CLOCK_TIME(1, 0));
    if ((time >= CLOCK_TIME(4, 0)) && (time < CLOCK_TIME(8, 0))) {
        return FISHMOD_TIME_DAWN;
    } else if ((time >= CLOCK_TIME(8, 0)) && (time < CLOCK_TIME(17, 0))) {
        return FISHMOD_TIME_DAY;
    } else if ((time >= CLOCK_TIME(17, 0)) && (time < CLOCK_TIME(20, 0))) {
        return FISHMOD_TIME_DUSK;
    }
    return FISHMOD_TIME_NIGHT;
}

/** How active it is now, 0-3 (its species' rhythm on its own clock). */
static s32 EnFishmod_Activity(EnFishmod* this) {
    return FISHMOD_ACTIVITY(this->species, EnFishmod_TimeOfDay(this));
}

/**
 * Where in the water column it keeps (AI v2): its spot in the species' band, higher when it's feeding (active, in
 * low light: deep fish come up at dawn and dusk, night feeders at night) and deeper in bright light for fish that
 * shy from it (research: fishmod/docs/research/biomes-time-behaviour.md).
 */
static f32 EnFishmod_DepthY(EnFishmod* this, PlayState* play, f32 surface, f32 floor) {
    const FishmodSpecies* sp = this->species;
    f32 clearance = EnFishmod_BodyClearance(this);
    f32 light = EnFishmod_Shared(play)->light;
    f32 activity = EnFishmod_Activity(this) * (1.0f / 3.0f);
    f32 pref = this->depthPref * (1.0f / 255.0f);
    f32 f = (sp->depthTop + (sp->depthBottom - sp->depthTop) * pref) * (1.0f / 255.0f);
    f32 room = (surface - clearance) - (floor + clearance);

    if (activity >= 0.6f) {
        f -= sp->rise * (1.0f / 255.0f) * activity * (1.0f - light);
    }
    if (light > 0.5f) {
        f += sp->lightShy * (1.0f / 255.0f) * (light - 0.5f) * 0.6f;
    }
    f = CLAMP(f, 0.0f, 1.0f);
    if (room <= 0.0f) {
        return (surface + floor) * 0.5f;
    }
    return surface - clearance - f * room;
}

/** How appealing the bobber is right now: bait, time of day and twitches. */
static f32 EnFishmod_BaitAppeal(EnFishmod* this) {
    f32 appeal = this->species->bait[gFishmodRodState.bait] * 0.01f;

    // a bait it has learned (got away with it, or broke off on it) it mostly leaves alone
    if (this->mood.shy & (1 << gFishmodRodState.bait)) {
        appeal *= 0.15f;
    }
    u16 time = gSaveContext.save.dayTime;
    s32 tod;

    if ((time >= CLOCK_TIME(4, 0)) && (time < CLOCK_TIME(8, 0))) {
        tod = FISHMOD_TIME_DAWN;
    } else if ((time >= CLOCK_TIME(8, 0)) && (time < CLOCK_TIME(17, 0))) {
        tod = FISHMOD_TIME_DAY;
    } else if ((time >= CLOCK_TIME(17, 0)) && (time < CLOCK_TIME(20, 0))) {
        tod = FISHMOD_TIME_DUSK;
    } else {
        tod = FISHMOD_TIME_NIGHT;
    }
    {
        static f32 sActivityAppeal[] = { 0.4f, 0.7f, 1.1f, 1.4f };

        appeal *= sActivityAppeal[EnFishmod_Activity(this)];
    }
    (void)tod;
    // the bait's action, each species its own way (Sega Bass Fishing's bass, TP's pike): a twitch is a draw to the
    // predators (x2.5 at action 100) and puts the bottom feeders off (x0.5 at 0); 50 is the old x1.5 for all. Worked
    // too often (more than three twitches lately), the wary see through it.
    if (gFishmodRodState.twitchTimer > 0) {
        appeal *= 0.5f + this->species->behavior.action * 0.02f;
    }
    if (gFishmodRodState.twitchHeat > 3) {
        appeal *= 1.0f - this->species->behavior.wariness * 0.006f;
    }
    return appeal;
}

/** True during this species' active times of day. */
static s32 EnFishmod_ActiveNow(EnFishmod* this) {
    u16 time = gSaveContext.save.dayTime;
    s32 tod;

    if ((time >= CLOCK_TIME(4, 0)) && (time < CLOCK_TIME(8, 0))) {
        tod = FISHMOD_TIME_DAWN;
    } else if ((time >= CLOCK_TIME(8, 0)) && (time < CLOCK_TIME(17, 0))) {
        tod = FISHMOD_TIME_DAY;
    } else if ((time >= CLOCK_TIME(17, 0)) && (time < CLOCK_TIME(20, 0))) {
        tod = FISHMOD_TIME_DUSK;
    } else {
        tod = FISHMOD_TIME_NIGHT;
    }
    return (this->species->activeTimes & (1 << tod)) != 0;
}

static void EnFishmod_PickWanderTarget(EnFishmod* this, PlayState* play) {
    Vec3f point;
    f32 surface;
    f32 floor;

    // a frightened fish keeps close to its home cover; a hungry one goes down to pick at the bottom more
    f32 range = 75.0f * (1.0f - 0.6f * MOOD_FEAR(this));
    f32 forage = 0.25f + 0.35f * MOOD_HUNGER(this);

    if (EnFishmod_FindWaterPoint(play, &this->actor.home.pos, range,
                                 CLAMP_MIN(12.0f, this->halfHeight * 2.0f + this->halfLength * 0.5f), &point,
                                 &surface, &floor)) {
        point.y = EnFishmod_DepthY(this, play, surface, floor);
        if ((Fishmod_RandZeroOne(gFishmodRngNow) < forage) && (point.y - floor < 80.0f)) {
            // down to pick at the bottom, if it's near
            point.y = floor + this->halfHeight + 1.0f;
        }
        this->target = point;
    } else {
        this->target = this->actor.home.pos;
    }
    this->stateTimer = 60 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 120.0f);
}

void EnFishmod_FishSetState(EnFishmod* this, s32 state) {
    if ((state != FISH_STATE_HOOKED) && (state != FISH_STATE_CAUGHT) && (state != FISH_STATE_NIBBLE) &&
        (state != FISH_STATE_BITE) && (state != FISH_STATE_INSPECT)) {
        EnFishmod_RodRelease(this);
    }
    if ((state != FISH_STATE_HOOKED) && (state != FISH_STATE_NIBBLE) && (state != FISH_STATE_BITE)) {
        this->jawRot = 0; // shuts its mouth (an escaped fish kept the bite's or the fight's gape)
    }

#if FISHMOD_UNDERWATER
    // bolting off the bottom: the bed's silt kicked up behind it
    if ((state == FISH_STATE_FLEE) && (this->fishState != FISH_STATE_FLEE) &&
        (this->actor.world.pos.y < this->floorY + 22.0f) && (this->actor.world.pos.y < this->waterY - 10.0f)) {
        Vec3f bed = this->actor.world.pos;

        bed.y = this->floorY + 2.0f;
        EnFishmod_SiltPuff(&bed, 14.0f, 2);
    }
#endif
    this->fishState = state;
    switch (state) {
        case FISH_STATE_WANDER:
            this->stateTimer = 0;
            break;
        case FISH_STATE_INSPECT:
            this->stateTimer = 30 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 60.0f);
            break;
        case FISH_STATE_NIBBLE:
            this->stateTimer = 12;
            break;
        case FISH_STATE_HOOKED:
            this->stamina = this->staminaMax;
            this->runTimer = 0;
            this->jumping = false;
            this->leapPending = 0;
            this->runYaw = this->actor.shape.rot.y;
            this->beached = false;
            break;
        case FISH_STATE_FLEE:
            this->stateTimer = 50;
            this->cooldown = 300 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 300.0f);
            // (free in mid-leap, the hook thrown: it finishes its fall first, Fish_Flee)
            this->jumping = this->jumping && (this->actor.world.pos.y > this->waterY);
            this->startle = (Fishmod_RandZeroOne(gFishmodRngNow) < 0.5f) ? 8 : -8;
            this->restTimer = 0;
            break;
    }
}

/**
 * A direction with open water a body length or two ahead, trying `preferred` first, then turning a little more
 * either way each try. Falls back to the way home.
 */
static s16 EnFishmod_OpenWaterYaw(EnFishmod* this, PlayState* play, s16 preferred) {
    static s16 sTurns[] = { 0, 0x1800, -0x1800, 0x3000, -0x3000, 0x4800, -0x4800, 0x6000, -0x6000, 0x8000 };
    f32 reach = this->halfLength * 2.0f + 15.0f;
    f32 savedWater = this->waterY;
    f32 savedFloor = this->floorY;
    s32 i;

    {
        // the open water map knows which way is away from the banks: the side of that the fish already favours
        s16 away;

        if (EnFishmod_OpenWaterDir(play, this->actor.world.pos.x, this->actor.world.pos.z, &away)) {
            s16 diff = preferred - away;

            // within 45 degrees of straight away from the bank, on the side it was already turning to
            return away + CLAMP(diff, -0x2000, 0x2000);
        }
    }

    for (i = 0; i < ARRAY_COUNT(sTurns); i++) {
        s16 yaw = preferred + sTurns[i];
        Vec3f probe;

        probe.x = this->actor.world.pos.x + Math_SinS(yaw) * reach;
        probe.y = this->actor.world.pos.y;
        probe.z = this->actor.world.pos.z + Math_CosS(yaw) * reach;
        if (EnFishmod_ProbeWater(this, play, &probe, yaw)) {
            this->waterY = savedWater;
            this->floorY = savedFloor;
            return yaw;
        }
    }
    this->waterY = savedWater;
    this->floorY = savedFloor;
    return Math_Vec3f_Yaw(&this->actor.world.pos, &this->actor.home.pos);
}

/** Steers toward target at the given speed, staying inside the water. Returns false if the shore blocked it. */
/**
 * Steers toward target at the given speed, staying inside the water (AI v2): a heading with pitch, so a fish swims
 * up or down to its target instead of easing its height. The water under it is looked up only when it moves into
 * another grid cell, and the way ahead is checked every few frames at one point a little in front of its nose; a
 * bank there turns it toward open water (the open water map) and it slides along. Returns false if the shore
 * blocked it.
 */
static s32 EnFishmod_SwimTowardImpl(EnFishmod* this, PlayState* play, Vec3f* target, f32 speed, s16 turnStep) {
    Vec3f* pos = &this->actor.world.pos;
    f32 dx = target->x - pos->x;
    f32 dz = target->z - pos->z;
    f32 dy = target->y - pos->y;
    f32 distXZSq = SQ(dx) + SQ(dz);
    f32 clearance = EnFishmod_BodyClearance(this);
    s32 cell;
    s16 yaw;
    s16 pitch;
    f32 horiz;
    f32 sinYaw;
    f32 cosYaw;

    // the water here: only when it enters another cell (the floor is the cell's highest corner)
    cell = EnFishmod_WaterCell(play, pos->x, pos->z);
    if ((cell != this->waterCell) || (cell < 0)) {
        f32 surface;
        f32 floor;

        if (EnFishmod_WaterFloor(play, pos->x, pos->z, &surface, &floor, true)) {
            this->waterY = surface;
            this->floorY = floor;
        }
        this->waterCell = cell;
    }

    // somehow inside a bank: push straight out toward open water
    if ((this->waterY - this->floorY) <= 1.0f) {
        s16 out;

        if (!EnFishmod_OpenWaterDir(play, pos->x, pos->z, &out)) {
            out = Math_Vec3f_Yaw(pos, &this->actor.home.pos);
        }
        pos->x += Math_SinS(out) * 1.5f;
        pos->z += Math_CosS(out) * 1.5f;
        Math_SmoothStepToS(&this->actor.shape.rot.y, out, 2, 0x800, 0x100);
        this->waterCell = -2;
        this->blocked = true;
        return false;
    }

    if (distXZSq < SQ(2.0f + this->halfLength * 0.3f)) {
        // basically there: hold the heading and drift onto the spot (turning toward a point this close would swing
        // the fish around with every tiny move)
        f32 dist = sqrtf(distXZSq);
        f32 step = CLAMP_MAX(dist * 0.2f, speed);

        Math_ApproachF(&this->speed, 0.0f, 1.0f, 0.08f);
        if (dist > 0.01f) {
            pos->x += dx / dist * step;
            pos->z += dz / dist * step;
        }
        pos->y += CLAMP(dy * 0.08f, -0.8f, 0.8f);
        Math_SmoothStepToS(&this->actor.shape.rot.x, 0, 4, 0x200, 0x20);
    } else {
        yaw = Math_Atan2S(dz, dx);
        if (this->detourTimer > 0) {
            // working around a bank: follow the way out for a while before aiming at the target again
            this->detourTimer--;
            yaw = this->detourYaw;
            turnStep = CLAMP_MIN(turnStep, 0x400);
        }
        Math_SmoothStepToS(&this->actor.shape.rot.y, yaw, 4, turnStep, 0x40);
        // pitch toward the target's height, at most 45 degrees (rot.x is nose down positive)
        pitch = CLAMP(Math_Atan2S(sqrtf(distXZSq), dy), -0x2000, 0x2000);
        Math_SmoothStepToS(&this->actor.shape.rot.x, -pitch, 4, 0x300, 0x40);
        Math_ApproachF(&this->speed, speed, 1.0f, 0.08f);

        // (the heading's sin and cos once: the same values as the calls they replace, each taken once)
        sinYaw = Math_SinS(this->actor.shape.rot.y);
        cosYaw = Math_CosS(this->actor.shape.rot.y);
        // the way ahead, every 4th frame (staggered by fish): one point in front of the nose
        if (((this->timer + this->depthPref) & 3) == 0) {
            f32 reach = this->halfLength + 4.0f + this->speed * 6.0f;
            f32 surface;
            f32 floor;
            f32 ax = pos->x + sinYaw * reach;
            f32 az = pos->z + cosYaw * reach;

            if (!EnFishmod_WaterFloor(play, ax, az, &surface, &floor, true) ||
                ((surface - floor) < clearance * 2.0f + 2.0f)) {
                // a bank ahead: turn toward open water, on the side it was already turning to, and slow down
                s16 away;

                if (EnFishmod_OpenWaterDir(play, pos->x, pos->z, &away)) {
                    s16 diff = this->actor.shape.rot.y - away;

                    away += CLAMP(diff, -0x3000, 0x3000);
                } else {
                    away = Math_Vec3f_Yaw(pos, &this->actor.home.pos);
                }
                this->detourYaw = away;
                this->detourTimer = 20;
                this->speed = CLAMP_MIN(this->speed * 0.5f, 0.4f);
                this->blocked = true;
            } else {
                this->blocked = false;
            }
        }
        horiz = this->speed * Math_CosS(this->actor.shape.rot.x);
        pos->x += sinYaw * horiz;
        pos->z += cosYaw * horiz;
        pos->y -= this->speed * Math_SinS(this->actor.shape.rot.x);
    }
    pos->y = EnFishmod_ClampY(this, pos->y);
    return !this->blocked;
}

#if FISHMOD_DEBUG
static s32 EnFishmod_SwimToward(EnFishmod* this, PlayState* play, Vec3f* target, f32 speed, s16 turnStep) {
    s32 ret;

    FISHMOD_PROF(FISHMOD_PROF_U_STEER, ret = EnFishmod_SwimTowardImpl(this, play, target, speed, turnStep));
    return ret;
}
#else
#define EnFishmod_SwimToward EnFishmod_SwimTowardImpl
#endif

static void EnFishmod_AddFear(EnFishmod* this, s32 amount) {
    this->mood.fear = CLAMP_MAX(this->mood.fear + amount, 255);
}

/** Whether it can see `pos`: ahead of it (fish see wide, but not behind), lit enough and near enough. */
static s32 EnFishmod_CanSee(EnFishmod* this, PlayState* play, Vec3f* pos, f32 range) {
    EnFishmodShared* shared = EnFishmod_Shared(play);
    s16 off = Math_Vec3f_Yaw(&this->actor.world.pos, pos) - this->actor.shape.rot.y;

    // night and rain shorten it (rain breaks up the surface)
    range *= (0.55f + 0.45f * shared->light) * (shared->raining ? 0.75f : 1.0f);
    return (ABS(off) < 0x5800) && (Math_Vec3f_DistXYZ(&this->actor.world.pos, pos) < range);
}

/** A school member took fright: its leader bolts too, and the rest follow the leader (EnFishmod_SchoolFollow). */
static void EnFishmod_SchoolAlarm(EnFishmod* this) {
    EnFishmod* lead = (this->leaderIndex != FISHMOD_NO_ROSTER) ? EnFishmod_RosterFish(this->leaderIndex) : NULL;

    if ((lead != NULL) && (lead->fishState == FISH_STATE_WANDER)) {
        EnFishmod_FishSetState(lead, FISH_STATE_FLEE);
        lead->runYaw = this->runYaw;
        lead->fleeFromLink = true;
        EnFishmod_AddFear(lead, 60);
    }
}

static void EnFishmod_CheckSpookImpl(EnFishmod* this, PlayState* play) {
    FishmodRod* rod = &gFishmodRodState;
    Player* player = GET_PLAYER(play);
    f32 warySq = 30.0f + this->species->behavior.wariness * 0.7f;
    // a frightened fish startles at less, from further
    f32 nerves = 1.0f + MOOD_FEAR(this) * 0.7f;

    warySq *= nerves;
    // the bobber landing right beside it (felt along its side, seen or not): a hungry, calm fish only flinches
    // unless it lands almost on top of it
    if (rod->splashed &&
        (Math_Vec3f_DistXZ(&this->actor.world.pos, &rod->bobberPos) <
         warySq * (((this->mood.hunger > 170) && (this->mood.fear < 60)) ? 0.4f : 1.0f))) {
        EnFishmod_FishSetState(this, FISH_STATE_FLEE);
        EnFishmod_AddFear(this, 60);
        this->runYaw = Math_Vec3f_Yaw(&rod->bobberPos, &this->actor.world.pos);
        EnFishmod_SchoolAlarm(this);
        return;
    }
    // Link: wading in nearby, running along the bank, or simply too close (nothing lets itself be stepped on)
    {
        f32 dist = Math_Vec3f_DistXZ(&this->actor.world.pos, &player->actor.world.pos);
        f32 calm = 20.0f + this->species->behavior.wariness * 0.6f + this->halfLength;
        s32 scared;

        // rain hides the bank from the water
        calm *= nerves * (EnFishmod_Shared(play)->raining ? 0.8f : 1.0f);
        // (Link wading or swimming is told to the fish round about by the manager: EnFishmod_HearLink)
        scared = (dist < this->halfLength + 25.0f) || ((player->actor.speed > 4.0f) && (dist < calm));
        // a nervous fish doesn't wait for him to move: it's enough to see him close
        if (!scared && (this->mood.fear > 100) && EnFishmod_CanSee(this, play, &player->actor.world.pos, calm)) {
            scared = true;
        }

        if (scared) {
            EnFishmod_FishSetState(this, FISH_STATE_FLEE);
            this->runYaw = Math_Vec3f_Yaw(&player->actor.world.pos, &this->actor.world.pos);
            this->fleeFromLink = true;
            EnFishmod_AddFear(this, 90);
            EnFishmod_SchoolAlarm(this);
        }
    }
}

/**
 * Link in the water near it (the manager tells the fish round about every few frames while he wades or swims,
 * instead of each fish looking for him): it bolts if he's within what it can stand, further for a wary or frightened
 * fish and for a fast-moving Link, a little less in rain.
 */
void EnFishmod_HearLink(EnFishmod* this, PlayState* play, Vec3f* linkPos, f32 speed) {
    f32 calm;
    f32 dist;

    if ((this->fishState != FISH_STATE_WANDER) && (this->fishState != FISH_STATE_APPROACH) &&
        (this->fishState != FISH_STATE_INSPECT)) {
        return;
    }
    calm = (20.0f + this->species->behavior.wariness * 0.6f + this->halfLength) * (1.0f + MOOD_FEAR(this) * 0.7f) *
           (EnFishmod_Shared(play)->raining ? 0.8f : 1.0f) * (1.3f + CLAMP(speed, 0.0f, 10.0f) * 0.05f);
    dist = Math_Vec3f_DistXZ(&this->actor.world.pos, linkPos);
    if (dist < calm) {
        EnFishmod_FishSetState(this, FISH_STATE_FLEE);
        this->runYaw = Math_Vec3f_Yaw(linkPos, &this->actor.world.pos);
        this->fleeFromLink = true;
        EnFishmod_AddFear(this, 90);
        EnFishmod_SchoolAlarm(this);
    }
}

/**
 * It got away with this bait, or broke off with it in its mouth: it mostly leaves that bait alone from then on, until
 * the scene is loaded again (the roster is made anew then).
 */
void EnFishmod_LearnBait(EnFishmod* this, s32 bait) {
    if ((bait > 0) && (bait < 16)) {
        this->mood.shy |= 1 << bait;
    }
}

#if FISHMOD_DEBUG
static void EnFishmod_CheckSpook(EnFishmod* this, PlayState* play) {
    FISHMOD_PROF(FISHMOD_PROF_U_SPOOK, EnFishmod_CheckSpookImpl(this, play));
}
#else
#define EnFishmod_CheckSpook EnFishmod_CheckSpookImpl
#endif

/** Where a school member keeps its place: behind and to one side of its leader. Returns the school's spacing. */
__attribute__((always_inline)) static inline f32 EnFishmod_SchoolSlot(EnFishmod* this, EnFishmod* lead, Vec3f* slot) {
    s32 k = this->rosterIndex - this->leaderIndex; // 1, 2, ... down the school
    f32 unit = lead->halfLength * 1.3f + 3.0f;
    f32 side = ((k & 1) ? 1.0f : -1.0f) * unit * (0.7f + 0.25f * (k % 3));
    f32 back = unit * (0.4f + 0.55f * ((k + 1) / 2));
    f32 fx = Math_SinS(lead->actor.shape.rot.y);
    f32 fz = Math_CosS(lead->actor.shape.rot.y);

    slot->x = lead->actor.world.pos.x - fx * back + fz * side;
    slot->z = lead->actor.world.pos.z - fz * back - fx * side;
    slot->y = lead->actor.world.pos.y + ((k * 5) % 7 - 3) * 1.2f;
    return unit;
}

/**
 * A school member far from attention (past the full rig's distance from the camera and the bobber): it eases into
 * its place in the school without steering or looking at the water itself (the leader did that for the school: its
 * water is borrowed). Far away a follower's own steering only showed as a fish a little out of place; this costs a
 * small part of it. False (the full AI) when it's on its own, the leader isn't cruising, or it has fallen well
 * behind (it may have a bank to get round). `frames`: how many frames this one stands for (the furthest only keep
 * their places every 2nd or 4th frame: EnFishmod_Update): that many frames' way toward its place at once.
 */
__attribute__((noinline)) static s32 EnFishmod_FollowFar(EnFishmod* this, PlayState* play, s32 frames) {
    EnFishmod* lead;
    Vec3f slot;
    f32 unit;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 distSq;
    f32 step;

    if (this->leaderIndex == FISHMOD_NO_ROSTER) {
        return false;
    }
    lead = EnFishmod_RosterFish(this->leaderIndex);
    if ((lead == NULL) || (lead == this) || (lead->fishState != FISH_STATE_WANDER) || (this->escapeTimer > 0)) {
        return false;
    }
    unit = EnFishmod_SchoolSlot(this, lead, &slot);
    dx = slot.x - this->actor.world.pos.x;
    dy = slot.y - this->actor.world.pos.y;
    dz = slot.z - this->actor.world.pos.z;
    distSq = SQ(dx) + SQ(dz);
    if (distSq > SQ(unit * 4.0f)) {
        return false;
    }
    // the leader's pace, more while out of place (as up close), straight at the slot
    step = (lead->speed + 1.5f) * frames;
    if (distSq > SQ(step)) {
        f32 scale = step / sqrtf(distSq);

        dx *= scale;
        dz *= scale;
    }
    this->actor.world.pos.x += dx;
    this->actor.world.pos.z += dz;
    this->actor.world.pos.y += CLAMP(dy * 0.2f, -1.0f, 1.0f);
    this->speed = lead->speed;
    Math_SmoothStepToS(&this->actor.shape.rot.y, lead->actor.shape.rot.y, 6, 0x400, 0x20);
    Math_SmoothStepToS(&this->actor.shape.rot.x, lead->actor.shape.rot.x, 6, 0x200, 0x20);
    this->waterY = lead->waterY;
    this->floorY = lead->floorY;
    this->waterCell = -2; // (its own water looked up again when it steers for itself)
    this->actor.world.pos.y = EnFishmod_ClampY(this, this->actor.world.pos.y);
    this->swimPhaseStep = lead->swimPhaseStep;
    this->swimMag = lead->swimMag;
    this->restTimer = 0;
    this->target = this->actor.world.pos;
    this->stateTimer = 1;
    this->stuckTimer = 0;
    this->stuckPos = this->actor.world.pos;
    this->cooldown = (this->cooldown > frames) ? (this->cooldown - frames) : 0;
    this->blocked = false;
    return true;
}

/**
 * A school member keeping its place: behind and to one side of its leader (sides alternating, further back the
 * further down the school), resting when the leader rests and bolting when it bolts. Costs a steer toward the slot
 * instead of its own wandering. False when it's on its own (it leads, or its leader is away at the bobber, caught
 * or not spawned): then it wanders by itself.
 */
static s32 EnFishmod_SchoolFollow(EnFishmod* this, PlayState* play) {
    EnFishmod* lead;
    Vec3f slot;
    f32 unit;
    f32 gap;

    if (this->leaderIndex == FISHMOD_NO_ROSTER) {
        return false;
    }
    lead = EnFishmod_RosterFish(this->leaderIndex);
    if ((lead == NULL) || (lead == this)) {
        return false;
    }
    if (lead->fishState == FISH_STATE_FLEE) {
        // the school bolts together, the same way
        EnFishmod_FishSetState(this, FISH_STATE_FLEE);
        this->runYaw = lead->runYaw;
        this->fleeFromLink = true;
        return true;
    }
    if (lead->fishState != FISH_STATE_WANDER) {
        return false;
    }
    unit = EnFishmod_SchoolSlot(this, lead, &slot);
    {
        // room from the one ahead of it in the school (crossing to its slot, it would swim through it)
        EnFishmod* ahead = EnFishmod_RosterFish(this->rosterIndex - 1);

        if ((ahead != NULL) && (ahead != lead) && (ahead->leaderIndex == this->leaderIndex) &&
            (ahead->fishState == FISH_STATE_WANDER)) {
            f32 dx = this->actor.world.pos.x - ahead->actor.world.pos.x;
            f32 dz = this->actor.world.pos.z - ahead->actor.world.pos.z;
            f32 dSq = SQ(dx) + SQ(dz);
            f32 room = unit * 0.7f;

            if ((dSq < SQ(room)) && (dSq > 0.01f)) {
                f32 d = sqrtf(dSq);
                f32 push = (room - d) * 0.25f / d;

                this->actor.world.pos.x += dx * push;
                this->actor.world.pos.z += dz * push;
            }
        }
    }
    gap = Math_Vec3f_DistXYZ(&this->actor.world.pos, &slot);
    // keep up: the leader's pace, more while it's out of place
    EnFishmod_SwimToward(this, play, &slot, lead->speed + CLAMP(gap * 0.05f, 0.0f, 1.5f), 0x500);
    if (gap < unit) {
        // in place: face the way the school faces, and swim like the leader
        Math_SmoothStepToS(&this->actor.shape.rot.y, lead->actor.shape.rot.y, 6, 0x200, 0x20);
        this->swimPhaseStep = lead->swimPhaseStep;
        this->swimMag = lead->swimMag;
        // holding its place isn't being stuck, however long the leader rests (EnFishmod_Unstick)
        this->stuckTimer = 0;
        this->stuckLevel = 0;
        this->stuckPos = this->actor.world.pos;
    } else {
        this->swimPhaseStep = 0.15f + this->speed * 0.12f;
        this->swimMag = 1300.0f;
    }
    this->restTimer = 0;
    this->target = this->actor.world.pos;
    this->stateTimer = 1;
#if FISHMOD_DEBUG
    {
        // how the schools are doing: followers with their leader, and how many are in their places
        static u32 sFrame;
        static s32 sWith;
        static s32 sInPlace;

        if (sFrame != play->gameplayFrames) {
            Fishmod_DebugPrintf(3, "schools: %d following, %d in place", sWith, sInPlace);
            sFrame = play->gameplayFrames;
            sWith = sInPlace = 0;
        }
        sWith++;
        sInPlace += (gap < unit * 1.5f);
    }
#endif
    return true;
}

/** True if there's water deep enough for this fish all the way from it to `to` (it can see and reach it). */
static s32 EnFishmod_OpenWaterToImpl(EnFishmod* this, PlayState* play, Vec3f* to) {
    s32 i;

    // up to just short of the target (the fish stops a body length back), with the interpolated floor: the
    // cautious one reads the water next to a steep bank as dry
    for (i = 1; i <= 5; i++) {
        f32 t = i / 6.0f;
        f32 surface;
        f32 floor;

        if (!EnFishmod_WaterFloor(play, this->actor.world.pos.x + (to->x - this->actor.world.pos.x) * t,
                                  this->actor.world.pos.z + (to->z - this->actor.world.pos.z) * t, &surface, &floor,
                                  false) ||
            ((surface - floor) < this->halfHeight * 1.5f)) {
            return false;
        }
    }
    return true;
}

// where a fish takes the bait: the bait on its line under the bobber, or just under the bobber
#define FISHMOD_BAIT_MOUTH_Y(rod) FISHMOD_ROD_BAIT_Y(rod)

#if FISHMOD_DEBUG

static s32 EnFishmod_OpenWaterTo(EnFishmod* this, PlayState* play, Vec3f* to) {
    s32 ret;

    FISHMOD_PROF(FISHMOD_PROF_U_SEE, ret = EnFishmod_OpenWaterToImpl(this, play, to));
    return ret;
}
#else
#define EnFishmod_OpenWaterTo EnFishmod_OpenWaterToImpl
#endif

/**
 * Where the fish's center goes so its mouth is `reach` body-halves short of the bobber, along the heading it
 * came in on (runYaw, set when it starts inspecting). Keeping one heading under the bobber stops it from
 * swinging around to face the bobber every time either of them moves a little.
 */
static void EnFishmod_BobberStation(EnFishmod* this, f32 reach, f32 y, Vec3f* out) {
    FishmodRod* rod = &gFishmodRodState;

    out->x = rod->bobberPos.x - Math_SinS(this->runYaw) * this->halfLength * reach;
    out->z = rod->bobberPos.z - Math_CosS(this->runYaw) * this->halfLength * reach;
    out->y = y;
}

/**
 * A watchdog for fish that stop getting anywhere (wedged against a bank or in a corner the steering keeps turning
 * back into): every 40 frames, if a swimming fish has moved less than 4 units, it picks somewhere deep it can see
 * nearby and heads there for a while. If that doesn't free it either, it is nudged straight there.
 * Returns true while it is busy getting unstuck (the normal AI waits).
 */
static s32 EnFishmod_UnstickImpl(EnFishmod* this, PlayState* play) {
    s32 swimming = (this->fishState == FISH_STATE_WANDER) || (this->fishState == FISH_STATE_APPROACH) ||
                   (this->fishState == FISH_STATE_FLEE);

    // a fish resting on purpose isn't stuck (the watchdog used to send resting fish off on escapes)
    if ((this->fishState == FISH_STATE_WANDER) && (this->restTimer > 0) && (this->escapeTimer <= 0)) {
        swimming = false;
    }

    if (!swimming) {
        this->stuckTimer = 0;
        this->stuckLevel = 0;
        this->escapeTimer = 0;
        this->stuckPos = this->actor.world.pos;
        return false;
    }

    if (++this->stuckTimer >= 40) {
        if (Math_Vec3f_DistXZ(&this->actor.world.pos, &this->stuckPos) < 4.0f) {
            f32 surface;
            f32 floor;
            s32 i;

            this->stuckLevel = CLAMP_MAX(this->stuckLevel + 1, 3);
            for (i = 0; i < 4; i++) {
                if (EnFishmod_FindWaterPoint(play, &this->actor.world.pos, 40.0f + i * 20.0f,
                                             this->halfHeight * 2.0f + 4.0f, &this->escape, &surface, &floor) &&
                    ((this->stuckLevel >= 2) || EnFishmod_OpenWaterTo(this, play, &this->escape))) {
                    this->escapeTimer = 60;
                    break;
                }
            }
        } else {
            this->stuckLevel = 0;
        }
        this->stuckPos = this->actor.world.pos;
        this->stuckTimer = 0;
    }

    if (this->escapeTimer <= 0) {
        return false;
    }
    this->escapeTimer--;
    if (this->stuckLevel >= 2) {
        // the steering keeps failing: go straight there, slowly
        f32 dist = Math_Vec3f_DistXZ(&this->actor.world.pos, &this->escape);
        s16 yaw = Math_Vec3f_Yaw(&this->actor.world.pos, &this->escape);

        if (dist > 1.0f) {
            this->actor.world.pos.x += Math_SinS(yaw) * 0.8f;
            this->actor.world.pos.z += Math_CosS(yaw) * 0.8f;
        }
        Math_ApproachF(&this->actor.world.pos.y, this->escape.y, 0.1f, 0.5f);
        Math_SmoothStepToS(&this->actor.shape.rot.y, yaw, 3, 0x800, 0x100);
        this->speed = 0.8f;
    } else {
        EnFishmod_SwimToward(this, play, &this->escape, 0.8f, 0x800);
    }
    this->swimPhaseStep = 0.4f;
    this->swimMag = 1500.0f;
    if (this->escapeTimer == 0) {
        // free again: start over from here (an approach starts over too, later)
        this->target = this->escape;
        if (this->fishState == FISH_STATE_APPROACH) {
            this->cooldown = 200;
            EnFishmod_FishSetState(this, FISH_STATE_WANDER);
        }
    }
    return true;
}

#if FISHMOD_DEBUG
static s32 EnFishmod_Unstick(EnFishmod* this, PlayState* play) {
    s32 ret;

    FISHMOD_PROF(FISHMOD_PROF_U_UNSTICK, ret = EnFishmod_UnstickImpl(this, play));
    return ret;
}
#else
#define EnFishmod_Unstick EnFishmod_UnstickImpl
#endif

/**
 * A chunk of broken beehive (with larvae in it): tumbles onto the ground and lies there for half a minute. Swinging
 * an empty bottle at it scoops it up (Player's bottle catch list has it), like bugs.
 */
static void EnFishmod_CombUpdate(EnFishmod* this, PlayState* play) {
    if (this->actor.parent != NULL) {
        Actor_Kill(&this->actor); // in a bottle
        return;
    }
    if (--this->stateTimer <= 0) {
        Actor_Kill(&this->actor);
        return;
    }
    Actor_MoveXZGravity(&this->actor);
    Actor_UpdateBgCheckInfo(play, &this->actor, 8.0f, 8.0f, 8.0f,
                            UPDBGCHECKINFO_FLAG_0 | UPDBGCHECKINFO_FLAG_2 | UPDBGCHECKINFO_FLAG_3 |
                                UPDBGCHECKINFO_FLAG_4);
    if (this->actor.bgCheckFlags & BGCHECKFLAG_GROUND) {
        Math_ApproachZeroF(&this->actor.speed, 1.0f, 0.3f);
        Math_SmoothStepToS(&this->actor.shape.rot.x, 0x3400, 3, 0x800, 0x80); // lies tipped on its side
    } else {
        this->actor.shape.rot.x += 0x1200; // tumbling down
    }
    // in water it sinks slowly
    if (this->actor.bgCheckFlags & BGCHECKFLAG_WATER) {
        this->actor.velocity.y = CLAMP_MIN(this->actor.velocity.y, -0.5f);
    }
    Actor_OfferGetItem(&this->actor, play, GI_MAX, 60.0f, 30.0f);
}

/*
 * What the rod does to a fish: the rod's side of the fight goes through these (fishmod_rod.c doesn't write the fish's
 * fields itself).
 */

/** Hooked: it ate the bait, and it's terrified. Its strength on the line (FEEL fight_length) and its first leap a
 * few seconds off (as TP's: not straight away). */
void EnFishmod_FishHook(EnFishmod* this) {
    EnFishmod_FishSetState(this, FISH_STATE_HOOKED);
    this->mood.hunger = 30;
    this->mood.fear = 255;
    this->staminaMax = (60.0f + this->species->behavior.stamina * 3.0f + this->lengthInches * 4.0f) *
                       FEEL(FEEL_FIGHT_LENGTH);
    this->stamina = this->staminaMax;
    this->leapCooldown = 70 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 60.0f);
    this->runTimer = 0; // (its first run at once)
    this->fightDepth = 0.3f;
}

/** Fighting the line wears it out. */
void EnFishmod_FishTire(EnFishmod* this, f32 amount) {
    this->stamina = CLAMP_MIN(this->stamina - amount, 0.0f); // (spent is spent: below nothing it swam backwards)
}

/** Where the line lets it go this frame (it swims for it). */
void EnFishmod_FishPullTo(EnFishmod* this, Vec3f* pos) {
    this->target = *pos;
}

/** Let go back into the water at `spot`: it swims off. */
void EnFishmod_FishLetGo(EnFishmod* this, Vec3f* spot) {
    this->actor.world.pos = *spot;
    this->actor.shape.rot.z = 0;
    EnFishmod_FishSetState(this, FISH_STATE_FLEE);
}

// A hooked fish's leap: it rushes the surface from at most LEAP_RUSH_DEPTH under it (gathering LEAP_RUSH_ACCEL a frame
// up to LEAP_RUSH_SPEED: about 18 frames from that deep); from deeper it first swims up at LEAP_RISE_SPEED, for
// LEAP_PENDING_FRAMES at most
#define LEAP_RUSH_DEPTH 200.0f
#define LEAP_RUSH_SPEED 15.0f
#define LEAP_RUSH_ACCEL 2.5f
#define LEAP_RISE_SPEED 5.0f
#define LEAP_PENDING_FRAMES 80
#if FISHMOD_DEBUG
static s16 sLeapRushFrames; // (the fight's tests: how long the rush up took)
#endif

/** What every state of the fish's AI looks at, worked out once a frame (EnFishmod_FishAI). */
typedef struct FishAI {
    FishmodRod* rod;
    const FishmodBehavior* b;
    f32 bobberDist; // from the bobber, across
    Vec3f below;    // where the bait hangs
} FishAI;

static void Fish_Wander(EnFishmod* this, PlayState* play, FishAI* ai) {
    FishmodRod* rod = ai->rod;
    const FishmodBehavior* b = ai->b;
    f32 bobberDist = ai->bobberDist;
    Vec3f below = ai->below;
    // Fish don't roam about at random: they hold station near home for a while (resting, fins
    // working), then make a short cruise somewhere nearby (sometimes down to pick at the bottom), and
    // settle again. Fish out of their active time of day rest longer.
    if (EnFishmod_SchoolFollow(this, play)) {
        // with its school
        if (this->fishState != FISH_STATE_WANDER) {
            return;
        }
    } else
    if (this->restTimer > 0) {
        this->restTimer--;
        // holding the spot it stopped at (the target was set there), gliding to a stop
        EnFishmod_SwimToward(this, play, &this->target, 0.15f, 0x100);
        // still alive while it rests: fins working, a slow hover up and down
        this->swimPhaseStep = 0.1f;
        this->swimMag = 650.0f;
        this->target.y += Math_SinS((s16)(this->timer * 0x300 + this->actor.params * 0x1234)) * 0.08f;
        if (this->restTimer == 0) {
            EnFishmod_PickWanderTarget(this, play);
        }
    } else {
        if ((this->stateTimer == 0) || (Math_Vec3f_DistXYZ(&this->actor.world.pos, &this->target) < 8.0f)) {
            // the more active its time of day, the shorter its rests (about 1.5 to 12 seconds); hungry fish
            // rest less (they're out looking), frightened ones more (lying low)
            this->restTimer =
                (30 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 220.0f - EnFishmod_Activity(this) * 55.0f)) *
                (1.25f - 0.5f * MOOD_HUNGER(this) + 0.6f * MOOD_FEAR(this));
            if ((this->stateTimer != 0) && (this->target.y < this->floorY + this->halfHeight + 3.0f)) {
                // reached the bottom it went down to: it picks at it and finds something
                this->mood.hunger = CLAMP_MIN(this->mood.hunger - 30, 0);
            }
            this->target = this->actor.world.pos;
        }
        EnFishmod_SwimToward(this, play, &this->target, 0.4f + b->speed * 0.008f, 0x200);
        this->swimPhaseStep = 0.15f + this->speed * 0.12f;
        this->swimMag = 1300.0f;
    }

    EnFishmod_CheckSpook(this, play);
    // Only one fish goes to look at a time (not while another is at the bobber), and not often: a bobber
    // is something new in the water, not food falling from the sky.
    if ((this->fishState == FISH_STATE_WANDER) && (this->cooldown == 0) && EnFishmod_RodBobberInWater() &&
        (rod->fish == NULL) && (((play->gameplayFrames + this->actor.params) % 10) == 0)) {
        f32 notice = 30.0f + b->curiosity * 1.0f;
        f32 keen = (0.3f + 1.4f * MOOD_HUNGER(this)) * (1.0f - MOOD_FEAR(this));
        EnFishmodShared* shared = EnFishmod_Shared(play);

        // hungry fish look further; frightened ones don't come out at all
        notice *= 0.6f + 0.8f * MOOD_HUNGER(this);
        if (this->mood.fear > 140) {
            notice = 0.0f;
        }
        // a plop nearby: the hungry come to see what fell in (felt all round, seen or not)
        if ((play->gameplayFrames - shared->splashFrame < 60) && (this->mood.hunger > 150) &&
            (Math_Vec3f_DistXZ(&this->actor.world.pos, &shared->splashPos) < notice + 60.0f)) {
            keen *= 3.0f;
            notice += 60.0f;
        }
        if ((play->gameplayFrames - this->scentFrame) < 40) {
            // it smelled the bait (natural bait soaking: EnFishmod_SmellBait): it follows the scent, seen or not
            notice += 40.0f;
            keen *= 1.5f;
        } else if (rod->twitchTimer > 0) {
            // a twitch is felt all round too: the more the more it likes action (30 at 50)
            notice += b->action * 0.6f;
        } else if ((rod->reeling == 1) && (b->chase > 30)) {
            // a bait drawn slowly through the water: the chasers come after it, seen or not
            notice += (b->chase - 30) * 0.8f;
        } else if (!EnFishmod_CanSee(this, play, &rod->bobberPos, notice + 20.0f) &&
                   (bobberDist > this->halfLength + 25.0f)) {
            // otherwise it has to see it (or have it right beside it)
            notice = 0.0f;
        }
        // it has to be able to see the bait: not too far above or below it either (deep fish need the bait
        // brought down to them, or to have come up to feed)
        if (ABS(FISHMOD_ROD_BAIT_Y(rod) - this->actor.world.pos.y) > notice * 1.2f) {
            notice = 0.0f;
        }
        if ((bobberDist < notice) &&
            (Fishmod_RandZeroOne(gFishmodRngNow) < b->curiosity * 0.0015f * EnFishmod_BaitAppeal(this) * keen) &&
            EnFishmod_OpenWaterTo(this, play, &rod->bobberPos)) {
            this->fishState = FISH_STATE_APPROACH;
            this->stateTimer = 200;
            // it noticed: a flick of the tail toward the bobber (the player sees it take interest)
            this->startle = ((s16)(Math_Vec3f_Yaw(&this->actor.world.pos, &rod->bobberPos) -
                                   this->actor.shape.rot.y) > 0) ? 6 : -6;
            // a fish deep below has further to come: time for the climb too
            this->stateTimer += (s16)CLAMP(ABS(rod->waterY - this->actor.world.pos.y) * 2.5f, 0, 1000);
        }
    }
}

static void Fish_Approach(EnFishmod* this, PlayState* play, FishAI* ai) {
    FishmodRod* rod = ai->rod;
    const FishmodBehavior* b = ai->b;
    f32 bobberDist = ai->bobberDist;
    Vec3f below = ai->below;
    if (!EnFishmod_RodBobberInWater() || (this->stateTimer == 0)) {
        // gave up (couldn't get there): don't come straight back
        this->cooldown = 150;
        EnFishmod_FishSetState(this, FISH_STATE_WANDER);
        return;
    }
    {
        Vec3f station;

        // come in nose first: aim for the spot a body length short of the bobber
        this->runYaw = Math_Vec3f_Yaw(&this->actor.world.pos, &rod->bobberPos);
        EnFishmod_BobberStation(this, 0.9f, below.y, &station);
        EnFishmod_SwimToward(this, play, &station, 0.7f + b->speed * 0.01f, 0x400);
    }
    this->swimPhaseStep = 0.2f + this->speed * 0.15f;
    EnFishmod_CheckSpook(this, play);
    if ((this->fishState == FISH_STATE_APPROACH) && (bobberDist < 14.0f + this->halfLength)) {
        if (EnFishmod_RodClaim(this)) {
            this->nibblesLeft = b->nibbles;
            // a hungry fish doesn't fuss as long
            if ((this->mood.hunger > 190) && (this->nibblesLeft > 0)) {
                this->nibblesLeft--;
            }
            this->interest = 0.0f;
            this->settled = false;
            EnFishmod_FishSetState(this, FISH_STATE_INSPECT);
        } else {
            // someone else got there first: hang around a bit
            this->cooldown = 60;
            EnFishmod_FishSetState(this, FISH_STATE_WANDER);
        }
    }
}

static void Fish_Inspect(EnFishmod* this, PlayState* play, FishAI* ai) {
    FishmodRod* rod = ai->rod;
    const FishmodBehavior* b = ai->b;
    Vec3f below = ai->below;
    Vec3f hover = below;
    f32 hoverDist;

    if (!EnFishmod_RodBobberInWater() || (rod->fish != this)) {
        EnFishmod_FishSetState(this, FISH_STATE_WANDER);
        return;
    }
    // hold station under the bobber, nose toward it, swaying a little
    EnFishmod_BobberStation(this, 0.9f, below.y, &hover);
    hover.x += Math_CosS(this->runYaw) * Math_SinS(this->timer * 0x200) * 2.0f;
    hover.z -= Math_SinS(this->runYaw) * Math_SinS(this->timer * 0x200) * 2.0f;
    // now and then it backs off a little without turning, then comes back in (vanilla's pond fish do
    // this: it reads as the fish making up its mind)
    if (((u16)(this->timer + this->depthPref) % 90) < 22) { // (unsigned: the timer wraps to negative)
        this->actor.world.pos.x -= Math_SinS(this->runYaw) * 0.3f;
        this->actor.world.pos.z -= Math_CosS(this->runYaw) * 0.3f;
        this->speed = 0.0f;
    } else {
        EnFishmod_SwimToward(this, play, &hover, 0.25f, 0x200);
    }
    Math_SmoothStepToS(&this->actor.shape.rot.y, this->runYaw, 8, 0x100, 0x20);
    this->swimPhaseStep = 0.12f;
    EnFishmod_CheckSpook(this, play);
    if (this->fishState != FISH_STATE_INSPECT) {
        return;
    }

    this->interest += 0.01f * EnFishmod_BaitAppeal(this);
    // the bait moving: a chaser follows a slow reel keener for it, the rest lose interest (a still bait is what they
    // want)
    if (rod->reeling == 1) {
        this->interest += (b->chase - 40) * 0.0002f;
        this->interest = CLAMP_MIN(this->interest, 0.0f);
    }
    // reeling the bobber away too fast is suspicious to wary fish (the bobber has moved away from the spot the fish
    // is holding); a chaser follows a slow reel, and is put off less by a fast one. A fish still coming in is that far
    // off too: that only counts once it has reached its spot, or the bobber is reeled or yanked away meanwhile (reached:
    // near enough that backing off, 22 frames at 0.3, doesn't take it past the limit; yanked away: further off than a
    // fish coming in to a still bobber ever is, about 27 for the longest)
    hoverDist = Math_Vec3f_DistXZ(&this->actor.world.pos, &hover);
    if ((hoverDist < 5.0f) || (hoverDist > 30.0f) || (rod->reeling != 0)) {
        this->settled = true;
    }
    if (this->settled && (hoverDist > 12.0f) &&
        (Fishmod_RandZeroOne(gFishmodRngNow) <
         b->wariness * 0.002f * ((rod->reeling == 1) ? (100 - b->chase) * 0.01f : (1.5f - b->chase * 0.01f)))) {
        this->cooldown = 200;
        EnFishmod_FishSetState(this, FISH_STATE_WANDER);
        return;
    }
    if (this->stateTimer == 0) {
        if (this->nibblesLeft > 0) {
            EnFishmod_FishSetState(this, FISH_STATE_NIBBLE);
        } else if (Fishmod_RandZeroOne(gFishmodRngNow) <
                   (b->aggression * 0.012f * (0.6f + this->interest) * (0.5f + MOOD_HUNGER(this)) *
                    // stop-and-go: the bait stopping just after it moved (a twitch, the reel) is when a chaser
                    // strikes (up to x3.4 for the pike's 95)
                    (((rod->stillFrames > 0) && (rod->stillFrames <= 30)) ? (1.0f + b->chase / 40.0f) : 1.0f))) {
            this->fishState = FISH_STATE_BITE;
            // a wind-up first: it draws back, then strikes (the bite comes when it reaches the bait)
            this->stateTimer = 14;
            this->biteStruck = false;
        } else {
            // lost interest
            this->cooldown = 500 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 300.0f);
            // a refusal the player can see: a sharp turn and a short dart away
            EnFishmod_FishSetState(this, FISH_STATE_FLEE);
            this->stateTimer = 22;
            // (Fish_Flee only picks a way out at the start of a full-length flight: this one's is picked here)
            this->runYaw = EnFishmod_OpenWaterYaw(this, play, Math_Vec3f_Yaw(&rod->bobberPos, &this->actor.world.pos));
            this->cooldown = 500 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 300.0f);
        }
    }
}

static void Fish_Nibble(EnFishmod* this, PlayState* play, FishAI* ai) {
    FishmodRod* rod = ai->rod;
    Vec3f below = ai->below;
    Vec3f peck = rod->bobberPos;

    if (!EnFishmod_RodBobberInWater() || (rod->fish != this)) {
        EnFishmod_FishSetState(this, FISH_STATE_WANDER);
        return;
    }
    // dart forward to peck, then back off, without turning
    if (this->stateTimer > 6) {
        EnFishmod_BobberStation(this, 0.45f, FISHMOD_ROD_BAIT_Y(rod), &peck);
    } else {
        EnFishmod_BobberStation(this, 0.9f, below.y, &peck);
    }
    EnFishmod_SwimToward(this, play, &peck, 0.8f, 0x200);
    Math_SmoothStepToS(&this->actor.shape.rot.y, this->runYaw, 8, 0x100, 0x20);
    this->swimPhaseStep = 0.35f;
    this->jawRot = (this->stateTimer > 4) ? 4000 : 0;
    if (this->stateTimer == 6) {
        EnFishmod_RodNibble(this);
    }
    if (this->stateTimer == 0) {
        this->nibblesLeft--;
        this->jawRot = 0;
        this->fishState = FISH_STATE_INSPECT;
        // (the species' own rhythm between taps, give or take a third: a bass raps at it, a carp takes its time)
        this->stateTimer = (s16)(ai->b->nibbleGap * FEEL(FEEL_NIBBLE_GAP) *
                                 (0.67f + Fishmod_RandZeroFloat(gFishmodRngNow, 0.66f)));
    }
}

static void Fish_Bite(EnFishmod* this, PlayState* play, FishAI* ai) {
    FishmodRod* rod = ai->rod;
    Vec3f mouth = rod->bobberPos;

    if (!EnFishmod_RodBobberInWater() || (rod->fish != this)) {
        EnFishmod_FishSetState(this, FISH_STATE_WANDER);
        return;
    }
    if (!this->biteStruck) {
        if (this->stateTimer > 7) {
            // drawing back
            this->actor.world.pos.x -= Math_SinS(this->runYaw) * 0.45f;
            this->actor.world.pos.z -= Math_CosS(this->runYaw) * 0.45f;
            this->swimPhaseStep = 0.3f;
            Math_SmoothStepToS(&this->actor.shape.rot.y, this->runYaw, 8, 0x100, 0x20);
            return;
        }
        // the strike: fast, straight at it
        EnFishmod_BobberStation(this, 0.5f, FISHMOD_BAIT_MOUTH_Y(rod), &mouth);
        EnFishmod_SwimToward(this, play, &mouth, 2.4f, 0x600);
        this->swimPhaseStep = 0.7f;
        this->jawRot = 6000;
        if ((this->stateTimer == 0) ||
            (Math_Vec3f_DistXZ(&this->actor.world.pos, &mouth) < 3.0f + this->halfLength * 0.2f)) {
            this->biteStruck = true;
            EnFishmod_RodBite(this);
        }
        return;
    }
    // takes the bait and pulls the bobber down
    EnFishmod_BobberStation(this, 0.5f, FISHMOD_BAIT_MOUTH_Y(rod), &mouth);
    EnFishmod_SwimToward(this, play, &mouth, 1.0f, 0x200);
    Math_SmoothStepToS(&this->actor.shape.rot.y, this->runYaw, 8, 0x100, 0x20);
    this->actor.shape.rot.x = 0x1000;
    this->swimPhaseStep = 0.45f;
    this->jawRot = 6000;
}

static void Fish_Hooked(EnFishmod* this, PlayState* play, FishAI* ai) {
    FishmodRod* rod = ai->rod;
    const FishmodBehavior* b = ai->b;
    Player* player = GET_PLAYER(play);
    Vec3f next;

    this->jawRot = 3000;
    if (this->leapCooldown > 0) {
        this->leapCooldown--;
    }
    // The fight in phases by what it has left (as TP's and Sega Bass Fishing's fish): fresh, it never settles, re-aiming
    // its run every half second to second and a half (TP's fish re-aim every 0.3-1.7 s), shaking its head between;
    // working, longer runs and the leaps; tiring, short surges further apart; spent, it barely pulls. Each run aims
    // roughly away from Link (within about 55 degrees, as TP's), across the line, or (fresh) a charge back at him.
    // A run's start is when it may leap (TP rolls at each new run): by its species' jumpiness, bigger ones more
    // often, never near Link nor soon after the last.
    if (--this->runTimer <= 0) {
        s16 awayYaw = Math_Vec3f_Yaw(&player->actor.world.pos, &this->actor.world.pos);
        f32 fresh = this->stamina / this->staminaMax;
        f32 roll = Fishmod_RandZeroOne(gFishmodRngNow);
        s16 yaw;

        if ((fresh > 0.5f) && (roll < 0.15f)) {
            this->runKind = FISH_RUN_CHARGE;
            yaw = awayYaw + 0x8000 + (s16)Fishmod_RandCenteredFloat(gFishmodRngNow, 0x3000);
        } else if (roll < 0.55f) {
            this->runKind = FISH_RUN_ACROSS;
            yaw = awayYaw + ((Fishmod_RandZeroOne(gFishmodRngNow) < 0.5f) ? 0x3800 : -0x3800) +
                  (s16)Fishmod_RandCenteredFloat(gFishmodRngNow, 0x1000);
        } else {
            this->runKind = FISH_RUN_AWAY;
            yaw = awayYaw + (s16)Fishmod_RandCenteredFloat(gFishmodRngNow, 0x5000);
        }
        this->runYaw = EnFishmod_OpenWaterYaw(this, play, yaw);
        if (fresh > 0.66f) {
            this->runTimer = 10 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 22.0f);
        } else if (fresh > 0.33f) {
            this->runTimer = 18 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 32.0f);
        } else {
            this->runTimer = 30 + (s16)Fishmod_RandZeroFloat(gFishmodRngNow, 45.0f);
        }
        this->stateTimer = (s16)((12.0f + b->strength * 0.3f) * (0.3f + 0.7f * fresh));
        if (this->runKind == FISH_RUN_CHARGE) {
            this->stateTimer = this->stateTimer * 2 / 3;
        }
        // where in the water it fights this run: its species' band (the bottom feeders stay down)
        this->fightDepth =
            (this->species->depthTop +
             Fishmod_RandZeroFloat(gFishmodRngNow, this->species->depthBottom - this->species->depthTop)) /
            255.0f;
        // a leap?
        if (!this->jumping && (this->leapCooldown == 0) && (fresh > 0.2f) &&
            (Math_Vec3f_DistXZ(&player->actor.world.pos, &this->actor.world.pos) > 120.0f) &&
            (Fishmod_RandZeroOne(gFishmodRngNow) <
             b->jumpiness * 0.006f * ((this->lengthInches >= this->species->lengthTypical) ? 1.3f : 0.7f))) {
            // (from wherever it's holding: it comes up first if it's very deep, then rushes the surface)
            this->leapPending = LEAP_PENDING_FRAMES;
        }
    }
#if FISHMOD_DEBUG // (the fight's tests: a leap as soon as the last is over; holding at the bottom)
    if ((gFishmodFightTest & FIGHT_TEST_LEAP) && !this->jumping && (this->leapCooldown == 0) &&
        (this->leapPending == 0)) {
        this->leapPending = LEAP_PENDING_FRAMES;
    }
    if ((gFishmodFightTest & FIGHT_TEST_DEEP) && (this->leapPending == 0)) {
        this->fightDepth = 1.0f;
    }
    FT_LOW(FT_STAMINA_MIN, this->stamina * 10.0f);
#endif
    // a leap it has in mind: from within a rush's reach of the surface it goes (the rush up is the angler's warning);
    // from deeper it swims up first (below), and thinks better of it if that takes too long
    if ((this->leapPending > 0) && !this->jumping) {
        f32 reach = LEAP_RUSH_DEPTH;

#if FISHMOD_DEBUG
        if (gFishmodFightTest & FIGHT_TEST_FAR) {
            reach *= 1.0f / 6.0f;
        }
#endif
        if (this->waterY - this->actor.world.pos.y <= reach) {
            this->leapPending = 0;
            this->jumping = true;
            this->leapCooldown = 25;
            this->leapRise = 0.0f;
            this->vel.y = 7.0f + b->strength * 0.04f; // (the speed it leaves the water at)
            FT_ADD(FT_LEAPS);
            FT_HIGH(FT_LEAP_DEPTH, this->waterY - this->actor.world.pos.y);
#if FISHMOD_DEBUG
            sLeapRushFrames = 0;
#endif
        } else {
            this->leapPending--;
            FT_ADD(FT_SWIM_UP);
            if (this->leapPending == 0) {
                FT_ADD(FT_GAVE_UP);
            }
        }
    }
    this->leapVelPrev = this->vel.y;

    // rod has computed where the line lets it go
    next = this->target;
    if (this->jumping) {
        f32 surface;
        f32 floor;

        if (!EnFishmod_WaterAt(play, next.x, next.z, &surface, &floor) || (floor > surface - 4.0f)) {
            // don't leap out over the bank
            next.x = this->actor.world.pos.x;
            next.z = this->actor.world.pos.z;
        }
        if ((this->vel.y > 0.0f) && (this->actor.world.pos.y < this->waterY - 2.0f)) {
            // the rush up from where it was holding: gathering speed, then easing to the speed it leaves the water at
            // as it nears the surface (no faster than the eye follows: under a second from LEAP_RUSH_DEPTH down)
            f32 depth = this->waterY - this->actor.world.pos.y;

            this->leapRise = CLAMP_MAX(this->leapRise + LEAP_RUSH_ACCEL, LEAP_RUSH_SPEED);
            next.y = this->actor.world.pos.y +
                     CLAMP_MAX(this->leapRise, CLAMP_MIN(depth * 0.35f, CLAMP_MAX(this->vel.y, this->leapRise + 2.0f)));
            FT_HIGH(FT_RISE_MAX, (next.y - this->actor.world.pos.y) * 10.0f);
#if FISHMOD_DEBUG
            FT_HIGH(FT_RUSH_FRAMES, ++sLeapRushFrames);
#endif
        } else {
            this->vel.y -= 0.7f;
            next.y = this->actor.world.pos.y + this->vel.y;
        }
        if ((this->vel.y > 0.0f) && (this->actor.world.pos.y < this->waterY) && (next.y >= this->waterY)) {
            // it breaks the surface
            Vec3f splash = next;

            splash.y = this->waterY;
            EffectSsGSplash_Spawn(play, &splash, NULL, NULL, 0, 300);
            Actor_PlaySfx(&this->actor, NA_SE_EV_FISH_LEAP);
            FT_ADD(FT_SURFACED);
        }
        if ((this->vel.y <= 0.0f) && (next.y < this->waterY - 2.0f)) {
            this->jumping = false;
            FT_ADD(FT_REENTRIES);
            next.y = EnFishmod_ClampY(this, this->waterY - 4.0f);
            {
                Vec3f splash = next;

                splash.y = this->waterY;
                EffectSsGSplash_Spawn(play, &splash, NULL, NULL, 0, 250);
                EffectSsGRipple_Spawn(play, &splash, 80, 400, 0);
            }
            Actor_PlaySfx(&this->actor, NA_SE_EV_DIVE_INTO_WATER_L);
        }
        this->actor.shape.rot.x = -(s16)(this->vel.y * 1500.0f);
        this->actor.world.pos = next;
    } else {
        f32 surface;
        f32 floor;
        s32 fits = EnFishmod_ProbeWater(this, play, &next, this->runYaw);
        // the line drags it toward Link, even through water too shallow to swim in
        s32 reeledIn = Math_Vec3f_DistXZ(&next, &player->actor.world.pos) <
                       Math_Vec3f_DistXZ(&this->actor.world.pos, &player->actor.world.pos);

        if (fits) {
            // up near the surface while it runs, sounding deep while it holds against the line
            f32 band = (this->stateTimer > 0) ? this->fightDepth * 0.6f : this->fightDepth; // (up a little on a run)
            f32 depthY = CLAMP(this->waterY - 6.0f - (this->waterY - this->floorY) * band,
                               this->floorY + this->halfHeight + 2.0f, this->waterY - 6.0f);

            next.y = this->actor.world.pos.y;
            if (this->leapPending > 0) {
                // up for a leap: toward the surface, and quickly
                Math_ApproachF(&next.y, this->waterY - 6.0f, 0.2f, LEAP_RISE_SPEED);
            } else {
                Math_ApproachF(&next.y, depthY, 0.1f, 1.0f);
            }
            next.y = EnFishmod_ClampY(this, next.y);
            this->actor.world.pos = next;
            this->actor.shape.rot.x = 0;
        } else if (reeledIn && EnFishmod_WaterAt(play, next.x, next.z, &surface, &floor) &&
                   (surface - floor > 1.0f)) {
            // thrashing in the shallows, belly on the bottom
            this->waterY = surface;
            this->floorY = floor;
            this->waterCell = -2;
            next.y = CLAMP_MIN(floor + this->halfHeight, (floor + surface) * 0.5f);
            this->actor.world.pos = next;
            this->actor.shape.rot.x = 0;
        } else if (reeledIn && (Math_Vec3f_DistXZ(&next, &player->actor.world.pos) < 90.0f)) {
            // up the bank at Link's feet (not onto a bar out in the lake: that's a shore to it, below)
            this->beached = true;
        } else {
            // can't go that way: shore. Turn for open water.
            this->runYaw = EnFishmod_OpenWaterYaw(this, play, this->runYaw + 0x4000);
            this->runTimer = 20;
        }
    }

    if (this->stateTimer > 0) {
        // running: hard, fast tail beats
        Math_SmoothStepToS(&this->actor.shape.rot.y, this->runYaw, 3, 0x1000, 0x100);
        this->swimPhaseStep = 0.55f + (this->stamina / this->staminaMax) * 0.3f;
        this->swimMag = 2600.0f;
        this->actor.shape.rot.z = 0;
    } else {
        // holding against the line: head shakes and rolls, weaker as it tires
        f32 fight = 0.3f + 0.7f * (this->stamina / this->staminaMax);

        Math_SmoothStepToS(&this->actor.shape.rot.y,
                           this->runYaw + (s16)(Math_SinS(this->timer * 0x1800) * 0xC00 * fight * fight), 3, 0x1400,
                           0x100);
        this->actor.shape.rot.z = Math_SinS(this->timer * 0x1C00) * 0xA00 * fight;
        this->swimPhaseStep = 0.35f + (this->stamina / this->staminaMax) * 0.3f;
        this->swimMag = 1800.0f;
    }

    // splashy fight at the surface
    if (((this->timer % 12) == 0) && !this->jumping) {
        Vec3f ripple = this->actor.world.pos;

        ripple.y = this->waterY;
        EffectSsGRipple_Spawn(play, &ripple, 40, 200, 0);
    }
}

static void Fish_Caught(EnFishmod* this, PlayState* play, FishAI* ai) {
    Player* player = GET_PLAYER(play);
    // Hanging by the mouth from Link's right hand: move the fish so its mouth (its snout's tip, measured on the last
    // draw, so it's right for every species and size) ends up at the hand.
    Vec3f* hand = &player->bodyPartsPos[PLAYER_BODYPART_R_HAND];
    Vec3f off;

    off.x = hand->x - this->mouthPos.x;
    off.y = hand->y - 1.0f - this->mouthPos.y;
    off.z = hand->z - this->mouthPos.z;
    // a big fish held by a small Link rests its tail on the ground rather than going into it
    off.y = CLAMP_MIN(off.y, player->actor.world.pos.y + 1.0f - this->boundsMin.y);
    if ((SQ(off.x) + SQ(off.y) + SQ(off.z)) > SQ(80.0f)) {
        // just landed: start with the body hanging under the hand
        this->actor.world.pos = *hand;
        this->actor.world.pos.y -= this->halfLength;
    } else {
        this->actor.world.pos.x += off.x * 0.6f;
        this->actor.world.pos.y += off.y * 0.6f;
        this->actor.world.pos.z += off.z * 0.6f;
    }
    // head up, swinging and twisting on the line
    this->actor.shape.rot.y = player->actor.shape.rot.y + 0x4000 + (s16)(Math_SinS(this->timer * 0x900) * 0x1800);
    this->actor.shape.rot.x = -0x4000 + (s16)(Math_SinS(this->timer * 0x700) * 0x500);
    this->actor.shape.rot.z = 0;
    this->swimPhaseStep = 0.6f;
    this->swimMag = 2500.0f;
}

static void Fish_Flee(EnFishmod* this, PlayState* play, FishAI* ai) {
    FishmodRod* rod = ai->rod;
    const FishmodBehavior* b = ai->b;
    Vec3f away;

    if (this->jumping) {
        // it threw the hook at the top of its leap: down it comes, and in with a splash, before it's off
        this->vel.y = CLAMP_MAX(this->vel.y, 0.0f) - 0.7f;
        this->actor.world.pos.y += this->vel.y;
        this->actor.shape.rot.x = -(s16)(this->vel.y * 1500.0f);
        if (this->actor.world.pos.y < this->waterY - 2.0f) {
            Vec3f splash = this->actor.world.pos;

            this->jumping = false;
            this->vel.y = 0.0f;
            FT_ADD(FT_AIR_FALLS);
            this->actor.world.pos.y = EnFishmod_ClampY(this, this->waterY - 4.0f);
            splash.y = this->waterY;
            EffectSsGSplash_Spawn(play, &splash, NULL, NULL, 0, 250);
            EffectSsGRipple_Spawn(play, &splash, 80, 400, 0);
            Actor_PlaySfx(&this->actor, NA_SE_EV_DIVE_INTO_WATER_L);
        }
        this->stateTimer = 50; // (its flight starts when it's back in the water)
        return;
    }
    // pick a way out once (away from the bobber, toward open water), and again only if the shore is
    // in the way
    if (this->stateTimer == 49) {
        this->runYaw = EnFishmod_OpenWaterYaw(
            this, play,
            this->fleeFromLink ? this->runYaw : Math_Vec3f_Yaw(&rod->bobberPos, &this->actor.world.pos));
        this->fleeFromLink = false;
    }
    away.x = this->actor.world.pos.x + Math_SinS(this->runYaw) * 60.0f;
    away.y = this->actor.world.pos.y - 5.0f;
    away.z = this->actor.world.pos.z + Math_CosS(this->runYaw) * 60.0f;
    if (!EnFishmod_SwimToward(this, play, &away, 2.0f + b->speed * 0.02f, 0x800)) {
        this->runYaw = EnFishmod_OpenWaterYaw(this, play, this->runYaw);
    }
    this->swimPhaseStep = 0.6f;
    this->swimMag = 1800.0f;
    this->jawRot = 0;
    this->actor.shape.rot.z = 0;
    if (this->stateTimer == 0) {
        EnFishmod_FishSetState(this, FISH_STATE_WANDER);
    }
}

static void Fish_Photo(EnFishmod* this, PlayState* play, FishAI* ai) {
    this->actor.world.pos = this->actor.home.pos;
    if (FISHMOD_STUDIO_ON) {
        // the animation studio moves it
        this->actor.shape.rot.y = gFishmodStudio.yaw;
        this->actor.shape.rot.x = gFishmodStudio.pitch;
        this->actor.shape.rot.z = gFishmodStudio.roll;
        this->swimMag = gFishmodStudio.swimMag;
        this->swimPhaseStep = gFishmodStudio.swimPhaseStep;
        this->jawRot = gFishmodStudio.jawRot;
        if (gFishmodStudio.startle != 0) {
            this->startle = gFishmodStudio.startle;
        }
        return;
    }
    this->actor.shape.rot.y = gFishmodPhoto.yaw;
    this->actor.shape.rot.x = gFishmodPhoto.pitch;
    // a gentle, nearly straight pose for portraits
    this->swimMag = 250.0f;
    this->swimPhaseStep = 0.08f;
}

void EnFishmod_FishAI(EnFishmod* this, PlayState* play) {
    FishAI ai;

    if (this->cooldown > 0) {
        this->cooldown--;
    }
    if (this->stateTimer > 0) {
        this->stateTimer--;
    }

    ai.rod = &gFishmodRodState;
    ai.b = &this->species->behavior;
    ai.bobberDist = Math_Vec3f_DistXZ(&this->actor.world.pos, &ai.rod->bobberPos);
    ai.below = ai.rod->bobberPos;
    // where the bait hangs: the float depth set on this cast
    ai.below.y = FISHMOD_ROD_BAIT_Y(ai.rod) - 2.0f;

    if (EnFishmod_Unstick(this, play)) {
        return;
    }

    switch (this->fishState) {
        case FISH_STATE_WANDER:
            Fish_Wander(this, play, &ai);
            break;
        case FISH_STATE_APPROACH:
            Fish_Approach(this, play, &ai);
            break;
        case FISH_STATE_INSPECT:
            Fish_Inspect(this, play, &ai);
            break;
        case FISH_STATE_NIBBLE:
            Fish_Nibble(this, play, &ai);
            break;
        case FISH_STATE_BITE:
            Fish_Bite(this, play, &ai);
            break;
        case FISH_STATE_HOOKED:
            Fish_Hooked(this, play, &ai);
            break;
        case FISH_STATE_CAUGHT:
            Fish_Caught(this, play, &ai);
            break;
        case FISH_STATE_FLEE:
            Fish_Flee(this, play, &ai);
            break;
        case FISH_STATE_PHOTO:
            Fish_Photo(this, play, &ai);
            break;
    }
}

static void EnFishmod_UpdateSwim(EnFishmod* this) {
    s32 i;

    // Only the full model shows the wave (the far card doesn't bend): a fish not drawn in full for a few frames only
    // keeps the bookkeeping going (its last heading, a startle running out), not the wave's angles.
    if (this->drawnFull == 0) {
        this->lastYaw = this->actor.shape.rot.y;
        if (this->startle != 0) {
            this->startle -= (this->startle > 0) ? 1 : -1;
        }
        this->startleBend = 0;
        return;
    }
    this->drawnFull--;

    // Small schooling fish swim in bursts: a few quick beats of the tail, then a glide (the big fish's steady wave
    // looks wrong on a minnow). Only while swimming, not resting.
    if ((this->species->schoolMax > 0) && (this->swimMag > 900.0f)) {
        s32 t = (u16)(this->timer + this->actor.params * 7) % 24; // (unsigned: the timer wraps to negative)

        if (t < 9) {
            this->swimPhase += this->swimPhaseStep * 2.2f;
            Math_ApproachF(&this->swimGain, 1.3f, 0.5f, 0.2f);
        } else {
            this->swimPhase += this->swimPhaseStep * 0.25f;
            Math_ApproachF(&this->swimGain, 0.35f, 0.3f, 0.1f);
        }
    } else {
        this->swimPhase += this->swimPhaseStep;
        Math_ApproachF(&this->swimGain, 1.0f, 0.3f, 0.1f);
    }
    if (this->swimPhase > 2.0f * M_PI) {
        this->swimPhase -= 2.0f * M_PI;
    }

    // Turning bends the whole body into the turn (each joint adds to the one before, so the tail sweeps wide),
    // and a startle throws it into a sharp C for a moment before it shoots off.
    {
        s16 turn = this->actor.shape.rot.y - this->lastYaw;
        s16 bendTarget = CLAMP(turn * 5, -0x1400, 0x1400);

        if (this->species->lookFlags & FISHMOD_LOOK_CURLS) {
            // (a catfish) all body: it curls hard into its turns, and lies curled on the bed when it rests (to its
            // own side, every time)
            bendTarget = CLAMP(turn * 9, -0x2400, 0x2400);
            if ((this->fishState == FISH_STATE_WANDER) && (this->restTimer > 0) &&
                (this->actor.world.pos.y - this->floorY < this->halfHeight + 8.0f)) {
                bendTarget += (this->look & 0x80) ? 0x1800 : -0x1800;
            }
        }
        this->lastYaw = this->actor.shape.rot.y;
        Math_SmoothStepToS(&this->turnBend, bendTarget, 3, 0x600, 0x40);
    }
    // traveling wave down the body, stronger toward the tail
    for (i = 0; i < 4; i++) {
        // the sine table instead of cosf: the same wave to well under a degree
        this->bodyYaw[i] = Math_CosS((s16)((this->swimPhase - (i * 1.1f)) * (0x8000 / M_PI))) * this->swimMag *
                               this->swimGain *
                               (0.6f + (i * 0.55f)) -
                           this->turnBend * (0.25f + i * 0.2f);
    }
    if (this->startle != 0) {
        s32 dir = (this->startle > 0) ? 1 : -1;
        s32 left = ABS(this->startle);

        for (i = 0; i < 4; i++) {
            this->bodyYaw[i] += dir * 0x900 * (left > 4 ? 1.0f : -0.6f) * (0.5f + i * 0.3f);
        }
        this->startleBend = dir * 0x900 * (left > 4 ? 1.0f : -0.6f);
        this->startle -= dir;
    } else {
        this->startleBend = 0;
    }
    this->finYaw = (Math_SinS(this->timer * 0x900) * 1800.0f) + 1800.0f;
}

#if FISHMOD_DEBUG
static void EnFishmod_UpdateImpl(Actor* thisx, PlayState* play);
static void EnFishmod_DrawImpl(Actor* thisx, PlayState* play);

void EnFishmod_Update(Actor* thisx, PlayState* play) {
    OSTime start = FISHMOD_CLOCK();

    EnFishmod_UpdateImpl(thisx, play);
    gFishmodCpuTime[(((EnFishmod*)thisx)->type == FISHMOD_TYPE_ROD) ? FISHMOD_CPU_ROD_UPDATE
                                                                    : FISHMOD_CPU_FISH_UPDATE] +=
        FISHMOD_SINCE(start);
}

void EnFishmod_Draw(Actor* thisx, PlayState* play) {
    OSTime start = FISHMOD_CLOCK();

    EnFishmod_DrawImpl(thisx, play);
    gFishmodCpuTime[(((EnFishmod*)thisx)->type == FISHMOD_TYPE_ROD) ? FISHMOD_CPU_ROD_DRAW : FISHMOD_CPU_FISH_DRAW] +=
        FISHMOD_SINCE(start);
}

#define EnFishmod_Update EnFishmod_UpdateImpl
#define EnFishmod_Draw EnFishmod_DrawImpl
#endif

#if FISHMOD_DEBUG
/**
 * The debug readouts (the nearest fish's state, how far bodies poke out of the water, the follow camera's fish): out
 * of the update's line, so the update's own code stays together in the instruction cache (fishmod/docs: the update
 * slowed by a third when unrelated code moved it onto other cache lines)
 */
__attribute__((noinline, cold)) static void EnFishmod_DebugReadout(EnFishmod* this, PlayState* play) {
    OSTime debugStart = FISHMOD_CLOCK();
    {
        // nearest fish to the camera focus, for testing
        static const char* sStateNames[] = { "wander", "approach", "inspect", "nibble", "bite",
                                             "hooked", "caught",   "flee",    "photo" };
        static u32 sFrame;
        static f32 sBestDist;
        static s32 sCount;
        Player* player = GET_PLAYER(play);
        f32 dist = EnFishmod_RodBobberInWater()
                       ? Math_Vec3f_DistXZ(&this->actor.world.pos, &gFishmodRodState.bobberPos)
                       : Math_Vec3f_DistXZ(&this->actor.world.pos, &player->actor.world.pos);
        static s32 sClipFrames;
        static f32 sClipMax;
        static s32 sClipState;
        static s32 sClipSize;

        // how far any fish's body pokes out of the water or into the floor
        if ((this->fishState != FISH_STATE_CAUGHT) && (this->fishState != FISH_STATE_PHOTO) && !this->jumping &&
            !(this->fishState == FISH_STATE_HOOKED && (this->waterY - this->floorY) < this->halfHeight * 2.0f)) {
            f32 surface;
            f32 floor;
            f32 out = 0.0f;

            if (EnFishmod_WaterAt(play, this->actor.world.pos.x, this->actor.world.pos.z, &surface, &floor)) {
                out = CLAMP_MIN(this->actor.world.pos.y + this->halfHeight - surface,
                                floor - (this->actor.world.pos.y - this->halfHeight));
            }
            if (out > 1.0f) {
                sClipFrames++;
                if (out > sClipMax) {
                    sClipMax = out;
                    sClipState = this->fishState;
                    sClipSize = (s32)this->lengthInches;
                }
            }
        }
        // biggest one-frame heading change while at the bobber (the old "flashing")
        {
            static s32 sTurnMax;
            s32 turn = ABS((s16)(this->actor.shape.rot.y - this->actor.world.rot.y));

            if (((this->fishState == FISH_STATE_INSPECT) || (this->fishState == FISH_STATE_NIBBLE) ||
                 (this->fishState == FISH_STATE_BITE)) &&
                (turn > sTurnMax)) {
                sTurnMax = turn;
            }
            this->actor.world.rot.y = this->actor.shape.rot.y;
            Fishmod_DebugPrintf(8, "fish clip %d max %d turn %X", sClipFrames, (s32)sClipMax, sTurnMax);
        }

        if (sFrame != play->gameplayFrames) {
            sFrame = play->gameplayFrames;
            sBestDist = 99999.0f;
            sCount = 0;
        }
        sCount++;
        // the school camera (FISHMOD_VIEW_SCHOOL) only follows school leaders
        if (gFishmodDebugFocusSchool &&
            !((this->leaderIndex == FISHMOD_NO_ROSTER) && (this->species->schoolMax > 0))) {
            dist = 99999.0f;
        }
        if (dist < sBestDist) {
            sBestDist = dist;
            gFishmodDebugFocus = this->actor.world.pos;
            gFishmodDebugFocusYaw = this->actor.shape.rot.y;
            Fishmod_DebugPrintf(5, "fish%d %s %s h%d f%d", sCount, this->species->name, sStateNames[this->fishState],
                                this->mood.hunger, this->mood.fear);
            Fishmod_DebugPrintf(6, " %d %d %d w%d f%d hh%d hl%d b%d", (s32)this->actor.world.pos.x, (s32)this->actor.world.pos.y, (s32)this->actor.world.pos.z, (s32)this->waterY, (s32)this->floorY, (s32)this->halfHeight, (s32)this->halfLength, this->blocked);
        }
    }
    gFishmodProf[FISHMOD_PROF_U_DEBUG] += FISHMOD_SINCE(debugStart);
    gFishmodProfCount[FISHMOD_PROF_U_DEBUG]++;
}
#endif

/** A frame without the AI: keep going the way it was headed. */
static void EnFishmod_Glide(EnFishmod* this) {
    this->actor.world.pos.x += Math_SinS(this->actor.shape.rot.y) * this->speed;
    this->actor.world.pos.z += Math_CosS(this->actor.shape.rot.y) * this->speed;
    if (this->stateTimer > 0) {
        this->stateTimer--;
    }
    // its rest runs on whether it thinks this frame or not (else a far fish rests many times as long, and is still
    // resting, frozen, when the camera comes close)
    if (this->restTimer > 1) {
        this->restTimer--;
    }
    if (this->cooldown > 0) {
        this->cooldown--;
    }
    EnFishmod_UpdateSwim(this);
}

void EnFishmod_Update(Actor* thisx, PlayState* play) {
    EnFishmod* this = (EnFishmod*)thisx;

    this->timer++;
    if (this->type == FISHMOD_TYPE_MANAGER) {
        EnFishmod_ManagerUpdate(this, play);
        return;
    }

#if FISHMOD_DEBUG
    if ((gFishmodBench & FISHMOD_BENCH_NOFISHAI) && (this->type == FISHMOD_TYPE_FISH)) {
        return; // the hardware bench, timing the rest without the fish's thinking and swimming
    }
#endif
    if (this->type == FISHMOD_TYPE_ROD) {
        // (cleared before, not after: the fish update after the rod, and see a splash until its next update)
        gFishmodRodState.splashed = false;
        EnFishmod_RodUpdate(this, play);
        return;
    }
    if (this->type == FISHMOD_TYPE_COMB) {
        EnFishmod_CombUpdate(this, play);
        return;
    }

    // Away from attention (the camera or the bobber, whichever is nearer) a fish does
    // less: past 500 units it thinks every 2nd frame, past 800 every 4th, past 1200 every 8th (gliding on in
    // between), and past 1600 it goes dormant: it holds still (and is out of drawing range) until attention comes.
    f32 attnDist = 0.0f; // (once a frame: it was worked out twice)
    s32 followFrames;

    // A school member that only kept its place behind its leader last time, too far off to be drawn as more than its
    // far shape: it does that every 2nd frame past 800 units from attention, every 4th past 1200 (a few units' move,
    // under a pixel or two at that distance), and nothing in between. Each has its own frames (by its number), and
    // anything else happening to it (a fright, a startle, its full model drawn) has it back on every frame at once.
    if ((this->followSkip != 0) && (((this->timer + this->actor.params) & this->followSkip) != 0) &&
        (this->fishState == FISH_STATE_WANDER) && (this->drawnFull == 0) && (this->startle == 0) &&
        !FISHMOD_PHOTO_ON) {
        return;
    }
    followFrames = this->followSkip + 1; // (the frames since it last kept its place)
    this->followSkip = 0;                // (and every frame from here, unless it only keeps its place again)
    if ((this->fishState == FISH_STATE_WANDER) && !FISHMOD_PHOTO_ON) {
        FISHMOD_PROF(FISHMOD_PROF_U_ATTN, attnDist = EnFishmod_AttentionDist(this, play));
        if (attnDist > 1600.0f) {
            return;
        }
        this->thinkMask = (attnDist > 1200.0f) ? 7 : (attnDist > 800.0f) ? 3 : (attnDist > 500.0f) ? 1 : 0;
    } else {
        this->thinkMask = 0;
    }
    // a school member away from attention: into its place behind the leader, nothing more
    if ((this->fishState == FISH_STATE_WANDER) && !FISHMOD_PHOTO_ON && (attnDist > FISHMOD_FOLLOW_FAR_DIST)) {
        s32 followed;

        FISHMOD_PROF(FISHMOD_PROF_U_FOLLOW, followed = EnFishmod_FollowFar(this, play, followFrames));
        if (followed) {
            this->followSkip = (attnDist > 1200.0f) ? 3 : (attnDist > 800.0f) ? 1 : 0;
            if (this->drawnFull == 0) {
                // (EnFishmod_UpdateSwim's first case, here: most of these fish aren't drawn in full, and the swim
                // function's code is a cache line or two more each)
                this->lastYaw = this->actor.shape.rot.y;
                if (this->startle != 0) {
                    this->startle -= (this->startle > 0) ? 1 : -1;
                }
                this->startleBend = 0;
            } else {
                FISHMOD_PROF(FISHMOD_PROF_U_GLIDE, EnFishmod_UpdateSwim(this));
            }
            return;
        }
    }
    // away from attention, a wandering fish thinks every other frame and glides on in between
    if ((this->fishState == FISH_STATE_WANDER) && (this->timer & FISHMOD_THINK_MASK(this)) && !FISHMOD_PHOTO_ON &&
        (attnDist > 500.0f)) {
        FISHMOD_PROF(FISHMOD_PROF_U_GLIDE, EnFishmod_Glide(this));
        return;
    }
    if ((this->type == FISHMOD_TYPE_FISH) && !EnFishmod_ThinkAllowed(this, play)) {
        FISHMOD_PROF(FISHMOD_PROF_U_GLIDE, EnFishmod_Glide(this));
        return;
    }
    FISHMOD_PROF(FISHMOD_PROF_U_AI, EnFishmod_FishAI(this, play));
    FISHMOD_PROF(FISHMOD_PROF_U_SWIM, EnFishmod_UpdateSwim(this));

#if FISHMOD_DEBUG
    // (not in the benches: they time the game as it ships, and this cost 2.4 ms a frame there)
    if (!gFishmodTimingAsShipped) {
        EnFishmod_DebugReadout(this, play);
    }
#endif
}

s32 EnFishmod_OverrideLimbDraw(PlayState* play, s32 limbIndex, Gfx** dList, Vec3f* pos, Vec3s* rot, void* thisx) {
    EnFishmod* this = (EnFishmod*)thisx;
    s32 li = limbIndex - 1;
    u8* partMap = EnFishmod_PartMap(this->species);
    u8 part;
    Vec3f* scale;
    Vec3f parentScale;

    if (li >= this->limbCount) {
        return false;
    }

    if ((this->species->base == FISHMOD_BASE_SMALL) && (*dList != NULL)) {
        s32 k;

        for (k = 0; k < 3; k++) {
            if (*dList == sSmallDLSources[k]) {
                *dList = sSmallDLs[k];
                break;
            }
        }
    }

    // swimming
    if (this->species->base == FISHMOD_BASE_SMALL) {
        if (limbIndex == 4) {
            rot->y += this->bodyYaw[1];
        } else if (limbIndex == 6) {
            rot->y += this->bodyYaw[3];
        }
    } else if (this->species->base == FISHMOD_BASE_LOACH) {
        if ((limbIndex >= 3) && (limbIndex <= 5)) {
            rot->y += this->bodyYaw[limbIndex - 2];
        } else if ((limbIndex == 9) || (limbIndex == 10)) {
            rot->y += (limbIndex == 9) ? this->finYaw : -this->finYaw;
        }
    } else {
        if ((limbIndex == 2) || (limbIndex == 3)) {
            rot->y += this->bodyYaw[limbIndex - 1];
        } else if (limbIndex == 4) {
            rot->y += this->bodyYaw[3];
        } else if (limbIndex == FISHMOD_BASS_JAW_LIMB + 1) {
            // shut at rest (the model's own pose gapes); jawRot opens it from there
            rot->z += FISHMOD_BASS_JAW_SHUT - this->jawRot;
        } else if (limbIndex == 0xE) {
            rot->y -= this->finYaw;
        } else if (limbIndex == 0xF) {
            rot->y += this->finYaw;
        }
    }

    // color
    part = partMap[li];
    if ((part != FISHMOD_PART_NONE) && (part != this->lastTintPart)) {
        const u8* tint = this->species->partTint[part];

        this->lastTintPart = part;

        OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
        {
            u8 own[3];

            EnFishmod_LookColor(this, tint, own);
            gDPSetPrimColor(POLY_OPA_DISP++, 0, 0x80, own[0], own[1], own[2], 255);
        }
        CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
    }


    // Per-part scale. Scaling a limb would also scale its children, so each limb undoes its parent's scale,
    // moves its joint by the parent's scale so it stays attached, then applies its own scale.
    scale = &this->limbScale[li];
    if (this->limbParent[li] != 0xFF) {
        parentScale = this->limbScale[this->limbParent[li]];
    } else {
        parentScale.x = parentScale.y = parentScale.z = 1.0f;
    }

    switch (this->limbMode[li]) {
        case LIMB_MODE_OWN_SCALE:
            Matrix_TranslateRotateZYX(pos, rot);
            Matrix_Scale(scale->x, scale->y, scale->z, MTXMODE_APPLY);
            pos->x = pos->y = pos->z = 0.0f;
            rot->x = rot->y = rot->z = 0;
            return false;
        case LIMB_MODE_UNDO_PARENT:
            Matrix_Scale(1.0f / parentScale.x, 1.0f / parentScale.y, 1.0f / parentScale.z, MTXMODE_APPLY);
            pos->x *= parentScale.x;
            pos->y *= parentScale.y;
            pos->z *= parentScale.z;
            return false;
        case LIMB_MODE_PLAIN:
            return false;
        default:
            break;
    }
    if (this->limbMode[li] != LIMB_MODE_PLAIN) {
        Matrix_Scale(1.0f / parentScale.x, 1.0f / parentScale.y, 1.0f / parentScale.z, MTXMODE_APPLY);
        pos->x *= parentScale.x;
        pos->y *= parentScale.y;
        pos->z *= parentScale.z;
        Matrix_TranslateRotateZYX(pos, rot);
        Matrix_Scale(scale->x, scale->y, scale->z, MTXMODE_APPLY);
        pos->x = pos->y = pos->z = 0.0f;
        rot->x = rot->y = rot->z = 0;
    }

    return false;
}

// Whiskers in fish space, as fractions of the fish's length: { forward, up, side } for root, middle, tip.
// Mirrored on the side axis for the other whisker of each pair.
static Vec3f sWhiskerPoints[][3] = {
    { { 0.00f, -0.01f, 0.03f }, { 0.04f, -0.05f, 0.12f }, { -0.02f, -0.13f, 0.20f } }, // long upper pair
    { { 0.00f, -0.03f, 0.015f }, { 0.02f, -0.08f, 0.04f }, { -0.01f, -0.14f, 0.06f } }, // short chin pair
};

static Vec3f sWhiskerWorld[4][3];

/**
 * Places the whiskers at the snout using the fish's facing, so they hang forward and down like barbels.
 */
static void EnFishmod_UpdateWhiskers(EnFishmod* this) {
    f32 dx = this->boundsMax.x - this->boundsMin.x;
    f32 dz = this->boundsMax.z - this->boundsMin.z;
    f32 length = sqrtf(SQ(dx) + SQ(dz)) * 1.9f;
    f32 fwdX = Math_SinS(this->actor.shape.rot.y);
    f32 fwdZ = Math_CosS(this->actor.shape.rot.y);
    s32 i;
    s32 k;
    s32 side;

    for (i = 0; i < 2; i++) {
        for (k = 0; k < 3; k++) {
            Vec3f* p = &sWhiskerPoints[i][k];
            f32 sway = Math_SinS(this->timer * 0x500 + k * 0x2400) * 0.01f * k;

            for (side = 0; side < 2; side++) {
                f32 sideAmt = (side == 0) ? p->z : -p->z;
                Vec3f* out = &sWhiskerWorld[i * 2 + side][k];

                // snout: the head limb origin pushed forward a little
                out->x = this->headPos.x + (fwdX * (p->x + 0.03f) + fwdZ * (sideAmt + sway)) * length;
                out->y = this->headPos.y + p->y * length;
                out->z = this->headPos.z + (fwdZ * (p->x + 0.03f) - fwdX * (sideAmt + sway)) * length;
            }
        }
    }
}

void EnFishmod_PostLimbDraw(PlayState* play, s32 limbIndex, Gfx** dList, Vec3s* rot, void* thisx) {
    EnFishmod* this = (EnFishmod*)thisx;
    static Vec3f sZero = { 0.0f, 0.0f, 0.0f };
    s32 i;
    s32 k;
    Vec3f limbPos;

    Matrix_MultVec3f(&sZero, &limbPos);
    if (limbIndex == 1) {
        this->boundsMin = this->boundsMax = limbPos;
    } else {
        this->boundsMin.x = CLAMP_MAX(this->boundsMin.x, limbPos.x);
        this->boundsMin.y = CLAMP_MAX(this->boundsMin.y, limbPos.y);
        this->boundsMin.z = CLAMP_MAX(this->boundsMin.z, limbPos.z);
        this->boundsMax.x = CLAMP_MIN(this->boundsMax.x, limbPos.x);
        this->boundsMax.y = CLAMP_MIN(this->boundsMax.y, limbPos.y);
        this->boundsMax.z = CLAMP_MIN(this->boundsMax.z, limbPos.z);
    }

    if (limbIndex != 1) {
        return;
    }

    this->headPos = limbPos;
    this->mouthPos = limbPos; // (the limb-drawn fish: its head's the nearest there is)

}

#if FISHMOD_DEBUG
// the limb callbacks with profile timers around them (debug builds only)
static s32 EnFishmod_OverrideLimbDrawProf(PlayState* play, s32 limbIndex, Gfx** dList, Vec3f* pos, Vec3s* rot,
                                          void* thisx) {
    s32 ret;

    FISHMOD_PROF(FISHMOD_PROF_D_LIMB_CB, ret = EnFishmod_OverrideLimbDraw(play, limbIndex, dList, pos, rot, thisx));
    return ret;
}

static void EnFishmod_PostLimbDrawProf(PlayState* play, s32 limbIndex, Gfx** dList, Vec3s* rot, void* thisx) {
    FISHMOD_PROF(FISHMOD_PROF_D_LIMB_CB, EnFishmod_PostLimbDraw(play, limbIndex, dList, rot, thisx));
}
#define FISHMOD_LIMB_OVERRIDE EnFishmod_OverrideLimbDrawProf
#define FISHMOD_LIMB_POST EnFishmod_PostLimbDrawProf
#else
#define FISHMOD_LIMB_OVERRIDE EnFishmod_OverrideLimbDraw
#define FISHMOD_LIMB_POST EnFishmod_PostLimbDraw
#endif

static void EnFishmod_DrawWhiskers(EnFishmod* this, PlayState* play) {
    s32 i;
    s32 k;
    const u8* tint = this->species->partTint[FISHMOD_PART_HEAD];

    OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);

    POLY_OPA_DISP = Gfx_SetupDL(POLY_OPA_DISP, SETUPDL_25);
    gDPSetCombineMode(POLY_OPA_DISP++, G_CC_PRIMITIVE, G_CC_PRIMITIVE);
    gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, tint[0] / 2, tint[1] / 2, tint[2] / 2, 255);

    for (i = 0; i < ARRAY_COUNT(sWhiskerWorld); i++) {
        for (k = 0; k < 2; k++) {
            Vec3f* a = &sWhiskerWorld[i][k];
            Vec3f* b = &sWhiskerWorld[i][k + 1];
            f32 dx = b->x - a->x;
            f32 dy = b->y - a->y;
            f32 dz = b->z - a->z;
            f32 distXZ = sqrtf(SQ(dx) + SQ(dz));
            f32 dist = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));

            Matrix_Translate(a->x, a->y, a->z, MTXMODE_NEW);
            Matrix_RotateY(Math_FAtan2F(dx, dz), MTXMODE_APPLY);
            Matrix_RotateX(-Math_FAtan2F(dy, distXZ), MTXMODE_APPLY);
            Matrix_Scale(0.005f * this->actor.scale.z * 300.0f * (1.0f - k * 0.45f), 1.0f, dist * 0.001f,
                         MTXMODE_APPLY);
            MATRIX_FINALIZE_AND_LOAD(POLY_OPA_DISP++, play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
            gSPDisplayList(POLY_OPA_DISP++, gFishingLineModelDL);
        }
    }

    CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
}

/**
 * Photo mode backdrop: a vertical gradient over the whole screen, drawn before the fish.
 * Rooms and the skybox are not drawn in photo mode, so nothing else is in the frame.
 */
void EnFishmod_DrawPhotoBackdrop(PlayState* play) {
    s32 band;

    OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);

    gDPPipeSync(POLY_OPA_DISP++);
    gDPSetCycleType(POLY_OPA_DISP++, G_CYC_FILL);
    gDPSetRenderMode(POLY_OPA_DISP++, G_RM_NOOP, G_RM_NOOP2);

    for (band = 0; band < 24; band++) {
        // pale water blue at the top to a deeper blue-green at the bottom
        s32 r = 200 - band * 4;
        s32 g = 225 - band * 3;
        s32 b = 230 - band * 2;
        u16 color = GPACK_RGBA5551(r, g, b, 1);

        gDPSetFillColor(POLY_OPA_DISP++, (color << 16) | color);
        gDPFillRectangle(POLY_OPA_DISP++, 0, band * 10, SCREEN_WIDTH - 1, band * 10 + 9);
    }

    gDPPipeSync(POLY_OPA_DISP++);
    gDPSetCycleType(POLY_OPA_DISP++, G_CYC_1CYCLE);

    // capture marker: tells the capture script which photo is on screen
    gDPSetCycleType(OVERLAY_DISP++, G_CYC_FILL);
    gDPSetRenderMode(OVERLAY_DISP++, G_RM_NOOP, G_RM_NOOP2);
    {
        // marker n -> red = 16 * n, so the capture script can read it back
        u16 markerColor = GPACK_RGBA5551(gFishmodPhoto.marker * 16, 0, 255, 1);

        gDPSetFillColor(OVERLAY_DISP++, (markerColor << 16) | markerColor);
    }
    gDPFillRectangle(OVERLAY_DISP++, 4, 4, 11, 11);
    gDPPipeSync(OVERLAY_DISP++);
    gDPSetCycleType(OVERLAY_DISP++, G_CYC_1CYCLE);

    CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
}


/**
 * The far shape's material for a species: its side texture (the scale pattern the model tiles along
 * the body) with its palette, coloured by the vertex colours. The manager sets it once per species.
 */
/**
 * How fogged a point is (0-255), as the RSP fogs a vertex: from its depth (z / w after the view and projection,
 * -1 at the near plane, 1 at the far) by the factors Gfx_SetFog gives the scene's fog (Play_SetFog: from fogNear to
 * the haze's far). For a flat fish (EnFishmod_RigDraw), whose fog is one amount for all of it.
 */
/**
 * The light a flat fish is coloured by (in place of lighting each vertex): the scene's ambient light and a share of its
 * two directional lights, the average a lit fish's sides catch (fitted on the lit fish: FISHMOD_FLAT_DIR_SHARE). So a
 * fish that goes flat keeps its brightness, and at night it is as dark as a lit one would be.
 */
#define FISHMOD_FLAT_DIR_SHARE 0.22f
void EnFishmod_FlatLight(PlayState* play, u8* out) {
    // (once a frame: the same for every fish)
    static u32 sFrame = 0xFFFFFFFF;
    static u8 sLight[3];

    if (sFrame != play->gameplayFrames) {
        s32 c;

        sFrame = play->gameplayFrames;
        for (c = 0; c < 3; c++) {
            f32 v = play->lightCtx.ambientColor[c] + FISHMOD_FLAT_DIR_SHARE * (play->envCtx.dirLight1.params.dir.color[c] +
                                                                           play->envCtx.dirLight2.params.dir.color[c]);

            sLight[c] = (v >= 255.0f) ? 255 : (u8)v;
        }
    }
    out[0] = sLight[0];
    out[1] = sLight[1];
    out[2] = sLight[2];
}

s32 EnFishmod_FogAmount(PlayState* play, Vec3f* pos, u8* rgb) {
    MtxF* m = &play->viewProjectionMtxF;
    s32 near = play->lightCtx.fogNear;
    s32 far = 1000 - (s32)((1000 - FISHMOD_HAZE_FOG_FAR) * gFishmodHaze);
    f32 z = m->zx * pos->x + m->zy * pos->y + m->zz * pos->z + m->zw;
    f32 w = m->wx * pos->x + m->wy * pos->y + m->wz * pos->z + m->ww;
    f32 fm;
    f32 fo;
    f32 fog;
    s16 wfm;
    s16 wfo;

    // under the lake's surface, seen from above it: the water's fog (fishmod.c Fishmod_WaterFogFactor), as the bed's
    if (Fishmod_WaterFogFactor(FISHMOD_LAKE_SURFACE - pos->y, &wfm, &wfo)) {
        rgb[0] = gFishmodWaterFog.water[0];
        rgb[1] = gFishmodWaterFog.water[1];
        rgb[2] = gFishmodWaterFog.water[2];
        if (w < 1.0f) {
            return 0;
        }
        fog = (z / w) * wfm + wfo;
        return (fog <= 0.0f) ? 0 : (fog >= 255.0f) ? 255 : (s32)fog;
    }
    rgb[0] = play->lightCtx.fogColor[0];
    rgb[1] = play->lightCtx.fogColor[1];
    rgb[2] = play->lightCtx.fogColor[2];
    if (far == near) {
        far++;
    }
    if (near >= 1000) {
        return 0;
    }
    if (near < 0) {
        return 255;
    }
    if (near > 996) {
        fm = 0x7FFF;
        fo = -0x7F00;
    } else {
        fm = 128000.0f / (far - near);
        fo = (500 - near) * 256.0f / (far - near);
    }
    if (w < 1.0f) {
        return 0; // (at or behind the eye: unfogged, as the nearest)
    }
    fog = (z / w) * fm + fo;
    return (fog <= 0.0f) ? 0 : (fog >= 255.0f) ? 255 : (s32)fog;
}

void EnFishmod_BillboardMaterial(EnFishmod* this, PlayState* play) {
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    s32 speciesIndex = this->species - gFishmodSpecies;
    u8* tex = sSpeciesTexturesCI[speciesIndex][FISHMOD_TEX_ROLE_SIDE];

    OPEN_DISPS(gfxCtx, "../z_en_fishmod.c", __LINE__);
    Gfx_SetupDL_25Opa(gfxCtx);
    gDPPipeSync(POLY_OPA_DISP++);
    if (FISHMOD_FLAT_TEST == FISHMOD_FLAT_TEST_ALL_LIT) {
        gSPClearGeometryMode(POLY_OPA_DISP++, G_LIGHTING | G_CULL_BOTH | G_TEXTURE_GEN); // (as before: a comparison)
    } else {
        // flat, as the rig past its lit distance: one cycle, the fog in the combiner (each shape's own environment
        // colour and corner colours: EnFishmod_DrawBillboard), not in the blender
        gSPClearGeometryMode(POLY_OPA_DISP++, G_LIGHTING | G_CULL_BOTH | G_TEXTURE_GEN | G_FOG);
        gDPSetCycleType(POLY_OPA_DISP++, G_CYC_1CYCLE);
        gDPSetRenderMode(POLY_OPA_DISP++, G_RM_RA_ZB_OPA_SURF, G_RM_RA_ZB_OPA_SURF2);
    }
    if ((tex != NULL) && (sSpeciesPalettes[speciesIndex] != NULL)) {
        s32 big = FISHMOD_BASE_TEX_SIZE(gFishmodSpecies[speciesIndex].base) == 32;

        gDPLoadTLUT_pal256(POLY_OPA_DISP++, sSpeciesPalettes[speciesIndex]);
        gDPSetTextureLUT(POLY_OPA_DISP++, G_TT_RGBA16);
        if (big) {
            gDPLoadTextureBlock(POLY_OPA_DISP++, tex, G_IM_FMT_CI, G_IM_SIZ_8b, 32, 32, 0, G_TX_WRAP | G_TX_NOMIRROR,
                                G_TX_WRAP | G_TX_NOMIRROR, 5, 5, G_TX_NOLOD, G_TX_NOLOD);
        } else {
            gDPLoadTextureBlock(POLY_OPA_DISP++, tex, G_IM_FMT_CI, G_IM_SIZ_8b, 16, 16, 0, G_TX_WRAP | G_TX_NOMIRROR,
                                G_TX_WRAP | G_TX_NOMIRROR, 4, 4, G_TX_NOLOD, G_TX_NOLOD);
        }
        gSPTexture(POLY_OPA_DISP++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
        if (FISHMOD_FLAT_TEST == FISHMOD_FLAT_TEST_ALL_LIT) {
            gDPSetCombineMode(POLY_OPA_DISP++, G_CC_MODULATEIDECALA, G_CC_MODULATEIDECALA);
        } else {
            gDPSetCombineLERP(POLY_OPA_DISP++, TEXEL0, 0, SHADE, ENVIRONMENT, 0, 0, 0, 1, TEXEL0, 0, SHADE,
                              ENVIRONMENT, 0, 0, 0, 1);
        }
    } else {
        gSPTexture(POLY_OPA_DISP++, 0, 0, 0, G_TX_RENDERTILE, G_OFF);
        if (FISHMOD_FLAT_TEST == FISHMOD_FLAT_TEST_ALL_LIT) {
            gDPSetCombineMode(POLY_OPA_DISP++, G_CC_SHADE, G_CC_SHADE);
        } else {
            gDPSetCombineLERP(POLY_OPA_DISP++, 1, 0, SHADE, ENVIRONMENT, 0, 0, 0, 1, 1, 0, SHADE, ENVIRONMENT, 0, 0, 0,
                              1);
        }
    }
    CLOSE_DISPS(gfxCtx, "../z_en_fishmod.c", __LINE__);
}

/**
 * A distant fish: a flat hexagon (nose, back, tail, belly) turned about its long axis to face the camera, with its
 * scale pattern tiled along it and coloured like the model (head, back and belly colours), set by
 * EnFishmod_BillboardMaterial.
 */
void EnFishmod_DrawBillboard(EnFishmod* this, PlayState* play) {
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    Vtx* vtx = GRAPH_ALLOC(gfxCtx, 6 * sizeof(Vtx));
    f32 fx = Math_SinS(this->actor.shape.rot.y);
    f32 fz = Math_CosS(this->actor.shape.rot.y);
    f32 vx = this->actor.world.pos.x - play->view.eye.x;
    f32 vy = this->actor.world.pos.y - play->view.eye.y;
    f32 vz = this->actor.world.pos.z - play->view.eye.z;
    // Facing the camera, its length foreshortened by the angle it's seen at (nose-on it's a short oval, never a line
    // seen edge-on, which made fish vanish from straight ahead or behind): along = F with the line of sight taken out
    f32 vl = sqrtf(SQ(vx) + SQ(vy) + SQ(vz));
    f32 ax;
    f32 ay;
    f32 az;
    f32 al;
    f32 fore;
    f32 ux;
    f32 uy;
    f32 uz;
    f32 ul;
    f32 hl = this->halfLength;
    f32 hh = this->halfHeight * 1.3f;

#define BILLBOARD_ALONG_Y (ay * fore)
    static const f32 sShape[6][2] = {
        { 1.0f, 0.0f }, { 0.3f, 1.0f }, { -0.5f, 0.7f }, { -1.0f, 0.0f }, { -0.5f, -0.7f }, { 0.3f, -1.0f },
    };
    // nose, back (front), back (rear), tail, belly (rear), belly (front)
    static const u8 sPart[6] = { FISHMOD_PART_HEAD,      FISHMOD_PART_BODY_FRONT, FISHMOD_PART_BODY_REAR,
                                 FISHMOD_PART_TAIL,      FISHMOD_PART_FIN_BELLY,  FISHMOD_PART_BODY_FRONT };
    // the pattern tiled about twice along the body and once across, like on the model
    s32 texSize = FISHMOD_BASE_TEX_SIZE(this->species->base);
    const u8* tint = this->species->tint;
    s32 i;
    // (all lit, a comparison: the blender fogs it, as before)
    s32 fog = (FISHMOD_FLAT_TEST == FISHMOD_FLAT_TEST_ALL_LIT) ? 0 : EnFishmod_FogAmount(play, &this->actor.world.pos, this->fogRgb);
    s32 keep = 255 - fog;
    u8 light[3] = { 255, 255, 255 }; // (all lit, a comparison: unlit, as before)
    s32 scale[3];

    if (FISHMOD_FLAT_TEST != FISHMOD_FLAT_TEST_ALL_LIT) {
        EnFishmod_FlatLight(play, light); // (as the flat rig: the same brightness where one becomes the other)
    }
    for (i = 0; i < 3; i++) {
        scale[i] = light[i] * keep; // (65025ths, taken as 65536ths: a shift, not a division)
    }
    if (vl < 0.001f) {
        vl = 0.001f;
    }
    {
        f32 inv = 1.0f / vl; // (one division, not three)

        vx *= inv;
        vy *= inv;
        vz *= inv;
    }
    {
        f32 d = fx * vx + fz * vz; // F . V (F is level)

        ax = fx - d * vx;
        ay = -d * vy;
        az = fz - d * vz;
    }
    al = sqrtf(SQ(ax) + SQ(ay) + SQ(az)); // the sine of the angle between the fish and the line of sight
    if (al < 0.05f) {
        // dead ahead or behind: any direction across the view will do (the oval is round enough)
        ax = vz;
        ay = 0.0f;
        az = -vx;
        al = sqrtf(SQ(ax) + SQ(az)) + 0.0001f;
    }
    {
        f32 inv = 1.0f / al;

        ax *= inv;
        ay *= inv;
        az *= inv;
    }
    fore = CLAMP(al, hh / CLAMP_MIN(hl, 1.0f), 1.0f);
    // across: at right angles to the length and the line of sight
    ux = ay * vz - az * vy;
    uy = az * vx - ax * vz;
    uz = ax * vy - ay * vx;
    ul = sqrtf(SQ(ux) + SQ(uy) + SQ(uz));
    // the drawing below uses (fx, 0, fz) as the length: the foreshortened direction instead
    fx = ax * fore;
    fz = az * fore;
    if (ul < 0.001f) {
        ux = 0.0f;
        uy = 1.0f;
        uz = 0.0f;
    } else {
        f32 inv = 1.0f / ul;

        ux *= inv;
        uy *= inv;
        uz *= inv;
    }
    {
        // its corner colours: its looks on its species' part tints, lighter on the belly, darker to the tail; they
        // depend on nothing that moves, so made once (18 divisions and 6 colour mixes a fish a frame before)
        s32 key = ((this->species - gFishmodSpecies) << 8) | this->look | 0x10000;

        if (this->bbKey != key) {
            this->bbKey = key;
            for (i = 0; i < 6; i++) {
                u8 c[3];
                u8 shade = (i >= 4) ? 235 : (i == 3) ? 170 : 205;

                EnFishmod_LookColor(this, this->species->partTint[sPart[i]], c);
                this->bbColor[i][0] = c[0] * shade / 255;
                this->bbColor[i][1] = c[1] * shade / 255;
                this->bbColor[i][2] = c[2] * shade / 255;
            }
        }
    }
    // (in world coordinates: every far fish is drawn under the same identity matrix, loaded once by the caller,
    // instead of a matrix of its own a fish)
    for (i = 0; i < 6; i++) {
        f32 along = sShape[i][0] * hl;
        f32 across = sShape[i][1] * hh;

        vtx[i].v.ob[0] = (s16)(this->actor.world.pos.x + fx * along + ux * across);
        vtx[i].v.ob[1] = (s16)(this->actor.world.pos.y + BILLBOARD_ALONG_Y * along + uy * across);
        vtx[i].v.ob[2] = (s16)(this->actor.world.pos.z + fz * along + uz * across);
        vtx[i].v.flag = 0;
        vtx[i].v.tc[0] = (s16)((1.0f - sShape[i][0]) * texSize * 32.0f);
        vtx[i].v.tc[1] = (s16)((1.0f - sShape[i][1]) * 0.5f * texSize * 32.0f);
        vtx[i].v.cn[0] = (this->bbColor[i][0] * scale[0]) >> 16;
        vtx[i].v.cn[1] = (this->bbColor[i][1] * scale[1]) >> 16;
        vtx[i].v.cn[2] = (this->bbColor[i][2] * scale[2]) >> 16;
        vtx[i].v.cn[3] = 255;
    }

    OPEN_DISPS(gfxCtx, "../z_en_fishmod.c", __LINE__);
    gDPSetEnvColor(POLY_OPA_DISP++, (this->fogRgb[0] * fog) >> 8, (this->fogRgb[1] * fog) >> 8,
                   (this->fogRgb[2] * fog) >> 8, 255);
    gSPVertex(POLY_OPA_DISP++, vtx, 6, 0);
    gSP2Triangles(POLY_OPA_DISP++, 0, 1, 2, 0, 0, 2, 3, 0);
    gSP2Triangles(POLY_OPA_DISP++, 0, 3, 4, 0, 0, 4, 5, 0);
    CLOSE_DISPS(gfxCtx, "../z_en_fishmod.c", __LINE__);
}
#undef BILLBOARD_ALONG_Y

/** A species' textures and palette behind their segments (the manager does this once per species). */
void EnFishmod_SetSpeciesTextures(EnFishmod* this, PlayState* play) {
    s32 speciesIndex = this->species - gFishmodSpecies;
    s32 role;
    IF_F3DEX3_DONT_SKIP_TEX_INIT();

    OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
    IF_F3DEX3_DONT_SKIP_TEX_HERE(POLY_OPA_DISP++, speciesIndex);
    if (sSpeciesPalettes[speciesIndex] != NULL) {
        gDPLoadTLUT_pal256(POLY_OPA_DISP++, sSpeciesPalettes[speciesIndex]);
    }
    for (role = 0; role < FISHMOD_TEX_ROLE_MAX; role++) {
        void* tex = sSpeciesTexturesCI[speciesIndex][role];

        if (tex != NULL) {
            gSPSegment(POLY_OPA_DISP++, 0x08 + role, tex);
        }
    }
    CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
}

/**
 * Whiskers fixed to the head (no sway): the same shapes and sizes as before, placed from the head's position and
 * the fish's facing, pitch and head swing. One matrix and one vertex load per fish.
 */
void EnFishmod_DrawWhiskersRigid(EnFishmod* this, PlayState* play) {
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    const u8* tint = this->species->partTint[FISHMOD_PART_HEAD];
    Vtx* vtx = GRAPH_ALLOC(gfxCtx, 32 * sizeof(Vtx));
    f32 dx = this->boundsMax.x - this->boundsMin.x;
    f32 dz = this->boundsMax.z - this->boundsMin.z;
    f32 length = sqrtf(SQ(dx) + SQ(dz)) * 1.9f;
    Vec3f pts[4][3];
    f32 rot[3][3];
    s16 yaw = this->actor.shape.rot.y + this->bodyYaw[0] / 2;
    f32 sy = Math_SinS(yaw);
    f32 cy = Math_CosS(yaw);
    f32 sx = Math_SinS(this->actor.shape.rot.x);
    f32 cx = Math_CosS(this->actor.shape.rot.x);
    s32 i;
    s32 k;
    s32 side;
    s32 v = 0;

    // fish frame: Ry(yaw + head swing) * Rx(pitch); fish swim upright, so roll is left out
    rot[0][0] = cy;
    rot[0][1] = sy * sx;
    rot[0][2] = sy * cx;
    rot[1][0] = 0.0f;
    rot[1][1] = cx;
    rot[1][2] = -sx;
    rot[2][0] = -sy;
    rot[2][1] = cy * sx;
    rot[2][2] = cy * cx;

    for (i = 0; i < 2; i++) {
        for (k = 0; k < 3; k++) {
            Vec3f* p = &sWhiskerPoints[i][k];

            for (side = 0; side < 2; side++) {
                // fish space: x = side, y = up, z = forward
                f32 lx = ((side == 0) ? p->z : -p->z) * length;
                f32 ly = p->y * length;
                f32 lz = (p->x + 0.03f) * length;
                Vec3f* out = &pts[i * 2 + side][k];

                // relative to the head, in eighths of a unit (the vertices are s16)
                out->x = (rot[0][0] * lx + rot[0][1] * ly + rot[0][2] * lz) * 8.0f;
                out->y = (rot[1][0] * lx + rot[1][1] * ly + rot[1][2] * lz) * 8.0f;
                out->z = (rot[2][0] * lx + rot[2][1] * ly + rot[2][2] * lz) * 8.0f;
            }
        }
    }

    // each segment a flat, level ribbon like the fishing line model, as wide as before
    for (i = 0; i < 4; i++) {
        for (k = 0; k < 2; k++) {
            Vec3f* a = &pts[i][k];
            Vec3f* b = &pts[i][k + 1];
            f32 segX = b->x - a->x;
            f32 segZ = b->z - a->z;
            f32 distXZ = sqrtf(SQ(segX) + SQ(segZ));
            f32 half = 150.0f * this->actor.scale.z * (1.0f - k * 0.45f) * 8.0f;
            f32 wx = (distXZ > 0.01f) ? (segZ / distXZ) * half : half;
            f32 wz = (distXZ > 0.01f) ? (-segX / distXZ) * half : 0.0f;
            Vec3f c[4];
            s32 n;

            c[0].x = a->x - wx;
            c[0].y = a->y;
            c[0].z = a->z - wz;
            c[1].x = a->x + wx;
            c[1].y = a->y;
            c[1].z = a->z + wz;
            c[2].x = b->x + wx;
            c[2].y = b->y;
            c[2].z = b->z + wz;
            c[3].x = b->x - wx;
            c[3].y = b->y;
            c[3].z = b->z - wz;
            for (n = 0; n < 4; n++, v++) {
                vtx[v].v.ob[0] = c[n].x;
                vtx[v].v.ob[1] = c[n].y;
                vtx[v].v.ob[2] = c[n].z;
                vtx[v].v.flag = 0;
                vtx[v].v.tc[0] = vtx[v].v.tc[1] = 0;
                vtx[v].v.cn[0] = vtx[v].v.cn[1] = vtx[v].v.cn[2] = 0;
                vtx[v].v.cn[3] = 0xFF;
            }
        }
    }

    OPEN_DISPS(gfxCtx, "../z_en_fishmod.c", __LINE__);
    POLY_OPA_DISP = Gfx_SetupDL(POLY_OPA_DISP, SETUPDL_25);
    gDPSetCombineMode(POLY_OPA_DISP++, G_CC_PRIMITIVE, G_CC_PRIMITIVE);
    gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, tint[0] / 2, tint[1] / 2, tint[2] / 2, 255);
    Matrix_Translate(this->headPos.x, this->headPos.y, this->headPos.z, MTXMODE_NEW);
    Matrix_Scale(1.0f / 8.0f, 1.0f / 8.0f, 1.0f / 8.0f, MTXMODE_APPLY);
    MATRIX_FINALIZE_AND_LOAD(POLY_OPA_DISP++, gfxCtx, "../z_en_fishmod.c", __LINE__);
    gSPVertex(POLY_OPA_DISP++, vtx, 32, 0);
    for (i = 0; i < 32; i += 8) {
        gSP2Triangles(POLY_OPA_DISP++, i + 0, i + 1, i + 2, 0, i + 0, i + 2, i + 3, 0);
        gSP2Triangles(POLY_OPA_DISP++, i + 4, i + 5, i + 6, 0, i + 4, i + 6, i + 7, 0);
    }
    CLOSE_DISPS(gfxCtx, "../z_en_fishmod.c", __LINE__);
}

/** Photo mode: where the fish is and how big, for the camera. */
void EnFishmod_PhotoBounds(EnFishmod* this) {
    f32 dx = this->boundsMax.x - this->boundsMin.x;
    f32 dy = this->boundsMax.y - this->boundsMin.y;
    f32 dz = this->boundsMax.z - this->boundsMin.z;

    gFishmodPhoto.center.x = (this->boundsMin.x + this->boundsMax.x) * 0.5f;
    gFishmodPhoto.center.y = (this->boundsMin.y + this->boundsMax.y) * 0.5f;
    gFishmodPhoto.center.z = (this->boundsMin.z + this->boundsMax.z) * 0.5f;
    gFishmodPhoto.extent = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));
}

void EnFishmod_Draw(Actor* thisx, PlayState* play) {
    EnFishmod* this = (EnFishmod*)thisx;
    const u8* shape;
#if FISHMOD_DEBUG
    OSTime profStart;
#endif

    if (this->type == FISHMOD_TYPE_ROD) {
        EnFishmod_RodDraw(this, play);
        return;
    }
    if (this->type == FISHMOD_TYPE_MANAGER) {
        EnFishmod_ManagerDraw(this, play);
        return;
    }
    // far from the camera, a flat shape in the fish's colour instead of the textured skeleton
    if ((this->type == FISHMOD_TYPE_FISH) && !FISHMOD_PHOTO_ON && (this->fishState != FISH_STATE_CAUGHT) &&
        (Math_Vec3f_DistXYZ(&this->actor.world.pos, &play->view.eye) > FISHMOD_LOD_DIST)) {
        EnFishmod_BillboardMaterial(this, play);
        OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
        gSPMatrix(POLY_OPA_DISP++, &gIdentityMtx, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW); // (world coordinates)
        CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
        FISHMOD_PROF(FISHMOD_PROF_D_BILLBOARD, EnFishmod_DrawBillboard(this, play));
        return;
    }
    if (this->type == FISHMOD_TYPE_COMB) {
        // flickers for its last few seconds
        if ((this->stateTimer > 60) || (this->timer & 2)) {
            OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
            Gfx_SetupDL_25Opa(play->state.gfxCtx);
            // turned about its middle (the hive model stands 236 units tall from its origin), like Obj_Comb does
            Matrix_SetTranslateRotateYXZ(this->actor.world.pos.x, this->actor.world.pos.y + 118.0f * this->actor.scale.y,
                                         this->actor.world.pos.z, &this->actor.shape.rot);
            Matrix_Translate(0.0f, -118.0f * this->actor.scale.y, 0.0f, MTXMODE_APPLY);
            Matrix_Scale(this->actor.scale.x, this->actor.scale.y, this->actor.scale.z, MTXMODE_APPLY);
            MATRIX_FINALIZE_AND_LOAD(POLY_OPA_DISP++, play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
            gSPDisplayList(POLY_OPA_DISP++, gFieldBeehiveDL);
            CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
        }
        return;
    }

    if (FISHMOD_PHOTO_ON && (gFishmodPhoto.backdropFrame != play->gameplayFrames)) {
        gFishmodPhoto.backdropFrame = play->gameplayFrames;
        EnFishmod_DrawPhotoBackdrop(play);
    }

#if FISHMOD_DEBUG
    profStart = FISHMOD_CLOCK();
#endif
    Gfx_SetupDL_25Opa(play->state.gfxCtx);

    {
        s32 texSet = EnFishmod_TexSet(this->species);
        s32 speciesIndex = this->species - gFishmodSpecies;
        s32 role;
        IF_F3DEX3_DONT_SKIP_TEX_INIT();

        OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
        // every species draws the same display lists with its own textures behind the segments
        IF_F3DEX3_DONT_SKIP_TEX_HERE(POLY_OPA_DISP++, speciesIndex);
        // palette textures: every role has one, and the species' palette goes into the upper half of TMEM
        if (sSpeciesPalettes[speciesIndex] != NULL) {
            gDPLoadTLUT_pal256(POLY_OPA_DISP++, sSpeciesPalettes[speciesIndex]);
        }
        for (role = 0; role < FISHMOD_TEX_ROLE_MAX; role++) {
            void* tex = sSpeciesTexturesCI[speciesIndex][role];

            if (tex != NULL) {
                gSPSegment(POLY_OPA_DISP++, 0x08 + role, tex);
            }
        }
        (void)texSet;
        CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
    }

    shape = this->species->shape;
#if FISHMOD_DEBUG
    gFishmodProf[FISHMOD_PROF_D_SETUP] += FISHMOD_SINCE(profStart);
    gFishmodProfCount[FISHMOD_PROF_D_SETUP]++;
    profStart = FISHMOD_CLOCK();
#endif

    Matrix_Translate(this->actor.world.pos.x, this->actor.world.pos.y, this->actor.world.pos.z, MTXMODE_NEW);
    Matrix_RotateY(BINANG_TO_RAD_ALT(this->actor.shape.rot.y), MTXMODE_APPLY);
    Matrix_RotateX(BINANG_TO_RAD_ALT(this->actor.shape.rot.x), MTXMODE_APPLY);
    Matrix_RotateZ(BINANG_TO_RAD_ALT(this->actor.shape.rot.z), MTXMODE_APPLY);
    Matrix_Scale(this->actor.scale.x, this->actor.scale.y, this->actor.scale.z, MTXMODE_APPLY);

    if (this->species->base == FISHMOD_BASE_SMALL) {
        // the bottle fish's animation already turns its root, so no quarter turn here
        Matrix_RotateY(BINANG_TO_RAD(this->bodyYaw[0]) * 0.5f, MTXMODE_APPLY);
        Matrix_Scale(shape[0] * 0.01f, shape[1] * 0.01f, shape[2] * 0.01f, MTXMODE_APPLY);
        Matrix_Translate(-650.0f, 0.0f, 0.0f, MTXMODE_APPLY);
    } else if (this->species->base == FISHMOD_BASE_LOACH) {
        Matrix_RotateY(BINANG_TO_RAD(this->bodyYaw[0]) * 0.5f - (M_PI / 2), MTXMODE_APPLY);
        Matrix_Scale(shape[0] * 0.01f, shape[1] * 0.01f, shape[2] * 0.01f, MTXMODE_APPLY);
        // center the model on the actor: the loach spans about x 5500..18600
        Matrix_Translate(-8000.0f, 500.0f, 0.0f, MTXMODE_APPLY);
    } else {
        Matrix_RotateY(BINANG_TO_RAD(this->bodyYaw[0]) * 0.5f - (M_PI / 2), MTXMODE_APPLY);
        Matrix_Scale(shape[0] * 0.01f, shape[1] * 0.01f, shape[2] * 0.01f, MTXMODE_APPLY);
        // the bass spans about x 1800..6100
        Matrix_Translate(-2300.0f, -300.0f, 0.0f, MTXMODE_APPLY);
    }

    this->lastTintPart = 0xFE;
#if FISHMOD_DEBUG
    gFishmodProf[FISHMOD_PROF_D_ROOT] += FISHMOD_SINCE(profStart);
    gFishmodProfCount[FISHMOD_PROF_D_ROOT]++;
#endif
    // its own pattern (the patched display lists take their render tiles from it)
    EnFishmod_LookTable(this, play);
    // The bass's display lists don't set culling (EnFishmod_PatchSkeleton): with its mouth open you look at the
    // inside of the head and body, their back faces, so it draws both sides then; shut, it culls them
    if (this->species->base == FISHMOD_BASE_BASS) {
        OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
        if (this->jawRot > 0) {
            gSPClearGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);
        } else {
            gSPSetGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);
        }
        CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
    }
    FISHMOD_PROF(FISHMOD_PROF_D_POSE,
                 SkelAnime_DrawFlexOpa(play, this->skelAnime.skeleton, this->skelAnime.jointTable,
                                       this->skelAnime.dListCount, FISHMOD_LIMB_OVERRIDE, FISHMOD_LIMB_POST, this));
    if (this->species->base == FISHMOD_BASE_BASS) {
        OPEN_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
        gSPSetGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);
        CLOSE_DISPS(play->state.gfxCtx, "../z_en_fishmod.c", __LINE__);
    }

    if (this->species->lookFlags & FISHMOD_LOOK_WHISKERS) {
        FISHMOD_PROF(FISHMOD_PROF_D_WHISKERS,
                     (EnFishmod_UpdateWhiskers(this), EnFishmod_DrawWhiskers(this, play)));
    }

    if (FISHMOD_PHOTO_ON) {
        f32 dx = this->boundsMax.x - this->boundsMin.x;
        f32 dy = this->boundsMax.y - this->boundsMin.y;
        f32 dz = this->boundsMax.z - this->boundsMin.z;

        gFishmodPhoto.center.x = (this->boundsMin.x + this->boundsMax.x) * 0.5f;
        gFishmodPhoto.center.y = (this->boundsMin.y + this->boundsMax.y) * 0.5f;
        gFishmodPhoto.center.z = (this->boundsMin.z + this->boundsMax.z) * 0.5f;
        gFishmodPhoto.extent = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));
    }
}
