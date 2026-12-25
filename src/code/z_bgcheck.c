#include "fishmod.h"
#include "fishmod_tri.h"
#include "ultra64/libc.h"
#include "libc64/malloc.h"
#include "libu64/debug.h"
#include "array_count.h"
#include "attributes.h"
#include "line_numbers.h"
#include "printf.h"
#include "regs.h"
#include "segmented_address.h"
#include "stack_pad.h"
#include "sys_math3d.h"
#include "terminal.h"
#include "translation.h"
#include "z_lib.h"
#include "bgcheck.h"
#include "sys_cfb.h"
#include "play_state.h"
#include "player.h"
#include "skin_matrix.h"

#pragma increment_block_number "ntsc-1.0:136 ntsc-1.1:136 ntsc-1.2:136"

u16 DynaSSNodeList_GetNextNodeIdx(DynaSSNodeList* nodeList);
void BgCheck_GetStaticLookupIndicesFromPos(CollisionContext* colCtx, Vec3f* pos, Vec3i* sector);
s32 BgCheck_PosInStaticBoundingBox(CollisionContext* colCtx, Vec3f* pos);
s32 BgCheck_CheckLineImpl(CollisionContext* colCtx, u16 xpFlags1, u16 xpFlags2, Vec3f* posA, Vec3f* posB,
                          Vec3f* posResult, CollisionPoly** outPoly, s32* outBgId, Actor* actor, f32 chkDist,
                          u32 bccFlags);
void SSNodeList_Initialize(SSNodeList* this);
void SSNodeList_Alloc(PlayState* play, SSNodeList* this, s32 tblMax, s32 numPolys);
u16 SSNodeList_GetNextNodeIdx(SSNodeList* this);
void DynaPoly_Init(PlayState* play, DynaCollisionContext* dyna);
void DynaPoly_Alloc(PlayState* play, DynaCollisionContext* dyna);
f32 BgCheck_RaycastDownDyna(DynaRaycastDown* dynaRaycastDown);
s32 BgCheck_SphVsDynaWall(CollisionContext* colCtx, u16 xpFlags, f32* outX, f32* outZ, Vec3f* pos, f32 radius,
                          CollisionPoly** outPoly, s32* outBgId, Actor* actor);
s32 BgCheck_CheckDynaCeiling(CollisionContext* colCtx, u16 xpFlags, f32* outY, Vec3f* pos, f32 chkDist,
                             CollisionPoly** outPoly, s32* outBgId, Actor* actor);
s32 BgCheck_CheckLineAgainstDyna(CollisionContext* colCtx, u16 xpFlags, Vec3f* posA, Vec3f* posB, Vec3f* posResult,
                                 CollisionPoly** outPoly, f32* distSq, s32* outBgId, Actor* actor, f32 chkDist,
                                 s32 bccFlags);
s32 BgCheck_SphVsFirstDynaPoly(CollisionContext* colCtx, u16 xpFlags, CollisionPoly** outPoly, s32* outBgId,
                               Vec3f* center, f32 radius, Actor* actor, u16 bciFlags);
void BgCheck_ResetPolyCheckTbl(SSNodeList* nodeList, s32 numPolys);
u32 SurfaceType_IsSoft(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId);

#define SS_NULL 0xFFFF

// fishmod: the current line test's number in polyCheckTbl (BgCheck_ResetPolyCheckTbl)
static u8 sPolyCheckStamp;

// fishmod: the scene's collision vertices, and the same as floats (made once by BgCheck_Allocate)
// fishmod: one past the highest BgActor slot used since DynaPoly_Alloc: no slot above it is in use, so the loops over
// the slots that only act on used ones stop there (the same slots visited; there are 50, a scene uses a few)
static s32 sDynaHighWater;

// fishmod: which actors may hold a moving-platform slot, as bits of a hash of their address (DynaPoly_ActorBit): set
// when an actor takes a slot, made again from the slots in use once a frame (DynaPoly_UpdateContext). A clear bit means
// the actor holds none, so DynaPoly_UnsetAllInteractFlags has nothing to look for; a set bit, look as before.
static u32 sDynaActorBits[2];

/*
 * collision-opt: each moving-platform slot's reach across the ground, for the searches' slot loops: its bounding
 * sphere's box (x and z, a little wider), made when the platforms are set up for the frame (DynaPoly_UpdateContext),
 * all the slots' in a few cache lines (the slots themselves are 100 bytes apart, their flags elsewhere). A question
 * out of a slot's reach is one its own sphere test would turn away (each search's test, below, is at least as narrow),
 * so the slot is passed over without reading it: the same slots searched, in the same order. Not used from when a slot
 * is taken until the next setup (its sphere isn't made yet: the loops as they were).
 */
typedef struct {
    f32 minX;
    f32 maxX;
    f32 minZ;
    f32 maxZ;
} DynaReach;
static DynaReach sDynaReach[BG_ACTOR_MAX];
static s32 sDynaReachValid;

// (the same boxes a unit wider, as 16-bit integers, for a point cut to an integer: the floor search's question to them
// all at once, DynaPoly_PointInAnyReach)
typedef struct {
    s16 minX;
    s16 maxX;
    s16 minZ;
    s16 maxZ;
} DynaReach16;
static DynaReach16 sDynaReach16[BG_ACTOR_MAX];

/**
 * collision-opt: whether the point may be in any slot's reach (if not, BgCheck_RaycastDownDyna would pass over every
 * slot: its answer is then BGCHECK_Y_MIN, with nothing written but the bgId it starts with, BGCHECK_SCENE)
 */
static s32 DynaPoly_PointInAnyReach(Vec3f* pos) {
    DynaReach16* reach;
    DynaReach16* end;
    s32 x;
    s32 z;

    if (!sDynaReachValid || !(fabsf(pos->x) < 30000.0f) || !(fabsf(pos->z) < 30000.0f)) {
        return true;
    }
    x = (s32)pos->x;
    z = (s32)pos->z;
    end = &sDynaReach16[sDynaHighWater];
    for (reach = sDynaReach16; reach < end; reach++) {
        if ((x >= reach->minX) && (x <= reach->maxX) && (z >= reach->minZ) && (z <= reach->maxZ)) {
            return true;
        }
    }
    return false;
}

#define DYNA_OUT_OF_REACH(i, xLo, xHi, zLo, zHi)                                                  \
    (sDynaReachValid && (((xHi) < sDynaReach[i].minX) || (sDynaReach[i].maxX < (xLo)) || \
                         ((zHi) < sDynaReach[i].minZ) || (sDynaReach[i].maxZ < (zLo))))

static u32 DynaPoly_ActorBit(Actor* actor) {
    u32 a = (u32)actor;

    return ((a >> 4) ^ (a >> 10)) & 63;
}

static Vec3s* sStaticVtxS;
static Vec3f* sStaticVtxF;
// fishmod: each scene poly's box on the ground (z and x), for the floor check's early out (BgCheck_Allocate), and what
// the floor search's first tests read (the flags that exclude it, whether it faces down, its lowest vertex), all in one
// 16-byte record: one cache line for a poly passed over, where the poly, its three vertices and the box were up to five.
// The box and height are the vertices' own 16-bit values (compared as floats, as before: the same comparisons).
// collision-opt: the wall, ceiling, line and sphere searches read their first tests from it too, and the wall search
// its 1 / the normal's length across the ground (BgCheck_SphVsStaticWallImpl), made here once with the expressions the
// search used to compute for each wall it reached: the same floats.
typedef struct {
    s16 minZ;
    s16 maxZ;
    s16 minX;
    s16 maxX;
    s16 minY;   // the lowest of its vertices' y
    u16 flags;  // flags_vIA's exclusion bits (0xE000), and the STATICPOLY_* bits below
    f32 invNormalXZ; // 1.0f / sqrtf(SQ(nx) + SQ(nz)) (0 with STATICPOLY_NO_XZ)
} StaticPolyBox;
static StaticPolyBox* sStaticPolyBox;

// collision-opt: StaticPolyBox.flags' low bits
#define STATICPOLY_FACES_DOWN (1 << 0)  // its normal's y is below 0
#define STATICPOLY_STEEP_FOR_Z (1 << 1) // the wall search's z pass passes it over: fabsf(nz) * invNormalXZ < 0.4f
#define STATICPOLY_STEEP_FOR_X (1 << 2) // the x pass passes it over: fabsf(nx) * invNormalXZ < 0.4f
#define STATICPOLY_NO_XZ (1 << 3)       // its normal has no length across the ground: the wall search computes as before
#define STATICPOLY_LINE_X (1 << 5) // the line test's x projection may take it: fabsf(nx) > 0.5f (CollisionPoly_LineVsPoly)
#define STATICPOLY_LINE_Y (1 << 6) // its y projection: fabsf(ny) > 0.5f
#define STATICPOLY_LINE_Z (1 << 7) // its z projection: fabsf(nz) > 0.5f
#define STATICPOLY_SOFT (1 << 8)   // SurfaceType_IsSoft's answer for it (the floor search lowers a soft floor by a unit)
#define STATICPOLY_GETMINY_DIFFERS (1 << 4) // CollisionPoly_GetMinY gives another height than minY (its @bug: a poly whose
                                            // normal's y is stored as exactly 1 or -1 gives its first vertex's): the line
                                            // test asks it, as before

// fishmod: answers of the scene's floor search kept for questions asked again exactly (BgCheck_RaycastDownImplBody);
// emptied when a scene's collision is made (a new generation)
#define FLOOR_CACHE_SIZE 64
typedef struct {
    u32 x;
    u32 y;
    u32 z;
    u32 chkDist;
    u32 downChkFlags;
    u16 xpFlags;
    u16 gen;
    f32 result;
    CollisionPoly* poly;
} FloorCacheEntry;
static FloorCacheEntry sFloorCache[FLOOR_CACHE_SIZE];
static u16 sFloorCacheGen = 1;

typedef union {
    f32 f;
    u32 w;
} FloorCacheBits;

static u32 FloorCache_Bits(f32 f) {
    FloorCacheBits b;

    b.f = f;
    return b.w;
}

static s32 FloorCache_Slot(Vec3f* pos, u16 xpFlags, u32 downChkFlags, f32 chkDist) {
    u32 h = FloorCache_Bits(pos->x) * 0x9E3779B1u;

    h ^= FloorCache_Bits(pos->y) * 0x85EBCA77u;
    h ^= FloorCache_Bits(pos->z) * 0xC2B2AE3Du;
    h ^= (FloorCache_Bits(chkDist) + xpFlags + (downChkFlags << 8)) * 0x27D4EB2Fu;
    return (h >> 26) & (FLOOR_CACHE_SIZE - 1);
}

static s32 FloorCache_Same(FloorCacheEntry* e, Vec3f* pos, u16 xpFlags, u32 downChkFlags, f32 chkDist) {
    return (e->x == FloorCache_Bits(pos->x)) && (e->y == FloorCache_Bits(pos->y)) &&
           (e->z == FloorCache_Bits(pos->z)) && (e->chkDist == FloorCache_Bits(chkDist)) &&
           (e->downChkFlags == downChkFlags) && (e->xpFlags == xpFlags);
}

static void FloorCache_Store(FloorCacheEntry* e, Vec3f* pos, u16 xpFlags, u32 downChkFlags, f32 chkDist, f32 result,
                             CollisionPoly* poly) {
    e->x = FloorCache_Bits(pos->x);
    e->y = FloorCache_Bits(pos->y);
    e->z = FloorCache_Bits(pos->z);
    e->chkDist = FloorCache_Bits(chkDist);
    e->downChkFlags = downChkFlags;
    e->xpFlags = xpFlags;
    e->gen = sFloorCacheGen;
    e->result = result;
    e->poly = poly;
}

/*
 * fishmod: a scene poly's height under (x, z) if the point is within chkDist of it seen from above, for the floor
 * (detMax 0) and ceiling (detMax 300, chkDist 1) searches, which have already tested its box when there are records: what
 * CollisionPoly_CheckYIntersect and CollisionPoly_CheckYIntersectApprox2 compute (the same vertices, normal and
 * expressions), with the point test inlined and its box test skipped (fishmod_tri.h). The same answers.
 */
void CollisionPoly_GetNormalF(CollisionPoly* poly, f32* nx, f32* ny, f32* nz);
void CollisionPoly_GetVertices(CollisionPoly* poly, Vec3s* vtxList, Vec3f* dest);

static s32 StaticPoly_CheckYIntersect(CollisionContext* colCtx, s32 polyId, f32 x, f32 z, f32* yIntersect, f32 detMax,
                                      f32 chkDist) {
    CollisionPoly* poly = &colCtx->colHeader->polyList[polyId];
    Vec3f verts[3];
    Vec3f* v0;
    Vec3f* v1;
    Vec3f* v2;
    f32 nx;
    f32 ny;
    f32 nz;

    CollisionPoly_GetNormalF(poly, &nx, &ny, &nz);
    if (IS_ZERO(ny)) {
        return false;
    }
    if ((colCtx->colHeader->vtxList == sStaticVtxS) && (sStaticVtxF != NULL)) {
        // (the float copy of the scene's vertices, read in place)
        v0 = &sStaticVtxF[COLPOLY_VTX_INDEX(poly->flags_vIA)];
        v1 = &sStaticVtxF[COLPOLY_VTX_INDEX(poly->flags_vIB)];
        v2 = &sStaticVtxF[poly->vIC];
    } else {
        CollisionPoly_GetVertices(poly, colCtx->colHeader->vtxList, verts);
        v0 = &verts[0];
        v1 = &verts[1];
        v2 = &verts[2];
    }
    if (Fishmod_TriChkPointParaY(v0, v1, v2, z, x, detMax, chkDist, ny, sStaticPolyBox != NULL)) {
        *yIntersect = (f32)((((-nx * x) - (nz * z)) - (f32)poly->dist) / ny);
        return true;
    }
    return false;
}

// bccFlags
#define BGCHECK_CHECK_WALL (1 << 0)
#define BGCHECK_CHECK_FLOOR (1 << 1)
#define BGCHECK_CHECK_CEILING (1 << 2)
#define BGCHECK_CHECK_ONE_FACE (1 << 3)
#define BGCHECK_CHECK_DYNA (1 << 4)
#define BGCHECK_CHECK_ALL \
    (BGCHECK_CHECK_WALL | BGCHECK_CHECK_FLOOR | BGCHECK_CHECK_CEILING | BGCHECK_CHECK_ONE_FACE | BGCHECK_CHECK_DYNA)

// bciFlags
#define BGCHECK_IGNORE_NONE 0
#define BGCHECK_IGNORE_CEILING (1 << 0)
#define BGCHECK_IGNORE_WALL (1 << 1)
#define BGCHECK_IGNORE_FLOOR (1 << 2)

// raycast down flags (downChkFlags)
#define BGCHECK_RAYCAST_DOWN_CHECK_CEILINGS (1 << 0)
#define BGCHECK_RAYCAST_DOWN_CHECK_WALLS (1 << 1)
#define BGCHECK_RAYCAST_DOWN_CHECK_FLOORS (1 << 2)
#define BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE (1 << 3) // stops checking dyna walls on finding first candidate result
#define BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY (1 << 4)  // skips walls and ceilings with normal.y < 0

// raycast down groundChk flag. When enabled, search range is limited to floors and walls with a normal.y >= 0
#define BGCHECK_GROUND_CHECK_ON (1 << 0)

s32 D_80119D90[WALL_TYPE_MAX] = {
    0,                         // WALL_TYPE_0
    WALL_FLAG_0,               // WALL_TYPE_1
    WALL_FLAG_0 | WALL_FLAG_1, // WALL_TYPE_2
    WALL_FLAG_0 | WALL_FLAG_2, // WALL_TYPE_3
    WALL_FLAG_3,               // WALL_TYPE_4
    WALL_FLAG_CRAWLSPACE_1,    // WALL_TYPE_5
    WALL_FLAG_CRAWLSPACE_2,    // WALL_TYPE_6
    WALL_FLAG_6,               // WALL_TYPE_7
};

u16 sSurfaceMaterialToSfxOffset[SURFACE_MATERIAL_MAX] = {
    SURFACE_SFX_OFFSET_DIRT,          // SURFACE_MATERIAL_DIRT
    SURFACE_SFX_OFFSET_SAND,          // SURFACE_MATERIAL_SAND
    SURFACE_SFX_OFFSET_STONE,         // SURFACE_MATERIAL_STONE
    SURFACE_SFX_OFFSET_JABU,          // SURFACE_MATERIAL_JABU
    SURFACE_SFX_OFFSET_WATER_SHALLOW, // SURFACE_MATERIAL_WATER_SHALLOW
    SURFACE_SFX_OFFSET_WATER_DEEP,    // SURFACE_MATERIAL_WATER_DEEP
    SURFACE_SFX_OFFSET_TALL_GRASS,    // SURFACE_MATERIAL_TALL_GRASS
    SURFACE_SFX_OFFSET_LAVA,          // SURFACE_MATERIAL_LAVA
    SURFACE_SFX_OFFSET_GRASS,         // SURFACE_MATERIAL_GRASS
    SURFACE_SFX_OFFSET_BRIDGE,        // SURFACE_MATERIAL_BRIDGE
    SURFACE_SFX_OFFSET_WOOD,          // SURFACE_MATERIAL_WOOD
    SURFACE_SFX_OFFSET_DIRT,          // SURFACE_MATERIAL_DIRT_SOFT
    SURFACE_SFX_OFFSET_ICE,           // SURFACE_MATERIAL_ICE
    SURFACE_SFX_OFFSET_CARPET,        // SURFACE_MATERIAL_CARPET
};

#if DEBUG_FEATURES
/**
 * original name: T_BGCheck_PosErrorCheck
 */
s32 BgCheck_PosErrorCheck(Vec3f* pos, const char* file, int line) {
    if (pos->x >= BGCHECK_XYZ_ABSMAX || pos->x <= -BGCHECK_XYZ_ABSMAX || pos->y >= BGCHECK_XYZ_ABSMAX ||
        pos->y <= -BGCHECK_XYZ_ABSMAX || pos->z >= BGCHECK_XYZ_ABSMAX || pos->z <= -BGCHECK_XYZ_ABSMAX) {
        PRINTF_COLOR_RED();
        PRINTF(T("T_BGCheck_PosErrorCheck():位置が妥当ではありません。pos (%f,%f,%f) file:%s line:%d\n",
                 "T_BGCheck_PosErrorCheck(): Position is invalid. pos (%f,%f,%f) file:%s line:%d\n"),
               pos->x, pos->y, pos->z, file, line);
        PRINTF_RST();
        return true;
    }
    return false;
}
#endif

/**
 * Set SSNode
 */
void SSNode_SetValue(SSNode* node, s16* polyId, u16 next) {
    node->polyId = *polyId;
    node->next = next;
}

/**
 * Set SSList to SS_NULL
 */
void SSList_SetNull(SSList* ssList) {
    ssList->head = SS_NULL;
}

/**
 * Insert `polyId` at the start of the static `ssList` list
 */
void SSNodeList_SetSSListHead(SSNodeList* nodeList, SSList* ssList, s16* polyId) {
    u16 newNodeId = SSNodeList_GetNextNodeIdx(nodeList);

    SSNode_SetValue(&nodeList->tbl[newNodeId], polyId, ssList->head);
    ssList->head = newNodeId;
}

/**
 * Insert `polyId` at the start of the dyna `ssList` list
 */
void DynaSSNodeList_SetSSListHead(DynaSSNodeList* nodeList, SSList* ssList, s16* polyId) {
    u16 newNodeId = DynaSSNodeList_GetNextNodeIdx(nodeList);

    ASSERT(newNodeId != SS_NULL, "new_node != SS_NULL", "../z_bgcheck.c", 1776);
    SSNode_SetValue(&nodeList->tbl[newNodeId], polyId, ssList->head);
    ssList->head = newNodeId;
}

/**
 * Initialize DynaSSNodeList
 */
void DynaSSNodeList_Initialize(UNUSED PlayState* play, DynaSSNodeList* nodeList) {
    nodeList->tbl = NULL;
    nodeList->count = 0;
}

/**
 * Initialize DynaSSNodeList tbl
 */
void DynaSSNodeList_Alloc(PlayState* play, DynaSSNodeList* nodeList, s32 max) {
    nodeList->tbl = THA_AllocTailAlign(&play->state.tha, max * sizeof(SSNode), ALIGNOF_MASK(SSNode));

    ASSERT(nodeList->tbl != NULL, "psst->tbl != NULL", "../z_bgcheck.c", 1811);

    nodeList->max = max;
    nodeList->count = 0;
}

/**
 * Reset DynaSSNodeList count
 */
void DynaSSNodeList_ResetCount(DynaSSNodeList* nodeList) {
    nodeList->count = 0;
}

/**
 * Get next available node index in DynaSSNodeList
 * returns SS_NULL if list is full
 */
u16 DynaSSNodeList_GetNextNodeIdx(DynaSSNodeList* nodeList) {
    u16 idx = nodeList->count++;

    if (nodeList->max <= idx) {
        return SS_NULL;
    }

    return idx;
}

/**
 * original name: T_BGCheck_Vec3sToVec3f
 */
void BgCheck_Vec3sToVec3f(Vec3s* src, Vec3f* dst) {
    dst->x = src->x;
    dst->y = src->y;
    dst->z = src->z;
}

/**
 * original name: T_BGCheck_Vec3fToVec3s
 */
void BgCheck_Vec3fToVec3s(Vec3s* dst, Vec3f* src) {
    dst->x = src->x;
    dst->y = src->y;
    dst->z = src->z;
}

/**
 * Get CollisionPoly's lowest y point
 */
s16 CollisionPoly_GetMinY(CollisionPoly* poly, Vec3s* vtxList) {
    //! @bug Due to rounding errors, some polys with a slight slope have a y normal of 1.0f/-1.0f. As such, this
    //! optimization returns the wrong minimum y for a subset of these polys.
    if (poly->normal.y == COLPOLY_SNORMAL(1.0f) || poly->normal.y == COLPOLY_SNORMAL(-1.0f)) {
        return vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)].y;
    } else {
        s32 a = COLPOLY_VTX_INDEX(poly->flags_vIA);
        s32 b = COLPOLY_VTX_INDEX(poly->flags_vIB);
        s32 c = poly->vIC;
        s16 min = vtxList[a].y;

        if (min > vtxList[b].y) {
            min = vtxList[b].y;
        }
        if (min < vtxList[c].y) {
            return min;
        }
        return vtxList[c].y;
    }
}

/**
 * CollisionPoly get unit normal
 */
void CollisionPoly_GetNormalF(CollisionPoly* poly, f32* nx, f32* ny, f32* nz) {
    *nx = COLPOLY_GET_NORMAL(poly->normal.x);
    *ny = COLPOLY_GET_NORMAL(poly->normal.y);
    *nz = COLPOLY_GET_NORMAL(poly->normal.z);
}

/**
 * Compute transform matrix mapping +y (up) to the collision poly's normal
 */
void func_80038A28(CollisionPoly* poly, f32 tx, f32 ty, f32 tz, MtxF* dest) {
    f32 nx;
    f32 ny;
    f32 nz;
    STACK_PAD(s32);
    f32 xx;
    f32 zz;
    f32 yz;
    f32 xxInv;
    f32 zzInv;

    if (poly == NULL) {
        return;
    }
    CollisionPoly_GetNormalF(poly, &nx, &ny, &nz);

    xx = sqrtf(1.0f - SQ(nx));
    if (!IS_ZERO(xx)) {
        xxInv = 1.0f / xx;
        zz = ny * xxInv;
        yz = -(nz * xxInv);
    } else {
        zz = sqrtf(1.0f - SQ(ny));
        if (1) {}
        if (!IS_ZERO(zz)) {
            zzInv = 1.0f / zz;
            yz = nx * zzInv;
            xx = -(nz * zzInv);
        } else {
            yz = 0.0f;
            xx = 0.0f;
        }
    }
    dest->xx = xx;
    dest->yx = -nx * zz;
    dest->zx = nx * yz;
    dest->xy = nx;
    dest->yy = ny;
    dest->zy = nz;
    dest->yz = yz;
    dest->zz = zz;
    dest->wx = 0.0f;
    dest->wy = 0.0f;
    dest->xz = 0.0f;
    dest->wz = 0.0f;
    dest->xw = tx;
    dest->yw = ty;
    dest->zw = tz;
    dest->ww = 1.0f;
}

/**
 * Calculate point distance from plane along normal
 */
f32 CollisionPoly_GetPointDistanceFromPlane(CollisionPoly* poly, Vec3f* point) {
    return (poly->normal.x * point->x + poly->normal.y * point->y + poly->normal.z * point->z) * COLPOLY_NORMAL_FRAC +
           poly->dist;
}

/**
 * Get Poly Vertices
 */
void CollisionPoly_GetVertices(CollisionPoly* poly, Vec3s* vtxList, Vec3f* dest) {
    // fishmod: the scene's vertices are converted to floats once (BgCheck_Allocate); the same values, a 16-bit
    // integer being exact as a float
    if ((vtxList == sStaticVtxS) && (sStaticVtxF != NULL)) {
        dest[0] = sStaticVtxF[COLPOLY_VTX_INDEX(poly->flags_vIA)];
        dest[1] = sStaticVtxF[COLPOLY_VTX_INDEX(poly->flags_vIB)];
        dest[2] = sStaticVtxF[poly->vIC];
        return;
    }
    BgCheck_Vec3sToVec3f(&vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)], &dest[0]);
    BgCheck_Vec3sToVec3f(&vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)], &dest[1]);
    BgCheck_Vec3sToVec3f(&vtxList[poly->vIC], &dest[2]);
}

/**
 * Get vertices by bgId
 * original name: T_Polygon_GetVertex_bg_ai
 */
void CollisionPoly_GetVerticesByBgId(CollisionPoly* poly, s32 bgId, CollisionContext* colCtx, Vec3f* dest) {
    Vec3s* vtxList;

    if (poly == NULL || bgId > BG_ACTOR_MAX || dest == NULL) {
        PRINTF_COLOR_ERROR();
        PRINTF(T("T_Polygon_GetVertex_bg_ai(): Error %d %d %d 引数が適切ではありません。処理を終了します。\n",
                 "T_Polygon_GetVertex_bg_ai(): Error %d %d %d Argument not appropriate. Processing terminated.\n"),
               poly == NULL, bgId > BG_ACTOR_MAX, dest == NULL);
        PRINTF_RST();

        if (dest != NULL) {
            //! @bug dest[2] x and y are not set to 0
            dest[0].x = dest[0].y = dest[0].z = dest[1].x = dest[1].y = dest[1].z = dest[2].z = 0.0f;
        }
    } else {
        if (bgId == BGCHECK_SCENE) {
            vtxList = colCtx->colHeader->vtxList;
        } else {
            vtxList = colCtx->dyna.vtxList;
        }

        CollisionPoly_GetVertices(poly, vtxList, dest);
    }
}

/**
 * Checks if point (`x`,`z`) is within `chkDist` of `poly`, computing `yIntersect` if true
 * Determinant max 300.0f
 */
s32 CollisionPoly_CheckYIntersectApprox1(CollisionPoly* poly, Vec3s* vtxList, f32 x, f32 z, f32* yIntersect,
                                         f32 chkDist) {
    static Vec3f polyVerts[3];
    f32 nx;
    f32 ny;
    f32 nz;
    Vec3s* vA;
    Vec3s* vB;
    Vec3s* vC;

    vA = &vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)];
    Math_Vec3s_ToVec3f(&polyVerts[0], vA);
    vB = &vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)];
    Math_Vec3s_ToVec3f(&polyVerts[1], vB);
    vC = &vtxList[poly->vIC];
    Math_Vec3s_ToVec3f(&polyVerts[2], vC);

    nx = COLPOLY_GET_NORMAL(poly->normal.x);
    ny = COLPOLY_GET_NORMAL(poly->normal.y);
    nz = COLPOLY_GET_NORMAL(poly->normal.z);

    return Math3D_TriChkPointParaYIntersectDist(&polyVerts[0], &polyVerts[1], &polyVerts[2], nx, ny, nz, poly->dist, z,
                                                x, yIntersect, chkDist);
}

/**
 * Checks if point (`x`,`z`) is within `chkDist` of `poly`, computing `yIntersect` if true
 * Determinant max 0.0f (checks if on or within poly)
 */
s32 CollisionPoly_CheckYIntersect(CollisionPoly* poly, Vec3s* vtxList, f32 x, f32 z, f32* yIntersect, f32 chkDist) {
    static Vec3f polyVerts[3];
    f32 nx;
    f32 ny;
    f32 nz;

    CollisionPoly_GetVertices(poly, vtxList, polyVerts);
    CollisionPoly_GetNormalF(poly, &nx, &ny, &nz);
    return Math3D_TriChkPointParaYIntersectInsideTri(&polyVerts[0], &polyVerts[1], &polyVerts[2], nx, ny, nz,
                                                     poly->dist, z, x, yIntersect, chkDist);
}

/**
 * Checks if point (`x`,`z`) is within 1.0f of `poly`, computing `yIntersect` if true
 * Determinant max 300.0f
 */
s32 CollisionPoly_CheckYIntersectApprox2(CollisionPoly* poly, Vec3s* vtxList, f32 x, f32 z, f32* yIntersect) {
    return CollisionPoly_CheckYIntersectApprox1(poly, vtxList, x, z, yIntersect, 1.0f);
}

/**
 * Checks if point (`y`,`z`) is within 1.0f of `poly`, computing `xIntersect` if true
 * Determinant max 300.0f
 */
s32 CollisionPoly_CheckXIntersectApprox(CollisionPoly* poly, Vec3s* vtxList, f32 y, f32 z, f32* xIntersect) {
    static Vec3f polyVerts[3];
    f32 nx;
    f32 ny;
    f32 nz;

    CollisionPoly_GetVertices(poly, vtxList, polyVerts);
    CollisionPoly_GetNormalF(poly, &nx, &ny, &nz);
    return Math3D_TriChkPointParaXIntersect(&polyVerts[0], &polyVerts[1], &polyVerts[2], nx, ny, nz, poly->dist, y, z,
                                            xIntersect);
}

/**
 * Checks if point (`x`,`y`) is within 1.0f of `poly`, computing `zIntersect` if true
 * Determinant max 300.0f
 */
s32 CollisionPoly_CheckZIntersectApprox(CollisionPoly* poly, Vec3s* vtxList, f32 x, f32 y, f32* zIntersect) {
    static Vec3f polyVerts[3];
    f32 nx;
    f32 ny;
    f32 nz;

    CollisionPoly_GetVertices(poly, vtxList, polyVerts);
    CollisionPoly_GetNormalF(poly, &nx, &ny, &nz);
    return Math3D_TriChkPointParaZIntersect(&polyVerts[0], &polyVerts[1], &polyVerts[2], nx, ny, nz, poly->dist, x, y,
                                            zIntersect);
}

/**
 * Test if travelling from `posA` to `posB` intersects `poly`
 * returns true if an intersection occurs, else false
 * returns `planeIntersect`, which is the point at which the line from `posA` to `posB` crosses `poly`'s plane
 * if `chkOneFace` is true, return false (no intersection) when going through the poly from A to B is done in the
 * normal's direction
 */
s32 CollisionPoly_LineVsPoly(CollisionPoly* poly, Vec3s* vtxList, Vec3f* posA, Vec3f* posB, Vec3f* planeIntersect,
                             s32 chkOneFace, f32 chkDist) {
    static Vec3f polyVerts[3];
    static Plane plane;
    f32 planeDistA;
    f32 planeDistB;
    f32 planeDistDelta;

    plane.originDist = poly->dist;
    planeDistA =
        (poly->normal.x * posA->x + poly->normal.y * posA->y + poly->normal.z * posA->z) * COLPOLY_NORMAL_FRAC +
        plane.originDist;
    planeDistB =
        (poly->normal.x * posB->x + poly->normal.y * posB->y + poly->normal.z * posB->z) * COLPOLY_NORMAL_FRAC +
        plane.originDist;

    planeDistDelta = planeDistA - planeDistB;
    if ((planeDistA >= 0.0f && planeDistB >= 0.0f) || (planeDistA < 0.0f && planeDistB < 0.0f) ||
        (chkOneFace && planeDistA < 0.0f && planeDistB > 0.0f) || IS_ZERO(planeDistDelta)) {
        return false;
    }

    CollisionPoly_GetNormalF(poly, &plane.normal.x, &plane.normal.y, &plane.normal.z);
    CollisionPoly_GetVertices(poly, vtxList, polyVerts);
    Math3D_LineSplitRatio(posA, posB, planeDistA / planeDistDelta, planeIntersect);
    if ((fabsf(plane.normal.x) > 0.5f &&
         Math3D_TriChkPointParaXDist(&polyVerts[0], &polyVerts[1], &polyVerts[2], &plane, planeIntersect->y,
                                     planeIntersect->z, chkDist)) ||
        (fabsf(plane.normal.y) > 0.5f &&
         Math3D_TriChkPointParaYDist(&polyVerts[0], &polyVerts[1], &polyVerts[2], &plane, planeIntersect->z,
                                     planeIntersect->x, chkDist)) ||
        (fabsf(plane.normal.z) > 0.5f &&
         Math3D_TriChkLineSegParaZDist(&polyVerts[0], &polyVerts[1], &polyVerts[2], &plane, planeIntersect->x,
                                       planeIntersect->y, chkDist))) {
        return true;
    }
    return false;
}

/**
 * Tests if sphere `center` `radius` intersects `poly`
 */
s32 CollisionPoly_SphVsPoly(CollisionPoly* poly, Vec3s* vtxList, Vec3f* center, f32 radius) {
    static Sphere16 sphere;
    static TriNorm tri;
    Vec3f intersect;

    CollisionPoly_GetVertices(poly, vtxList, tri.vtx);
    CollisionPoly_GetNormalF(poly, &tri.plane.normal.x, &tri.plane.normal.y, &tri.plane.normal.z);
    tri.plane.originDist = poly->dist;
    sphere.center.x = center->x;
    sphere.center.y = center->y;
    sphere.center.z = center->z;
    sphere.radius = radius;
    return Math3D_TriVsSphIntersect(&sphere, &tri, &intersect);
}

/**
 * Add poly to StaticLookup table
 * Table is sorted by poly's smallest y vertex component
 * `ssList` is the list to append a new poly to
 * `polyList` is the CollisionPoly lookup list
 * `vtxList` is the vertex lookup list
 * `polyId` is the index of the poly in polyList to insert into the lookup table
 */
void StaticLookup_AddPolyToSSList(CollisionContext* colCtx, SSList* ssList, CollisionPoly* polyList, Vec3s* vtxList,
                                  s16 polyId) {
    SSNode* curNode;
    SSNode* nextNode;
    s32 polyYMin;
    s16 curPolyId;
    u16 newNodeId;

    // if list is null
    if (ssList->head == SS_NULL) {
        SSNodeList_SetSSListHead(&colCtx->polyNodes, ssList, &polyId);
        return;
    }

    polyYMin = CollisionPoly_GetMinY(&polyList[polyId], vtxList);
    curNode = &colCtx->polyNodes.tbl[ssList->head];
    curPolyId = curNode->polyId;

    // if the poly being inserted has a lower y than the first poly
    if (polyYMin < vtxList[COLPOLY_VTX_INDEX(polyList[curPolyId].flags_vIA)].y &&
        polyYMin < vtxList[COLPOLY_VTX_INDEX(polyList[curPolyId].flags_vIB)].y &&
        polyYMin < vtxList[polyList[curPolyId].vIC].y) {
        SSNodeList_SetSSListHead(&colCtx->polyNodes, ssList, &polyId);
        return;
    }
    while (true) {
        // if at the end of the list
        if (curNode->next == SS_NULL) {
            STACK_PAD(s32);

            newNodeId = SSNodeList_GetNextNodeIdx(&colCtx->polyNodes);
            SSNode_SetValue(&colCtx->polyNodes.tbl[newNodeId], &polyId, SS_NULL);
            curNode->next = newNodeId;
            return;
        }

        nextNode = &colCtx->polyNodes.tbl[curNode->next];
        curPolyId = nextNode->polyId;

        // if the poly being inserted is lower than the next poly
        if (polyYMin < vtxList[COLPOLY_VTX_INDEX(polyList[curPolyId].flags_vIA)].y &&
            polyYMin < vtxList[COLPOLY_VTX_INDEX(polyList[curPolyId].flags_vIB)].y &&
            polyYMin < vtxList[polyList[curPolyId].vIC].y) {
            newNodeId = SSNodeList_GetNextNodeIdx(&colCtx->polyNodes);
            SSNode_SetValue(&colCtx->polyNodes.tbl[newNodeId], &polyId, curNode->next);
            curNode->next = newNodeId;
            return;
        }
        curNode = nextNode;
    }
}

/**
 * Add CollisionPoly to StaticLookup list
 */
void StaticLookup_AddPoly(StaticLookup* lookup, CollisionContext* colCtx, CollisionPoly* polyList, Vec3s* vtxList,
                          s16 index) {
    if (polyList[index].normal.y > COLPOLY_SNORMAL(0.5f)) {
        StaticLookup_AddPolyToSSList(colCtx, &lookup->floor, polyList, vtxList, index);
    } else if (polyList[index].normal.y < COLPOLY_SNORMAL(-0.8f)) {
        StaticLookup_AddPolyToSSList(colCtx, &lookup->ceiling, polyList, vtxList, index);
    } else {
        StaticLookup_AddPolyToSSList(colCtx, &lookup->wall, polyList, vtxList, index);
    }
}

/**
 * Locates the closest static poly directly underneath `pos`, starting at list `ssList`
 * returns yIntersect of the closest poly, or `yIntersectMin`
 * stores the pointer of the closest poly to `outPoly`
 * if BGCHECK_GROUND_CHECK_ON is set, ignore polys with a normal.y < 0 (from vertical walls to ceilings)
 */
f32 BgCheck_RaycastDownStaticList(CollisionContext* colCtx, u16 xpFlags, SSList* ssList, CollisionPoly** outPoly,
                                  Vec3f* pos, f32 yIntersectMin, f32 chkDist, s32 groundChk) {
    SSNode* curNode;
    s32 polyId;
    f32 result;
    f32 yIntersect;

    result = yIntersectMin;
    if (ssList->head == SS_NULL) {
        return result;
    }

    curNode = &colCtx->polyNodes.tbl[ssList->head];

    while (true) {
        polyId = curNode->polyId;

        if (sStaticPolyBox != NULL) {
            // fishmod: the first tests from the poly's record (one cache line): the same flags, the same facing, and
            // the point below its lowest vertex exactly when it's below all three
            StaticPolyBox* box = &sStaticPolyBox[polyId];

            if (COLPOLY_VTX_CHECK_FLAGS_ANY(box->flags, xpFlags) ||
                ((groundChk & BGCHECK_GROUND_CHECK_ON) && (box->flags & STATICPOLY_FACES_DOWN))) {
                if (curNode->next == SS_NULL) {
                    break;
                }
                curNode = &colCtx->polyNodes.tbl[curNode->next];
                continue;
            }
            if (pos->y < box->minY) {
                break;
            }
        } else if (COLPOLY_VTX_CHECK_FLAGS_ANY(colCtx->colHeader->polyList[polyId].flags_vIA, xpFlags) ||
            ((groundChk & BGCHECK_GROUND_CHECK_ON) && colCtx->colHeader->polyList[polyId].normal.y < 0)) {
            if (curNode->next == SS_NULL) {
                break;
            }
            curNode = &colCtx->polyNodes.tbl[curNode->next];
            continue;
        } else if (pos->y < colCtx->colHeader->vtxList[COLPOLY_VTX_INDEX(colCtx->colHeader->polyList[polyId].flags_vIA)].y &&
            pos->y < colCtx->colHeader->vtxList[COLPOLY_VTX_INDEX(colCtx->colHeader->polyList[polyId].flags_vIB)].y &&
            pos->y < colCtx->colHeader->vtxList[colCtx->colHeader->polyList[polyId].vIC].y) {
            break;
        }

        // fishmod: the poly's box against the point first, the same test Math3D_TriChkPointParaYImpl starts with
        // (Math3D_CirSquareVsTriSquare, the same floats compared the same way), so a miss costs four compares instead
        // of fetching the poly; the same answers
        if ((sStaticPolyBox != NULL) && !(((sStaticPolyBox[polyId].minZ - chkDist) <= pos->z) &&
                                          ((sStaticPolyBox[polyId].maxZ + chkDist) >= pos->z) &&
                                          ((sStaticPolyBox[polyId].minX - chkDist) <= pos->x) &&
                                          ((sStaticPolyBox[polyId].maxX + chkDist) >= pos->x))) {
            // (missed: on to the next)
        } else if (StaticPoly_CheckYIntersect(colCtx, polyId, pos->x, pos->z, &yIntersect, 0.0f, chkDist)) {
            // if poly is closer to pos without going over
            if (yIntersect < pos->y && result < yIntersect) {
                result = yIntersect;
                *outPoly = &colCtx->colHeader->polyList[polyId];
            }
        }

        if (curNode->next == SS_NULL) {
            break;
        }
        curNode = &colCtx->polyNodes.tbl[curNode->next];
    }
    return result;
}

/*
 * collision-opt: the floor search's index. A lookup cell's lists hold every poly near the cell, and the floor search
 * (BgCheck_RaycastDownStaticList) walks them testing each poly's box against the point: some 30 boxes for the 3
 * triangles it tests. Here each list is kept again as plain poly numbers, a long one cut by the ground it covers: the
 * cell's ground is cut BGSUB_S x BGSUB_S, and each piece has the list's polys, in the list's order, whose box (widened
 * by BGSUB_MARGIN + 1) reaches it. The short way (BgCheck_RaycastDownFast) walks these.
 *
 * The same answers, for a list sorted by lowest vertex (each poly's no lower than the one before): the walk ends at
 * the first poly it doesn't exclude whose lowest vertex is above the point, and in a sorted list every poly after it
 * is above the point too, so whether the walk ends at that poly or at a later one, the same polys were tested before
 * the end; and the polys a piece's list leaves out are ones whose box test fails for any point of the piece (the
 * search checks the point is in the piece it computed, within half a unit, and its chkDist is no more than the
 * margin). A list that isn't sorted (the insertion's quirk with CollisionPoly_GetMinY's @bug) isn't kept: the search
 * as it was.
 *
 * A cell's lists in sSubEntries, from its base: at off[k] (BGSUB_NONE: not kept), a count and that many polys (a short
 * list, whole), or -1, the pieces' starts (BGSUB_S * BGSUB_S + 1 of them) and the polys they count from.
 */
#define BGSUB_S 4
#define BGSUB_MIN_LIST 6
#define BGSUB_MARGIN 1.0f
#define BGSUB_NONE 0xFFFF

typedef struct {
    f32 minX; // the cell's corner
    f32 minZ;
    u32 base;
    u16 off[3]; // floor, wall, ceiling
    u16 pad;
} SubCell; // 20 bytes

static u16* sSubCellOf; // each lookup cell's SubCell (BGSUB_NONE: none; BGSUB_UNBUILT: not made yet)
static SubCell* sSubCells;
static s16* sSubEntries;
static f32 sSubW; // a piece's size
static f32 sSubD;
static f32 sSubWInv;
static f32 sSubDInv;

/** A list's length if it's sorted by lowest vertex, else -1 */
static s32 BgCheck_SubListLength(CollisionContext* colCtx, SSList* ssList) {
    s32 n = 0;
    s32 prev = -0x8000;
    u16 at = ssList->head;

    while (at != SS_NULL) {
        SSNode* node = &colCtx->polyNodes.tbl[at];
        s32 minY = sStaticPolyBox[node->polyId].minY;

        if (minY < prev) {
            return -1;
        }
        prev = minY;
        n++;
        at = node->next;
    }
    return n;
}

/**
 * Walks a list, counting for each piece of the cell the polys that reach it (`counts`), and, with `out`, writing them
 * there in the list's order (each piece's from `starts`). Returns the pieces' counts' sum.
 */
static s32 BgCheck_SubWalkList(CollisionContext* colCtx, SSList* ssList, f32 cellMinX, f32 cellMinZ, s32* counts,
                               s16* out, s16* starts) {
    u16 at = ssList->head;
    s32 sum = 0;
    s32 i;

    for (i = 0; i < BGSUB_S * BGSUB_S; i++) {
        counts[i] = 0;
    }
    while (at != SS_NULL) {
        SSNode* node = &colCtx->polyNodes.tbl[at];
        StaticPolyBox* box = &sStaticPolyBox[node->polyId];
        s32 sx;
        s32 sz;

        for (sz = 0; sz < BGSUB_S; sz++) {
            f32 rectMinZ = cellMinZ + sz * sSubD;

            if (((box->maxZ + (BGSUB_MARGIN + 1.0f)) < rectMinZ) ||
                ((rectMinZ + sSubD) < (box->minZ - (BGSUB_MARGIN + 1.0f)))) {
                continue;
            }
            for (sx = 0; sx < BGSUB_S; sx++) {
                f32 rectMinX = cellMinX + sx * sSubW;

                if (((box->maxX + (BGSUB_MARGIN + 1.0f)) < rectMinX) ||
                    ((rectMinX + sSubW) < (box->minX - (BGSUB_MARGIN + 1.0f)))) {
                    continue;
                }
                i = sz * BGSUB_S + sx;
                if (out != NULL) {
                    out[starts[i] + counts[i]] = node->polyId;
                }
                counts[i]++;
                sum++;
            }
        }
        at = node->next;
    }
    return sum;
}

#define BGSUB_UNBUILT 0xFFFE
#define BGSUB_BUDGET 0x18000 // the index's memory, past its table of cells (what's made of it: the cells searched)

static u32 sSubCellCount; // cells made so far
static s16* sSubTop;      // the entries grow down from the memory's end to here, the SubCells up from its start

/**
 * Makes a cell's part of the index, when the short way first comes to the cell (a scene has thousands of cells and a
 * frame's searches are in a few: made at once for all, the index held up a scene's loading by a quarter of a second).
 * Returns its SubCell's number, or BGSUB_NONE: none of its lists is kept, or there's no room left.
 */
static u16 BgCheck_SubBuildCell(CollisionContext* colCtx, s32 c) {
    StaticLookup* lookup = &colCtx->lookupTbl[c];
    s32 len[3];
    s32 words[3];
    s32 counts[3][BGSUB_S * BGSUB_S];
    s32 k;
    s32 i;
    f32 cellMinX;
    f32 cellMinZ;
    s32 cellWords = 0;
    s32 at = 0;
    SubCell* cell;

    sSubCellOf[c] = BGSUB_NONE;
    cellMinX = colCtx->minBounds.x + (c % colCtx->subdivAmount.x) * colCtx->subdivLength.x;
    cellMinZ = colCtx->minBounds.z + (c / (colCtx->subdivAmount.x * colCtx->subdivAmount.y)) * colCtx->subdivLength.z;
    for (k = 0; k < 3; k++) {
        len[k] = BgCheck_SubListLength(colCtx, (SSList*)lookup + k);
        words[k] = 0;
        if (len[k] > 0) {
            words[k] = (len[k] < BGSUB_MIN_LIST)
                           ? (1 + len[k])
                           : (2 + BGSUB_S * BGSUB_S + BgCheck_SubWalkList(colCtx, (SSList*)lookup + k, cellMinX,
                                                                          cellMinZ, counts[k], NULL, NULL));
        }
        cellWords += words[k];
    }
    if ((cellWords == 0) || (cellWords > 0x7FFE) || (sSubCellCount >= BGSUB_UNBUILT)) {
        return BGSUB_NONE;
    }
    // (room for one more SubCell below the entries, and these entries above the SubCells)
    if ((uintptr_t)&sSubCells[sSubCellCount + 1] > (uintptr_t)(sSubTop - cellWords)) {
        return BGSUB_NONE;
    }
    sSubTop -= cellWords;
    cell = &sSubCells[sSubCellCount];
    cell->minX = cellMinX;
    cell->minZ = cellMinZ;
    cell->base = sSubTop - sSubEntries;
    cell->pad = 0;
    for (k = 0; k < 3; k++) {
        s16* e = sSubTop + at;

        if (words[k] == 0) {
            cell->off[k] = BGSUB_NONE;
            continue;
        }
        cell->off[k] = at;
        at += words[k];
        if (len[k] < BGSUB_MIN_LIST) {
            u16 node = ((SSList*)lookup + k)->head;

            *e++ = len[k];
            while (node != SS_NULL) {
                *e++ = colCtx->polyNodes.tbl[node].polyId;
                node = colCtx->polyNodes.tbl[node].next;
            }
        } else {
            s32 sum = 0;

            e[0] = -1;
            for (i = 0; i < BGSUB_S * BGSUB_S; i++) {
                e[1 + i] = sum;
                sum += counts[k][i];
            }
            e[1 + BGSUB_S * BGSUB_S] = sum;
            BgCheck_SubWalkList(colCtx, (SSList*)lookup + k, cellMinX, cellMinZ, counts[k], e + 2 + BGSUB_S * BGSUB_S,
                                e + 1);
        }
    }
    sSubCellOf[c] = sSubCellCount;
    return sSubCellCount++;
}

/**
 * fish-oot: `size` bytes, 16-byte aligned, from the play state's memory for the tables below, or 0 if there isn't that
 * much left (GAME_STATE_ALLOC doesn't check in a retail build: it would give memory that's in use).
 */
static uintptr_t BgCheck_AllocTables(PlayState* play, u32 size) {
    // (30: the most that aligning the arena's end takes, before and after)
    if (THA_GetRemaining(&play->state.tha) < (s32)(size + 30)) {
        return 0;
    }
    return (uintptr_t)GAME_STATE_ALLOC(&play->state, size, "../z_bgcheck.c", __LINE__);
}

/**
 * Sets the index up, empty, if the polys have their records and there's memory for it that the game didn't have (see
 * BgCheck_MakeStaticTables): a table of the lookup's cells, and BGSUB_BUDGET (or what there is) for the cells made.
 */
static void BgCheck_MakeSubIndex(CollisionContext* colCtx, PlayState* play) {
    s32 numLookups = colCtx->subdivAmount.x * colCtx->subdivAmount.y * colCtx->subdivAmount.z;
    u32 tableSize = ALIGN16(numLookups * sizeof(u16));
    u32 size;
    uintptr_t mem;
    s32 c;

    sSubCellOf = NULL;
    if (sStaticPolyBox == NULL) {
        return;
    }
    sSubW = colCtx->subdivLength.x / BGSUB_S;
    sSubD = colCtx->subdivLength.z / BGSUB_S;
    sSubWInv = 1.0f / sSubW;
    sSubDInv = 1.0f / sSubD;
    // (fish-oot: with an Expansion Pak, from the 2 MB more the mod gives Play; without one, none)
    if (osMemSize < 0x800000) {
        return;
    }
    size = tableSize + BGSUB_BUDGET;
    mem = BgCheck_AllocTables(play, size + 15);
    if (mem == 0) {
        return;
    }
    mem = ALIGN16(mem);
    sSubCells = (SubCell*)(mem + tableSize);
    sSubEntries = (s16*)sSubCells;
    sSubTop = (s16*)((mem + size) & ~(uintptr_t)1);
    sSubCellCount = 0;
    sSubCellOf = (u16*)mem;
    for (c = 0; c < numLookups; c++) {
        sSubCellOf[c] = BGSUB_UNBUILT;
    }
}

/**
 * collision-opt: the floor search's short way. A floor question runs through a dozen functions (the cell, its lists,
 * each poly's tests, the triangle test's every case), some 8 KB of code that the rest of the frame has pushed out of
 * the instruction cache by the next question: most of a search's time was fetching its own code. This is the usual
 * search in one small function: the point's cell and piece, the piece's lists (the list walk's tests),
 * the triangle test (StaticPoly_CheckYIntersect's) and the height, all with the same expressions as the long way.
 * Anything else goes the long way: a search this can't answer (a list that isn't kept, a point out of the scene's box
 * or of its piece) returns false with nothing written, for the search as it was.
 */
static s32 BgCheck_RaycastDownFast(CollisionContext* colCtx, u16 xpFlags, CollisionPoly** outPoly, Vec3f* pos,
                                   u32 downChkFlags, f32 chkDist, f32* outY) {
    StaticLookup* lookup;
    SubCell* cell;
    CollisionPoly* polyList;
    CollisionPoly* poly;
    StaticPolyBox* box;
    s16* entries;
    Vec3f* v0;
    Vec3f* v1;
    Vec3f* v2;
    s32 sx;
    s32 sy;
    s32 sz;
    s32 piece;
    s32 k;
    s32 count;
    s32 polyId;
    s32 lists;
    u16 skip;
    u16 id;
    f32 rectMin;
    f32 result;
    f32 yIntersect;
    f32 nx;
    f32 ny;
    f32 nz;
    f32 detv0v1;
    f32 detv1v2;
    f32 detv2v0;
    f32 chkDistSq;
    f32 distToEdgeSq;
    f32 checkY;
    s32 wanted;
    f32 x = pos->x;
    f32 z = pos->z;

    if ((sSubCellOf == NULL) || (sStaticVtxF == NULL) || !(chkDist <= BGSUB_MARGIN) ||
        (colCtx->colHeader->vtxList != sStaticVtxS)) {
        return false;
    }
    // the lists the search walks (BgCheck_RaycastDownStatic)
    wanted = 0;
    if (downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_FLOORS) {
        wanted |= 1;
    }
    if (downChkFlags & (BGCHECK_RAYCAST_DOWN_CHECK_WALLS | BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE)) {
        wanted |= 2;
    }
    if (downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_CEILINGS) {
        wanted |= 4;
    }
    polyList = colCtx->colHeader->polyList;

    // down the cells under the point, as the search's loop: until one has a floor, or below the scene's box
    for (checkY = pos->y;; checkY -= colCtx->subdivLength.y) {
        if (checkY < colCtx->minBounds.y) {
            *outY = BGCHECK_Y_MIN;
            return true;
        }
        // the cell (BgCheck_GetStaticLookup's tests and expressions)
        if ((x < (colCtx->minBounds.x - BGCHECK_SUBDIV_OVERLAP)) || ((colCtx->maxBounds.x + BGCHECK_SUBDIV_OVERLAP) < x) ||
            (checkY < (colCtx->minBounds.y - BGCHECK_SUBDIV_OVERLAP)) ||
            ((colCtx->maxBounds.y + BGCHECK_SUBDIV_OVERLAP) < checkY) ||
            (z < (colCtx->minBounds.z - BGCHECK_SUBDIV_OVERLAP)) || ((colCtx->maxBounds.z + BGCHECK_SUBDIV_OVERLAP) < z)) {
            return false;
        }
        sx = (x - colCtx->minBounds.x) * colCtx->subdivLengthInv.x;
        sy = (checkY - colCtx->minBounds.y) * colCtx->subdivLengthInv.y;
        sz = (z - colCtx->minBounds.z) * colCtx->subdivLengthInv.z;
        if (sx < 0) {
            sx = 0;
        } else if (sx >= colCtx->subdivAmount.x) {
            sx = colCtx->subdivAmount.x - 1;
        }
        if (sy < 0) {
            sy = 0;
        } else if (sy >= colCtx->subdivAmount.y) {
            sy = colCtx->subdivAmount.y - 1;
        }
        if (sz < 0) {
            sz = 0;
        } else if (sz >= colCtx->subdivAmount.z) {
            sz = colCtx->subdivAmount.z - 1;
        }
        k = sx + (sy + sz * colCtx->subdivAmount.y) * colCtx->subdivAmount.x;
        lookup = &colCtx->lookupTbl[k];
        id = sSubCellOf[k];
        if (id == BGSUB_UNBUILT) {
            id = BgCheck_SubBuildCell(colCtx, k);
        }
        lists = wanted;
        if (id == BGSUB_NONE) {
            // (none of its lists kept: an empty cell is passed, as the search passes it; else the search as it was)
            for (k = 0; k < 3; k++) {
                if ((lists & (1 << k)) && (((SSList*)lookup + k)->head != SS_NULL)) {
                    return false;
                }
            }
            continue;
        }
        cell = &sSubCells[id];
        // the point's piece of it
        sx = (s32)((x - cell->minX) * sSubWInv);
        sz = (s32)((z - cell->minZ) * sSubDInv);
        if ((sx < 0) || (sx >= BGSUB_S) || (sz < 0) || (sz >= BGSUB_S)) {
            return false;
        }
        rectMin = cell->minX + sx * sSubW;
        if (!((x >= (rectMin - 0.5f)) && (x <= ((rectMin + sSubW) + 0.5f)))) {
            return false;
        }
        rectMin = cell->minZ + sz * sSubD;
        if (!((z >= (rectMin - 0.5f)) && (z <= ((rectMin + sSubD) + 0.5f)))) {
            return false;
        }
        piece = sz * BGSUB_S + sx;
        // each list the search walks must be kept, or be empty
        for (k = 0; k < 3; k++) {
            if ((lists & (1 << k)) && (cell->off[k] == BGSUB_NONE)) {
                if (((SSList*)lookup + k)->head != SS_NULL) {
                    return false;
                }
                lists &= ~(1 << k);
            }
        }

        result = BGCHECK_Y_MIN;
        for (k = 0; k < 3; k++) {
            if (!(lists & (1 << k))) {
                continue;
            }
            skip = (xpFlags & 7) << 13;
            if ((k != 0) && (downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY)) {
                skip |= STATICPOLY_FACES_DOWN;
            }
            entries = &sSubEntries[cell->base + cell->off[k]];
            if (entries[0] >= 0) {
                count = entries[0];
                entries++;
            } else {
                count = entries[2 + piece] - entries[1 + piece];
                entries += (2 + BGSUB_S * BGSUB_S) + entries[1 + piece];
            }
            for (; count > 0; count--, entries++) {
                polyId = *entries;
                box = &sStaticPolyBox[polyId];
                if (box->flags & skip) {
                    continue;
                }
                if (pos->y < box->minY) {
                    break;
                }
                if (!(((box->minZ - chkDist) <= z) && ((box->maxZ + chkDist) >= z) && ((box->minX - chkDist) <= x) &&
                      ((box->maxX + chkDist) >= x))) {
                    continue;
                }
                // (StaticPoly_CheckYIntersect, for a point the triangle test's determinants take)
                poly = &polyList[polyId];
                ny = COLPOLY_GET_NORMAL(poly->normal.y);
                if (IS_ZERO(ny)) {
                    continue;
                }
                v0 = &sStaticVtxF[COLPOLY_VTX_INDEX(poly->flags_vIA)];
                v1 = &sStaticVtxF[COLPOLY_VTX_INDEX(poly->flags_vIB)];
                v2 = &sStaticVtxF[poly->vIC];
                detv0v1 = ((v0->z - z) * (v1->x - x)) - ((v0->x - x) * (v1->z - z));
                detv1v2 = ((v1->z - z) * (v2->x - x)) - ((v1->x - x) * (v2->z - z));
                detv2v0 = ((v2->z - z) * (v0->x - x)) - ((v2->x - x) * (v0->z - z));
                if (((0.0f >= detv0v1) && (0.0f >= detv1v2) && (0.0f >= detv2v0)) ||
                    ((-0.0f <= detv0v1) && (-0.0f <= detv1v2) && (-0.0f <= detv2v0))) {
                    nx = COLPOLY_GET_NORMAL(poly->normal.x);
                    nz = COLPOLY_GET_NORMAL(poly->normal.z);
                    yIntersect = (f32)((((-nx * x) - (nz * z)) - (f32)poly->dist) / ny);
                } else {
                    // (the rest of the triangle test: near a corner, or, for a poly this flat, near an edge)
                    chkDistSq = SQ(chkDist);
                    if (!((((SQ(v0->z - z) + SQ(v0->x - x)) < chkDistSq) || ((SQ(v1->z - z) + SQ(v1->x - x)) < chkDistSq) ||
                           ((SQ(v2->z - z) + SQ(v2->x - x)) < chkDistSq)) ||
                          ((fabsf(ny) > 0.5f) &&
                           ((Fishmod_PointDistSqToSeg2D(z, x, v0->z, v0->x, v1->z, v1->x, &distToEdgeSq) && (distToEdgeSq < chkDistSq)) ||
                            (Fishmod_PointDistSqToSeg2D(z, x, v1->z, v1->x, v2->z, v2->x, &distToEdgeSq) && (distToEdgeSq < chkDistSq)) ||
                            (Fishmod_PointDistSqToSeg2D(z, x, v2->z, v2->x, v0->z, v0->x, &distToEdgeSq) && (distToEdgeSq < chkDistSq)))))) {
                        continue;
                    }
                    nx = COLPOLY_GET_NORMAL(poly->normal.x);
                    nz = COLPOLY_GET_NORMAL(poly->normal.z);
                    yIntersect = (f32)((((-nx * x) - (nz * z)) - (f32)poly->dist) / ny);
                }
                // if poly is closer to pos without going over
                if (yIntersect < pos->y && result < yIntersect) {
                    result = yIntersect;
                    *outPoly = poly;
                }
            }
        }
        if (result > BGCHECK_Y_MIN) {
            *outY = result;
            return true;
        }
    }
}

/**
 * Locates the closest static poly directly underneath `pos` within `lookup`.
 * returns yIntersect of the closest poly, or `yIntersectMin`
 * stores the pointer of the closest poly to `outPoly`
 */
f32 BgCheck_RaycastDownStatic(StaticLookup* lookup, CollisionContext* colCtx, u16 xpFlags, CollisionPoly** poly,
                              Vec3f* pos, u32 downChkFlags, f32 chkDist, f32 yIntersectMin) {
    f32 yIntersect = yIntersectMin;
    s32 groundChk;

    if (downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_FLOORS) {
        yIntersect = BgCheck_RaycastDownStaticList(colCtx, xpFlags, &lookup->floor, poly, pos, yIntersect, chkDist, 0);
    }

    if ((downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_WALLS) || (downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE)) {
        groundChk = 0;
        if (downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY) {
            groundChk |= BGCHECK_GROUND_CHECK_ON;
        }
        yIntersect =
            BgCheck_RaycastDownStaticList(colCtx, xpFlags, &lookup->wall, poly, pos, yIntersect, chkDist, groundChk);
    }

    if (downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_CEILINGS) {
        groundChk = 0;
        if (downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY) {
            groundChk |= BGCHECK_GROUND_CHECK_ON;
        }
        yIntersect =
            BgCheck_RaycastDownStaticList(colCtx, xpFlags, &lookup->ceiling, poly, pos, yIntersect, chkDist, groundChk);
    }

    return yIntersect;
}

/**
 * Compute wall displacement on `posX` and `posZ`
 * sets `wallPolyPtr` to `poly` if `wallPolyPtr` is NULL or doesn't have `surfaceData[0] & 0x08000000` set
 * returns true if `wallPolyPtr` was changed
 * `invXZlength` is 1 / sqrt( sq(poly.normal.x) + sq(poly.normal.z) )
 */
s32 BgCheck_ComputeWallDisplacement(CollisionContext* colCtx, CollisionPoly* poly, f32* posX, f32* posZ, f32 nx,
                                    UNUSED f32 ny, f32 nz, f32 invXZlength, f32 planeDist, f32 radius,
                                    CollisionPoly** wallPolyPtr) {
    CollisionPoly* wallPoly;
    u32 surfaceData;
    u32 hasFlag27;
    f32 displacement = (radius - planeDist) * invXZlength;

    *posX += displacement * nx;
    *posZ += displacement * nz;

    wallPoly = *wallPolyPtr;
    if (wallPoly == NULL) {
        *wallPolyPtr = poly;
        return true;
    }

    surfaceData = colCtx->colHeader->surfaceTypeList[wallPoly->type].data[1];
    hasFlag27 = surfaceData & 0x08000000 ? 1 : 0;

    if (!hasFlag27) {
        *wallPolyPtr = poly;
        return true;
    }
    return false;
}

/**
 * Performs collision detection on static poly walls within `lookup` on sphere `pos`, `radius`
 * returns true if a collision was detected
 * `outX` `outZ` return the displaced x,z coordinates,
 * `outPoly` returns the pointer to the nearest poly collided with, or NULL
 */
static s32 BgCheck_SphVsStaticWallImplPlain(StaticLookup* lookup, CollisionContext* colCtx, u16 xpFlags, f32* outX,
                                            f32* outZ, Vec3f* pos, f32 radius, CollisionPoly** outPoly) {
    Vec3f resultPos;
    f32 zTemp;
    f32 xTemp;
    f32 planeDist;
    f32 intersect;
    s32 result;
    CollisionPoly* curPoly;
    CollisionPoly* polyList;
    SSNode* curNode;
    f32 invNormalXZ;
    s32 polyId;
    f32 normalXZ;
    f32 nx;
    f32 ny;
    f32 nz;
    STACK_PAD(s32);
    Vec3s* vtxList;
    f32 temp_f16;
    f32 zMin;
    f32 zMax;
    f32 xMin;
    f32 xMax;

    result = false;
    if (lookup->wall.head == SS_NULL) {
        return result;
    }
    resultPos = *pos;

    polyList = colCtx->colHeader->polyList;
    vtxList = colCtx->colHeader->vtxList;
    curNode = &colCtx->polyNodes.tbl[lookup->wall.head];

    while (true) {
        polyId = curNode->polyId;
        curPoly = &polyList[polyId];
        if (pos->y < vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIA)].y &&
            pos->y < vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIB)].y && pos->y < vtxList[curPoly->vIC].y) {
            break;
        }

        // fishmod: the poly's z range (with the radius) first, from its precomputed box: the same test this loop makes
        // below (the same floats), before the plane distance, its square root and division; the same answers
        if ((sStaticPolyBox != NULL) && ((resultPos.z < (sStaticPolyBox[polyId].minZ - radius)) ||
                                         (resultPos.z > (sStaticPolyBox[polyId].maxZ + radius)))) {
            if (curNode->next == SS_NULL) {
                break;
            }
            curNode = &colCtx->polyNodes.tbl[curNode->next];
            continue;
        }

        nx = COLPOLY_GET_NORMAL(curPoly->normal.x);
        ny = COLPOLY_GET_NORMAL(curPoly->normal.y);
        nz = COLPOLY_GET_NORMAL(curPoly->normal.z);
        normalXZ = sqrtf(SQ(nx) + SQ(nz));
        planeDist = Math3D_DistPlaneToPos(nx, ny, nz, curPoly->dist, &resultPos);
        if (radius < fabsf(planeDist) || COLPOLY_VTX_CHECK_FLAGS_ANY(curPoly->flags_vIA, xpFlags)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &colCtx->polyNodes.tbl[curNode->next];
                continue;
            }
        }

        ASSERT(!IS_ZERO(normalXZ), "!IS_ZERO(ac_size)", "../z_bgcheck.c", 2854);

        invNormalXZ = 1.0f / normalXZ;
        temp_f16 = fabsf(nz) * invNormalXZ;
        if (temp_f16 < 0.4f) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &colCtx->polyNodes.tbl[curNode->next];
                continue;
            }
        }

        // compute curPoly zMin/zMax
        zTemp = vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIA)].z;
        zMax = zMin = zTemp;
        zTemp = vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIB)].z;

        if (zTemp < zMin) {
            zMin = zTemp;
        } else if (zMax < zTemp) {
            zMax = zTemp;
        }
        zTemp = vtxList[curPoly->vIC].z;
        if (zTemp < zMin) {
            zMin = zTemp;
        } else if (zTemp > zMax) {
            zMax = zTemp;
        }

        zMin -= radius;
        zMax += radius;

        if (resultPos.z < zMin || resultPos.z > zMax) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &colCtx->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        if (CollisionPoly_CheckZIntersectApprox(curPoly, vtxList, resultPos.x, pos->y, &intersect)) {
            f32 zIntersectDist = intersect - resultPos.z;

            if (fabsf(zIntersectDist) <= radius / temp_f16) {
                if (zIntersectDist * nz <= 4.0f) {
                    BgCheck_ComputeWallDisplacement(colCtx, curPoly, &resultPos.x, &resultPos.z, nx, ny, nz,
                                                    invNormalXZ, planeDist, radius, outPoly);
                    result = true;
                }
            }
        }
        if (curNode->next == SS_NULL) {
            break;
        }
        curNode = &colCtx->polyNodes.tbl[curNode->next];
    }

    curNode = &colCtx->polyNodes.tbl[lookup->wall.head];

    while (true) {
        polyId = curNode->polyId;
        curPoly = &polyList[polyId];
        if (pos->y < vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIA)].y &&
            pos->y < vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIB)].y && pos->y < vtxList[curPoly->vIC].y) {
            break;
        }

        // fishmod: as the first pass, with the x range
        if ((sStaticPolyBox != NULL) && ((resultPos.x < (sStaticPolyBox[polyId].minX - radius)) ||
                                         ((sStaticPolyBox[polyId].maxX + radius) < resultPos.x))) {
            if (curNode->next == SS_NULL) {
                break;
            }
            curNode = &colCtx->polyNodes.tbl[curNode->next];
            continue;
        }

        nx = COLPOLY_GET_NORMAL(curPoly->normal.x);
        ny = COLPOLY_GET_NORMAL(curPoly->normal.y);
        nz = COLPOLY_GET_NORMAL(curPoly->normal.z);
        normalXZ = sqrtf(SQ(nx) + SQ(nz));
        planeDist = Math3D_DistPlaneToPos(nx, ny, nz, curPoly->dist, &resultPos);
        if (radius < fabsf(planeDist) || COLPOLY_VTX_CHECK_FLAGS_ANY(curPoly->flags_vIA, xpFlags)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &colCtx->polyNodes.tbl[curNode->next];
                continue;
            }
        }

        ASSERT(!IS_ZERO(normalXZ), "!IS_ZERO(ac_size)", "../z_bgcheck.c", 2964);

        invNormalXZ = 1.0f / normalXZ;
        temp_f16 = fabsf(nx) * invNormalXZ;
        if (temp_f16 < 0.4f) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &colCtx->polyNodes.tbl[curNode->next];
                continue;
            }
        }

        // compute curPoly xMin/xMax
        xTemp = vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIA)].x;
        xMax = xMin = xTemp;
        xTemp = vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIB)].x;

        if (xTemp < xMin) {
            xMin = xTemp;
        } else if (xMax < xTemp) {
            xMax = xTemp;
        }
        xTemp = vtxList[curPoly->vIC].x;
        if (xTemp < xMin) {
            xMin = xTemp;
        } else if (xMax < xTemp) {
            xMax = xTemp;
        }

        xMin -= radius;
        xMax += radius;

        if (resultPos.x < xMin || xMax < resultPos.x) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &colCtx->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        if (CollisionPoly_CheckXIntersectApprox(curPoly, vtxList, pos->y, resultPos.z, &intersect)) {
            f32 xIntersectDist = intersect - resultPos.x;

            if (fabsf(xIntersectDist) <= radius / temp_f16) {
                if (xIntersectDist * nx <= 4.0f) {
                    BgCheck_ComputeWallDisplacement(colCtx, curPoly, &resultPos.x, &resultPos.z, nx, ny, nz,
                                                    invNormalXZ, planeDist, radius, outPoly);
                    result = true;
                }
            }
        }
        if (curNode->next == SS_NULL) {
            break;
        }
        curNode = &colCtx->polyNodes.tbl[curNode->next];
    }

    *outX = resultPos.x;
    *outZ = resultPos.z;
    return result;
}

/*
 * collision-opt: the wall search from the polys' records (StaticPolyBox): the same walls tested with the same floats in
 * the same order, so the same answers; what changed is what a wall passed over costs.
 * - Below the cell's walls (the list is sorted by lowest vertex): the record's minY, one load, where the poly and its
 *   three vertices were read (below all three exactly when below the lowest).
 * - The flags that exclude a wall and the steepness that each pass skips (fabsf(nz) or fabsf(nx) times 1 / the
 *   normal's length across the ground, under 0.4) from the record's flags, before the plane distance: tests with no
 *   effects, so their order doesn't change which walls are passed over.
 * - 1 / that length from the record (made with the same expressions at BgCheck_Allocate) instead of a square root and
 *   a division for each wall reached.
 * - The poly's z (x) range with the radius, tested a second time from its vertices, now only once (from the record:
 *   the same 16-bit values less or plus the same radius, compared the same way).
 * Without the records, or in a scene with a wall whose normal has no length across the ground (the search's own
 * arithmetic goes through infinities there), the search as it was (BgCheck_SphVsStaticWallImplPlain).
 */
static s32 sWallRecordsUsable;

static s32 BgCheck_SphVsStaticWallImpl(StaticLookup* lookup, CollisionContext* colCtx, u16 xpFlags, f32* outX,
                                       f32* outZ, Vec3f* pos, f32 radius, CollisionPoly** outPoly) {
    Vec3f resultPos;
    f32 planeDist;
    f32 intersect;
    s32 result;
    CollisionPoly* curPoly;
    CollisionPoly* polyList;
    SSNode* nodeTbl;
    SSNode* curNode;
    StaticPolyBox* box;
    f32 invNormalXZ;
    f32 ratio;
    f32 nx;
    f32 ny;
    f32 nz;
    Vec3s* vtxList;
    u16 skipFlags;

    if ((sStaticPolyBox == NULL) || !sWallRecordsUsable) {
        return BgCheck_SphVsStaticWallImplPlain(lookup, colCtx, xpFlags, outX, outZ, pos, radius, outPoly);
    }
    result = false;
    if (lookup->wall.head == SS_NULL) {
        return result;
    }
    resultPos = *pos;

    polyList = colCtx->colHeader->polyList;
    vtxList = colCtx->colHeader->vtxList;
    nodeTbl = colCtx->polyNodes.tbl;

    // the z pass
    skipFlags = ((xpFlags & 7) << 13) | STATICPOLY_STEEP_FOR_Z;
    curNode = &nodeTbl[lookup->wall.head];
    while (true) {
        box = &sStaticPolyBox[curNode->polyId];
        if (pos->y < box->minY) {
            break;
        }
        if (!((resultPos.z < (box->minZ - radius)) || (resultPos.z > (box->maxZ + radius)) ||
              (box->flags & skipFlags))) {
            curPoly = &polyList[curNode->polyId];
            nx = COLPOLY_GET_NORMAL(curPoly->normal.x);
            ny = COLPOLY_GET_NORMAL(curPoly->normal.y);
            nz = COLPOLY_GET_NORMAL(curPoly->normal.z);
            planeDist = Math3D_DistPlaneToPos(nx, ny, nz, curPoly->dist, &resultPos);
            if (!(radius < fabsf(planeDist))) {
                invNormalXZ = box->invNormalXZ;
                ratio = fabsf(nz) * invNormalXZ;
                if (CollisionPoly_CheckZIntersectApprox(curPoly, vtxList, resultPos.x, pos->y, &intersect)) {
                    f32 zIntersectDist = intersect - resultPos.z;

                    if (fabsf(zIntersectDist) <= radius / ratio) {
                        if (zIntersectDist * nz <= 4.0f) {
                            BgCheck_ComputeWallDisplacement(colCtx, curPoly, &resultPos.x, &resultPos.z, nx, ny, nz,
                                                            invNormalXZ, planeDist, radius, outPoly);
                            result = true;
                        }
                    }
                }
            }
        }
        if (curNode->next == SS_NULL) {
            break;
        }
        curNode = &nodeTbl[curNode->next];
    }

    // the x pass
    skipFlags = ((xpFlags & 7) << 13) | STATICPOLY_STEEP_FOR_X;
    curNode = &nodeTbl[lookup->wall.head];
    while (true) {
        box = &sStaticPolyBox[curNode->polyId];
        if (pos->y < box->minY) {
            break;
        }
        if (!((resultPos.x < (box->minX - radius)) || ((box->maxX + radius) < resultPos.x) ||
              (box->flags & skipFlags))) {
            curPoly = &polyList[curNode->polyId];
            nx = COLPOLY_GET_NORMAL(curPoly->normal.x);
            ny = COLPOLY_GET_NORMAL(curPoly->normal.y);
            nz = COLPOLY_GET_NORMAL(curPoly->normal.z);
            planeDist = Math3D_DistPlaneToPos(nx, ny, nz, curPoly->dist, &resultPos);
            if (!(radius < fabsf(planeDist))) {
                invNormalXZ = box->invNormalXZ;
                ratio = fabsf(nx) * invNormalXZ;
                if (CollisionPoly_CheckXIntersectApprox(curPoly, vtxList, pos->y, resultPos.z, &intersect)) {
                    f32 xIntersectDist = intersect - resultPos.x;

                    if (fabsf(xIntersectDist) <= radius / ratio) {
                        if (xIntersectDist * nx <= 4.0f) {
                            BgCheck_ComputeWallDisplacement(colCtx, curPoly, &resultPos.x, &resultPos.z, nx, ny, nz,
                                                            invNormalXZ, planeDist, radius, outPoly);
                            result = true;
                        }
                    }
                }
            }
        }
        if (curNode->next == SS_NULL) {
            break;
        }
        curNode = &nodeTbl[curNode->next];
    }

    *outX = resultPos.x;
    *outZ = resultPos.z;
    return result;
}

/*
 * fishmod: the scene's wall answers kept for questions asked again exactly (an actor standing still or pressed against
 * a wall asks the same one every frame), like the floor's (sFloorCache): the static part of a wall test depends only on
 * its inputs (the cell, the sphere, the flags and the wall already found, which decides between two) while the scene's
 * collision stays as it was made. Emptied with the floor's (a new generation). The answer: the result, the place pushed
 * out to (written whenever the cell has walls, hit or not) and the wall.
 */
#define WALL_CACHE_SIZE 32
typedef struct {
    StaticLookup* lookup;
    CollisionPoly* inPoly;
    u32 px;
    u32 py;
    u32 pz;
    u32 radius;
    u16 xpFlags;
    u16 gen;
    s16 result;
    s16 wrote;
    u32 outX;
    u32 outZ;
    CollisionPoly* outPoly;
} WallCacheEntry;
static WallCacheEntry sWallCache[WALL_CACHE_SIZE];

/*
 * fishmod (frames11): a clearance bound for the scene's wall tests. After a test of a cell that found no wall, how far
 * the position could move before any of the cell's walls could pass the test's rejections (each wall's z range for the
 * first pass and x range for the second, or its plane distance: each changes by no more than the distance moved).
 * Within that (less the radius and a margin), the answer is certainly "no wall" again: the place unchanged, the poly
 * untouched, false, without walking the list. Every wall in the cell counts, whatever its height or flags (more than
 * the test looks at: the bound only gets smaller). Emptied with the floor cache (a new generation). The exact answers:
 * fishmod/tools/collog.sh compares the collision logs with FISHMOD_NO_WALLCLEAR.
 * (Off since frames13, only built with FISHMOD_WALLCLEAR: on the console it cost more than it saved. With it alone
 * left out of frames11, the CPU's update was 1.3 ms less and the visible hitches 19% instead of 28-31%: its
 * measurement of every wall in a cell, and the misses of the table, outweighed the walks it skipped.)
 */
#ifdef FISHMOD_WALLCLEAR
#define WALL_CLEAR_SIZE 64
typedef struct {
    StaticLookup* lookup;
    f32 x;
    f32 y;
    f32 z;
    f32 clear; // (distance from the wall's rejections at the anchor, the radius not taken off: see WallClear_Measure)
    u16 gen;
    u8 misses;
} WallClear;
static WallClear sWallClear[WALL_CLEAR_SIZE];

/** The least, over the cell's walls, of how far each stays rejected by both passes' tests (the radius not counted). */
static f32 WallClear_Measure(StaticLookup* lookup, CollisionContext* colCtx, Vec3f* pos) {
    CollisionPoly* polyList = colCtx->colHeader->polyList;
    SSNode* curNode = &colCtx->polyNodes.tbl[lookup->wall.head];
    f32 clear = 1.0e9f;

    while (true) {
        s32 polyId = curNode->polyId;
        CollisionPoly* curPoly = &polyList[polyId];
        StaticPolyBox* box = &sStaticPolyBox[polyId];
        f32 nx = COLPOLY_GET_NORMAL(curPoly->normal.x);
        f32 ny = COLPOLY_GET_NORMAL(curPoly->normal.y);
        f32 nz = COLPOLY_GET_NORMAL(curPoly->normal.z);
        f32 plane = fabsf(Math3D_DistPlaneToPos(nx, ny, nz, curPoly->dist, pos));
        f32 sepZ = MAX(box->minZ - pos->z, pos->z - box->maxZ);
        f32 sepX = MAX(box->minX - pos->x, pos->x - box->maxX);
        f32 normalXZ = sqrtf(SQ(nx) + SQ(nz));
        f32 pass1 = MAX(sepZ, plane);
        f32 pass2 = MAX(sepX, plane);

        // (a wall too far from facing z, or x, never passes that pass: as the test's 0.4)
        if ((normalXZ > 0.0f) && ((fabsf(nz) / normalXZ) < 0.39f)) {
            pass1 = 1.0e9f;
        }
        if ((normalXZ > 0.0f) && ((fabsf(nx) / normalXZ) < 0.39f)) {
            pass2 = 1.0e9f;
        }
        clear = MIN(clear, MIN(pass1, pass2));
        if (curNode->next == SS_NULL) {
            break;
        }
        curNode = &colCtx->polyNodes.tbl[curNode->next];
    }
    return clear;
}
#endif

s32 BgCheck_SphVsStaticWall(StaticLookup* lookup, CollisionContext* colCtx, u16 xpFlags, f32* outX, f32* outZ,
                            Vec3f* pos, f32 radius, CollisionPoly** outPoly) {
#ifdef FISHMOD_WALLCLEAR
    WallClear* c = &sWallClear[((u32)lookup >> 2) & (WALL_CLEAR_SIZE - 1)];

    if ((sStaticPolyBox != NULL) && (lookup->wall.head != SS_NULL) && (c->gen == sFloorCacheGen) &&
        (c->lookup == lookup)) {
        f32 d = sqrtf(SQ(pos->x - c->x) + SQ(pos->y - c->y) + SQ(pos->z - c->z));

        // (the normals' length is 1 to 1 part in 30,000; 1.001 and a unit cover it and the tests' rounding)
        if ((d * 1.001f + radius + 1.0f) < c->clear) {
            *outX = pos->x;
            *outZ = pos->z;
            return false;
        }
    }
#endif
    {
    u32 px = FloorCache_Bits(pos->x);
    u32 py = FloorCache_Bits(pos->y);
    u32 pz = FloorCache_Bits(pos->z);
    u32 r = FloorCache_Bits(radius);
    u32 h = (px * 0x9E3779B1u) ^ (pz * 0x85EBCA77u) ^ (py * 0xC2B2AE3Du) ^
            ((r + xpFlags + (u32)lookup + (u32)*outPoly) * 0x27D4EB2Fu);
    WallCacheEntry* e = &sWallCache[(h >> 27) & (WALL_CACHE_SIZE - 1)];
    u32 inX = FloorCache_Bits(*outX);
    u32 inZ = FloorCache_Bits(*outZ);
    CollisionPoly* inPoly = *outPoly;
    s32 result;

    // (not when the poly given is a moving platform's: its place in that list can hold another poly by now, and the
    // answer depends on the poly's type)
    if ((e->gen == sFloorCacheGen) && (e->lookup == lookup) && (e->inPoly == inPoly) && (e->px == px) &&
        (e->py == py) && (e->pz == pz) && (e->radius == r) && (e->xpFlags == xpFlags) &&
        (((u32)inPoly - (u32)colCtx->dyna.polyList) >= (colCtx->dyna.polyListMax * sizeof(CollisionPoly)))) {
        if (e->wrote) {
            FloorCacheBits b;

            b.w = e->outX;
            *outX = b.f;
            b.w = e->outZ;
            *outZ = b.f;
        }
        *outPoly = e->outPoly;
        return e->result;
    }
    result = BgCheck_SphVsStaticWallImpl(lookup, colCtx, xpFlags, outX, outZ, pos, radius, outPoly);
    e->gen = sFloorCacheGen;
    e->lookup = lookup;
    e->inPoly = inPoly;
    e->px = px;
    e->py = py;
    e->pz = pz;
    e->radius = r;
    e->xpFlags = xpFlags;
    e->result = result;
    // (whether it wrote the place: the cell has walls, or the value changed; a write of the same value is the same)
    e->wrote = (lookup->wall.head != SS_NULL) || (FloorCache_Bits(*outX) != inX) || (FloorCache_Bits(*outZ) != inZ);
    e->outX = FloorCache_Bits(*outX);
    e->outZ = FloorCache_Bits(*outZ);
    e->outPoly = *outPoly;
#ifdef FISHMOD_WALLCLEAR
    // nothing found: how far from here nothing can be (at most every 4th time for a cell that keeps missing)
    if (!result && (sStaticPolyBox != NULL) && (lookup->wall.head != SS_NULL) &&
        ((c->gen != sFloorCacheGen) || (c->lookup != lookup) || ((++c->misses & 3) == 0))) {
        c->lookup = lookup;
        c->gen = sFloorCacheGen;
        c->x = pos->x;
        c->y = pos->y;
        c->z = pos->z;
        c->clear = WallClear_Measure(lookup, colCtx, pos);
    }
#endif
    return result;
    }
}

/**
 * Tests for collision with a static poly ceiling
 * returns true if a collision occurs, else false
 * `outPoly` returns the poly collided with
 * `outY` returns the y coordinate needed to not collide with `outPoly`
 */
s32 BgCheck_CheckStaticCeiling(StaticLookup* lookup, u16 xpFlags, CollisionContext* colCtx, f32* outY, Vec3f* pos,
                               f32 checkHeight, CollisionPoly** outPoly) {
    s32 result = false;
    STACK_PAD(s32);
    CollisionPoly* curPoly;
    CollisionPoly* polyList;
    f32 ceilingY;
    Vec3s* vtxList;
    SSNode* curNode;
    s32 curPolyId;

    if (lookup->ceiling.head == SS_NULL) {
        return false;
    }
    curNode = &colCtx->polyNodes.tbl[lookup->ceiling.head];
    polyList = colCtx->colHeader->polyList;
    vtxList = colCtx->colHeader->vtxList;

    *outY = pos->y;

    while (true) {
        f32 intersectDist;
        f32 ny;

        curPolyId = curNode->polyId;
        // collision-opt: the flags from the poly's record (its flags_vIA's bits 0xE000), so a poly passed over costs
        // its record's cache line, not the poly's as well
        if (COLPOLY_VTX_CHECK_FLAGS_ANY((sStaticPolyBox != NULL) ? sStaticPolyBox[curPolyId].flags
                                                                 : colCtx->colHeader->polyList[curPolyId].flags_vIA,
                                        xpFlags)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &colCtx->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        curPoly = &polyList[curPolyId];

        // fishmod: the poly's box first, as the floor search (CheckYIntersectApprox2's own first test, within 1.0f)
        if ((sStaticPolyBox != NULL) && !(((sStaticPolyBox[curPolyId].minZ - 1.0f) <= pos->z) &&
                                          ((sStaticPolyBox[curPolyId].maxZ + 1.0f) >= pos->z) &&
                                          ((sStaticPolyBox[curPolyId].minX - 1.0f) <= pos->x) &&
                                          ((sStaticPolyBox[curPolyId].maxX + 1.0f) >= pos->x))) {
            // (missed: on to the next)
        } else if (StaticPoly_CheckYIntersect(colCtx, curPolyId, pos->x, pos->z, &ceilingY, 300.0f, 1.0f)) {
            intersectDist = ceilingY - *outY;
            ny = COLPOLY_GET_NORMAL(curPoly->normal.y);

            if (intersectDist > 0.0f && intersectDist < checkHeight && intersectDist * ny <= 0) {
                *outY = ceilingY - checkHeight;
                *outPoly = curPoly;
                result = true;
            }
        }
        if (curNode->next == SS_NULL) {
            break;
        } else {
            curNode = &colCtx->polyNodes.tbl[curNode->next];
            continue;
        }
    }
    return result;
}

/**
 * collision-opt: whether CollisionPoly_LineVsPoly certainly returns false for this poly and line, by its record alone.
 * It returns true only for a point P of the line (where it crosses the poly's plane: posA + (posB - posA) * ratio,
 * ratio in [0, 1]) that one of its projections takes, and each projection starts with the triangle's box widened by
 * chkDist (Math3D_CirSquareVsTriSquare): the x projection needs P.z in the box, the y projection P.x and P.z, the z
 * projection P.x. P is within the line's own range on each axis but for the rounding of a few operations, far under
 * a unit: so if the line's x and z ranges, widened by chkDist + 1, leave out every projection the poly can be taken by,
 * the test can't be true (and its other output, the plane's crossing point, is only read when it is).
 */
static s32 BgCheck_LineMissesPoly(StaticPolyBox* box, u16 flags, Vec3f* posA, Vec3f* posB, f32 chkDist) {
    f32 margin = chkDist + 1.0f;
    f32 lo;
    f32 hi;
    s32 xIn;
    s32 zIn;

    if (posA->x < posB->x) {
        lo = posA->x;
        hi = posB->x;
    } else {
        lo = posB->x;
        hi = posA->x;
    }
    xIn = !((hi < (box->minX - margin)) || ((box->maxX + margin) < lo));
    if (posA->z < posB->z) {
        lo = posA->z;
        hi = posB->z;
    } else {
        lo = posB->z;
        hi = posA->z;
    }
    zIn = !((hi < (box->minZ - margin)) || ((box->maxZ + margin) < lo));

    if ((flags & STATICPOLY_LINE_X) && zIn) {
        return false;
    }
    if ((flags & STATICPOLY_LINE_Y) && xIn && zIn) {
        return false;
    }
    if ((flags & STATICPOLY_LINE_Z) && xIn) {
        return false;
    }
    return true;
}

/**
 * Tests if line `posA` to `posB` intersects with a static poly in list `ssList`. Uses polyCheckTbl
 * returns true if such a poly exists, else false
 * `outPoly` returns the pointer of the poly intersected
 * `posB` and `outPos` returns the point of intersection with `outPoly`
 * `outDistSq` returns the squared distance from `posA` to the point of intersect
 */
s32 BgCheck_CheckLineAgainstSSList(SSList* ssList, CollisionContext* colCtx, u16 xpFlags1, u16 xpFlags2, Vec3f* posA,
                                   Vec3f* posB, Vec3f* outPos, CollisionPoly** outPoly, f32* outDistSq, f32 chkDist,
                                   s32 bccFlags) {
    SSNode* curNode;
    u8* checkedPoly;
    Vec3f polyIntersect;
    CollisionPoly* polyList;
    CollisionPoly* curPoly;
    s32 result;
    f32 minY;
    f32 distSq;

    result = false;
    polyList = colCtx->colHeader->polyList;
    if (ssList->head == SS_NULL) {
        return result;
    }

    curNode = &colCtx->polyNodes.tbl[ssList->head];
    while (true) {
        s16 polyId = curNode->polyId;
        // collision-opt: the flags and the lowest vertex from the poly's record (the same bits, the same 16-bit y; the
        // polys where CollisionPoly_GetMinY gives another, its @bug, still ask it), so a poly passed over costs its
        // record, not the poly and its three vertices as well
        u16 polyFlags = (sStaticPolyBox != NULL) ? sStaticPolyBox[polyId].flags : polyList[polyId].flags_vIA;

        checkedPoly = &colCtx->polyNodes.polyCheckTbl[polyId];

        if (*checkedPoly == sPolyCheckStamp || COLPOLY_VTX_CHECK_FLAGS_ANY(polyFlags, xpFlags1) ||
            !(xpFlags2 == 0 || COLPOLY_VTX_CHECK_FLAGS_ANY(polyFlags, xpFlags2))) {

            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &colCtx->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        *checkedPoly = sPolyCheckStamp;
        curPoly = &polyList[polyId];
        minY = ((sStaticPolyBox != NULL) && !(polyFlags & STATICPOLY_GETMINY_DIFFERS))
                   ? sStaticPolyBox[polyId].minY
                   : CollisionPoly_GetMinY(curPoly, colCtx->colHeader->vtxList);
        if (posA->y < minY && posB->y < minY) {
            break;
        }
        // collision-opt: a poly the line can't touch, by its record, isn't tested (see BgCheck_LineMissesPoly)
        if ((sStaticPolyBox != NULL) && BgCheck_LineMissesPoly(&sStaticPolyBox[polyId], polyFlags, posA, posB, chkDist)) {
            if (curNode->next == SS_NULL) {
                break;
            }
            curNode = &colCtx->polyNodes.tbl[curNode->next];
            continue;
        }
        if (CollisionPoly_LineVsPoly(curPoly, colCtx->colHeader->vtxList, posA, posB, &polyIntersect,
                                     (bccFlags & BGCHECK_CHECK_ONE_FACE) != 0, chkDist)) {
            distSq = Math3D_Vec3fDistSq(posA, &polyIntersect);
            if (distSq < *outDistSq) {

                *outDistSq = distSq;
                *outPos = polyIntersect;
                *posB = polyIntersect;
                *outPoly = curPoly;
                result = true;
            }
        }
        if (curNode->next == SS_NULL) {
            break;
        }
        curNode = &colCtx->polyNodes.tbl[curNode->next];
    }
    return result;
}

/**
 * collision-opt: whether `lookup` has any of the lists BgCheck_CheckLineInSubdivision would test for `bccFlags`
 */
static s32 BgCheck_LookupHasLineLists(StaticLookup* lookup, u32 bccFlags) {
    return ((bccFlags & BGCHECK_CHECK_FLOOR) && (lookup->floor.head != SS_NULL)) ||
           ((bccFlags & BGCHECK_CHECK_WALL) && (lookup->wall.head != SS_NULL)) ||
           ((bccFlags & BGCHECK_CHECK_CEILING) && (lookup->ceiling.head != SS_NULL));
}

/**
 * Tests if line `posA` to `posB` intersects with a static poly in `lookup`. Uses polyCheckTbl
 * returns true if such a poly exists, else false
 * `outPoly` returns the pointer of the poly intersected
 * `posB` and `outPos` returns the point of intersection with `outPoly`
 * `outDistSq` returns the squared distance from `posA` to the point of intersect
 */
s32 BgCheck_CheckLineInSubdivision(StaticLookup* lookup, CollisionContext* colCtx, u16 xpFlags1, u16 xpFlags2,
                                   Vec3f* posA, Vec3f* posB, Vec3f* outPos, CollisionPoly** outPoly, f32 chkDist,
                                   f32* outDistSq, u32 bccFlags) {
    s32 result = false;

    if ((bccFlags & BGCHECK_CHECK_FLOOR) && lookup->floor.head != SS_NULL) {
        if (BgCheck_CheckLineAgainstSSList(&lookup->floor, colCtx, xpFlags1, xpFlags2, posA, posB, outPos, outPoly,
                                           outDistSq, chkDist, bccFlags)) {
            result = true;
        }
    }

    if ((bccFlags & BGCHECK_CHECK_WALL) && lookup->wall.head != SS_NULL) {
        if (BgCheck_CheckLineAgainstSSList(&lookup->wall, colCtx, xpFlags1, xpFlags2, posA, posB, outPos, outPoly,
                                           outDistSq, chkDist, bccFlags)) {
            result = true;
        }
    }

    if ((bccFlags & BGCHECK_CHECK_CEILING) && lookup->ceiling.head != SS_NULL) {
        if (BgCheck_CheckLineAgainstSSList(&lookup->ceiling, colCtx, xpFlags1, xpFlags2, posA, posB, outPos, outPoly,
                                           outDistSq, chkDist, bccFlags)) {
            result = true;
        }
    }
    return result;
}

/**
 * Get first static poly intersecting sphere `center` `radius` from list `node`
 * returns true if any poly intersects the sphere, else returns false
 * `outPoly` returns the pointer of the first poly found that intersects
 */
s32 BgCheck_SphVsFirstStaticPolyList(SSNode* node, u16 xpFlags, CollisionContext* colCtx, Vec3f* center, f32 radius,
                                     CollisionPoly** outPoly) {
    CollisionPoly* polyList = colCtx->colHeader->polyList;
    Vec3s* vtxList = colCtx->colHeader->vtxList;

    while (true) {
        STACK_PAD(s16);
        s16 curPolyId = node->polyId;
        CollisionPoly* curPoly = &polyList[curPolyId];

        // collision-opt: the flags and the lowest vertex from the poly's record, as the line test
        if (sStaticPolyBox != NULL) {
            if (COLPOLY_VTX_CHECK_FLAGS_ANY(sStaticPolyBox[curPolyId].flags, xpFlags)) {
                if (node->next == SS_NULL) {
                    break;
                } else {
                    node = &colCtx->polyNodes.tbl[node->next];
                    continue;
                }
            }
            // (below all three exactly when below the lowest)
            if (center->y + radius < sStaticPolyBox[curPolyId].minY) {
                break;
            }
        } else {
            if (COLPOLY_VTX_CHECK_FLAGS_ANY(colCtx->colHeader->polyList[curPolyId].flags_vIA, xpFlags)) {
                if (node->next == SS_NULL) {
                    break;
                } else {
                    node = &colCtx->polyNodes.tbl[node->next];
                    continue;
                }
            }

            if (center->y + radius < vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIA)].y &&
                center->y + radius < vtxList[COLPOLY_VTX_INDEX(curPoly->flags_vIB)].y &&
                center->y + radius < vtxList[curPoly->vIC].y) {
                break;
            }
        }

        if (CollisionPoly_SphVsPoly(curPoly, vtxList, center, radius)) {
            *outPoly = curPoly;
            return true;
        }
        if (node->next == SS_NULL) {
            break;
        }
        node = &colCtx->polyNodes.tbl[node->next];
    }
    return false;
}

/**
 * Get first static poly intersecting sphere `center` `radius` within `lookup`
 * returns true if any poly intersects the sphere, else false
 * `outPoly` returns the first poly found that intersects
 */
s32 BgCheck_SphVsFirstStaticPoly(StaticLookup* lookup, u16 xpFlags, CollisionContext* colCtx, Vec3f* center, f32 radius,
                                 CollisionPoly** outPoly, u16 bciFlags) {
    if (lookup->floor.head != SS_NULL && !(bciFlags & BGCHECK_IGNORE_FLOOR) &&
        BgCheck_SphVsFirstStaticPolyList(&colCtx->polyNodes.tbl[lookup->floor.head], xpFlags, colCtx, center, radius,
                                         outPoly)) {
        return true;
    }

    if (lookup->wall.head != SS_NULL && !(bciFlags & BGCHECK_IGNORE_WALL) &&
        BgCheck_SphVsFirstStaticPolyList(&colCtx->polyNodes.tbl[lookup->wall.head], xpFlags, colCtx, center, radius,
                                         outPoly)) {
        return true;
    }

    if (lookup->ceiling.head != SS_NULL && !(bciFlags & BGCHECK_IGNORE_CEILING) &&
        BgCheck_SphVsFirstStaticPolyList(&colCtx->polyNodes.tbl[lookup->ceiling.head], xpFlags, colCtx, center, radius,
                                         outPoly)) {
        return true;
    }

    return false;
}

/**
 * Get StaticLookup from `pos`
 * Does not return NULL
 */
StaticLookup* BgCheck_GetNearestStaticLookup(CollisionContext* colCtx, StaticLookup* lookupTbl, Vec3f* pos) {
    Vec3i sector;
    s32 subdivAmountX;

    BgCheck_GetStaticLookupIndicesFromPos(colCtx, pos, &sector);
    subdivAmountX = colCtx->subdivAmount.x;
    return (sector.z * subdivAmountX) * colCtx->subdivAmount.y + lookupTbl + sector.x + sector.y * subdivAmountX;
}

/**
 * Get StaticLookup from `pos`
 * Returns NULL if just outside the mesh bounding box
 */
StaticLookup* BgCheck_GetStaticLookup(CollisionContext* colCtx, StaticLookup* lookupTbl, Vec3f* pos) {
    Vec3i sector;
    s32 subdivAmountX;

    if (!BgCheck_PosInStaticBoundingBox(colCtx, pos)) {
        return NULL;
    }
    BgCheck_GetStaticLookupIndicesFromPos(colCtx, pos, &sector);
    subdivAmountX = colCtx->subdivAmount.x;
    return (sector.z * subdivAmountX) * colCtx->subdivAmount.y + lookupTbl + sector.x + sector.y * subdivAmountX;
}

/**
 * Get StaticLookup subdivision indices from `pos`
 * `sector` returns the subdivision x,y,z indices containing or is nearest to `pos`
 */
void BgCheck_GetStaticLookupIndicesFromPos(CollisionContext* colCtx, Vec3f* pos, Vec3i* sector) {
    sector->x = (pos->x - colCtx->minBounds.x) * colCtx->subdivLengthInv.x;
    sector->y = (pos->y - colCtx->minBounds.y) * colCtx->subdivLengthInv.y;
    sector->z = (pos->z - colCtx->minBounds.z) * colCtx->subdivLengthInv.z;

    if (sector->x < 0) {
        sector->x = 0;
    } else if (sector->x >= colCtx->subdivAmount.x) {
        sector->x = colCtx->subdivAmount.x - 1;
    }

    if (sector->y < 0) {
        sector->y = 0;
    } else if (sector->y >= colCtx->subdivAmount.y) {
        sector->y = colCtx->subdivAmount.y - 1;
    }

    if (sector->z < 0) {
        sector->z = 0;
    } else if (sector->z >= colCtx->subdivAmount.z) {
        sector->z = colCtx->subdivAmount.z - 1;
    }
}

/**
 * Get negative bias subdivision indices
 * decrements indices if `pos` is within BGCHECK_SUBDIV_OVERLAP units of the negative subdivision boundary
 * `sx`, `sy`, `sz` returns the subdivision x, y, z indices
 */
void BgCheck_GetSubdivisionMinBounds(CollisionContext* colCtx, Vec3f* pos, s32* sx, s32* sy, s32* sz) {
    f32 dx = pos->x - colCtx->minBounds.x;
    f32 dy = pos->y - colCtx->minBounds.y;
    f32 dz = pos->z - colCtx->minBounds.z;

    *sx = dx * colCtx->subdivLengthInv.x;
    *sy = dy * colCtx->subdivLengthInv.y;
    *sz = dz * colCtx->subdivLengthInv.z;

    if (((s32)dx % (s32)colCtx->subdivLength.x < BGCHECK_SUBDIV_OVERLAP) && (*sx > 0)) {
        *sx -= 1;
    }

    if (((s32)dy % (s32)colCtx->subdivLength.y < BGCHECK_SUBDIV_OVERLAP) && (*sy > 0)) {
        *sy -= 1;
    }

    if (((s32)dz % (s32)colCtx->subdivLength.z < BGCHECK_SUBDIV_OVERLAP) && (*sz > 0)) {
        *sz -= 1;
    }
}

/**
 * Get positive bias subdivision indices
 * increments indices if `pos` is within BGCHECK_SUBDIV_OVERLAP units of the positive subdivision boundary
 * `sx`, `sy`, `sz` returns the subdivision x, y, z indices
 */
void BgCheck_GetSubdivisionMaxBounds(CollisionContext* colCtx, Vec3f* pos, s32* sx, s32* sy, s32* sz) {
    f32 dx = pos->x - colCtx->minBounds.x;
    f32 dy = pos->y - colCtx->minBounds.y;
    f32 dz = pos->z - colCtx->minBounds.z;

    *sx = dx * colCtx->subdivLengthInv.x;
    *sy = dy * colCtx->subdivLengthInv.y;
    *sz = dz * colCtx->subdivLengthInv.z;

    if (((s32)colCtx->subdivLength.x - BGCHECK_SUBDIV_OVERLAP < (s32)dx % (s32)colCtx->subdivLength.x) &&
        (*sx < colCtx->subdivAmount.x - 1)) {
        *sx += 1;
    }

    if (((s32)colCtx->subdivLength.y - BGCHECK_SUBDIV_OVERLAP < (s32)dy % (s32)colCtx->subdivLength.y) &&
        (*sy < colCtx->subdivAmount.y - 1)) {
        *sy += 1;
    }

    if (((s32)colCtx->subdivLength.z - BGCHECK_SUBDIV_OVERLAP < (s32)dz % (s32)colCtx->subdivLength.z) &&
        (*sz < colCtx->subdivAmount.z - 1)) {
        *sz += 1;
    }
}

/**
 * Calculate the subdivision index bounding box for CollisionPoly `polyId`
 * `subdivMinX`, `subdivMinY`, `subdivMinZ` returns the minimum subdivision x, y, z indices
 * `subdivMaxX`, `subdivMaxY`, `subdivMaxZ` returns the maximum subdivision x, y, z indices
 */
void BgCheck_GetPolySubdivisionBounds(CollisionContext* colCtx, Vec3s* vtxList, CollisionPoly* polyList,
                                      s32* subdivMinX, s32* subdivMinY, s32* subdivMinZ, s32* subdivMaxX,
                                      s32* subdivMaxY, s32* subdivMaxZ, s16 polyId) {
    u16* vtxDataTemp;
    Vec3f minVtx;
    Vec3f maxVtx;

    f32 x;
    f32 y;
    f32 z;

    Vec3s* vtx;
    s16 vtxId = COLPOLY_VTX_INDEX(polyList[polyId].vtxData[0]);

    Math_Vec3s_ToVec3f(&maxVtx, &vtxList[vtxId]);
    Math_Vec3f_Copy(&minVtx, &maxVtx);

    for (vtxDataTemp = polyList[polyId].vtxData + 1; vtxDataTemp < polyList[polyId].vtxData + 3; vtxDataTemp++) {
        vtxId = COLPOLY_VTX_INDEX(*vtxDataTemp);
        vtx = &vtxList[vtxId];
        x = vtx->x;
        y = vtx->y;
        z = vtx->z;

        if (minVtx.x > x) {
            minVtx.x = x;
        } else if (maxVtx.x < x) {
            maxVtx.x = x;
        }

        if (minVtx.y > y) {
            minVtx.y = y;
        } else if (maxVtx.y < y) {
            maxVtx.y = y;
        }

        if (minVtx.z > z) {
            minVtx.z = z;
        } else if (maxVtx.z < z) {
            maxVtx.z = z;
        }
    }
    BgCheck_GetSubdivisionMinBounds(colCtx, &minVtx, subdivMinX, subdivMinY, subdivMinZ);
    BgCheck_GetSubdivisionMaxBounds(colCtx, &maxVtx, subdivMaxX, subdivMaxY, subdivMaxZ);
}

/**
 * Test if poly `polyList`[`polyId`] intersects cube `min` `max`
 * returns true if the poly intersects the cube, else false
 */
s32 BgCheck_PolyIntersectsSubdivision(Vec3f* min, Vec3f* max, CollisionPoly* polyList, Vec3s* vtxList, s16 polyId) {
    f32 intersect;
    Vec3f va2;
    Vec3f vb2;
    Vec3f vc2;
    CollisionPoly* poly;
    f32 nx;
    f32 ny;
    f32 nz;
    f32 dist;
    Vec3f va;
    Vec3f vb;
    Vec3f vc;
    s32 flags[3];

    flags[0] = flags[1] = 0;
    poly = &polyList[polyId];

    BgCheck_Vec3sToVec3f(&vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)], &va);
    flags[0] = Math3D_PointRelativeToCubeFaces(&va, min, max);
    if (flags[0] == 0) {
        return true;
    }

    BgCheck_Vec3sToVec3f(&vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)], &vb);
    flags[1] = Math3D_PointRelativeToCubeFaces(&vb, min, max);
    if (flags[1] == 0) {
        return true;
    }

    BgCheck_Vec3sToVec3f(&vtxList[poly->vIC], &vc);
    flags[2] = Math3D_PointRelativeToCubeFaces(&vc, min, max);
    if (flags[2] == 0) {
        return true;
    }

    if (flags[0] & flags[1] & flags[2]) {
        return false;
    }

    flags[0] |= Math3D_PointRelativeToCubeEdges(&va, min, max) << 8;
    flags[1] |= Math3D_PointRelativeToCubeEdges(&vb, min, max) << 8;
    flags[2] |= Math3D_PointRelativeToCubeEdges(&vc, min, max) << 8;
    if (flags[0] & flags[1] & flags[2]) {
        return false;
    }

    flags[0] |= Math3D_PointRelativeToCubeVertices(&va, min, max) << 0x18;
    flags[1] |= Math3D_PointRelativeToCubeVertices(&vb, min, max) << 0x18;
    flags[2] |= Math3D_PointRelativeToCubeVertices(&vc, min, max) << 0x18;
    if (flags[0] & flags[1] & flags[2]) {
        return false;
    }

    CollisionPoly_GetNormalF(poly, &nx, &ny, &nz);
    dist = poly->dist;

    if (Math3D_TriChkLineSegParaYIntersect(&va, &vb, &vc, nx, ny, nz, dist, min->z, min->x, &intersect, min->y,
                                           max->y) ||
        Math3D_TriChkLineSegParaYIntersect(&va, &vb, &vc, nx, ny, nz, dist, max->z, min->x, &intersect, min->y,
                                           max->y) ||
        Math3D_TriChkLineSegParaYIntersect(&va, &vb, &vc, nx, ny, nz, dist, min->z, max->x, &intersect, min->y,
                                           max->y) ||
        Math3D_TriChkLineSegParaYIntersect(&va, &vb, &vc, nx, ny, nz, dist, max->z, max->x, &intersect, min->y,
                                           max->y)) {
        return true;
    }
    if (Math3D_TriChkLineSegParaZIntersect(&va, &vb, &vc, nx, ny, nz, dist, min->x, min->y, &intersect, min->z,
                                           max->z) ||
        Math3D_TriChkLineSegParaZIntersect(&va, &vb, &vc, nx, ny, nz, dist, min->x, max->y, &intersect, min->z,
                                           max->z) ||
        Math3D_TriChkLineSegParaZIntersect(&va, &vb, &vc, nx, ny, nz, dist, max->x, min->y, &intersect, min->z,
                                           max->z) ||
        Math3D_TriChkLineSegParaZIntersect(&va, &vb, &vc, nx, ny, nz, dist, max->x, max->y, &intersect, min->z,
                                           max->z)) {
        return true;
    }
    if (Math3D_TriChkLineSegParaXIntersect(&va, &vb, &vc, nx, ny, nz, dist, min->y, min->z, &intersect, min->x,
                                           max->x) ||
        Math3D_TriChkLineSegParaXIntersect(&va, &vb, &vc, nx, ny, nz, dist, min->y, max->z, &intersect, min->x,
                                           max->x) ||
        Math3D_TriChkLineSegParaXIntersect(&va, &vb, &vc, nx, ny, nz, dist, max->y, min->z, &intersect, min->x,
                                           max->x) ||
        Math3D_TriChkLineSegParaXIntersect(&va, &vb, &vc, nx, ny, nz, dist, max->y, max->z, &intersect, min->x,
                                           max->x)) {
        return true;
    }

    BgCheck_Vec3sToVec3f(&vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)], &va2);
    BgCheck_Vec3sToVec3f(&vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)], &vb2);
    BgCheck_Vec3sToVec3f(&vtxList[poly->vIC], &vc2);
    if (Math3D_LineVsCube(min, max, &va2, &vb2) || Math3D_LineVsCube(min, max, &vb2, &vc2) ||
        Math3D_LineVsCube(min, max, &vc2, &va2)) {
        return true;
    }
    return false;
}

/**
 * Initialize StaticLookup Table
 * returns size of table, in bytes
 */
u32 BgCheck_InitializeStaticLookup(CollisionContext* colCtx, UNUSED PlayState* play, StaticLookup* lookupTbl) {
    Vec3s* vtxList;
    CollisionPoly* polyList;
    s32 polyMax;
    s32 polyIdx;
    s32 sx;
    s32 sy;
    s32 sz;
    // subdivMin indices
    s32 sxMin;
    s32 syMin;
    s32 szMin;
    // subdivMax indices
    s32 sxMax;
    s32 syMax;
    s32 szMax;
    // subdiv min/max bounds for adding a poly
    Vec3f curSubdivMin;
    Vec3f curSubdivMax;
    CollisionHeader* colHeader = colCtx->colHeader;
    StaticLookup* lookupTblXY;
    StaticLookup* lookupTblX;
    StaticLookup* lookup;
    s32 subdivAmountXY;
    f32 subdivLengthX;
    f32 subdivLengthY;
    f32 subdivLengthZ;

    for (lookupTblXY = lookupTbl;
         lookupTblXY < (colCtx->subdivAmount.x * colCtx->subdivAmount.y * colCtx->subdivAmount.z + lookupTbl);
         lookupTblXY++) {
        lookupTblXY->floor.head = SS_NULL;
        lookupTblXY->wall.head = SS_NULL;
        lookupTblXY->ceiling.head = SS_NULL;
    }

    polyMax = colHeader->numPolygons;
    vtxList = colHeader->vtxList;
    polyList = colHeader->polyList;
    subdivAmountXY = colCtx->subdivAmount.x * colCtx->subdivAmount.y;
    subdivLengthX = colCtx->subdivLength.x + (2 * BGCHECK_SUBDIV_OVERLAP);
    subdivLengthY = colCtx->subdivLength.y + (2 * BGCHECK_SUBDIV_OVERLAP);
    subdivLengthZ = colCtx->subdivLength.z + (2 * BGCHECK_SUBDIV_OVERLAP);

    for (polyIdx = 0; polyIdx < polyMax; polyIdx++) {
        BgCheck_GetPolySubdivisionBounds(colCtx, vtxList, polyList, &sxMin, &syMin, &szMin, &sxMax, &syMax, &szMax,
                                         polyIdx);
        lookupTblXY = szMin * subdivAmountXY + lookupTbl;
        curSubdivMin.z = (colCtx->subdivLength.z * szMin + colCtx->minBounds.z) - BGCHECK_SUBDIV_OVERLAP;
        curSubdivMax.z = curSubdivMin.z + subdivLengthZ;

        for (sz = szMin; sz < szMax + 1; sz++) {
            lookupTblX = (colCtx->subdivAmount.x * syMin) + lookupTblXY;
            curSubdivMin.y = (colCtx->subdivLength.y * syMin + colCtx->minBounds.y) - BGCHECK_SUBDIV_OVERLAP;
            curSubdivMax.y = curSubdivMin.y + subdivLengthY;

            for (sy = syMin; sy < syMax + 1; sy++) {
                lookup = sxMin + lookupTblX;
                curSubdivMin.x = (colCtx->subdivLength.x * sxMin + colCtx->minBounds.x) - BGCHECK_SUBDIV_OVERLAP;
                curSubdivMax.x = curSubdivMin.x + subdivLengthX;

                for (sx = sxMin; sx < sxMax + 1; sx++) {
                    if (BgCheck_PolyIntersectsSubdivision(&curSubdivMin, &curSubdivMax, polyList, vtxList, polyIdx)) {
                        StaticLookup_AddPoly(lookup, colCtx, polyList, vtxList, polyIdx);
                    }
                    curSubdivMin.x += colCtx->subdivLength.x;
                    curSubdivMax.x += colCtx->subdivLength.x;
                    lookup++;
                }
                curSubdivMin.y += colCtx->subdivLength.y;
                curSubdivMax.y += colCtx->subdivLength.y;
                lookupTblX += colCtx->subdivAmount.x;
            }
            curSubdivMin.z += colCtx->subdivLength.z;
            curSubdivMax.z += colCtx->subdivLength.z;
            lookupTblXY += subdivAmountXY;
        }
    }
    return colCtx->polyNodes.count * sizeof(SSNode);
}

/**
 * Is current scene a SPOT scene
 */
s32 BgCheck_IsSpotScene(PlayState* play) {
    static s16 spotScenes[] = {
        SCENE_HYRULE_FIELD,          SCENE_KAKARIKO_VILLAGE,     SCENE_GRAVEYARD,     SCENE_ZORAS_RIVER,
        SCENE_KOKIRI_FOREST,         SCENE_SACRED_FOREST_MEADOW, SCENE_LAKE_HYLIA,    SCENE_ZORAS_DOMAIN,
        SCENE_ZORAS_FOUNTAIN,        SCENE_GERUDO_VALLEY,        SCENE_LOST_WOODS,    SCENE_DESERT_COLOSSUS,
        SCENE_GERUDOS_FORTRESS,      SCENE_HAUNTED_WASTELAND,    SCENE_HYRULE_CASTLE, SCENE_DEATH_MOUNTAIN_TRAIL,
        SCENE_DEATH_MOUNTAIN_CRATER, SCENE_GORON_CITY,           SCENE_LON_LON_RANCH,
    };
    s16* i;

    for (i = spotScenes; i < spotScenes + ARRAY_COUNT(spotScenes); i++) {
        if (play->sceneId == *i) {
            return true;
        }
    }
    return false;
}

typedef struct BgCheckSceneMemEntry {
    s16 sceneId;
    u32 memSize;
} BgCheckSceneMemEntry;

/**
 * Get custom scene memSize
 */
s32 BgCheck_TryGetCustomMemsize(s32 sceneId, u32* memSize) {
    static BgCheckSceneMemEntry sceneMemList[] = {
        { SCENE_HYRULE_FIELD, 0xB798 },         { SCENE_GANONS_TOWER_COLLAPSE_EXTERIOR, 0x78C8 },
        { SCENE_GANON_BOSS, 0x70C8 },           { SCENE_SPIRIT_TEMPLE_BOSS, 0xACC8 },
        { SCENE_CHAMBER_OF_THE_SAGES, 0x70C8 }, { SCENE_SPIRIT_TEMPLE, 0x16CC8 },
        { SCENE_FIRE_TEMPLE, 0x198C8 },         { SCENE_GANONDORF_BOSS, 0x84C8 },
    };
    s32 i;

    for (i = 0; i < ARRAY_COUNT(sceneMemList); i++) {
        if (sceneId == sceneMemList[i].sceneId) {
            *memSize = sceneMemList[i].memSize;
            return true;
        }
    }
    return false;
}

/**
 * Compute subdivLength for scene mesh lookup, for a single dimension
 */
void BgCheck_SetSubdivisionDimension(f32 min, s32 subdivAmount, f32* max, f32* subdivLength, f32* subdivLengthInv) {
    f32 length = (*max - min);

    *subdivLength = (s32)(length / subdivAmount) + 1;
    *subdivLength = CLAMP_MIN(*subdivLength, BGCHECK_SUBDIV_MIN);
    *subdivLengthInv = 1.0f / *subdivLength;

    *max = *subdivLength * subdivAmount + min;
}

typedef struct BgCheckSceneSubdivisionEntry {
    s16 sceneId;
    Vec3s subdivAmount;
    s32 nodeListMax; // if -1, dynamically compute max nodes
} BgCheckSceneSubdivisionEntry;

/**
 * Allocate CollisionContext
 */
/**
 * fishmod (frames12): the static lookup's lists made contiguous. Each cell's floor, wall and ceiling lists are linked
 * lists of nodes, allocated as the polys were inserted into every cell in turn, so walking one cell's list jumped
 * across the node table: about a cache miss a node, before the poly's own record (the floor search was 58% waiting on
 * memory). Here every list's nodes are copied, in their order, into consecutive slots, the links renumbered: the same
 * lists in the same order (the same answers: fishmod/tools/collog.sh, FISHMOD_NO_COMPACT_LISTS), four nodes a cache
 * line. Done once, as the scene's collision is set up; a temporary copy of the table from the system heap (skipped,
 * as before, if there's no room).
 */
static void BgCheck_CompactStaticLists(CollisionContext* colCtx) {
    SSNodeList* nodes = &colCtx->polyNodes;
    s32 count = nodes->count;
    s32 cells = colCtx->subdivAmount.x * colCtx->subdivAmount.y * colCtx->subdivAmount.z;
    SSNode* old;
    s32 out = 0;
    s32 c;

    if (count <= 0) {
        return;
    }
    old = SYSTEM_ARENA_MALLOC(count * sizeof(SSNode), "../z_bgcheck.c", __LINE__);
    if (old == NULL) {
        return;
    }
    bcopy(nodes->tbl, old, count * sizeof(SSNode));
    for (c = 0; c < cells; c++) {
        StaticLookup* lookup = &colCtx->lookupTbl[c];
        SSList* lists[3];
        s32 l;

        lists[0] = &lookup->floor;
        lists[1] = &lookup->wall;
        lists[2] = &lookup->ceiling;
        for (l = 0; l < 3; l++) {
            u16 at = lists[l]->head;
            s32 prevOut = -1;

            if (at == SS_NULL) {
                continue;
            }
            lists[l]->head = out;
            while (at != SS_NULL) {
                nodes->tbl[out].polyId = old[at].polyId;
                nodes->tbl[out].next = SS_NULL;
                if (prevOut >= 0) {
                    nodes->tbl[prevOut].next = out;
                }
                prevOut = out;
                out++;
                at = old[at].next;
            }
        }
    }
    SYSTEM_ARENA_FREE(old, "../z_bgcheck.c", __LINE__);
}

/**
 * collision-opt: the scene's vertices as floats (CollisionPoly_GetVertices) and each poly's record (StaticPolyBox), made
 * once the lookup is built. Their memory, without taking any from what the game had (the play state's memory left after
 * the scene is set up becomes the actors' heap, so it isn't taken from there):
 * - the static node table's unused end (the table gets all of the scene's collision memory the lookup doesn't, and
 *   nothing uses its nodes past the last one the lookup took);
 * - or, when the scene's tables don't fit there, the Expansion Pak's memory, if there is one and the game left it
 *   unused (a retail build puts its frame buffers below 0x80400000, and nothing above them: SysCfb_Init);
 * - or none: then every search runs as it did (each has its way without the tables), the same answers either way.
 * fish-oot: before none, the play state's memory (as the mod's tables always took): the mod gives Play 2 MB more with
 * an Expansion Pak (and moves its frame buffers above 0x80400000, so the second choice above never applies).
 */
#ifndef BGCHECK_TABLES_RAM
#define BGCHECK_TABLES_RAM 0x80400000
#endif
#define BGCHECK_TABLES_RAM_SIZE 0x100000

static void BgCheck_MakeStaticTables(CollisionContext* colCtx, PlayState* play, CollisionHeader* colHeader) {
    SSNodeList* nodes = &colCtx->polyNodes;
    u32 vtxSize = ALIGN16(colHeader->numVertices * sizeof(Vec3f));
    u32 size = vtxSize + colHeader->numPolygons * sizeof(StaticPolyBox);
    uintptr_t start = ALIGN16((uintptr_t)&nodes->tbl[nodes->count]);
    uintptr_t mem;
    s32 i;

    if ((nodes->tbl != NULL) && (start + size <= (uintptr_t)&nodes->tbl[nodes->max])) {
        mem = start;
    } else if ((osMemSize >= 0x800000) && ((uintptr_t)SysCfb_GetFbEnd() <= (uintptr_t)BGCHECK_TABLES_RAM) &&
               (size <= BGCHECK_TABLES_RAM_SIZE)) {
        mem = (uintptr_t)BGCHECK_TABLES_RAM;
    } else {
        mem = BgCheck_AllocTables(play, size + 15);
        if (mem == 0) {
            return;
        }
        mem = ALIGN16(mem);
    }

    sStaticVtxF = (Vec3f*)mem;
    for (i = 0; i < colHeader->numVertices; i++) {
        BgCheck_Vec3sToVec3f(&colHeader->vtxList[i], &sStaticVtxF[i]);
    }

    // (a record a cache line: 16 bytes, from a 16-byte boundary)
    sStaticPolyBox = (StaticPolyBox*)(mem + vtxSize);
    sWallRecordsUsable = true;
    for (i = 0; i < colHeader->numPolygons; i++) {
        CollisionPoly* poly = &colHeader->polyList[i];
        Vec3s* va = &colHeader->vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)];
        Vec3s* vb = &colHeader->vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)];
        Vec3s* vc = &colHeader->vtxList[poly->vIC];

        sStaticPolyBox[i].minZ = MIN(MIN(va->z, vb->z), vc->z);
        sStaticPolyBox[i].maxZ = MAX(MAX(va->z, vb->z), vc->z);
        sStaticPolyBox[i].minX = MIN(MIN(va->x, vb->x), vc->x);
        sStaticPolyBox[i].maxX = MAX(MAX(va->x, vb->x), vc->x);
        sStaticPolyBox[i].minY = MIN(MIN(va->y, vb->y), vc->y);
        sStaticPolyBox[i].flags = (poly->flags_vIA & 0xE000) | ((poly->normal.y < 0) ? STATICPOLY_FACES_DOWN : 0);
        if (CollisionPoly_GetMinY(poly, colHeader->vtxList) != sStaticPolyBox[i].minY) {
            sStaticPolyBox[i].flags |= STATICPOLY_GETMINY_DIFFERS;
        }
        if (SurfaceType_IsSoft(colCtx, poly, BGCHECK_SCENE)) {
            sStaticPolyBox[i].flags |= STATICPOLY_SOFT;
        }
        // (which of the line test's projections can take it: CollisionPoly_GetNormalF's values, compared as it does)
        {
            f32 lnx;
            f32 lny;
            f32 lnz;

            CollisionPoly_GetNormalF(poly, &lnx, &lny, &lnz);
            if (fabsf(lnx) > 0.5f) {
                sStaticPolyBox[i].flags |= STATICPOLY_LINE_X;
            }
            if (fabsf(lny) > 0.5f) {
                sStaticPolyBox[i].flags |= STATICPOLY_LINE_Y;
            }
            if (fabsf(lnz) > 0.5f) {
                sStaticPolyBox[i].flags |= STATICPOLY_LINE_Z;
            }
        }
        // collision-opt: what the wall search computed for each wall it reached (BgCheck_SphVsStaticWallImpl), with
        // the same expressions: the same floats
        {
            f32 nx = COLPOLY_GET_NORMAL(poly->normal.x);
            f32 nz = COLPOLY_GET_NORMAL(poly->normal.z);
            f32 normalXZ = sqrtf(SQ(nx) + SQ(nz));

            if (normalXZ == 0.0f) {
                sStaticPolyBox[i].invNormalXZ = 0.0f;
                sStaticPolyBox[i].flags |= STATICPOLY_NO_XZ;
                // (a wall like this, in a wall list (StaticLookup_AddPoly): the wall search as it was)
                if ((poly->normal.y <= COLPOLY_SNORMAL(0.5f)) && (poly->normal.y >= COLPOLY_SNORMAL(-0.8f))) {
                    sWallRecordsUsable = false;
                }
            } else {
                f32 invNormalXZ = 1.0f / normalXZ;

                sStaticPolyBox[i].invNormalXZ = invNormalXZ;
                if ((fabsf(nz) * invNormalXZ) < 0.4f) {
                    sStaticPolyBox[i].flags |= STATICPOLY_STEEP_FOR_Z;
                }
                if ((fabsf(nx) * invNormalXZ) < 0.4f) {
                    sStaticPolyBox[i].flags |= STATICPOLY_STEEP_FOR_X;
                }
            }
        }
    }
}

void BgCheck_Allocate(CollisionContext* colCtx, PlayState* play, CollisionHeader* colHeader) {
    static BgCheckSceneSubdivisionEntry sceneSubdivisionList[] = {
        { SCENE_SHADOW_TEMPLE, { 23, 7, 14 }, -1 },
        { SCENE_FOREST_TEMPLE, { 38, 1, 38 }, -1 },
    };
    u32 tblMax;
    u32 memSize;
    UNUSED_NDEBUG u32 lookupTblMemSize;
    s32 customNodeListMax;
    STACK_PAD(s32);
    u32 customMemSize;
    s32 useCustomSubdivisions;
    s32 i;

    colCtx->colHeader = colHeader;
    // fishmod: a new scene's collision: the floor answers kept so far no longer hold
    if (++sFloorCacheGen == 0) {
        bzero(sFloorCache, sizeof(sFloorCache));
        bzero(sWallCache, sizeof(sWallCache));
        sFloorCacheGen = 1;
    }
    // collision-opt: no tables for this scene's collision until BgCheck_MakeStaticTables makes them (after the lookup)
    sStaticVtxS = colHeader->vtxList;
    sStaticVtxF = NULL;
    sStaticPolyBox = NULL;
    sSubCellOf = NULL;
    customNodeListMax = -1;

    PRINTF(T("/*---------------- BGCheck バッファーメモリサイズ -------------*/\n",
             "/*---------------- BGCheck Buffer Memory Size -------------*/\n"));

    if ((R_SCENE_CAM_TYPE == SCENE_CAM_TYPE_FIXED_SHOP_VIEWPOINT) ||
        (R_SCENE_CAM_TYPE == SCENE_CAM_TYPE_FIXED_TOGGLE_VIEWPOINT) || (R_SCENE_CAM_TYPE == SCENE_CAM_TYPE_FIXED) ||
        (R_SCENE_CAM_TYPE == SCENE_CAM_TYPE_FIXED_MARKET)) {
        if (play->sceneId == SCENE_STABLE) {
            PRINTF(T("/* BGCheck LonLonサイズ %dbyte */\n", "/* BGCheck LonLon Size %dbyte */\n"), 0x3520);
            colCtx->memSize = 0x3520;
        } else {
            PRINTF(T("/* BGCheck ミニサイズ %dbyte */\n", "/* BGCheck Mini Size %dbyte */\n"), 0x4E20);
            colCtx->memSize = 0x4E20;
        }
        colCtx->dyna.polyNodesMax = 500;
        colCtx->dyna.polyListMax = 256;
        colCtx->dyna.vtxListMax = 256;
        colCtx->subdivAmount.x = 2;
        colCtx->subdivAmount.y = 2;
        colCtx->subdivAmount.z = 2;
    } else if (BgCheck_IsSpotScene(play) == true) {
        colCtx->memSize = 0xF000;
        PRINTF(T("/* BGCheck Spot用サイズ %dbyte */\n", "/* BGCheck Spot Size %dbyte */\n"), 0xF000);
        colCtx->dyna.polyNodesMax = 1000;
        colCtx->dyna.polyListMax = 512;
        colCtx->dyna.vtxListMax = 512;
        colCtx->subdivAmount.x = 16;
        colCtx->subdivAmount.y = 4;
        colCtx->subdivAmount.z = 16;
    } else {
        if (BgCheck_TryGetCustomMemsize(play->sceneId, &customMemSize)) {
            colCtx->memSize = customMemSize;
        } else {
            colCtx->memSize = 0x1CC00;
        }
        PRINTF(T("/* BGCheck ノーマルサイズ %dbyte  */\n", "/* BGCheck Normal Size %dbyte  */\n"), colCtx->memSize);
        colCtx->dyna.polyNodesMax = 1000;
        colCtx->dyna.polyListMax = 512;
        colCtx->dyna.vtxListMax = 512;
        useCustomSubdivisions = false;

        for (i = 0; i < ARRAY_COUNT(sceneSubdivisionList); i++) {
            if (play->sceneId == sceneSubdivisionList[i].sceneId) {
                colCtx->subdivAmount.x = sceneSubdivisionList[i].subdivAmount.x;
                colCtx->subdivAmount.y = sceneSubdivisionList[i].subdivAmount.y;
                colCtx->subdivAmount.z = sceneSubdivisionList[i].subdivAmount.z;
                useCustomSubdivisions = true;
                customNodeListMax = sceneSubdivisionList[i].nodeListMax;
            }
        }
        if (!useCustomSubdivisions) {
            colCtx->subdivAmount.x = 16;
            colCtx->subdivAmount.y = 4;
            colCtx->subdivAmount.z = 16;
        }
    }
    // fishmod: room for the scene's prop collision, and a finer lookup grid for it (fishmod_collision_scenes.h)
    Fishmod_SizeCollision(play->sceneId, &colCtx->memSize, &colCtx->subdivAmount);
    colCtx->lookupTbl = THA_AllocTailAlign(&play->state.tha,
                                           colCtx->subdivAmount.x * sizeof(StaticLookup) * colCtx->subdivAmount.y *
                                               colCtx->subdivAmount.z,
                                           ALIGNOF_MASK(StaticLookup));

    if (colCtx->lookupTbl == NULL) {
        LogUtils_HungupThread("../z_bgcheck.c", LN1(4173, 4176));
    }

    colCtx->minBounds.x = colCtx->colHeader->minBounds.x;
    colCtx->minBounds.y = colCtx->colHeader->minBounds.y;
    colCtx->minBounds.z = colCtx->colHeader->minBounds.z;
    colCtx->maxBounds.x = colCtx->colHeader->maxBounds.x;
    colCtx->maxBounds.y = colCtx->colHeader->maxBounds.y;
    colCtx->maxBounds.z = colCtx->colHeader->maxBounds.z;
    BgCheck_SetSubdivisionDimension(colCtx->minBounds.x, colCtx->subdivAmount.x, &colCtx->maxBounds.x,
                                    &colCtx->subdivLength.x, &colCtx->subdivLengthInv.x);
    BgCheck_SetSubdivisionDimension(colCtx->minBounds.y, colCtx->subdivAmount.y, &colCtx->maxBounds.y,
                                    &colCtx->subdivLength.y, &colCtx->subdivLengthInv.y);
    BgCheck_SetSubdivisionDimension(colCtx->minBounds.z, colCtx->subdivAmount.z, &colCtx->maxBounds.z,
                                    &colCtx->subdivLength.z, &colCtx->subdivLengthInv.z);
    memSize = colCtx->subdivAmount.x * sizeof(StaticLookup) * colCtx->subdivAmount.y * colCtx->subdivAmount.z +
              colCtx->colHeader->numPolygons * sizeof(u8) + colCtx->dyna.polyNodesMax * sizeof(SSNode) +
              colCtx->dyna.polyListMax * sizeof(CollisionPoly) + colCtx->dyna.vtxListMax * sizeof(Vec3s) +
              sizeof(CollisionContext);

    if (customNodeListMax > 0) {
        // tblMax is set without checking if customNodeListMax will result in a memory overflow
        // this is a non-issue as long as sceneSubdivisionList.nodeListMax is -1
        tblMax = customNodeListMax;
    } else {
        if (colCtx->memSize < memSize) {
            LogUtils_HungupThread("../z_bgcheck.c", LN1(4227, 4230));
        }
        tblMax = (colCtx->memSize - memSize) / sizeof(SSNode);
    }

    SSNodeList_Initialize(&colCtx->polyNodes);
    SSNodeList_Alloc(play, &colCtx->polyNodes, tblMax, colCtx->colHeader->numPolygons);

    lookupTblMemSize = BgCheck_InitializeStaticLookup(colCtx, play, colCtx->lookupTbl);
#ifndef FISHMOD_NO_COMPACT_LISTS
    BgCheck_CompactStaticLists(colCtx);
#endif
    BgCheck_MakeStaticTables(colCtx, play, colCtx->colHeader);
    BgCheck_MakeSubIndex(colCtx, play);
#if FISHMOD_DEBUG
    Fishmod_DebugColNodes(play->sceneId, colCtx->polyNodes.count, colCtx->polyNodes.max);
#endif
    PRINTF_COLOR_GREEN();
    PRINTF(T("/*---結局 BG使用サイズ %dbyte---*/\n", "/*---BG size used in the end %dbyte---*/\n"),
           memSize + lookupTblMemSize);
    PRINTF_RST();

    DynaPoly_Init(play, &colCtx->dyna);
    DynaPoly_Alloc(play, &colCtx->dyna);
}

/**
 * Get CollisionHeader
 * original name: T_BGCheck_getBGDataInfo
 */
CollisionHeader* BgCheck_GetCollisionHeader(CollisionContext* colCtx, s32 bgId) {
    if (bgId == BGCHECK_SCENE) {
        return colCtx->colHeader;
    }
    if (bgId < 0 || bgId > BG_ACTOR_MAX) {
        return NULL;
    }
    if (!(colCtx->dyna.bgActorFlags[bgId] & BGACTOR_IN_USE)) {
        PRINTF_COLOR_WARNING();
        PRINTF(T("T_BGCheck_getBGDataInfo():そのbg_actor_indexは使われておりません。index=%d\n",
                 "T_BGCheck_getBGDataInfo(): That bg_actor_index is not in use. index=%d\n"));
        PRINTF_RST();
        return NULL;
    }
    return colCtx->dyna.bgActors[bgId].colHeader;
}

/**
 * Test if pos is near collision boundaries
 */
s32 BgCheck_PosInStaticBoundingBox(CollisionContext* colCtx, Vec3f* pos) {
    if (pos->x < (colCtx->minBounds.x - BGCHECK_SUBDIV_OVERLAP) ||
        (colCtx->maxBounds.x + BGCHECK_SUBDIV_OVERLAP) < pos->x ||
        pos->y < (colCtx->minBounds.y - BGCHECK_SUBDIV_OVERLAP) ||
        (colCtx->maxBounds.y + BGCHECK_SUBDIV_OVERLAP) < pos->y ||
        pos->z < (colCtx->minBounds.z - BGCHECK_SUBDIV_OVERLAP) ||
        (colCtx->maxBounds.z + BGCHECK_SUBDIV_OVERLAP) < pos->z) {
        return false;
    }
    return true;
}

/**
 * Raycast Downward
 * If `actor` != null, bgcheck will be skipped for that actor
 * returns the yIntersect of the nearest poly found directly below `pos`, or BGCHECK_Y_MIN if no floor detected
 * returns the poly found in `outPoly`, and the bgId of the entity in `outBgId`
 */
/*
 * fish-oot: the collision log (debug builds; on when gFishmodColLog is set, by the collog script): every question to the
 * five entry points below and its answer, folded into a hash a frame. Two builds playing the same route must give the
 * same hashes frame by frame when their collision gives the same answers (fishmod/tools/collog_compare.py). Triangles
 * go in as their index, actors as their id: no addresses, which move between builds.
 */
#if FISHMOD_DEBUG
u32* gFishmodColLog;      // [frame][8]: hash, then calls to floor, wall, ceiling, line, sphere; the frame; 0
u32 gFishmodColLogFrames; // frames stored
u32 gFishmodColLogMax;
static u32 sColLogHash = 2166136261u;
static u32 sColLogCalls[5];

static void ColLog_Word(u32 w) {
    sColLogHash = (sColLogHash ^ w) * 16777619u;
}

static void ColLog_F(f32 f) {
    union {
        f32 f;
        u32 w;
    } u;

    u.f = f;
    ColLog_Word(u.w);
}

static void ColLog_Vec(Vec3f* v) {
    ColLog_F(v->x);
    ColLog_F(v->y);
    ColLog_F(v->z);
}

static u32 ColLog_Poly(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    if (poly == NULL) {
        return 0xFFFFFFFF;
    }
    if (bgId == BGCHECK_SCENE) {
        // the poly as what it is (its surface type, flags and plane), not its index: merged collision (colpack)
        // renumbers the scene's polys, and an answer from a merged poly is the same answer
        u32 h = poly->type;

        h = h * 31 + (poly->flags_vIA & ~COLPOLY_VTX_INDEX(0xFFFF));
        h = h * 31 + (poly->flags_vIB & ~COLPOLY_VTX_INDEX(0xFFFF));
        h = h * 31 + (u16)poly->normal.x;
        h = h * 31 + (u16)poly->normal.y;
        h = h * 31 + (u16)poly->normal.z;
        return h * 31 + (u16)poly->dist;
    }
    return ((u32)bgId << 16) | (u32)(poly - colCtx->dyna.polyList);
}

static void ColLog_Begin(s32 fn, Actor* actor) {
    sColLogCalls[fn]++;
    ColLog_Word(fn);
    ColLog_Word((actor != NULL) ? actor->id : 0xFFFF);
}

/*
 * Repeats: how many of a frame's questions were asked exactly the same way the frame before (the same entry point,
 * actor and inputs): what an answer cache could serve. A hash of each question's inputs, kept for one frame.
 */
#define COLLOG_KEYS 128
static u32 sColLogKeys[2][COLLOG_KEYS];
static s32 sColLogKeyCount[2];
static s32 sColLogKeySet;
static u32 sColLogRepeats;

static u32 ColLog_KeyWord(u32 h, u32 w) {
    return (h ^ w) * 16777619u;
}

static u32 ColLog_KeyF(u32 h, f32 f) {
    union {
        f32 f;
        u32 w;
    } u;

    u.f = f;
    return ColLog_KeyWord(h, u.w);
}

static void ColLog_Key(u32 key) {
    s32 prev = sColLogKeySet ^ 1;
    s32 i;

    for (i = 0; i < sColLogKeyCount[prev]; i++) {
        if (sColLogKeys[prev][i] == key) {
            sColLogRepeats++;
            break;
        }
    }
    if (sColLogKeyCount[sColLogKeySet] < COLLOG_KEYS) {
        sColLogKeys[sColLogKeySet][sColLogKeyCount[sColLogKeySet]++] = key;
    }
}

/** Once a play frame (fishmod_debug.c): the frame's hash and counts stored, the next frame begun. */
void Fishmod_ColLogFrame(u32 frame) {
    if ((gFishmodColLog != NULL) && (gFishmodColLogFrames < gFishmodColLogMax)) {
        u32* r = &gFishmodColLog[gFishmodColLogFrames++ * 8];
        s32 i;

        r[0] = sColLogHash;
        for (i = 0; i < 5; i++) {
            r[1 + i] = sColLogCalls[i];
        }
        r[6] = frame;
        r[7] = sColLogRepeats; // (not part of the comparison)
    }
    sColLogHash = 2166136261u;
    bzero(sColLogCalls, sizeof(sColLogCalls));
    sColLogRepeats = 0;
    sColLogKeySet ^= 1;
    sColLogKeyCount[sColLogKeySet] = 0;
}
#endif

static f32 BgCheck_RaycastDownImplBody(PlayState* play, CollisionContext* colCtx, u16 xpFlags, CollisionPoly** outPoly,
                            s32* outBgId, Vec3f* pos, Actor* actor, u32 downChkFlags, f32 chkDist) {
    f32 yIntersectDyna;
    STACK_PAD(s32);
    StaticLookup* lookupTbl;
    Vec3f checkPos;
    StaticLookup* lookup;
    DynaRaycastDown dynaRaycastDown;
    f32 yIntersect;

    *outBgId = BGCHECK_SCENE;
    *outPoly = NULL;
    lookupTbl = colCtx->lookupTbl;
    yIntersect = BGCHECK_Y_MIN;
    checkPos = *pos;

    // fishmod: the scene's part of the answer depends only on these inputs while the scene's collision stays as it was
    // made (it does, within a scene): a question asked again exactly (an actor standing still, a check repeated in a
    // frame) gets the stored answer. The moving platforms' part below always runs.
    {
        FloorCacheEntry* e = &sFloorCache[FloorCache_Slot(pos, xpFlags, downChkFlags, chkDist)];

        if ((e->gen == sFloorCacheGen) && FloorCache_Same(e, pos, xpFlags, downChkFlags, chkDist)) {
            yIntersect = e->result;
            *outPoly = e->poly;
        } else {
            // collision-opt: the short way first (BgCheck_RaycastDownFast); the search as it was if it has no answer
            if (!BgCheck_RaycastDownFast(colCtx, xpFlags, outPoly, pos, downChkFlags, chkDist, &yIntersect))
            while (true) {
                if (checkPos.y < colCtx->minBounds.y) {
                    break;
                }

#if DEBUG_FEATURES
                if (BgCheck_PosErrorCheck(&checkPos, "../z_bgcheck.c", 4410)) {
                    if (actor != NULL) {
                        PRINTF(T("こいつ,pself_actor->name %d\n", "This guy, pself_actor->name %d\n"), actor->id);
                    }
                }
#endif

                lookup = BgCheck_GetStaticLookup(colCtx, lookupTbl, &checkPos);
                if (lookup == NULL) {
                    checkPos.y -= colCtx->subdivLength.y;
                    continue;
                }
                yIntersect = BgCheck_RaycastDownStatic(lookup, colCtx, xpFlags, outPoly, pos, downChkFlags, chkDist,
                                                       BGCHECK_Y_MIN);
                if (yIntersect > BGCHECK_Y_MIN) {
                    break;
                }
                checkPos.y -= colCtx->subdivLength.y;
            }
            FloorCache_Store(e, pos, xpFlags, downChkFlags, chkDist, yIntersect, *outPoly);
        }
    }

    dynaRaycastDown.play = play;
    dynaRaycastDown.colCtx = colCtx;
    dynaRaycastDown.xpFlags = xpFlags;
    dynaRaycastDown.resultPoly = outPoly;
    dynaRaycastDown.yIntersect = yIntersect;
    dynaRaycastDown.pos = pos;
    dynaRaycastDown.bgId = outBgId;
    dynaRaycastDown.actor = actor;
    dynaRaycastDown.downChkFlags = downChkFlags;
    dynaRaycastDown.chkDist = chkDist;

    // collision-opt: the platforms only when the point is in a slot's reach (else their search finds nothing)
    if (DynaPoly_PointInAnyReach(pos)) {
        yIntersectDyna = BgCheck_RaycastDownDyna(&dynaRaycastDown);

        if (yIntersect < yIntersectDyna) {
            yIntersect = yIntersectDyna;
        }
    }

    // (a scene poly's softness from its record: what SurfaceType_IsSoft answers for it)
    if (yIntersect != BGCHECK_Y_MIN) {
        if ((*outBgId == BGCHECK_SCENE) && (sStaticPolyBox != NULL) && (*outPoly != NULL)) {
            if (sStaticPolyBox[*outPoly - colCtx->colHeader->polyList].flags & STATICPOLY_SOFT) {
                yIntersect -= 1.0f;
            }
        } else if (SurfaceType_IsSoft(colCtx, *outPoly, *outBgId)) {
            yIntersect -= 1.0f;
        }
    }
    return yIntersect;
}

f32 BgCheck_RaycastDownImpl(PlayState* play, CollisionContext* colCtx, u16 xpFlags, CollisionPoly** outPoly,
                            s32* outBgId, Vec3f* pos, Actor* actor, u32 downChkFlags, f32 chkDist) {
    f32 y = BgCheck_RaycastDownImplBody(play, colCtx, xpFlags, outPoly, outBgId, pos, actor, downChkFlags, chkDist);

#if FISHMOD_DEBUG
    if (gFishmodColLog != NULL) {
        ColLog_Key(ColLog_KeyF(ColLog_KeyF(ColLog_KeyF(ColLog_KeyWord(ColLog_KeyWord(ColLog_KeyWord(2166136261u, 0),
                                                                                         (u32)actor),
                                                                          xpFlags | (downChkFlags << 16)),
                                                           pos->x),
                                            pos->y),
                             pos->z));
        ColLog_Begin(0, actor);
        ColLog_Word(xpFlags);
        ColLog_Vec(pos);
        ColLog_Word(downChkFlags);
        ColLog_F(chkDist);
        ColLog_F(y);
        ColLog_Word(*outBgId);
        ColLog_Word(ColLog_Poly(colCtx, *outPoly, *outBgId));
    }
#endif
    return y;
}

/**
 * Public raycast downward, ground check (UNUSED)
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_CameraRaycastDown1(CollisionContext* colCtx, CollisionPoly** outGroundPoly, Vec3f* pos) {
    s32 bgId;

    return BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_CAMERA, outGroundPoly, &bgId, pos, NULL,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS |
                                       BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY,
                                   1.0f);
}

/**
 * Public raycast downward, ground check
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_EntityRaycastDown1(CollisionContext* colCtx, CollisionPoly** outGroundPoly, Vec3f* pos) {
    s32 bgId;

    return BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_ENTITY, outGroundPoly, &bgId, pos, NULL,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS |
                                       BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY,
                                   1.0f);
}

/**
 * Public raycast downward, ground check
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_EntityRaycastDown2(PlayState* play, CollisionContext* colCtx, CollisionPoly** outGroundPoly, Vec3f* pos) {
    s32 bgId;

    return BgCheck_RaycastDownImpl(play, colCtx, COLPOLY_IGNORE_ENTITY, outGroundPoly, &bgId, pos, NULL,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS |
                                       BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY,
                                   1.0f);
}

/**
 * Public raycast downward, ground check
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_EntityRaycastDown3(CollisionContext* colCtx, CollisionPoly** outGroundPoly, s32* bgId, Vec3f* pos) {
    return BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_ENTITY, outGroundPoly, bgId, pos, NULL,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS |
                                       BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY,
                                   1.0f);
}

/**
 * Public raycast downward, ground check
 * If `actor` != null, bgcheck will be skipped for that actor
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_EntityRaycastDown4(CollisionContext* colCtx, CollisionPoly** outGroundPoly, s32* bgId, Actor* actor,
                               Vec3f* pos) {
    return BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_ENTITY, outGroundPoly, bgId, pos, actor,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS |
                                       BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY,
                                   1.0f);
}

/**
 * Public raycast downward, ground check
 * If `actor` != null, bgcheck will be skipped for that actor
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_EntityRaycastDown5(PlayState* play, CollisionContext* colCtx, CollisionPoly** outGroundPoly, s32* bgId,
                               Actor* actor, Vec3f* pos) {
    return BgCheck_RaycastDownImpl(play, colCtx, COLPOLY_IGNORE_ENTITY, outGroundPoly, bgId, pos, actor,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS |
                                       BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY,
                                   1.0f);
}

/**
 * Public raycast downward, ground check
 * If `actor` != null, bgcheck will be skipped for that actor
 * `chkDist` is the distance beyond the poly's boundary where the check will still pass
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_EntityRaycastDown6(CollisionContext* colCtx, CollisionPoly** outGroundPoly, s32* bgId, Actor* actor,
                               Vec3f* pos, f32 chkDist) {
    return BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_ENTITY, outGroundPoly, bgId, pos, actor,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS |
                                       BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY,
                                   chkDist);
}

/**
 * Public raycast downward, floor and exhaustive wall check (UNUSED)
 * If `actor` != null, bgcheck will be skipped for that actor
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_EntityRaycastDown7(CollisionContext* colCtx, CollisionPoly** outPoly, s32* bgId, Actor* actor, Vec3f* pos) {
    return BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_ENTITY, outPoly, bgId, pos, actor,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS, 1.0f);
}

/**
 * Public raycast downward, ground check
 * `outGroundPoly` returns original value if no poly detected
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_AnyRaycastDown1(CollisionContext* colCtx, CollisionPoly* outGroundPoly, Vec3f* pos) {
    CollisionPoly* checkResultPoly;
    f32 result;
    s32 bgId;

    result = BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_NONE, &checkResultPoly, &bgId, pos, NULL,
                                     BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS |
                                         BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY,
                                     1.0f);

    if (checkResultPoly != NULL) {
        *outGroundPoly = *checkResultPoly;
    }
    return result;
}

/**
 * Public raycast downward, ground check (UNUSED)
 * `outGroundPoly` returns original value if no poly detected
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_AnyRaycastDown2(CollisionContext* colCtx, CollisionPoly* outGroundPoly, s32* bgId, Vec3f* pos) {
    CollisionPoly* checkResultPoly;
    f32 result = BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_NONE, &checkResultPoly, bgId, pos, NULL,
                                         BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS |
                                             BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY,
                                         1.0f);

    if (checkResultPoly != NULL) {
        *outGroundPoly = *checkResultPoly;
    }
    return result;
}

/**
 * Public raycast downward, floor and exhaustive wall check
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_CameraRaycastDown2(CollisionContext* colCtx, CollisionPoly** outPoly, s32* bgId, Vec3f* pos) {
    return BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_CAMERA, outPoly, bgId, pos, NULL,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS, 1.0f);
}

/**
 * Public raycast downward, exhaustive wall check (UNUSED)
 * If `actor` != null, bgcheck will be skipped for that actor
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_EntityRaycastDownWalls(CollisionContext* colCtx, CollisionPoly** outPoly, s32* bgId, Actor* actor,
                                   Vec3f* pos) {
    return BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_ENTITY, outPoly, bgId, pos, actor,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS, 1.0f);
}

/**
 * Public raycast downward, floor and exhaustive wall check (UNUSED)
 * returns yIntersect of the poly found, or BGCHECK_Y_MIN if no poly detected
 */
f32 BgCheck_EntityRaycastDown9(CollisionContext* colCtx, CollisionPoly** outPoly, s32* bgId, Vec3f* pos) {
    return BgCheck_RaycastDownImpl(NULL, colCtx, COLPOLY_IGNORE_ENTITY, outPoly, bgId, pos, NULL,
                                   BGCHECK_RAYCAST_DOWN_CHECK_WALLS | BGCHECK_RAYCAST_DOWN_CHECK_FLOORS, 1.0f);
}

/**
 * Tests if moving from `posPrev` to `posNext` will collide with a "wall"
 * `radius` is used to form a sphere for collision detection purposes
 * `checkHeight` is the positive height above posNext to perform certain checks
 * returns true if a collision is detected, else false
 * `outPoly` returns the closest poly detected, while `outBgId` returns the poly owner
 */
static s32 BgCheck_CheckWallImplBody(CollisionContext* colCtx, u16 xpFlags, Vec3f* posResult, Vec3f* posNext, Vec3f* posPrev,
                          f32 radius, CollisionPoly** outPoly, s32* outBgId, Actor* actor, f32 checkHeight, u8 argA) {
    StaticLookup* lookupTbl;
    f32 temp_f0;
    s32 result;
    CollisionPoly* poly;
    f32 dx, dy, dz; // change between posPrev to posNext
    Vec3f sphCenter;
    s32 dynaPolyCollision;
    Vec3f posIntersect;
    s32 bgId;
    f32 temp_f0_2;
    f32 f32temp;
    f32 nx2, nz2;
    Vec3f checkLineNext;
    Vec3f checkLinePrev;
    f32 n2XZDist;
    f32 n3XZDist;
    s32 bccFlags;
    f32 nx;
    f32 nz;
    Vec3f posIntersect2;
    s32 bgId2;

    result = false;
    *outBgId = BGCHECK_SCENE;
    *outPoly = NULL;
    lookupTbl = colCtx->lookupTbl;
    *posResult = *posNext;
    dx = posNext->x - posPrev->x;
    dy = posNext->y - posPrev->y;
    dz = posNext->z - posPrev->z;

#if DEBUG_FEATURES
    if (BgCheck_PosErrorCheck(posNext, "../z_bgcheck.c", 4831) == true ||
        BgCheck_PosErrorCheck(posPrev, "../z_bgcheck.c", 4832) == true) {
        if (actor != NULL) {
            PRINTF(T("こいつ,pself_actor->name %d\n", "This guy, pself_actor->name %d\n"), actor->id);
        }
    }
#endif

    // if there's movement on the xz plane, and argA flag is 0,
    if ((dx != 0.0f || dz != 0.0f) && (argA & 1) == 0) {
        if ((checkHeight + dy) < 5.0f) {
            //! @bug checkHeight is not applied to posPrev/posNext
            result = BgCheck_CheckLineImpl(colCtx, xpFlags, COLPOLY_IGNORE_NONE, posPrev, posNext, &posIntersect, &poly,
                                           &bgId, actor, 1.0f, BGCHECK_CHECK_ALL & ~BGCHECK_CHECK_CEILING);
            if (result) {
                f32 ny = COLPOLY_GET_NORMAL(poly->normal.y);

                // if poly is floor, push result underneath the floor
                if (ny > 0.5f) {
                    posResult->x = posIntersect.x;
                    if (checkHeight > 1.0f) {
                        posResult->y = posIntersect.y - 1.0f;
                    } else {
                        posResult->y = posIntersect.y - checkHeight;
                    }
                    posResult->z = posIntersect.z;
                }
                // poly is wall
                else {
                    nx = COLPOLY_GET_NORMAL(poly->normal.x);
                    nz = COLPOLY_GET_NORMAL(poly->normal.z);
                    posResult->x = radius * nx + posIntersect.x;
                    posResult->y = radius * ny + posIntersect.y;
                    posResult->z = radius * nz + posIntersect.z;
                }
                *outPoly = poly;
                *outBgId = bgId;
            }
        } else {
            // if the radius is less than the distance travelled on the xz plane, also test for floor collisions
            bccFlags = SQ(radius) < (SQ(dx) + SQ(dz))
                           ? (BGCHECK_CHECK_ALL & ~BGCHECK_CHECK_CEILING)
                           : (BGCHECK_CHECK_ALL & ~BGCHECK_CHECK_FLOOR & ~BGCHECK_CHECK_CEILING);

            // perform a straight line test to see if a line at posNext.y + checkHeight from posPrev.xz to posNext.xz
            // passes through any wall and possibly floor polys
            checkLineNext = *posNext;
            checkLineNext.y += checkHeight;
            checkLinePrev = *posPrev;
            checkLinePrev.y = checkLineNext.y;
            result = BgCheck_CheckLineImpl(colCtx, xpFlags, COLPOLY_IGNORE_NONE, &checkLinePrev, &checkLineNext,
                                           &posIntersect, &poly, &bgId, actor, 1.0f, bccFlags);

            if (result) {
                nx2 = COLPOLY_GET_NORMAL(poly->normal.x);
                nz2 = COLPOLY_GET_NORMAL(poly->normal.z);
                n2XZDist = sqrtf(SQ(nx2) + SQ(nz2));

                // if poly is not a "flat" floor or "flat" ceiling
                if (!IS_ZERO(n2XZDist)) {
                    // normalize nx,nz and multiply each by the radius to go back to the other side of the wall
                    f32temp = 1.0f / n2XZDist;
                    temp_f0 = radius * f32temp;
                    posResult->x = temp_f0 * nx2 + posIntersect.x;
                    posResult->z = temp_f0 * nz2 + posIntersect.z;
                    *outPoly = poly;
                    *outBgId = bgId;
                    result = true;
                }
            }
        }
    }

    sphCenter = *posResult;
    dynaPolyCollision = false;
    sphCenter.y += checkHeight;
    // test if sphere (sphCenter, radius) collides with a dynamic wall, displacing the x/z coordinates
    if (BgCheck_SphVsDynaWall(colCtx, xpFlags, &posResult->x, &posResult->z, &sphCenter, radius, outPoly, outBgId,
                              actor)) {
        result = true;
        dynaPolyCollision = true;
        sphCenter = *posResult;
        sphCenter.y += checkHeight;
    }
    // test if sphere (sphCenter, radius) collides with a static wall, displacing the x/z coordinates
    if (BgCheck_PosInStaticBoundingBox(colCtx, posNext) == true &&
        // possible bug? if the sphere's radius is smaller than the distance to a subdivision boundary, some static
        // polys will be missed
        BgCheck_SphVsStaticWall(BgCheck_GetNearestStaticLookup(colCtx, lookupTbl, posResult), colCtx, xpFlags,
                                &posResult->x, &posResult->z, &sphCenter, radius, outPoly)) {
        *outBgId = BGCHECK_SCENE;
        result = true;
    }
    // if a collision with a dyna poly was detected
    if (dynaPolyCollision == true || *outBgId != BGCHECK_SCENE) {
        if (BgCheck_CheckLineImpl(colCtx, xpFlags, COLPOLY_IGNORE_NONE, posPrev, posResult, &posIntersect2, &poly,
                                  &bgId2, actor, 1.0f, BGCHECK_CHECK_ONE_FACE | BGCHECK_CHECK_WALL)) {
            f32 nx3 = COLPOLY_GET_NORMAL(poly->normal.x);
            f32 nz3 = COLPOLY_GET_NORMAL(poly->normal.z);

            n3XZDist = sqrtf(SQ(nx3) + SQ(nz3));

            // if poly is not a "flat" floor or "flat" ceiling
            if (!IS_ZERO(n3XZDist)) {
                // normalize nx,nz and multiply each by the radius to go back to the other side of the wall
                f32temp = 1.0f / n3XZDist;
                temp_f0_2 = radius * f32temp;
                posResult->x = temp_f0_2 * nx3 + posIntersect2.x;
                posResult->z = temp_f0_2 * nz3 + posIntersect2.z;
                *outPoly = poly;
                *outBgId = bgId2;
                result = true;
            }
        }
    }
    return result;
}

s32 BgCheck_CheckWallImpl(CollisionContext* colCtx, u16 xpFlags, Vec3f* posResult, Vec3f* posNext, Vec3f* posPrev,
                          f32 radius, CollisionPoly** outPoly, s32* outBgId, Actor* actor, f32 checkHeight, u8 argA) {
#if FISHMOD_DEBUG
    Vec3f next = *posNext; // (posResult may be posNext)
    Vec3f prev = *posPrev;
#endif
    s32 result = BgCheck_CheckWallImplBody(colCtx, xpFlags, posResult, posNext, posPrev, radius, outPoly, outBgId,
                                           actor, checkHeight, argA);

#if FISHMOD_DEBUG
    if (gFishmodColLog != NULL) {
        ColLog_Key(ColLog_KeyF(ColLog_KeyF(ColLog_KeyF(ColLog_KeyF(ColLog_KeyF(ColLog_KeyF(ColLog_KeyWord(
                                                                                                  2166136261u,
                                                                                                  1 ^ (u32)actor),
                                                                                              next.x),
                                                                                  next.y),
                                                                      next.z),
                                                          prev.x),
                                              prev.z),
                               radius));
        ColLog_Begin(1, actor);
        ColLog_Word(xpFlags);
        ColLog_Vec(&next);
        ColLog_Vec(&prev);
        ColLog_F(radius);
        ColLog_F(checkHeight);
        ColLog_Word(argA);
        ColLog_Word(result);
        ColLog_Vec(posResult);
        ColLog_Word(*outBgId);
        ColLog_Word(ColLog_Poly(colCtx, *outPoly, *outBgId));
    }
#endif
    return result;
}

/**
 * Public. Tests if moving from `posPrev` to `posNext` will collide with a "wall"
 * `radius` is used to form a sphere for collision detection purposes
 * `checkHeight` is the positive height above posNext to perform certain checks
 * returns true if a collision is detected, else false
 * `outPoly` returns the closest poly detected
 */
s32 BgCheck_EntitySphVsWall1(CollisionContext* colCtx, Vec3f* posResult, Vec3f* posNext, Vec3f* posPrev, f32 radius,
                             CollisionPoly** outPoly, f32 checkHeight) {
    s32 bgId;

    return BgCheck_CheckWallImpl(colCtx, COLPOLY_IGNORE_ENTITY, posResult, posNext, posPrev, radius, outPoly, &bgId,
                                 NULL, checkHeight, 0);
}

/**
 * Public. Tests if moving from `posPrev` to `posNext` will collide with a "wall"
 * `radius` is used to form a sphere for collision detection purposes
 * `checkHeight` is the positive height above posNext to perform certain checks
 * returns true if a collision is detected, else false
 * `outPoly` returns the closest poly detected, while `outBgId` returns the poly owner
 */
s32 BgCheck_EntitySphVsWall2(CollisionContext* colCtx, Vec3f* posResult, Vec3f* posNext, Vec3f* posPrev, f32 radius,
                             CollisionPoly** outPoly, s32* outBgId, f32 checkHeight) {
    return BgCheck_CheckWallImpl(colCtx, COLPOLY_IGNORE_ENTITY, posResult, posNext, posPrev, radius, outPoly, outBgId,
                                 NULL, checkHeight, 0);
}

/**
 * Public. Tests if moving from `posPrev` to `posNext` will collide with a "wall"
 * `radius` is used to form a sphere for collision detection purposes
 * `checkHeight` is the positive height above posNext to perform certain checks
 * `actor` is the actor performing the check, allowing it to be skipped
 * returns true if a collision is detected, else false
 * `outPoly` returns the closest poly detected, while `outBgId` returns the poly owner
 */
s32 BgCheck_EntitySphVsWall3(CollisionContext* colCtx, Vec3f* posResult, Vec3f* posNext, Vec3f* posPrev, f32 radius,
                             CollisionPoly** outPoly, s32* outBgId, Actor* actor, f32 checkHeight) {
    return BgCheck_CheckWallImpl(colCtx, COLPOLY_IGNORE_ENTITY, posResult, posNext, posPrev, radius, outPoly, outBgId,
                                 actor, checkHeight, 0);
}

/***
 * Public. Tests if moving from `posPrev` to `posNext` will collide with a "wall"
 * Skips a check that occurs only when moving on the xz plane
 * `radius` is used to form a sphere for collision detection purposes
 * `checkHeight` is the positive height above posNext to perform certain checks
 * `actor` is the actor performing the check, allowing it to be skipped
 * returns true if a collision is detected, else false
 * `outPoly` returns the closest poly detected, while `outBgId` returns the poly owner
 */
s32 BgCheck_EntitySphVsWall4(CollisionContext* colCtx, Vec3f* posResult, Vec3f* posNext, Vec3f* posPrev, f32 radius,
                             CollisionPoly** outPoly, s32* outBgId, Actor* actor, f32 checkHeight) {
    return BgCheck_CheckWallImpl(colCtx, COLPOLY_IGNORE_ENTITY, posResult, posNext, posPrev, radius, outPoly, outBgId,
                                 actor, checkHeight, 1);
}

/***
 * Tests for collision with a ceiling poly
 * `checkHeight` should be a positive value
 * returns true if a collision occurs, else false
 * `outPoly` returns the poly collided with, while `outBgId` returns the owner of the poly
 * `outY` returns the y coordinate of pos needed to not collide with `outPoly`
 */
static s32 BgCheck_CheckCeilingImplBody(CollisionContext* colCtx, u16 xpFlags, f32* outY, Vec3f* pos, f32 checkHeight,
                             CollisionPoly** outPoly, s32* outBgId, Actor* actor) {
    StaticLookup* lookupTbl;
    StaticLookup* lookup;
    s32 result;
    Vec3f posTemp;
    f32 tempY;

    *outBgId = BGCHECK_SCENE;
    *outY = pos->y;

#if DEBUG_FEATURES
    if (BgCheck_PosErrorCheck(pos, "../z_bgcheck.c", 5206) == true) {
        if (actor != NULL) {
            PRINTF(T("こいつ,pself_actor->name %d\n", "This guy, pself_actor->name %d\n"), actor->id);
        }
    }
#endif

    lookupTbl = colCtx->lookupTbl;
    if (!BgCheck_PosInStaticBoundingBox(colCtx, pos)) {
        return false;
    }

    lookup = BgCheck_GetNearestStaticLookup(colCtx, lookupTbl, pos);
    result = BgCheck_CheckStaticCeiling(lookup, xpFlags, colCtx, outY, pos, checkHeight, outPoly);

    posTemp = *pos;
    posTemp.y = *outY;
    tempY = *outY;

    if (BgCheck_CheckDynaCeiling(colCtx, xpFlags, &tempY, &posTemp, checkHeight, outPoly, outBgId, actor)) {
        *outY = tempY;
        result = true;
    }
    return result;
}

s32 BgCheck_CheckCeilingImpl(CollisionContext* colCtx, u16 xpFlags, f32* outY, Vec3f* pos, f32 checkHeight,
                             CollisionPoly** outPoly, s32* outBgId, Actor* actor) {
    s32 result = BgCheck_CheckCeilingImplBody(colCtx, xpFlags, outY, pos, checkHeight, outPoly, outBgId, actor);

#if FISHMOD_DEBUG
    if (gFishmodColLog != NULL) {
        ColLog_Begin(2, actor);
        ColLog_Word(xpFlags);
        ColLog_Vec(pos);
        ColLog_F(checkHeight);
        ColLog_Word(result);
        ColLog_F(*outY);
        ColLog_Word(*outBgId);
        ColLog_Word(result ? ColLog_Poly(colCtx, *outPoly, *outBgId) : 0); // (the poly is only set on a hit)
    }
#endif
    return result;
}

/**
 * Tests for collision with any ceiling poly
 * `checkHeight` must be a positive value
 * returns true if a collision occurs, else false
 * `outY` returns the displaced y coordinate needed to not collide with the poly
 */
s32 BgCheck_AnyCheckCeiling(CollisionContext* colCtx, f32* outY, Vec3f* pos, f32 checkHeight) {
    CollisionPoly* poly;
    s32 bgId;

    return BgCheck_CheckCeilingImpl(colCtx, COLPOLY_IGNORE_NONE, outY, pos, checkHeight, &poly, &bgId, NULL);
}

/**
 * Tests for collision with any entity solid ceiling poly
 * `checkHeight` must be a positive value
 * returns true if a collision occurs, else false
 * `outY` returns the displaced y coordinate needed to not collide with the poly
 */
s32 BgCheck_EntityCheckCeiling(CollisionContext* colCtx, f32* outY, Vec3f* pos, f32 checkHeight,
                               CollisionPoly** outPoly, s32* outBgId, Actor* actor) {
    return BgCheck_CheckCeilingImpl(colCtx, COLPOLY_IGNORE_ENTITY, outY, pos, checkHeight, outPoly, outBgId, actor);
}

/**
 * Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 * `posB`? `posResult` returns the point of intersection
 * `outPoly` returns the pointer to the intersected poly, while `outBgId` returns the entity the poly belongs to
 */
static s32 BgCheck_CheckLineImplBody(CollisionContext* colCtx, u16 xpFlags1, u16 xpFlags2, Vec3f* posA, Vec3f* posB,
                          Vec3f* posResult, CollisionPoly** outPoly, s32* outBgId, Actor* actor, f32 chkDist,
                          u32 bccFlags) {
    StaticLookup* lookupTbl = colCtx->lookupTbl;
    StaticLookup* iLookup;
    s32 subdivMin[3];
    s32 subdivMax[3];
    s32 i;
    s32 result;
    f32 distSq;
    Vec3f posBTemp = *posB;
    Vec3f sectorMin;
    Vec3f sectorMax;

    *outBgId = BGCHECK_SCENE;

#if DEBUG_FEATURES
    if (BgCheck_PosErrorCheck(posA, "../z_bgcheck.c", 5334) == true ||
        BgCheck_PosErrorCheck(posB, "../z_bgcheck.c", 5335) == true) {
        if (actor != NULL) {
            PRINTF(T("こいつ,pself_actor->name %d\n", "This guy, pself_actor->name %d\n"), actor->id);
        } else {
            PRINTF(T("pself_actor == NULLで犯人不明\n", "pself_actor == NULL culprit unknown\n"));
        }
    }
#endif

    BgCheck_ResetPolyCheckTbl(&colCtx->polyNodes, colCtx->colHeader->numPolygons);
    BgCheck_GetStaticLookupIndicesFromPos(colCtx, posA, (Vec3i*)&subdivMin);
    BgCheck_GetStaticLookupIndicesFromPos(colCtx, &posBTemp, (Vec3i*)&subdivMax);
    *posResult = *posB;
    result = false;
    distSq = 1.0e38f;
    *outPoly = NULL;

    if (subdivMin[0] != subdivMax[0] || subdivMin[1] != subdivMax[1] || subdivMin[2] != subdivMax[2]) {
        s32 k;
        s32 temp_lo;
        s32 j;

        for (i = 0; i < 3; i++) {
            if (subdivMax[i] < subdivMin[i]) {
                j = subdivMax[i];
                subdivMax[i] = subdivMin[i];
                subdivMin[i] = j;
            }
        }
        temp_lo = colCtx->subdivAmount.x * colCtx->subdivAmount.y;
        iLookup = lookupTbl + subdivMin[2] * temp_lo;
        sectorMin.z = subdivMin[2] * colCtx->subdivLength.z + colCtx->minBounds.z;
        sectorMax.z = colCtx->subdivLength.z + sectorMin.z;

        for (i = subdivMin[2]; i < subdivMax[2] + 1; i++) {
            StaticLookup* jLookup = iLookup + subdivMin[1] * colCtx->subdivAmount.x;

            sectorMin.y = subdivMin[1] * colCtx->subdivLength.y + colCtx->minBounds.y;
            sectorMax.y = colCtx->subdivLength.y + sectorMin.y;

            for (j = subdivMin[1]; j < subdivMax[1] + 1; j++) {
                StaticLookup* lookup = jLookup + subdivMin[0];

                sectorMin.x = subdivMin[0] * colCtx->subdivLength.x + colCtx->minBounds.x;
                sectorMax.x = colCtx->subdivLength.x + sectorMin.x;

                for (k = subdivMin[0]; k < subdivMax[0] + 1; k++) {
                    // collision-opt: a cell with none of the lists the test looks at is passed over before the line
                    // is tested against its cube (BgCheck_CheckLineInSubdivision would test nothing there, and the
                    // cube test has no effects): the same answers
                    if (BgCheck_LookupHasLineLists(lookup, bccFlags) &&
                        Math3D_LineVsCube(&sectorMin, &sectorMax, posA, &posBTemp) == true &&
                        BgCheck_CheckLineInSubdivision(lookup, colCtx, xpFlags1, xpFlags2, posA, &posBTemp, posResult,
                                                       outPoly, chkDist, &distSq, bccFlags)) {
                        result = true;
                    }

                    lookup++;
                    sectorMin.x += colCtx->subdivLength.x;
                    sectorMax.x += colCtx->subdivLength.x;
                }

                jLookup += colCtx->subdivAmount.x;
                sectorMin.y += colCtx->subdivLength.y;
                sectorMax.y += colCtx->subdivLength.y;
            }

            iLookup += temp_lo;
            sectorMin.z += colCtx->subdivLength.z;
            sectorMax.z += colCtx->subdivLength.z;
        }
    } else if (!BgCheck_PosInStaticBoundingBox(colCtx, posA)) {
        return false;
    } else {
        result =
            BgCheck_CheckLineInSubdivision(BgCheck_GetNearestStaticLookup(colCtx, lookupTbl, posA), colCtx, xpFlags1,
                                           xpFlags2, posA, &posBTemp, posResult, outPoly, chkDist, &distSq, bccFlags);
        if (result == true) {
            distSq = Math3D_Vec3fDistSq(posResult, posA);
        }
    }
    if ((bccFlags & BGCHECK_CHECK_DYNA) &&
        BgCheck_CheckLineAgainstDyna(colCtx, xpFlags1, posA, &posBTemp, posResult, outPoly, &distSq, outBgId, actor,
                                     chkDist, bccFlags)) {
        result = true;
    }
    return result;
}

s32 BgCheck_CheckLineImpl(CollisionContext* colCtx, u16 xpFlags1, u16 xpFlags2, Vec3f* posA, Vec3f* posB,
                          Vec3f* posResult, CollisionPoly** outPoly, s32* outBgId, Actor* actor, f32 chkDist,
                          u32 bccFlags) {
#if FISHMOD_DEBUG
    Vec3f a = *posA;
    Vec3f b = *posB;
#endif
    s32 result = BgCheck_CheckLineImplBody(colCtx, xpFlags1, xpFlags2, posA, posB, posResult, outPoly, outBgId, actor,
                                           chkDist, bccFlags);

#if FISHMOD_DEBUG
    if (gFishmodColLog != NULL) {
        ColLog_Begin(3, actor);
        ColLog_Word(xpFlags1);
        ColLog_Word(xpFlags2);
        ColLog_Vec(&a);
        ColLog_Vec(&b);
        ColLog_F(chkDist);
        ColLog_Word(bccFlags);
        ColLog_Word(result);
        if (result) { // (the result's point and poly are only meaningful on a hit)
            ColLog_Vec(posResult);
            ColLog_Word(*outBgId);
            ColLog_Word(ColLog_Poly(colCtx, *outPoly, *outBgId));
        }
    }
#endif
    return result;
}

/**
 * Get bccFlags
 */
u32 BgCheck_GetBccFlags(s32 chkWall, s32 chkFloor, s32 chkCeil, s32 chkOneFace, s32 chkDyna) {
    u32 result = 0;

    if (chkWall) {
        result = BGCHECK_CHECK_WALL;
    }
    if (chkFloor) {
        result |= BGCHECK_CHECK_FLOOR;
    }
    if (chkCeil) {
        result |= BGCHECK_CHECK_CEILING;
    }
    if (chkOneFace) {
        result |= BGCHECK_CHECK_ONE_FACE;
    }
    if (chkDyna) {
        result |= BGCHECK_CHECK_DYNA;
    }
    return result;
}

/**
 * Public. Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 */
s32 BgCheck_CameraLineTest1(CollisionContext* colCtx, Vec3f* posA, Vec3f* posB, Vec3f* posResult,
                            CollisionPoly** outPoly, s32 chkWall, s32 chkFloor, s32 chkCeil, s32 chkOneFace,
                            s32* bgId) {
    return BgCheck_CheckLineImpl(colCtx, COLPOLY_IGNORE_CAMERA, COLPOLY_IGNORE_NONE, posA, posB, posResult, outPoly,
                                 bgId, NULL, 1.0f, BgCheck_GetBccFlags(chkWall, chkFloor, chkCeil, chkOneFace, true));
}

/**
 * Public. Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 */
s32 BgCheck_CameraLineTest2(CollisionContext* colCtx, Vec3f* posA, Vec3f* posB, Vec3f* posResult,
                            CollisionPoly** outPoly, s32 chkWall, s32 chkFloor, s32 chkCeil, s32 chkOneFace,
                            s32* bgId) {
    return BgCheck_CheckLineImpl(colCtx, COLPOLY_IGNORE_NONE, COLPOLY_IGNORE_CAMERA, posA, posB, posResult, outPoly,
                                 bgId, NULL, 1.0f, BgCheck_GetBccFlags(chkWall, chkFloor, chkCeil, chkOneFace, true));
}

/**
 * Public. Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 */
s32 BgCheck_EntityLineTest1(CollisionContext* colCtx, Vec3f* posA, Vec3f* posB, Vec3f* posResult,
                            CollisionPoly** outPoly, s32 chkWall, s32 chkFloor, s32 chkCeil, s32 chkOneFace,
                            s32* bgId) {
    return BgCheck_CheckLineImpl(colCtx, COLPOLY_IGNORE_ENTITY, COLPOLY_IGNORE_NONE, posA, posB, posResult, outPoly,
                                 bgId, NULL, 1.0f, BgCheck_GetBccFlags(chkWall, chkFloor, chkCeil, chkOneFace, true));
}

/**
 * Public. Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 */
s32 BgCheck_EntityLineTest2(CollisionContext* colCtx, Vec3f* posA, Vec3f* posB, Vec3f* posResult,
                            CollisionPoly** outPoly, s32 chkWall, s32 chkFloor, s32 chkCeil, s32 chkOneFace, s32* bgId,
                            Actor* actor) {
    return BgCheck_CheckLineImpl(colCtx, COLPOLY_IGNORE_ENTITY, COLPOLY_IGNORE_NONE, posA, posB, posResult, outPoly,
                                 bgId, actor, 1.0f, BgCheck_GetBccFlags(chkWall, chkFloor, chkCeil, chkOneFace, true));
}

/**
 * Public. Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 */
s32 BgCheck_EntityLineTest3(CollisionContext* colCtx, Vec3f* posA, Vec3f* posB, Vec3f* posResult,
                            CollisionPoly** outPoly, s32 chkWall, s32 chkFloor, s32 chkCeil, s32 chkOneFace, s32* bgId,
                            Actor* actor, f32 chkDist) {
    return BgCheck_CheckLineImpl(colCtx, COLPOLY_IGNORE_ENTITY, COLPOLY_IGNORE_NONE, posA, posB, posResult, outPoly,
                                 bgId, actor, chkDist,
                                 BgCheck_GetBccFlags(chkWall, chkFloor, chkCeil, chkOneFace, true));
}

/**
 * Public. Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 */
s32 BgCheck_ProjectileLineTest(CollisionContext* colCtx, Vec3f* posA, Vec3f* posB, Vec3f* posResult,
                               CollisionPoly** outPoly, s32 chkWall, s32 chkFloor, s32 chkCeil, s32 chkOneFace,
                               s32* bgId) {
    return BgCheck_CheckLineImpl(colCtx, COLPOLY_IGNORE_PROJECTILES, COLPOLY_IGNORE_NONE, posA, posB, posResult,
                                 outPoly, bgId, NULL, 1.0f,
                                 BgCheck_GetBccFlags(chkWall, chkFloor, chkCeil, chkOneFace, true));
}

/**
 * Public. Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 */
s32 BgCheck_AnyLineTest1(CollisionContext* colCtx, Vec3f* posA, Vec3f* posB, Vec3f* posResult, CollisionPoly** outPoly,
                         s32 chkOneFace) {
    return BgCheck_AnyLineTest2(colCtx, posA, posB, posResult, outPoly, true, true, true, chkOneFace);
}

/**
 * Public. Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 */
s32 BgCheck_AnyLineTest2(CollisionContext* colCtx, Vec3f* posA, Vec3f* posB, Vec3f* posResult, CollisionPoly** outPoly,
                         s32 chkWall, s32 chkFloor, s32 chkCeil, s32 chkOneFace) {
    s32 bgId;

    return BgCheck_CheckLineImpl(colCtx, COLPOLY_IGNORE_NONE, COLPOLY_IGNORE_NONE, posA, posB, posResult, outPoly,
                                 &bgId, NULL, 1.0f, BgCheck_GetBccFlags(chkWall, chkFloor, chkCeil, chkOneFace, true));
}

/**
 * Public. Tests if a line from `posA` to `posB` intersects with a poly
 * returns true if it does, else false
 */
s32 BgCheck_AnyLineTest3(CollisionContext* colCtx, Vec3f* posA, Vec3f* posB, Vec3f* posResult, CollisionPoly** outPoly,
                         s32 chkWall, s32 chkFloor, s32 chkCeil, s32 chkOneFace, s32* bgId) {
    return BgCheck_CheckLineImpl(colCtx, COLPOLY_IGNORE_NONE, COLPOLY_IGNORE_NONE, posA, posB, posResult, outPoly, bgId,
                                 NULL, 1.0f, BgCheck_GetBccFlags(chkWall, chkFloor, chkCeil, chkOneFace, true));
}

/**
 * Get first poly intersecting sphere `center` `radius`
 * ignores `actor` dyna poly
 * returns true if any poly intersects the sphere, else false
 * `outPoly` returns the pointer of the first poly found that intersects
 * @bug `outBgId` always returns BGCHECK_SCENE due to a bug in `BgCheck_SphVsFirstDynaPoly`
 */
static s32 BgCheck_SphVsFirstPolyImplBody(CollisionContext* colCtx, u16 xpFlags, CollisionPoly** outPoly, s32* outBgId,
                               Vec3f* center, f32 radius, Actor* actor, u16 bciFlags) {
    StaticLookup* lookup;

    *outBgId = BGCHECK_SCENE;

#if DEBUG_FEATURES
    if (BgCheck_PosErrorCheck(center, "../z_bgcheck.c", 5852) == true) {
        if (actor != NULL) {
            PRINTF(T("こいつ,pself_actor->name %d\n", "This guy, pself_actor->name %d\n"), actor->id);
        }
    }
#endif

    lookup = BgCheck_GetStaticLookup(colCtx, colCtx->lookupTbl, center);
    if (lookup == NULL) {
        return false;
    } else if (BgCheck_SphVsFirstStaticPoly(lookup, xpFlags, colCtx, center, radius, outPoly, bciFlags) ||
               BgCheck_SphVsFirstDynaPoly(colCtx, xpFlags, outPoly, outBgId, center, radius, actor, bciFlags)) {
        return true;
    }
    return false;
}

s32 BgCheck_SphVsFirstPolyImpl(CollisionContext* colCtx, u16 xpFlags, CollisionPoly** outPoly, s32* outBgId,
                               Vec3f* center, f32 radius, Actor* actor, u16 bciFlags) {
    s32 result = BgCheck_SphVsFirstPolyImplBody(colCtx, xpFlags, outPoly, outBgId, center, radius, actor, bciFlags);

#if FISHMOD_DEBUG
    if (gFishmodColLog != NULL) {
        ColLog_Begin(4, actor);
        ColLog_Word(xpFlags);
        ColLog_Vec(center);
        ColLog_F(radius);
        ColLog_Word(bciFlags);
        ColLog_Word(result);
        if (result) {
            ColLog_Word(*outBgId);
            ColLog_Word(ColLog_Poly(colCtx, *outPoly, *outBgId));
        }
    }
#endif
    return result;
}

/**
 * Public get first poly intersecting sphere `center` `radius`
 */
s32 BgCheck_SphVsFirstPoly(CollisionContext* colCtx, Vec3f* center, f32 radius) {
    CollisionPoly* poly;
    s32 bgId;

    return BgCheck_SphVsFirstPolyImpl(colCtx, COLPOLY_IGNORE_NONE, &poly, &bgId, center, radius, NULL,
                                      BGCHECK_IGNORE_NONE);
}

/**
 * Public get first wall poly intersecting sphere `center` `radius`
 */
s32 BgCheck_SphVsFirstWall(CollisionContext* colCtx, Vec3f* center, f32 radius) {
    CollisionPoly* poly;
    s32 bgId;

    return BgCheck_SphVsFirstPolyImpl(colCtx, COLPOLY_IGNORE_NONE, &poly, &bgId, center, radius, NULL,
                                      BGCHECK_IGNORE_FLOOR | BGCHECK_IGNORE_CEILING);
}

/**
 * Init SSNodeList
 */
void SSNodeList_Initialize(SSNodeList* this) {
    this->max = 0;
    this->count = 0;
    this->tbl = NULL;
    this->polyCheckTbl = NULL;
}

/**
 * Allocate SSNodeList
 * tblMax is the number of SSNode records to allocate
 * numPolys is the number of polygons defined within the CollisionHeader
 */
void SSNodeList_Alloc(PlayState* play, SSNodeList* this, s32 tblMax, s32 numPolys) {
    this->max = tblMax;
    this->count = 0;
    this->tbl = THA_AllocTailAlign(&play->state.tha, tblMax * sizeof(SSNode), ALIGNOF_MASK(SSNode));

    ASSERT(this->tbl != NULL, "this->short_slist_node_tbl != NULL", "../z_bgcheck.c", 5975);

    this->polyCheckTbl = GAME_STATE_ALLOC(&play->state, numPolys, "../z_bgcheck.c", 5979);

    ASSERT(this->polyCheckTbl != NULL, "this->polygon_check != NULL", "../z_bgcheck.c", 5981);
    // fishmod: the table holds check numbers now (BgCheck_ResetPolyCheckTbl): it starts clear
    bzero(this->polyCheckTbl, numPolys);
    sPolyCheckStamp = 0;
}

/**
 * Get next SSNodeList SSNode
 */
SSNode* SSNodeList_GetNextNode(SSNodeList* this) {
    SSNode* result = &this->tbl[this->count];

    this->count++;
    ASSERT(this->count < this->max, "this->short_slist_node_last_index < this->short_slist_node_size", "../z_bgcheck.c",
           5998);
    if (!(this->count < this->max)) {
        return NULL;
    }
    return result;
}

/**
 * Get next SSNodeList SSNode index
 */
u16 SSNodeList_GetNextNodeIdx(SSNodeList* this) {
    u16 new_index = this->count++;

    ASSERT(new_index < this->max, "new_index < this->short_slist_node_size", "../z_bgcheck.c", 6021);
    return new_index;
}

/**
 * Initialize ScaleRotPos
 */
void ScaleRotPos_Initialize(ScaleRotPos* srp) {
    srp->scale.x = srp->scale.y = srp->scale.z = 1.0f;
    srp->pos.x = srp->pos.y = srp->pos.z = 0.0f;
    srp->rot.x = srp->rot.y = srp->rot.z = 0;
}

/**
 * Set ScaleRotPos
 */
void ScaleRotPos_SetValue(ScaleRotPos* srp, Vec3f* scale, Vec3s* rot, Vec3f* pos) {
    srp->scale = *scale;
    srp->rot = *rot;
    srp->pos = *pos;
}

/**
 * ScaleRotPos equality test
 */
s32 ScaleRotPos_Equals(ScaleRotPos* a, ScaleRotPos* b) {
    if (a->scale.x != b->scale.x || a->scale.y != b->scale.y || a->scale.z != b->scale.z || a->rot.x != b->rot.x ||
        a->rot.y != b->rot.y || a->rot.z != b->rot.z || a->pos.x != b->pos.x || a->pos.y != b->pos.y ||
        a->pos.z != b->pos.z) {
        return false;
    }
    return true;
}

/**
 * Reset DynaLookup lists
 */
void DynaLookup_ResetLists(DynaLookup* dynaLookup) {
    SSList_SetNull(&dynaLookup->ceiling);
    SSList_SetNull(&dynaLookup->wall);
    SSList_SetNull(&dynaLookup->floor);
}

/**
 * Reset DynaLookup
 */
void DynaLookup_Reset(DynaLookup* dynaLookup) {
    dynaLookup->polyStartIndex = 0;
    DynaLookup_ResetLists(dynaLookup);
}

/**
 * Reset vtxStartIndex
 */
void DynaLookup_ResetVtxStartIndex(u16* vtxStartIndex) {
    *vtxStartIndex = 0;
}

/**
 * Initialize BgActor
 */
void BgActor_Initialize(UNUSED PlayState* play, BgActor* bgActor) {
    bgActor->actor = NULL;
    bgActor->colHeader = NULL;
    ScaleRotPos_Initialize(&bgActor->prevTransform);
    ScaleRotPos_Initialize(&bgActor->curTransform);
    DynaLookup_Reset(&bgActor->dynaLookup);
    DynaLookup_ResetVtxStartIndex(&bgActor->vtxStartIndex);
    bgActor->boundingSphere.center.x = bgActor->boundingSphere.center.y = bgActor->boundingSphere.center.z = 0;
    bgActor->boundingSphere.radius = 0;
}

/**
 * setActor internal
 */
void BgActor_SetActor(BgActor* bgActor, Actor* actor, CollisionHeader* colHeader) {
    bgActor->actor = actor;
    bgActor->colHeader = colHeader;
    bgActor->prevTransform.scale = actor->scale;
    bgActor->prevTransform.rot = actor->shape.rot;
    bgActor->prevTransform.rot.x--;
    bgActor->prevTransform.pos = actor->world.pos;
    bgActor->curTransform.scale = actor->scale;
    bgActor->curTransform.rot = actor->shape.rot;
    bgActor->curTransform.pos = actor->world.pos;
}

/**
 * Test if the BgActor transform is the same
 */
s32 BgActor_IsTransformUnchanged(BgActor* bgActor) {
    return ScaleRotPos_Equals(&bgActor->prevTransform, &bgActor->curTransform);
}

/**
 * NULL polyList
 */
void DynaPoly_NullPolyList(CollisionPoly** polyList) {
    *polyList = NULL;
}

/**
 * Allocate dyna.polyList
 */
void DynaPoly_AllocPolyList(PlayState* play, CollisionPoly** polyList, s32 numPolys) {
    *polyList = THA_AllocTailAlign(&play->state.tha, numPolys * sizeof(CollisionPoly), ALIGNOF_MASK(CollisionPoly));
    ASSERT(*polyList != NULL, "ptbl->pbuf != NULL", "../z_bgcheck.c", 6247);
}

/**
 * NULL vtxList
 */
void DynaPoly_NullVtxList(Vec3s** vtxList) {
    *vtxList = NULL;
}

/**
 * Allocate dyna.vtxList
 */
void DynaPoly_AllocVtxList(PlayState* play, Vec3s** vtxList, s32 numVtx) {
    *vtxList = THA_AllocTailAlign(&play->state.tha, numVtx * sizeof(Vec3s), ALIGNOF_MASK(Vec3s));
    ASSERT(*vtxList != NULL, "ptbl->pbuf != NULL", "../z_bgcheck.c", 6277);
}

/**
 * Update BgActor's prevTransform
 */
void DynaPoly_SetBgActorPrevTransform(UNUSED PlayState* play, BgActor* bgActor) {
    bgActor->prevTransform = bgActor->curTransform;
}

/**
 * Is BgActor Id
 */
s32 DynaPoly_IsBgIdBgActor(s32 bgId) {
    if (bgId < 0 || bgId >= BG_ACTOR_MAX) {
        return false;
    }
    return true;
}

/**
 * Init DynaCollisionContext
 */
void DynaPoly_Init(PlayState* play, DynaCollisionContext* dyna) {
    dyna->bitFlag = DYNAPOLY_INVALIDATE_LOOKUP;
    DynaPoly_NullPolyList(&dyna->polyList);
    DynaPoly_NullVtxList(&dyna->vtxList);
    DynaSSNodeList_Initialize(play, &dyna->polyNodes);
}

/**
 * Set DynaCollisionContext
 */
void DynaPoly_Alloc(PlayState* play, DynaCollisionContext* dyna) {
    s32 i;

    sDynaReachValid = false;

    for (i = 0; i < BG_ACTOR_MAX; i++) {
        BgActor_Initialize(play, &dyna->bgActors[i]);
        dyna->bgActorFlags[i] = 0;
    }
    sDynaHighWater = 0;
    DynaPoly_NullPolyList(&dyna->polyList);
    DynaPoly_AllocPolyList(play, &dyna->polyList, dyna->polyListMax);

    DynaPoly_NullVtxList(&dyna->vtxList);
    DynaPoly_AllocVtxList(play, &dyna->vtxList, dyna->vtxListMax);

    DynaSSNodeList_Initialize(play, &dyna->polyNodes);
    DynaSSNodeList_Alloc(play, &dyna->polyNodes, dyna->polyNodesMax);
}

/**
 * Set BgActor
 * original name: DynaPolyInfo_setActor
 */
s32 DynaPoly_SetBgActor(UNUSED PlayState* play, DynaCollisionContext* dyna, Actor* actor, CollisionHeader* colHeader) {
    s32 bgId;
    s32 foundSlot = false;

    for (bgId = 0; bgId < BG_ACTOR_MAX; bgId++) {
        if (!(dyna->bgActorFlags[bgId] & BGACTOR_IN_USE)) {
            dyna->bgActorFlags[bgId] |= BGACTOR_IN_USE;
            if (bgId + 1 > sDynaHighWater) { // fishmod: the loops over the slots stop past the last one used
                sDynaHighWater = bgId + 1;
            }
            foundSlot = true;
            break;
        }
    }

    if (!foundSlot) {
        PRINTF_COLOR_RED();
        PRINTF(T("DynaPolyInfo_setActor():ダイナミックポリゴン 空きインデックスはありません\n",
                 "DynaPolyInfo_setActor(): Dynamic polygon no free indexes\n"));
        PRINTF_RST();
        return BG_ACTOR_MAX;
    }

    BgActor_SetActor(&dyna->bgActors[bgId], actor, colHeader);
    dyna->bitFlag |= DYNAPOLY_INVALIDATE_LOOKUP;
    sDynaReachValid = false; // (this slot's sphere isn't made until DynaPoly_UpdateContext)
    sDynaActorBits[DynaPoly_ActorBit(actor) >> 5] |= 1u << (DynaPoly_ActorBit(actor) & 31);

    dyna->bgActorFlags[bgId] &= ~BGACTOR_1;
    PRINTF_COLOR_GREEN();
    PRINTF("DynaPolyInfo_setActor():index %d\n", bgId);
    PRINTF_RST();
    return bgId;
}

/**
 * Gets the actor assigned to `bgId`
 * possible orginal name: DynaPolyInfo_getActor
 */
DynaPolyActor* DynaPoly_GetActor(CollisionContext* colCtx, s32 bgId) {
    if (!DynaPoly_IsBgIdBgActor(bgId) || !(colCtx->dyna.bgActorFlags[bgId] & BGACTOR_IN_USE) ||
        colCtx->dyna.bgActorFlags[bgId] & BGACTOR_1) {
        return NULL;
    }
    return (DynaPolyActor*)colCtx->dyna.bgActors[bgId].actor;
}

void DynaPoly_DisableCollision(UNUSED PlayState* play, DynaCollisionContext* dyna, s32 bgId) {
    if (DynaPoly_IsBgIdBgActor(bgId)) {
        dyna->bgActorFlags[bgId] |= BGACTOR_COLLISION_DISABLED;
        dyna->bitFlag |= DYNAPOLY_INVALIDATE_LOOKUP;
    }
}

void DynaPoly_EnableCollision(UNUSED PlayState* play, DynaCollisionContext* dyna, s32 bgId) {
    if (DynaPoly_IsBgIdBgActor(bgId)) {
        dyna->bgActorFlags[bgId] &= ~BGACTOR_COLLISION_DISABLED;
        dyna->bitFlag |= DYNAPOLY_INVALIDATE_LOOKUP;
    }
}

void DynaPoly_DisableCeilingCollision(UNUSED PlayState* play, DynaCollisionContext* dyna, s32 bgId) {
    if (DynaPoly_IsBgIdBgActor(bgId)) {
        dyna->bgActorFlags[bgId] |= BGACTOR_CEILING_COLLISION_DISABLED;
        dyna->bitFlag |= DYNAPOLY_INVALIDATE_LOOKUP;
    }
}

void DynaPoly_EnableCeilingCollision(UNUSED PlayState* play, DynaCollisionContext* dyna, s32 bgId) {
    if (DynaPoly_IsBgIdBgActor(bgId)) {
        dyna->bgActorFlags[bgId] &= ~BGACTOR_CEILING_COLLISION_DISABLED;
        dyna->bitFlag |= DYNAPOLY_INVALIDATE_LOOKUP;
    }
}

/**
 * original name: DynaPolyInfo_delReserve
 */
void DynaPoly_DeleteBgActor(PlayState* play, DynaCollisionContext* dyna, s32 bgId) {
    DynaPolyActor* actor;

    PRINTF_COLOR_GREEN();
    PRINTF("DynaPolyInfo_delReserve():index %d\n", bgId);
    PRINTF_RST();
    if (!DynaPoly_IsBgIdBgActor(bgId)) {

#if DEBUG_FEATURES
        if (bgId == -1) {
            PRINTF_COLOR_GREEN();
            PRINTF(T("DynaPolyInfo_delReserve():削除されているはずの(?)\n"
                     "インデックス(== -1)のため,処理を中止します。\n",
                     "DynaPolyInfo_delReserve():The index that should have been deleted(?)\n"
                     " was(== -1), processing aborted.\n"));
            PRINTF_RST();
        } else {
            PRINTF_COLOR_RED();
            PRINTF(T("DynaPolyInfo_delReserve():"
                     "確保していない／出来なかったインデックスの解放のため、処理を中止します。index == %d\n",
                     "DynaPolyInfo_delReserve():"
                     " Unable to deallocate index / index unallocated, processing aborted. index == %d\n"),
                   bgId);
            PRINTF_RST();
        }
#endif

    } else {
        actor = DynaPoly_GetActor(&play->colCtx, bgId);
        if (actor != NULL) {

            actor->bgId = BGACTOR_NEG_ONE;
            dyna->bgActors[bgId].actor = NULL;
            dyna->bgActorFlags[bgId] |= BGACTOR_1;
        }
    }
}

void DynaPoly_InvalidateLookup(UNUSED PlayState* play, DynaCollisionContext* dyna) {
    dyna->bitFlag |= DYNAPOLY_INVALIDATE_LOOKUP;
}

/**
 * original name: DynaPolyInfo_expandSRT
 */
void DynaPoly_AddBgActorToLookup(UNUSED PlayState* play, DynaCollisionContext* dyna, s32 bgId, s32* vtxStartIndex,
                                 s32* polyStartIndex) {
    MtxF mtx;
    Actor* actor;
    STACK_PAD(s32);
    f32 radiusSq;
    f32 numVtxInverse;
    s32 i;
    Vec3f pos;
    Sphere16* sphere;
    Vec3s* dVtxList;
    STACK_PAD(s32);
    Vec3f newCenterPoint;
    f32 newRadiusSq;
    CollisionHeader* pbgdata;
    Vec3f newVtx;
    Vec3f vtxA;
    Vec3f vtxB;
    Vec3f vtxC;
    Vec3f newNormal;

    pbgdata = dyna->bgActors[bgId].colHeader;
    sphere = &dyna->bgActors[bgId].boundingSphere;
    actor = dyna->bgActors[bgId].actor;
    dyna->bgActors[bgId].dynaLookup.polyStartIndex = *polyStartIndex;
    dyna->bgActors[bgId].vtxStartIndex = *vtxStartIndex;
    pos = actor->world.pos;
    pos.y += actor->shape.yOffset * actor->scale.y;

    ScaleRotPos_SetValue(&dyna->bgActors[bgId].curTransform, &actor->scale, &actor->shape.rot, &pos);

    if (dyna->bgActorFlags[bgId] & BGACTOR_COLLISION_DISABLED) {
        return;
    }

#if DEBUG_FEATURES
    if (!(dyna->polyListMax >= *polyStartIndex + pbgdata->numPolygons)) {
        PRINTF_COLOR_RED();
        PRINTF(T("DynaPolyInfo_expandSRT():polygon over %dが%dを越えるとダメ\n",
                 "DynaPolyInfo_expandSRT():polygon over do not use if %d exceeds %d\n"),
               *polyStartIndex + pbgdata->numPolygons, dyna->polyListMax);
    }

    if (!(dyna->vtxListMax >= *vtxStartIndex + pbgdata->numVertices)) {
        PRINTF_COLOR_RED();
        PRINTF(T("DynaPolyInfo_expandSRT():vertex over %dが%dを越えるとダメ\n",
                 "DynaPolyInfo_expandSRT():vertex over do not use if %d exceeds %d\n"),
               *vtxStartIndex + pbgdata->numVertices, dyna->vtxListMax);
    }

    ASSERT(dyna->polyListMax >= *polyStartIndex + pbgdata->numPolygons,
           "pdyna_poly_info->poly_num >= *pstart_poly_index + pbgdata->poly_num", "../z_bgcheck.c", 6687);
    ASSERT(dyna->vtxListMax >= *vtxStartIndex + pbgdata->numVertices,
           "pdyna_poly_info->vert_num >= *pstart_vert_index + pbgdata->vtx_num", "../z_bgcheck.c", 6688);
#endif

    if (!(dyna->bitFlag & DYNAPOLY_INVALIDATE_LOOKUP) &&
        (BgActor_IsTransformUnchanged(&dyna->bgActors[bgId]) == true)) {
        s32 pi;

        for (pi = *polyStartIndex; pi < *polyStartIndex + pbgdata->numPolygons; pi++) {
            CollisionPoly* poly = &dyna->polyList[pi];
            s16 normalY = poly->normal.y;

            if (normalY > COLPOLY_SNORMAL(0.5f)) {
                s16 polyIndex = pi;

                DynaSSNodeList_SetSSListHead(&dyna->polyNodes, &dyna->bgActors[bgId].dynaLookup.floor, &polyIndex);
            } else if (normalY < COLPOLY_SNORMAL(-0.8f)) {
                if (!(dyna->bgActorFlags[bgId] & BGACTOR_CEILING_COLLISION_DISABLED)) {
                    s16 polyIndex = pi;

                    DynaSSNodeList_SetSSListHead(&dyna->polyNodes, &dyna->bgActors[bgId].dynaLookup.ceiling,
                                                 &polyIndex);
                }
            } else {
                s16 polyIndex = pi;

                DynaSSNodeList_SetSSListHead(&dyna->polyNodes, &dyna->bgActors[bgId].dynaLookup.wall, &polyIndex);
            }
        }

        *polyStartIndex += pbgdata->numPolygons;
        *vtxStartIndex += pbgdata->numVertices;
        return;
    }

    SkinMatrix_SetTranslateRotateYXZScale(
        &mtx, dyna->bgActors[bgId].curTransform.scale.x, dyna->bgActors[bgId].curTransform.scale.y,
        dyna->bgActors[bgId].curTransform.scale.z, dyna->bgActors[bgId].curTransform.rot.x,
        dyna->bgActors[bgId].curTransform.rot.y, dyna->bgActors[bgId].curTransform.rot.z,
        dyna->bgActors[bgId].curTransform.pos.x, dyna->bgActors[bgId].curTransform.pos.y,
        dyna->bgActors[bgId].curTransform.pos.z);

    numVtxInverse = 1.0f / pbgdata->numVertices;
    newCenterPoint.x = newCenterPoint.y = newCenterPoint.z = 0.0f;
    for (i = 0; i < pbgdata->numVertices; i++) {
        Vec3f vtx;
        Vec3f vtxT; // Vtx after mtx transform
        STACK_PAD(s32);

        Math_Vec3s_ToVec3f(&vtx, &pbgdata->vtxList[i]);
        SkinMatrix_Vec3fMtxFMultXYZ(&mtx, &vtx, &vtxT);
        BgCheck_Vec3fToVec3s(&dyna->vtxList[*vtxStartIndex + i], &vtxT);

        if (i == 0) {
            dyna->bgActors[bgId].minY = dyna->bgActors[bgId].maxY = vtxT.y;
        } else if (vtxT.y < dyna->bgActors[bgId].minY) {
            dyna->bgActors[bgId].minY = vtxT.y;
        } else if (dyna->bgActors[bgId].maxY < vtxT.y) {
            dyna->bgActors[bgId].maxY = vtxT.y;
        }
        newCenterPoint.x += vtxT.x;
        newCenterPoint.y += vtxT.y;
        newCenterPoint.z += vtxT.z;
    }

    newCenterPoint.x *= numVtxInverse;
    newCenterPoint.y *= numVtxInverse;
    newCenterPoint.z *= numVtxInverse;
    sphere->center.x = newCenterPoint.x;
    sphere->center.y = newCenterPoint.y;
    sphere->center.z = newCenterPoint.z;
    newRadiusSq = -SQ(10.0f);

    for (i = 0; i < pbgdata->numVertices; i++) {
        newVtx.x = dyna->vtxList[*vtxStartIndex + i].x;
        newVtx.y = dyna->vtxList[*vtxStartIndex + i].y;
        newVtx.z = dyna->vtxList[*vtxStartIndex + i].z;
        radiusSq = Math3D_Vec3fDistSq(&newVtx, &newCenterPoint);
        if (newRadiusSq < radiusSq) {
            newRadiusSq = radiusSq;
        }
    }

    sphere->radius = sqrtf(newRadiusSq) * 1.1f;

    for (i = 0; i < pbgdata->numPolygons; i++) {
        CollisionPoly* newPoly = &dyna->polyList[*polyStartIndex + i];
        f32 newNormMagnitude;

        *newPoly = pbgdata->polyList[i];

        // Yeah, this is all kinds of fake, but my God, it matches.
        newPoly->flags_vIA =
            (COLPOLY_VTX_INDEX(newPoly->flags_vIA) + *vtxStartIndex) | COLPOLY_VTX_FLAGS_MASKED((*newPoly).flags_vIA);
        newPoly->flags_vIB =
            (COLPOLY_VTX_INDEX(newPoly->flags_vIB) + *vtxStartIndex) | COLPOLY_VTX_FLAGS_MASKED((*newPoly).flags_vIB);
        newPoly->vIC = *vtxStartIndex + newPoly->vIC;
        dVtxList = dyna->vtxList;
        vtxA.x = dVtxList[(u32)COLPOLY_VTX_INDEX(newPoly->flags_vIA)].x;
        vtxA.y = dVtxList[(u32)COLPOLY_VTX_INDEX(newPoly->flags_vIA)].y;
        vtxA.z = dVtxList[(u32)COLPOLY_VTX_INDEX(newPoly->flags_vIA)].z;
        vtxB.x = dVtxList[(u32)COLPOLY_VTX_INDEX(newPoly->flags_vIB)].x;
        vtxB.y = dVtxList[(u32)COLPOLY_VTX_INDEX(newPoly->flags_vIB)].y;
        vtxB.z = dVtxList[(u32)COLPOLY_VTX_INDEX(newPoly->flags_vIB)].z;
        vtxC.x = dVtxList[newPoly->vIC].x;
        vtxC.y = dVtxList[newPoly->vIC].y;
        vtxC.z = dVtxList[newPoly->vIC].z;
        Math3D_SurfaceNorm(&vtxA, &vtxB, &vtxC, &newNormal);
        newNormMagnitude = Math3D_Vec3fMagnitude(&newNormal);

        if (!IS_ZERO(newNormMagnitude)) {
            newNormal.x *= (1.0f / newNormMagnitude);
            newNormal.y *= (1.0f / newNormMagnitude);
            newNormal.z *= (1.0f / newNormMagnitude);
            newPoly->normal.x = COLPOLY_SNORMAL(newNormal.x);
            newPoly->normal.y = COLPOLY_SNORMAL(newNormal.y);
            newPoly->normal.z = COLPOLY_SNORMAL(newNormal.z);
        }

        newPoly->dist = -DOTXYZ(newNormal, dVtxList[(u32)COLPOLY_VTX_INDEX(newPoly->flags_vIA)]);
        if (newNormal.y > 0.5f) {
            s16 polyId = *polyStartIndex + i;

            DynaSSNodeList_SetSSListHead(&dyna->polyNodes, &dyna->bgActors[bgId].dynaLookup.floor, &polyId);
        } else if (newNormal.y < -0.8f) {
            s16 polyId = *polyStartIndex + i;

            DynaSSNodeList_SetSSListHead(&dyna->polyNodes, &dyna->bgActors[bgId].dynaLookup.ceiling, &polyId);
        } else {
            s16 polyId = *polyStartIndex + i;

            DynaSSNodeList_SetSSListHead(&dyna->polyNodes, &dyna->bgActors[bgId].dynaLookup.wall, &polyId);
        }
    }

    *polyStartIndex += pbgdata->numPolygons;
    *vtxStartIndex += pbgdata->numVertices;
}

void DynaPoly_UnsetAllInteractFlags(PlayState* play, DynaCollisionContext* dyna, Actor* actor) {
    DynaPolyActor* dynaActor;
    s32 i;

    {
        u32 bit = DynaPoly_ActorBit(actor);

        if (!(sDynaActorBits[bit >> 5] & (1u << (bit & 31)))) {
            return; // (it holds no slot)
        }
    }
    for (i = 0; i < sDynaHighWater; i++) {
        if (dyna->bgActorFlags[i] & BGACTOR_IN_USE) {
            dynaActor = DynaPoly_GetActor(&play->colCtx, i);
            if (dynaActor != NULL && &dynaActor->actor == actor) {
                DynaPolyActor_UnsetAllInteractFlags((DynaPolyActor*)actor);
                break;
            }
        }
    }
}

/**
 * Original name: "DynaPolyInfo_setup"
 */
void DynaPoly_UpdateContext(PlayState* play, DynaCollisionContext* dyna) {
    DynaPolyActor* actor;
    s32 vtxStartIndex;
    s32 polyStartIndex;
    s32 i;

    DynaSSNodeList_ResetCount(&dyna->polyNodes);
    sDynaReachValid = false;

    for (i = 0; i < BG_ACTOR_MAX; i++) {
        DynaLookup_ResetLists(&dyna->bgActors[i].dynaLookup);
    }

    for (i = 0; i < sDynaHighWater; i++) {
        if (dyna->bgActorFlags[i] & BGACTOR_1) {
            // Initialize BgActor
            PRINTF_COLOR_GREEN();
            PRINTF(T("DynaPolyInfo_setup():削除 index=%d\n", "DynaPolyInfo_setup(): Delete index=%d\n"), i);
            PRINTF_RST();

            dyna->bgActorFlags[i] = 0;
            BgActor_Initialize(play, &dyna->bgActors[i]);
            dyna->bitFlag |= DYNAPOLY_INVALIDATE_LOOKUP;
        }
        if (dyna->bgActors[i].actor != NULL && dyna->bgActors[i].actor->update == NULL) {
            // Delete BgActor
            PRINTF_COLOR_GREEN();
            PRINTF(T("DynaPolyInfo_setup():削除 index=%d\n", "DynaPolyInfo_setup(): Delete index=%d\n"), i);
            PRINTF_RST();
            actor = DynaPoly_GetActor(&play->colCtx, i);
            if (actor == NULL) {
                return;
            }
            actor->bgId = BGACTOR_NEG_ONE;
            dyna->bgActorFlags[i] = 0;

            BgActor_Initialize(play, &dyna->bgActors[i]);
            dyna->bitFlag |= DYNAPOLY_INVALIDATE_LOOKUP;
        }
    }
    vtxStartIndex = 0;
    polyStartIndex = 0;
    for (i = 0; i < sDynaHighWater; i++) {
        if (dyna->bgActorFlags[i] & BGACTOR_IN_USE) {
            DynaPoly_AddBgActorToLookup(play, dyna, i, &vtxStartIndex, &polyStartIndex);
        }
    }
    dyna->bitFlag &= ~DYNAPOLY_INVALIDATE_LOOKUP;
    // collision-opt: the slots' reach (sDynaReach): each sphere's box, 2 units wider (the searches' own tests are in
    // floats of these 16-bit values: a point more than a unit out of the box is out of the sphere, whatever the rounding)
    for (i = 0; i < sDynaHighWater; i++) {
        Sphere16* sph = &dyna->bgActors[i].boundingSphere;
        s32 r = ABS(sph->radius) + 2;

        sDynaReach[i].minX = sph->center.x - r;
        sDynaReach[i].maxX = sph->center.x + r;
        sDynaReach[i].minZ = sph->center.z - r;
        sDynaReach[i].maxZ = sph->center.z + r;
        sDynaReach16[i].minX = CLAMP(sph->center.x - (r + 1), -0x8000, 0x7FFF);
        sDynaReach16[i].maxX = CLAMP(sph->center.x + (r + 1), -0x8000, 0x7FFF);
        sDynaReach16[i].minZ = CLAMP(sph->center.z - (r + 1), -0x8000, 0x7FFF);
        sDynaReach16[i].maxZ = CLAMP(sph->center.z + (r + 1), -0x8000, 0x7FFF);
    }
    sDynaReachValid = true;
    // (the slot holders' bits made again: the slots in use now)
    sDynaActorBits[0] = sDynaActorBits[1] = 0;
    for (i = 0; i < sDynaHighWater; i++) {
        if ((dyna->bgActorFlags[i] & BGACTOR_IN_USE) && (dyna->bgActors[i].actor != NULL)) {
            u32 bit = DynaPoly_ActorBit(dyna->bgActors[i].actor);

            sDynaActorBits[bit >> 5] |= 1u << (bit & 31);
        }
    }
}

/**
 * Update all BgActor's previous ScaleRotPos
 */
void DynaPoly_UpdateBgActorTransforms(PlayState* play, DynaCollisionContext* dyna) {
    s32 i;

    for (i = 0; i < sDynaHighWater; i++) {
        if (dyna->bgActorFlags[i] & BGACTOR_IN_USE) {
            DynaPoly_SetBgActorPrevTransform(play, &dyna->bgActors[i]);
        }
    }
}

#define DYNA_RAYCAST_FLOORS 1
#define DYNA_RAYCAST_WALLS 2
#define DYNA_RAYCAST_CEILINGS 4

/**
 * Performs a downward raycast check on a list of floor, wall, or ceiling dyna polys
 * `listType` specifies the poly list type (e.g. DYNA_RAYCAST_FLOORS)
 */
f32 BgCheck_RaycastDownDynaList(DynaRaycastDown* dynaRaycastDown, u32 listType) {
    CollisionPoly* polyList;
    SSNode* curNode;
    f32 result;
    f32 yIntersect;
    s16 id;

    result = dynaRaycastDown->yIntersect;
    if (dynaRaycastDown->ssList->head == SS_NULL) {
        return result;
    }
    polyList = dynaRaycastDown->dyna->polyList;
    curNode = &dynaRaycastDown->dyna->polyNodes.tbl[dynaRaycastDown->ssList->head];

    while (true) {
        id = curNode->polyId;
        if (COLPOLY_VTX_CHECK_FLAGS_ANY(polyList[id].flags_vIA, dynaRaycastDown->xpFlags)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dynaRaycastDown->dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        if ((listType & (DYNA_RAYCAST_WALLS | DYNA_RAYCAST_CEILINGS)) &&
            (dynaRaycastDown->downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_GROUND_ONLY) &&
            COLPOLY_GET_NORMAL(polyList[id].normal.y) < 0.0f) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dynaRaycastDown->dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        if (CollisionPoly_CheckYIntersectApprox1(&polyList[id], dynaRaycastDown->dyna->vtxList, dynaRaycastDown->pos->x,
                                                 dynaRaycastDown->pos->z, &yIntersect,
                                                 dynaRaycastDown->chkDist) == true &&
            yIntersect < dynaRaycastDown->pos->y && result < yIntersect) {
            result = yIntersect;
            *dynaRaycastDown->resultPoly = &dynaRaycastDown->dyna->polyList[id];
        }
        if (curNode->next == SS_NULL) {
            break;
        } else {
            curNode = &dynaRaycastDown->dyna->polyNodes.tbl[curNode->next];
            continue;
        }
    }
    return result;
}

/**
 * Performs a downward raycast check on dyna polys
 * returns the yIntersect of the poly found, or BGCHECK_Y_MIN if no poly is found
 */
f32 BgCheck_RaycastDownDyna(DynaRaycastDown* dynaRaycastDown) {
    s32 i;
    f32 result;
    f32 intersect2;
    s32 i2;
    s32 isPaused;
    DynaPolyActor* dynaActor;
    CollisionPoly* poly;
    Vec3f polyVtx[3];
    Vec3f polyNorm;
    u32 polyIndex;
    CollisionPoly* polyMin;
    MtxF srpMtx;
    f32 magnitude;
    Vec3s* vtxList;
    f32 polyDist;
    Vec3f vtx;
    f32 intersect;
    ScaleRotPos* curTransform;

    result = BGCHECK_Y_MIN;
    *dynaRaycastDown->bgId = BGCHECK_SCENE;

    for (i = 0; i < sDynaHighWater; i++) {
        if (DYNA_OUT_OF_REACH(i, dynaRaycastDown->pos->x, dynaRaycastDown->pos->x, dynaRaycastDown->pos->z,
                              dynaRaycastDown->pos->z)) {
            continue; // (collision-opt: its Math3D_XZInSphere below would turn the point away)
        }
        if (!(dynaRaycastDown->colCtx->dyna.bgActorFlags[i] & BGACTOR_IN_USE)) {
            continue;
        }

        if (dynaRaycastDown->actor == dynaRaycastDown->colCtx->dyna.bgActors[i].actor ||
            dynaRaycastDown->pos->y < dynaRaycastDown->colCtx->dyna.bgActors[i].minY ||
            !Math3D_XZInSphere(&dynaRaycastDown->colCtx->dyna.bgActors[i].boundingSphere, dynaRaycastDown->pos->x,
                               dynaRaycastDown->pos->z)) {
            continue;
        }

        dynaRaycastDown->dyna = &dynaRaycastDown->colCtx->dyna;
        if (dynaRaycastDown->downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_FLOORS) {
            dynaRaycastDown->ssList = &dynaRaycastDown->colCtx->dyna.bgActors[i].dynaLookup.floor;
            intersect2 = BgCheck_RaycastDownDynaList(dynaRaycastDown, DYNA_RAYCAST_FLOORS);

            if (dynaRaycastDown->yIntersect < intersect2) {
                dynaRaycastDown->yIntersect = intersect2;
                *dynaRaycastDown->bgId = i;
                result = intersect2;
            }
        }
        if ((dynaRaycastDown->downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_WALLS) ||
            (*dynaRaycastDown->resultPoly == NULL &&
             (dynaRaycastDown->downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_WALLS_SIMPLE))) {
            dynaRaycastDown->ssList = &dynaRaycastDown->colCtx->dyna.bgActors[i].dynaLookup.wall;
            intersect2 = BgCheck_RaycastDownDynaList(dynaRaycastDown, DYNA_RAYCAST_WALLS);

            if (dynaRaycastDown->yIntersect < intersect2) {
                dynaRaycastDown->yIntersect = intersect2;
                *dynaRaycastDown->bgId = i;
                result = intersect2;
            }
        }

        if (dynaRaycastDown->downChkFlags & BGCHECK_RAYCAST_DOWN_CHECK_CEILINGS) {
            dynaRaycastDown->ssList = &dynaRaycastDown->colCtx->dyna.bgActors[i].dynaLookup.ceiling;
            intersect2 = BgCheck_RaycastDownDynaList(dynaRaycastDown, DYNA_RAYCAST_CEILINGS);

            if (dynaRaycastDown->yIntersect < intersect2) {
                dynaRaycastDown->yIntersect = intersect2;
                *dynaRaycastDown->bgId = i;
                result = intersect2;
            }
        }
    }

    dynaActor = DynaPoly_GetActor(dynaRaycastDown->colCtx, *dynaRaycastDown->bgId);
    if ((result != BGCHECK_Y_MIN) && (dynaActor != NULL) && (dynaRaycastDown->play != NULL)) {
        isPaused = IS_PAUSED(&dynaRaycastDown->play->pauseCtx);
        if (!isPaused && (dynaRaycastDown->colCtx->dyna.bgActorFlags[*dynaRaycastDown->bgId] & BGACTOR_1)) {
            curTransform = &dynaRaycastDown->dyna->bgActors[*dynaRaycastDown->bgId].curTransform;
            polyMin =
                &dynaRaycastDown->dyna
                     ->polyList[dynaRaycastDown->dyna->bgActors[*dynaRaycastDown->bgId].dynaLookup.polyStartIndex];
            polyIndex = *dynaRaycastDown->resultPoly - polyMin;
            poly = &dynaRaycastDown->dyna->bgActors[*dynaRaycastDown->bgId].colHeader->polyList[polyIndex];

            SkinMatrix_SetTranslateRotateYXZScale(&srpMtx, curTransform->scale.x, curTransform->scale.y,
                                                  curTransform->scale.z, curTransform->rot.x, curTransform->rot.y,
                                                  curTransform->rot.z, curTransform->pos.x, curTransform->pos.y,
                                                  curTransform->pos.z);

            vtxList = dynaRaycastDown->dyna->bgActors[*dynaRaycastDown->bgId].colHeader->vtxList;

            for (i2 = 0; i2 < 3; i2++) {
                STACK_PAD(s32);

                Math_Vec3s_ToVec3f(&vtx, &vtxList[COLPOLY_VTX_INDEX(poly->vtxData[i2])]);
                SkinMatrix_Vec3fMtxFMultXYZ(&srpMtx, &vtx, &polyVtx[i2]);
            }

            Math3D_SurfaceNorm(&polyVtx[0], &polyVtx[1], &polyVtx[2], &polyNorm);
            magnitude = Math3D_Vec3fMagnitude(&polyNorm);

            if (!IS_ZERO(magnitude)) {
                polyNorm.x *= 1.0f / magnitude;
                polyNorm.y *= 1.0f / magnitude;
                polyNorm.z *= 1.0f / magnitude;
                polyDist = -DOTXYZ(polyNorm, polyVtx[0]);
                if (Math3D_TriChkPointParaYIntersectInsideTri(
                        &polyVtx[0], &polyVtx[1], &polyVtx[2], polyNorm.x, polyNorm.y, polyNorm.z, polyDist,
                        dynaRaycastDown->pos->z, dynaRaycastDown->pos->x, &intersect, dynaRaycastDown->chkDist)) {
                    if (fabsf(intersect - result) < 1.0f) {

                        result = intersect;
                    }
                }
            }
        }
    }
    return result;
}

/**
 * Performs collision detection on a BgActor's wall polys on sphere `pos`, `radius`
 * returns true if a collision was detected
 * `outX` `outZ` return the displaced x,z coordinates
 * `outPoly` returns the pointer to the nearest poly collided with, or NULL
 * `outBgId` returns `bgId` if the poly SurfaceType's wall damage flag is not set, else ?
 */
s32 BgCheck_SphVsDynaWallInBgActor(CollisionContext* colCtx, u16 xpFlags, DynaCollisionContext* dyna, SSList* ssList,
                                   f32* outX, f32* outZ, CollisionPoly** outPoly, s32* outBgId, Vec3f* pos, f32 radius,
                                   s32 bgId) {
    STACK_PAD(s32);
    f32 intersect;
    s32 result = false;
    CollisionPoly* poly;
    SSNode* curNode;
    f32 nx;
    f32 ny;
    f32 nz;
    Vec3f resultPos;
    s16 polyId;
    f32 zTemp;
    f32 xTemp;
    f32 normalXZ;
    f32 invNormalXZ;
    f32 planeDist;
    f32 temp_f18;
    f32 zMin;
    f32 zMax;
    f32 xMin;
    f32 xMax;

    if (ssList->head == SS_NULL) {
        return result;
    }

    resultPos = *pos;
    curNode = &dyna->polyNodes.tbl[ssList->head];

    while (true) {
        polyId = curNode->polyId;
        poly = &dyna->polyList[polyId];
        CollisionPoly_GetNormalF(poly, &nx, &ny, &nz);
        normalXZ = sqrtf(SQ(nx) + SQ(nz));
        ASSERT(!IS_ZERO(normalXZ), "!IS_ZERO(ac_size)", "../z_bgcheck.c", 7382);

        planeDist = Math3D_DistPlaneToPos(nx, ny, nz, poly->dist, &resultPos);
        if (radius < fabsf(planeDist) || COLPOLY_VTX_CHECK_FLAGS_ANY(poly->flags_vIA, xpFlags)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        invNormalXZ = 1.0f / normalXZ;
        temp_f18 = fabsf(nz) * invNormalXZ;
        if (temp_f18 < 0.4f) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }

        // compute poly zMin/zMax
        zTemp = dyna->vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)].z;
        zMax = zMin = zTemp;

        zTemp = dyna->vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)].z;
        if (zTemp < zMin) {
            zMin = zTemp;
        } else if (zTemp > zMax) {
            zMax = zTemp;
        }

        zTemp = dyna->vtxList[poly->vIC].z;
        if (zTemp < zMin) {
            zMin = zTemp;
        } else if (zMax < zTemp) {
            zMax = zTemp;
        }

        zMin -= radius;
        zMax += radius;
        if (resultPos.z < zMin || zMax < resultPos.z) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        if (CollisionPoly_CheckZIntersectApprox(poly, dyna->vtxList, resultPos.x, pos->y, &intersect)) {
            f32 zIntersectDist = intersect - resultPos.z;

            if (fabsf(zIntersectDist) <= radius / temp_f18) {
                if (zIntersectDist * nz <= 4.0f) {
                    if (BgCheck_ComputeWallDisplacement(colCtx, poly, &resultPos.x, &resultPos.z, nx, ny, nz,
                                                        invNormalXZ, planeDist, radius, outPoly)) {
                        *outBgId = bgId;
                    }
                    result = true;
                }
            }
        }
        if (curNode->next == SS_NULL) {
            break;
        }
        curNode = &dyna->polyNodes.tbl[curNode->next];
    }

    curNode = &dyna->polyNodes.tbl[ssList->head];
    while (true) {
        polyId = curNode->polyId;
        poly = &dyna->polyList[polyId];
        CollisionPoly_GetNormalF(poly, &nx, &ny, &nz);
        normalXZ = sqrtf(SQ(nx) + SQ(nz));
        ASSERT(!IS_ZERO(normalXZ), "!IS_ZERO(ac_size)", "../z_bgcheck.c", 7489);

        planeDist = Math3D_DistPlaneToPos(nx, ny, nz, poly->dist, &resultPos);
        if (radius < fabsf(planeDist) || COLPOLY_VTX_CHECK_FLAGS_ANY(poly->flags_vIA, xpFlags)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }

        invNormalXZ = 1.0f / normalXZ;
        temp_f18 = fabsf(nx) * invNormalXZ;
        if (temp_f18 < 0.4f) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }

        // compute poly xMin/xMax
        xTemp = dyna->vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)].x;
        xMax = xMin = xTemp;
        xTemp = dyna->vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)].x;

        if (xTemp < xMin) {
            xMin = xTemp;
        } else if (xMax < xTemp) {
            xMax = xTemp;
        }
        xTemp = dyna->vtxList[poly->vIC].x;
        if (xTemp < xMin) {
            xMin = xTemp;
        } else if (xMax < xTemp) {
            xMax = xTemp;
        }

        xMin -= radius;
        xMax += radius;
        if (resultPos.x < xMin || xMax < resultPos.x) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }

        if (CollisionPoly_CheckXIntersectApprox(poly, dyna->vtxList, pos->y, resultPos.z, &intersect)) {
            f32 xIntersectDist = intersect - resultPos.x;

            if (fabsf(xIntersectDist) <= radius / temp_f18) {
                if (xIntersectDist * nx <= 4.0f) {
                    if (BgCheck_ComputeWallDisplacement(colCtx, poly, &resultPos.x, &resultPos.z, nx, ny, nz,
                                                        invNormalXZ, planeDist, radius, outPoly)) {
                        *outBgId = bgId;
                    }
                    result = true;
                }
            }
        }
        if (curNode->next == SS_NULL) {
            break;
        }
        curNode = &dyna->polyNodes.tbl[curNode->next];
    }
    *outX = resultPos.x;
    *outZ = resultPos.z;
    return result;
}

/**
 * Performs collision detection on all dyna poly walls using sphere `pos`, `radius`
 * returns true if a collision was detected
 * `outX` `outZ` return the displaced x,z coordinates
 * `outPoly` returns the pointer to the nearest poly collided with, or NULL
 * `outBgId` returns the index of the BgActor that owns `outPoly`
 * If `actor` is not NULL, an BgActor bound to that actor will be ignored
 */
s32 BgCheck_SphVsDynaWall(CollisionContext* colCtx, u16 xpFlags, f32* outX, f32* outZ, Vec3f* pos, f32 radius,
                          CollisionPoly** outPoly, s32* outBgId, Actor* actor) {
    Vec3f resultPos;
    s32 result;
    f32 r;
    f32 dz;
    f32 dx;
    BgActor* bgActor;
    s32 i;

    result = false;
    resultPos = *pos;

    for (i = 0; i < sDynaHighWater; i++) {
        if (DYNA_OUT_OF_REACH(i, resultPos.x - (radius + 1.0f), resultPos.x + (radius + 1.0f),
                              resultPos.z - (radius + 1.0f), resultPos.z + (radius + 1.0f))) {
            continue; // (collision-opt: SQ(r) < SQ(dx) + SQ(dz) below would turn it away, r the two radii's sum)
        }
        if (!(colCtx->dyna.bgActorFlags[i] & BGACTOR_IN_USE)) {
            continue;
        }
        if ((colCtx->dyna.bgActors + i)->actor == actor) {
            continue;
        }
        bgActor = &colCtx->dyna.bgActors[i];

        if (bgActor->minY > resultPos.y || bgActor->maxY < resultPos.y) {
            continue;
        }

        bgActor->boundingSphere.radius += (s16)radius;

        r = bgActor->boundingSphere.radius;
        dx = bgActor->boundingSphere.center.x - resultPos.x;
        dz = bgActor->boundingSphere.center.z - resultPos.z;
        if (SQ(r) < (SQ(dx) + SQ(dz)) || (!Math3D_XYInSphere(&bgActor->boundingSphere, resultPos.x, resultPos.y) &&
                                          !Math3D_YZInSphere(&bgActor->boundingSphere, resultPos.y, resultPos.z))) {
            bgActor->boundingSphere.radius -= (s16)radius;
            continue;
        }
        bgActor->boundingSphere.radius -= (s16)radius;
        if (BgCheck_SphVsDynaWallInBgActor(colCtx, xpFlags, &colCtx->dyna,
                                           &(colCtx->dyna.bgActors + i)->dynaLookup.wall, outX, outZ, outPoly, outBgId,
                                           &resultPos, radius, i)) {
            resultPos.x = *outX;
            resultPos.z = *outZ;
            result = true;
        }
    }
    return result;
}

/**
 * Tests for collision with a dyna poly ceiling, starting at `ssList`
 * returns true if a collision occurs, else false
 * `outPoly` returns the poly collided with
 * `outY` returns the y coordinate needed to not collide with `outPoly`
 */
s32 BgCheck_CheckDynaCeilingList(UNUSED CollisionContext* colCtx, u16 xpFlags, DynaCollisionContext* dyna,
                                 SSList* ssList, f32* outY, Vec3f* pos, f32 checkHeight, CollisionPoly** outPoly) {
    s16 polyId;
    SSNode* curNode;
    CollisionPoly* poly;
    Vec3f testPos;
    f32 ceilingY;
    f32 sign;
    f32 nx;
    f32 ny;
    f32 nz;
    s32 result = false;
    f32 intersectDist;
    STACK_PAD(s16);

    if (ssList->head == SS_NULL) {
        return false;
    }
    curNode = &dyna->polyNodes.tbl[ssList->head];
    testPos = *pos;

    while (true) {
        polyId = curNode->polyId;
        poly = &dyna->polyList[polyId];
        if (COLPOLY_VTX_CHECK_FLAGS_ANY(poly->flags_vIA, xpFlags)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        CollisionPoly_GetNormalF(poly, &nx, &ny, &nz);
        if (checkHeight < Math3D_UDistPlaneToPos(nx, ny, nz, poly->dist, &testPos)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        if (CollisionPoly_CheckYIntersectApprox2(poly, dyna->vtxList, testPos.x, testPos.z, &ceilingY)) {
            intersectDist = ceilingY - testPos.y;
            if (testPos.y < ceilingY && intersectDist < checkHeight && intersectDist * ny <= 0.0f) {
                sign = (0.0f <= ny) ? 1.0f : -1.0f;
                testPos.y = (sign * checkHeight) + ceilingY;
                result = true;
                *outPoly = poly;
            }
        }
        if (curNode->next == SS_NULL) {
            break;
        } else {
            curNode = &dyna->polyNodes.tbl[curNode->next];
            continue;
        }
    }
    *outY = testPos.y;
    return result;
}

/**
 * Tests collision with a dyna poly ceiling
 * returns true if a collision occurs, else false
 * `outPoly` returns the poly collided with, while `outBgId` returns the id of the BgActor that owns the poly
 * `outY` returns the y coordinate needed to not collide with `outPoly`, or `pos`.y + `chkDist` if no collision occurs
 */
s32 BgCheck_CheckDynaCeiling(CollisionContext* colCtx, u16 xpFlags, f32* outY, Vec3f* pos, f32 chkDist,
                             CollisionPoly** outPoly, s32* outBgId, Actor* actor) {
    s32 i = 0;
    s32 result = false;
    f32 resultY;
    f32 tempY = chkDist + pos->y;
    STACK_PAD(s32);
    CollisionPoly* poly;

    resultY = tempY;

    for (i = 0; i < sDynaHighWater; i++) {
        if (DYNA_OUT_OF_REACH(i, pos->x, pos->x, pos->z, pos->z)) {
            continue; // (collision-opt: its Math3D_XZInSphere below would turn the point away)
        }
        if (!(colCtx->dyna.bgActorFlags[i] & BGACTOR_IN_USE)) {
            continue;
        }
        if (actor == colCtx->dyna.bgActors[i].actor) {
            continue;
        }
        if (!Math3D_XZInSphere(&colCtx->dyna.bgActors[i].boundingSphere, pos->x, pos->z)) {
            continue;
        }
        if (BgCheck_CheckDynaCeilingList(colCtx, xpFlags, &colCtx->dyna, &colCtx->dyna.bgActors[i].dynaLookup.ceiling,
                                         &tempY, pos, chkDist, &poly) == true &&
            tempY < resultY) {

            resultY = tempY;
            *outPoly = poly;
            *outBgId = i;
            result = true;
        }
    }
    *outY = resultY;
    return result;
}

/**
 * Tests if DynaLineTest intersects with a poly
 * returns true if a poly was intersected, else false
 */
s32 BgCheck_CheckLineAgainstBgActorSSList(DynaLineTest* dynaLineTest) {
    f32 distSq;
    s32 result;
    CollisionPoly* curPoly;
    SSNode* curNode;
    Vec3f polyIntersect;
    s16 polyId;

    if (dynaLineTest->ssList->head == SS_NULL) {
        return false;
    }

    curNode = &dynaLineTest->dyna->polyNodes.tbl[dynaLineTest->ssList->head];
    result = false;

    while (true) {
        polyId = curNode->polyId;
        curPoly = &dynaLineTest->dyna->polyList[polyId];
        if (COLPOLY_VTX_CHECK_FLAGS_ANY(curPoly->flags_vIA, dynaLineTest->xpFlags)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dynaLineTest->dyna->polyNodes.tbl[curNode->next];
            }
        } else {
            if (CollisionPoly_LineVsPoly(curPoly, dynaLineTest->dyna->vtxList, dynaLineTest->posA, dynaLineTest->posB,
                                         &polyIntersect, dynaLineTest->chkOneFace, dynaLineTest->chkDist)) {
                distSq = Math3D_Vec3fDistSq(dynaLineTest->posA, &polyIntersect);
                if (distSq < *dynaLineTest->distSq) {
                    *dynaLineTest->distSq = distSq;
                    *dynaLineTest->posResult = polyIntersect;
                    *dynaLineTest->posB = polyIntersect;
                    *dynaLineTest->resultPoly = curPoly;
                    result = true;
                }
            }
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dynaLineTest->dyna->polyNodes.tbl[curNode->next];
            }
        }
    }
    return result;
}

/**
 * Tests if line `posA` `posB` intersects with a dyna poly within BgActor `bgId`
 * `distSq` is the maximum squared distance to check for a collision
 * returns true if an intersection occurred, else false
 * `posB`? and `posResult` return the point of intersection
 * `outPoly` returns the poly intersected
 * `distSq` returns the squared distance of the intersection
 */
s32 BgCheck_CheckLineAgainstBgActor(CollisionContext* colCtx, u16 xpFlags, Vec3f* posA, Vec3f* posB, Vec3f* posResult,
                                    CollisionPoly** outPoly, f32* distSq, s32 bgId, f32 chkDist, s32 bccFlags) {
    s32 result = false;
    DynaLineTest dynaLineTest;

    dynaLineTest.colCtx = colCtx;
    dynaLineTest.xpFlags = xpFlags;
    dynaLineTest.dyna = &colCtx->dyna;
    dynaLineTest.posA = posA;
    dynaLineTest.posB = posB;
    dynaLineTest.posResult = posResult;
    dynaLineTest.resultPoly = outPoly;
    dynaLineTest.chkOneFace = (bccFlags & BGCHECK_CHECK_ONE_FACE) != 0;
    dynaLineTest.distSq = distSq;
    dynaLineTest.chkDist = chkDist;

    dynaLineTest.ssList = &colCtx->dyna.bgActors[bgId].dynaLookup.wall;
    if (bccFlags & BGCHECK_CHECK_WALL) {
        if (BgCheck_CheckLineAgainstBgActorSSList(&dynaLineTest)) {
            result = true;
        }
    }
    dynaLineTest.ssList = &colCtx->dyna.bgActors[bgId].dynaLookup.floor;
    if (bccFlags & BGCHECK_CHECK_FLOOR) {
        if (BgCheck_CheckLineAgainstBgActorSSList(&dynaLineTest)) {
            result = true;
        }
    }
    dynaLineTest.ssList = &colCtx->dyna.bgActors[bgId].dynaLookup.ceiling;
    if (bccFlags & BGCHECK_CHECK_CEILING) {
        if (BgCheck_CheckLineAgainstBgActorSSList(&dynaLineTest)) {
            result = true;
        }
    }
    return result;
}

/**
 * Tests if line from `posA` to `posB` passes through a dyna poly.
 * returns true if so, otherwise false
 * `outPoly` returns the pointer of the poly intersected.
 * `outBgId` returns the BgActor index of the poly
 */
s32 BgCheck_CheckLineAgainstDyna(CollisionContext* colCtx, u16 xpFlags, Vec3f* posA, Vec3f* posB, Vec3f* posResult,
                                 CollisionPoly** outPoly, f32* distSq, s32* outBgId, Actor* actor, f32 chkDist,
                                 s32 bccFlags) {
    STACK_PAD(s32);
    s32 i;
    s32 result = false;
    Linef line;
    f32 ay;
    f32 by;

    for (i = 0; i < sDynaHighWater; i++) {
        // collision-opt: Math3D_LineVsSph below is only true for a point of the segment within the sphere
        if (DYNA_OUT_OF_REACH(i, ((posA->x < posB->x) ? posA->x : posB->x), ((posA->x < posB->x) ? posB->x : posA->x),
                              ((posA->z < posB->z) ? posA->z : posB->z), ((posA->z < posB->z) ? posB->z : posA->z))) {
            continue;
        }
        if (colCtx->dyna.bgActorFlags[i] & BGACTOR_IN_USE) {
            if (actor != colCtx->dyna.bgActors[i].actor) {
                ay = posA->y;
                by = posB->y;
                if (!(ay < colCtx->dyna.bgActors[i].minY) || !(by < colCtx->dyna.bgActors[i].minY)) {
                    if (!(colCtx->dyna.bgActors[i].maxY < ay) || !(colCtx->dyna.bgActors[i].maxY < by)) {
                        line.a = *posA;
                        line.b = *posB;
                        if (Math3D_LineVsSph(&colCtx->dyna.bgActors[i].boundingSphere, &line) != 0) {
                            if (BgCheck_CheckLineAgainstBgActor(colCtx, xpFlags, posA, posB, posResult, outPoly, distSq,
                                                                i, chkDist, bccFlags) == true) {
                                *outBgId = i;
                                result = true;
                            }
                        }
                    }
                }
            }
        }
    }
    return result;
}

/**
 * Get first dyna poly intersecting sphere `center` `radius` from list `ssList`
 * returns true if any poly intersects the sphere, else returns false
 * `outPoly` returns the pointer of the first poly found that intersects
 */
s32 BgCheck_SphVsFirstDynaPolyList(CollisionContext* colCtx, u16 xpFlags, CollisionPoly** outPoly, Vec3f* center,
                                   f32 radius, SSList* ssList) {
    CollisionPoly* curPoly;
    DynaCollisionContext* dyna;
    SSNode* curNode;
    s32 curPolyId;

    if (ssList->head == SS_NULL) {
        return false;
    }
    dyna = &colCtx->dyna;
    curNode = &dyna->polyNodes.tbl[ssList->head];
    while (true) {
        curPolyId = curNode->polyId;
        curPoly = &dyna->polyList[curPolyId];
        if (COLPOLY_VTX_CHECK_FLAGS_ANY(curPoly->flags_vIA, xpFlags)) {
            if (curNode->next == SS_NULL) {
                break;
            } else {
                curNode = &dyna->polyNodes.tbl[curNode->next];
                continue;
            }
        }
        if (CollisionPoly_SphVsPoly(curPoly, dyna->vtxList, center, radius)) {
            *outPoly = curPoly;
            return true;
        }
        if (curNode->next == SS_NULL) {
            break;
        } else {
            curNode = &dyna->polyNodes.tbl[curNode->next];
            continue;
        }
    }
    return false;
}

/**
 * Get first dyna poly intersecting sphere `center` `radius` from BgActor `bgId`
 * returns true if any poly intersects the sphere, else false
 * `outPoly` returns the pointer of the first poly found that intersects
 */
s32 BgCheck_SphVsFirstDynaPolyInBgActor(CollisionContext* colCtx, u16 xpFlags, CollisionPoly** outPoly, Vec3f* center,
                                        f32 radius, s32 bgId, u16 bciFlags) {
    if ((bciFlags & BGCHECK_IGNORE_CEILING) == 0) {
        if (BgCheck_SphVsFirstDynaPolyList(colCtx, xpFlags, outPoly, center, radius,
                                           &colCtx->dyna.bgActors[bgId].dynaLookup.ceiling)) {
            return true;
        }
    }
    if ((bciFlags & BGCHECK_IGNORE_WALL) == 0) {
        if (BgCheck_SphVsFirstDynaPolyList(colCtx, xpFlags, outPoly, center, radius,
                                           &colCtx->dyna.bgActors[bgId].dynaLookup.wall)) {
            return true;
        }
    }
    if ((bciFlags & BGCHECK_IGNORE_FLOOR) == 0) {
        if (BgCheck_SphVsFirstDynaPolyList(colCtx, xpFlags, outPoly, center, radius,
                                           &colCtx->dyna.bgActors[bgId].dynaLookup.floor)) {
            return true;
        }
    }
    return false;
}

/**
 * Gets first dyna poly intersecting sphere `center` `radius`
 * returns true if poly detected, else false
 * `outPoly` returns the first intersecting poly
 * @bug the bg ID is never written out to `outBgId`
 */
s32 BgCheck_SphVsFirstDynaPoly(CollisionContext* colCtx, u16 xpFlags, CollisionPoly** outPoly, UNUSED s32* outBgId,
                               Vec3f* center, f32 radius, Actor* actor, u16 bciFlags) {
    s32 i = 0;
    Sphere16 testSphere;

    for (i = 0; i < sDynaHighWater; i++) {
        if ((fabsf(center->x) < 30000.0f) && (fabsf(center->z) < 30000.0f) && (radius >= 0.0f) && (radius < 30000.0f) &&
            DYNA_OUT_OF_REACH(i, center->x - (radius + 3.0f), center->x + (radius + 3.0f), center->z - (radius + 3.0f),
                              center->z + (radius + 3.0f))) {
            continue; // (collision-opt: Math3D_SphVsSph below would find the spheres apart)
        }
        if (!(colCtx->dyna.bgActorFlags[i] & BGACTOR_IN_USE)) {
            continue;
        }
        if (colCtx->dyna.bgActors[i].actor == actor) {
            continue;
        }
        testSphere.center.x = center->x;
        testSphere.center.y = center->y;
        testSphere.center.z = center->z;
        testSphere.radius = radius;
        if (!Math3D_SphVsSph(&testSphere, &colCtx->dyna.bgActors[i].boundingSphere)) {
            continue;
        }
        if (BgCheck_SphVsFirstDynaPolyInBgActor(colCtx, xpFlags, outPoly, center, radius, i, bciFlags)) {
            return true;
        }
    }
    return false;
}

/**
 * SEGMENTED_TO_VIRTUAL CollisionHeader members
 */
void CollisionHeader_SegmentedToVirtual(CollisionHeader* colHeader) {
    colHeader->vtxList = SEGMENTED_TO_VIRTUAL(colHeader->vtxList);
    colHeader->polyList = SEGMENTED_TO_VIRTUAL(colHeader->polyList);
    colHeader->surfaceTypeList = SEGMENTED_TO_VIRTUAL(colHeader->surfaceTypeList);
    colHeader->bgCamList = SEGMENTED_TO_VIRTUAL(colHeader->bgCamList);
    colHeader->waterBoxes = SEGMENTED_TO_VIRTUAL(colHeader->waterBoxes);
}

/**
 * Convert CollisionHeader Segmented to Virtual addressing
 */
void CollisionHeader_GetVirtual(void* colHeader, CollisionHeader** dest) {
    *dest = SEGMENTED_TO_VIRTUAL(colHeader);
    CollisionHeader_SegmentedToVirtual(*dest);
}

/**
 * SEGMENT_TO_VIRTUAL all active BgActor CollisionHeaders
 */
void func_800418D0(CollisionContext* colCtx, PlayState* play) {
    DynaCollisionContext* dyna = &colCtx->dyna;
    s32 i;
    u16 flag;

    for (i = 0; i < sDynaHighWater; i++) {
        flag = dyna->bgActorFlags[i];
        if ((flag & BGACTOR_IN_USE) && !(flag & BGACTOR_1)) {
            Actor_SetObjectDependency(play, dyna->bgActors[i].actor);
            CollisionHeader_SegmentedToVirtual(dyna->bgActors[i].colHeader);
        }
    }
}

/**
 * Reset SSNodeList polyCheckTbl
 */
void BgCheck_ResetPolyCheckTbl(SSNodeList* nodeList, s32 numPolys) {
    // fishmod: the same result without clearing the table for every line test. A poly has been tested in this test
    // when its byte holds this test's number; a new test takes the next number. Cleared once in 255 tests (and when
    // the table is made), so an old number is never mistaken for the current one.
    if (++sPolyCheckStamp == 0) {
        bzero(nodeList->polyCheckTbl, numPolys);
        sPolyCheckStamp = 1;
    }
}

/**
 * Get SurfaceType property set
 */
u32 SurfaceType_GetData(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId, s32 dataIdx) {
    CollisionHeader* colHeader;
    SurfaceType* surfaceTypes;

    colHeader = BgCheck_GetCollisionHeader(colCtx, bgId);
    if (colHeader == NULL || poly == NULL) {
        return 0;
    }

    surfaceTypes = colHeader->surfaceTypeList;
    if (surfaceTypes == SEGMENTED_TO_VIRTUAL(NULL)) {
        return 0;
    }

    return surfaceTypes[poly->type].data[dataIdx];
}

u32 SurfaceType_GetBgCamIndex(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 0) & 0xFF;
}

/**
 * BgCam get setting of bgCam
 */
u16 BgCheck_GetBgCamSettingImpl(CollisionContext* colCtx, u32 bgCamIndex, s32 bgId) {
    u16 camSetting;
    CollisionHeader* colHeader;
    BgCamInfo* bgCamList;

    colHeader = BgCheck_GetCollisionHeader(colCtx, bgId);
    if (colHeader == NULL) {
        return CAM_SET_NONE;
    }

    bgCamList = colHeader->bgCamList;
    camSetting = bgCamList[bgCamIndex].setting;

    return camSetting;
}

/**
 * BgCam Get the camera setting of bgCam
 */
u16 BgCheck_GetBgCamSetting(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    CollisionHeader* colHeader = BgCheck_GetCollisionHeader(colCtx, bgId);
    BgCamInfo* bgCamList;
    SurfaceType* surfaceTypes;

    if (colHeader == NULL) {
        return CAM_SET_NONE;
    }

    bgCamList = colHeader->bgCamList;
    if (bgCamList == SEGMENTED_TO_VIRTUAL(NULL)) {
        return CAM_SET_NONE;
    }

    surfaceTypes = colHeader->surfaceTypeList;
    if (surfaceTypes == SEGMENTED_TO_VIRTUAL(NULL)) {
        return CAM_SET_NONE;
    }

    return BgCheck_GetBgCamSettingImpl(colCtx, SurfaceType_GetBgCamIndex(colCtx, poly, bgId), bgId);
}

/**
 * BgCam Get the total count of Vec3s data from bgCamFuncData
 */
u16 BgCheck_GetBgCamCountImpl(CollisionContext* colCtx, u32 bgCamIndex, s32 bgId) {
    CollisionHeader* colHeader = BgCheck_GetCollisionHeader(colCtx, bgId);
    BgCamInfo* bgCamList;

    if (colHeader == NULL) {
        return 0;
    }

    bgCamList = colHeader->bgCamList;
    if (bgCamList == SEGMENTED_TO_VIRTUAL(NULL)) {
        return 0;
    }

    return bgCamList[bgCamIndex].count;
}

/**
 * BgCam Get the total count of Vec3s data from bgCamFuncData
 */
u16 BgCheck_GetBgCamCount(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    CollisionHeader* colHeader = BgCheck_GetCollisionHeader(colCtx, bgId);
    BgCamInfo* bgCamList;
    SurfaceType* surfaceTypes;

    if (colHeader == NULL) {
        return 0;
    }

    bgCamList = colHeader->bgCamList;
    if (bgCamList == SEGMENTED_TO_VIRTUAL(NULL)) {
        return 0;
    }

    surfaceTypes = colHeader->surfaceTypeList;
    if (surfaceTypes == SEGMENTED_TO_VIRTUAL(NULL)) {
        return 0;
    }

    return BgCheck_GetBgCamCountImpl(colCtx, SurfaceType_GetBgCamIndex(colCtx, poly, bgId), bgId);
}

/**
 * BgCam Get Vec3s data from bgCamFuncData
 */
Vec3s* BgCheck_GetBgCamFuncDataImpl(CollisionContext* colCtx, s32 bgCamIndex, s32 bgId) {
    CollisionHeader* colHeader = BgCheck_GetCollisionHeader(colCtx, bgId);
    BgCamInfo* bgCamList;

    if (colHeader == NULL) {
        return NULL;
    }

    bgCamList = colHeader->bgCamList;
    if (bgCamList == SEGMENTED_TO_VIRTUAL(NULL)) {
        return NULL;
    }

    return (Vec3s*)SEGMENTED_TO_VIRTUAL(bgCamList[bgCamIndex].bgCamFuncData);
}

/**
 * BgCam Get Vec3s data from bgCamFuncData
 */
Vec3s* BgCheck_GetBgCamFuncData(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    CollisionHeader* colHeader = BgCheck_GetCollisionHeader(colCtx, bgId);
    BgCamInfo* bgCamList;
    SurfaceType* surfaceTypes;

    if (colHeader == NULL) {
        return NULL;
    }

    bgCamList = colHeader->bgCamList;
    if (bgCamList == SEGMENTED_TO_VIRTUAL(NULL)) {
        return NULL;
    }

    surfaceTypes = colHeader->surfaceTypeList;
    if (surfaceTypes == SEGMENTED_TO_VIRTUAL(NULL)) {
        return NULL;
    }

    return BgCheck_GetBgCamFuncDataImpl(colCtx, SurfaceType_GetBgCamIndex(colCtx, poly, bgId), bgId);
}

u32 SurfaceType_GetExitIndex(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 0) >> 8 & 0x1F;
}

u32 SurfaceType_GetFloorType(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 0) >> 13 & 0x1F;
}

/**
 * SurfaceType Get ? Property (& 0x001C 0000)
 */
u32 func_80041D70(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 0) >> 18 & 7;
}

u32 SurfaceType_GetWallType(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 0) >> 21 & 0x1F;
}

s32 SurfaceType_GetWallFlags(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return D_80119D90[SurfaceType_GetWallType(colCtx, poly, bgId)];
}

s32 SurfaceType_CheckWallFlag0(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return (SurfaceType_GetWallFlags(colCtx, poly, bgId) & WALL_FLAG_0) ? true : false;
}

s32 SurfaceType_CheckWallFlag1(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return (SurfaceType_GetWallFlags(colCtx, poly, bgId) & WALL_FLAG_1) ? true : false;
}

s32 SurfaceType_CheckWallFlag2(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return (SurfaceType_GetWallFlags(colCtx, poly, bgId) & WALL_FLAG_2) ? true : false;
}

u32 SurfaceType_GetFloorProperty2(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 0) >> 26 & 0xF;
}

u32 SurfaceType_GetFloorProperty(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 0) >> 26 & 0xF;
}

u32 SurfaceType_IsSoft(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 0) >> 30 & 1;
}

u32 SurfaceType_IsHorseBlocked(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 0) >> 31 & 1;
}

u32 SurfaceType_GetMaterial(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 1) & 0xF;
}

u16 SurfaceType_GetSfxOffset(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    s32 surfaceMaterial = SurfaceType_GetMaterial(colCtx, poly, bgId);

    if ((surfaceMaterial < 0) || (surfaceMaterial >= ARRAY_COUNT(sSurfaceMaterialToSfxOffset))) {
        return SURFACE_SFX_OFFSET_DIRT;
    }
    return sSurfaceMaterialToSfxOffset[surfaceMaterial];
}

u32 SurfaceType_GetFloorEffect(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 1) >> 4 & 3;
}

u32 SurfaceType_GetLightSetting(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 1) >> 6 & 0x1F;
}

u32 SurfaceType_GetEcho(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 1) >> 11 & 0x3F;
}

u32 SurfaceType_CanHookshot(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 1) >> 17 & 1;
}

/**
 * CollisionPoly is ignored by entities
 * Returns true if poly is ignored by entities, else false
 */
s32 SurfaceType_IsIgnoredByEntities(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    u32 flags;

    if (BgCheck_GetCollisionHeader(colCtx, bgId) == NULL) {
        return true;
    }
    flags = COLPOLY_VTX_CHECK_FLAGS_ANY(poly->flags_vIA, COLPOLY_IGNORE_ENTITY);
    return !!flags;
}

/**
 * CollisionPoly is ignored by projectiles
 * Returns true if poly is ignored by projectiles, else false
 */
s32 SurfaceType_IsIgnoredByProjectiles(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    u32 flags;

    if (BgCheck_GetCollisionHeader(colCtx, bgId) == NULL) {
        return true;
    }
    flags = COLPOLY_VTX_CHECK_FLAGS_ANY(poly->flags_vIA, COLPOLY_IGNORE_PROJECTILES);
    return !!flags;
}

/**
 * Checks if poly is a floor conveyor
 *
 * A conveyor surface is enabled with non-zero speed.
 * When enabled, the conveyor will exhibit two types of behaviour depending on the return value:
 *
 * If true, then it is a floor conveyor and will push player only while being stood on
 * If false, then it is a water conveyor and will push player only while in water
 */
s32 SurfaceType_IsFloorConveyor(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    u32 flags;

    if (BgCheck_GetCollisionHeader(colCtx, bgId) == NULL) {
        return true;
    }
    flags = COLPOLY_VTX_CHECK_FLAGS_ANY(poly->flags_vIB, COLPOLY_IS_FLOOR_CONVEYOR);
    return !!flags;
}

u32 SurfaceType_GetConveyorSpeed(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 1) >> 18 & 7;
}

/**
 * returns a value between 0-63, representing 360 / 64 degrees of rotation
 */
u32 SurfaceType_GetConveyorDirection(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return SurfaceType_GetData(colCtx, poly, bgId, 1) >> 21 & 0x3F;
}

u32 func_80042108(CollisionContext* colCtx, CollisionPoly* poly, s32 bgId) {
    return (SurfaceType_GetData(colCtx, poly, bgId, 1) & 0x08000000) ? 1 : 0;
}

/**
 * Zora's Domain WaterBox in King Zora's Room
 */
WaterBox sZorasDomainWaterBox = {
    -348,  // xMin
    877,   // ySurface
    -1746, // zMin
    553,   // xLength
    780,   // zLength
    WATERBOX_PROPERTIES(/* bgCamIndex */ 4, /* lightIndex */ 1, /* roomIndex */ 1, /* isDisabled */ false),
};

/**
 * WaterBox's effective bounding box
 */
f32 sZorasDomainWaterBoxMinX = -348.0f;
f32 sZorasDomainWaterBoxMinY = 777.0f;
f32 sZorasDomainWaterBoxMinZ = -1746.0f;
f32 sZorasDomainWaterBoxMaxX = 205.0f;
f32 sZorasDomainWaterBoxMaxY = 977.0f;
f32 sZorasDomainWaterBoxMaxZ = -967.0f;

/**
 * Get the water surface at point (`x`, `y`, `z`). `y` doubles as `outWaterSurface` result
 * returns true if point is within the xz boundaries of an active WaterBox, else false
 * `y` returns the WaterBox's surface
 * `outWaterBox` returns a pointer to the WaterBox
 *
 * This performs a special case check on a custom waterbox in Zora's Domain that has a finite depth
 * Otherwise, the search performed assumes waterboxes do not overlap, and have infinite depth.
 */
s32 BgCheck_GetWaterSurfaceAllHack(PlayState* play, CollisionContext* colCtx, f32 x, f32 z, f32* y,
                                   WaterBox** outWaterBox) {
    if (play->sceneId == SCENE_ZORAS_DOMAIN) {
        STACK_PAD(s32);

        if (sZorasDomainWaterBoxMinX < x && x < sZorasDomainWaterBoxMaxX && sZorasDomainWaterBoxMinY < *y &&
            *y < sZorasDomainWaterBoxMaxY && sZorasDomainWaterBoxMinZ < z && z < sZorasDomainWaterBoxMaxZ) {
            *outWaterBox = &sZorasDomainWaterBox;
            *y = sZorasDomainWaterBox.ySurface;
            return true;
        }
    }
    return BgCheck_GetWaterSurface(play, colCtx, x, z, y, outWaterBox);
}

/**
 * Get the water surface at point (`x`, `z`).
 * returns true if point is within the xz boundaries of an active WaterBox, else false
 * `outWaterSurface` returns the WaterBox's surface
 * `outWaterBox` returns a pointer to the WaterBox
 *
 * The search performed assumes waterboxes do not overlap, and have infinite depth.
 */
s32 BgCheck_GetWaterSurface(PlayState* play, CollisionContext* colCtx, f32 x, f32 z, f32* outWaterSurface,
                            WaterBox** outWaterBox) {
    CollisionHeader* colHeader = colCtx->colHeader;
    s32 room;
    WaterBox* waterBox;

    if (colHeader->numWaterBoxes == 0 || colHeader->waterBoxes == SEGMENTED_TO_VIRTUAL(NULL)) {
        return false;
    }

    for (waterBox = colHeader->waterBoxes; waterBox < colHeader->waterBoxes + colHeader->numWaterBoxes; waterBox++) {
        room = WATERBOX_ROOM(waterBox->properties);
        if (room != play->roomCtx.curRoom.num && room != WATERBOX_ROOM_ALL) {
            continue;
        }
        if (waterBox->properties & WATERBOX_IS_DISABLED) {
            continue;
        }
        //! @bug: WaterBox bounds check issue. This range check excludes all points falling exactly on the border of the
        //! WaterBox. Thus, when two waterboxes are flush against each other, a seam will exist between them where no
        //! water is detected.
        if (waterBox->xMin < x && x < waterBox->xMin + waterBox->xLength) {
            if (waterBox->zMin < z && z < waterBox->zMin + waterBox->zLength) {
                *outWaterBox = waterBox;
                *outWaterSurface = waterBox->ySurface;
                return true;
            }
        }
    }
    return false;
}

/**
 * Gets the first active WaterBox at `pos`, within +- `surfaceChkDist`
 * `surfaceChkDist` is the absolute y distance from the water surface to check
 * returns the index of the waterbox found, or -1 if no waterbox is found
 * `outWaterBox` returns the pointer to the waterbox found, or NULL if none is found
 */
s32 BgCheck_FindWaterBox(PlayState* play, CollisionContext* colCtx, Vec3f* pos, f32 surfaceChkDist,
                         WaterBox** outWaterBox) {
    CollisionHeader* colHeader = colCtx->colHeader;
    s32 room;
    s32 i;
    WaterBox* waterBox;
    UNUSED WaterBox* waterBoxList = colHeader->waterBoxes; // needed for matching

    if (colHeader->numWaterBoxes == 0 || colHeader->waterBoxes == SEGMENTED_TO_VIRTUAL(NULL)) {
        *outWaterBox = NULL;
        return -1;
    }

    for (i = 0; i < colHeader->numWaterBoxes; i++) {
        waterBox = &colHeader->waterBoxes[i];

        room = WATERBOX_ROOM(waterBox->properties);
        if (room != play->roomCtx.curRoom.num && room != WATERBOX_ROOM_ALL) {
            continue;
        }
        if (waterBox->properties & WATERBOX_IS_DISABLED) {
            continue;
        }
        //! @bug: WaterBox bounds check issue. See BgCheck_GetWaterSurface for more details.
        if ((waterBox->xMin < pos->x) && (pos->x < waterBox->xMin + waterBox->xLength)) {
            if ((waterBox->zMin < pos->z) && (pos->z < waterBox->zMin + waterBox->zLength)) {
                if (pos->y - surfaceChkDist < waterBox->ySurface && waterBox->ySurface < pos->y + surfaceChkDist) {
                    *outWaterBox = waterBox;
                    return i;
                }
            }
        }
    }

    *outWaterBox = NULL;
    return -1;
}

/**
 * WaterBox get BgCam index
 */
u32 WaterBox_GetBgCamIndex(UNUSED CollisionContext* colCtx, WaterBox* waterBox) {
    u32 bgCamIndex = waterBox->properties & 0xFF;

    return bgCamIndex;
}

/**
 * WaterBox get BgCam setting
 */
u16 WaterBox_GetBgCamSetting(CollisionContext* colCtx, WaterBox* waterBox) {
    s32 bgCamIndex = WaterBox_GetBgCamIndex(colCtx, waterBox);
    BgCamInfo* bgCamList = colCtx->colHeader->bgCamList;

    if (bgCamList == SEGMENTED_TO_VIRTUAL(NULL)) {
        return CAM_SET_NONE;
    }

    return colCtx->colHeader->bgCamList[bgCamIndex].setting;
}

/**
 * WaterBox get lighting settings
 */
u32 WaterBox_GetLightIndex(UNUSED CollisionContext* colCtx, WaterBox* waterBox) {
    u32 lightIndex = (waterBox->properties >> 8) & 0x1F;

    return lightIndex;
}

/**
 * Unused. Gets the water surface? at point (`x`, `z`) for disabled? waterboxes only.
 * returns true if point is within the xz boundaries of a disabled? WaterBox, else false
 * `outWaterSurface` returns the WaterBox's surface
 * `outWaterBox` returns a pointer to the WaterBox
 *
 * The search performed assumes waterboxes do not overlap.
 */
s32 func_800425B0(PlayState* play, CollisionContext* colCtx, f32 x, f32 z, f32* outWaterSurface,
                  WaterBox** outWaterBox) {
    CollisionHeader* colHeader = colCtx->colHeader;
    s32 room;
    WaterBox* waterBox;

    if (colHeader->numWaterBoxes == 0 || colHeader->waterBoxes == SEGMENTED_TO_VIRTUAL(NULL)) {
        return false;
    }

    for (waterBox = colHeader->waterBoxes; waterBox < colHeader->waterBoxes + colHeader->numWaterBoxes; waterBox++) {
        room = WATERBOX_ROOM(waterBox->properties);
        if ((room != play->roomCtx.curRoom.num) && (room != WATERBOX_ROOM_ALL)) {
            continue;
        }
        if (!(waterBox->properties & WATERBOX_IS_DISABLED)) {
            continue;
        }
        //! @bug: WaterBox bounds check issue. See BgCheck_GetWaterSurface for more details.
        if (waterBox->xMin < x && x < (waterBox->xMin + waterBox->xLength)) {
            if (waterBox->zMin < z && z < (waterBox->zMin + waterBox->zLength)) {
                *outWaterBox = waterBox;
                *outWaterSurface = waterBox->ySurface;
                return true;
            }
        }
    }
    return false;
}

/**
 * Gets the `closestPoint` to `point` on the line formed from the intesection of planes `polyA` and `polyB`
 * returns true if the `closestPoint` exists, else returns false
 */
s32 func_80042708(CollisionPoly* polyA, CollisionPoly* polyB, Vec3f* point, Vec3f* closestPoint) {
    f32 n1X;
    f32 n1Y;
    f32 n1Z;
    f32 n2X;
    f32 n2Y;
    f32 n2Z;

    CollisionPoly_GetNormalF(polyA, &n1X, &n1Y, &n1Z);
    CollisionPoly_GetNormalF(polyB, &n2X, &n2Y, &n2Z);
    return Math3D_PlaneVsPlaneVsLineClosestPoint(n1X, n1Y, n1Z, polyA->dist, n2X, n2Y, n2Z, polyB->dist, point,
                                                 closestPoint);
}

/**
 * Get the `closestPoint` to line (`pointA`, `pointB`) formed from the intersection of planes `polyA` and `polyB`
 * returns true if the `closestPoint` exists, else returns false
 */
s32 func_800427B4(CollisionPoly* polyA, CollisionPoly* polyB, Vec3f* pointA, Vec3f* pointB, Vec3f* closestPoint) {
    f32 n1X;
    f32 n1Y;
    f32 n1Z;
    f32 n2X;
    f32 n2Y;
    f32 n2Z;
    s32 result;

    CollisionPoly_GetNormalF(polyA, &n1X, &n1Y, &n1Z);
    CollisionPoly_GetNormalF(polyB, &n2X, &n2Y, &n2Z);
    result = Math3D_PlaneVsLineSegClosestPoint(n1X, n1Y, n1Z, polyA->dist, n2X, n2Y, n2Z, polyB->dist, pointA, pointB,
                                               closestPoint);
    return result;
}

#if DEBUG_FEATURES
/**
 * Draw a list of dyna polys, specified by `ssList`
 */
void BgCheck_DrawDynaPolyList(PlayState* play, UNUSED CollisionContext* colCtx, DynaCollisionContext* dyna,
                              SSList* ssList, u8 r, u8 g, u8 b) {
    s16 curPolyId;
    CollisionPoly* poly;
    SSNode* curNode;
    Vec3f vA;
    Vec3f vB;
    Vec3f vC;
    f32 nx;
    f32 ny;
    f32 nz;

    if (ssList->head != SS_NULL) {
        curNode = &dyna->polyNodes.tbl[ssList->head];
        while (true) {
            curPolyId = curNode->polyId;
            poly = &dyna->polyList[curPolyId];
            BgCheck_Vec3sToVec3f(COLPOLY_VTX_INDEX(poly->flags_vIA) + dyna->vtxList, &vA);
            BgCheck_Vec3sToVec3f(COLPOLY_VTX_INDEX(poly->flags_vIB) + dyna->vtxList, &vB);
            BgCheck_Vec3sToVec3f((s32)(poly->vIC) + dyna->vtxList, &vC);
            if (AREG(26)) {
                nx = COLPOLY_GET_NORMAL(poly->normal.x);
                ny = COLPOLY_GET_NORMAL(poly->normal.y);
                nz = COLPOLY_GET_NORMAL(poly->normal.z);
                vA.x += AREG(26) * nx;
                vA.y += AREG(26) * ny;
                vA.z += AREG(26) * nz;
                vB.x += AREG(26) * nx;
                vB.y += AREG(26) * ny;
                vB.z += AREG(26) * nz;
                vC.x += AREG(26) * nx;
                vC.y += AREG(26) * ny;
                vC.z += AREG(26) * nz;
            }
            Collider_DrawPoly(play->state.gfxCtx, &vA, &vB, &vC, r, g, b);
            if (curNode->next == SS_NULL) {
                break;
            }
            curNode = &dyna->polyNodes.tbl[curNode->next];
        }
    }
}

/**
 * Draw a BgActor's dyna polys
 * `bgId` is the BgActor index that should be drawn
 */
void BgCheck_DrawBgActor(PlayState* play, CollisionContext* colCtx, s32 bgId) {
    if (AREG(21)) {
        BgCheck_DrawDynaPolyList(play, colCtx, &colCtx->dyna, &colCtx->dyna.bgActors[bgId].dynaLookup.ceiling, 255, 0,
                                 0);
    }
    if (AREG(22)) {
        BgCheck_DrawDynaPolyList(play, colCtx, &colCtx->dyna, &colCtx->dyna.bgActors[bgId].dynaLookup.wall, 0, 255, 0);
    }
    if (AREG(23)) {
        BgCheck_DrawDynaPolyList(play, colCtx, &colCtx->dyna, &colCtx->dyna.bgActors[bgId].dynaLookup.floor, 0, 0, 255);
    }
}

/**
 * Draw all dyna polys
 */
void BgCheck_DrawDynaCollision(PlayState* play, CollisionContext* colCtx) {
    s32 bgId;

    for (bgId = 0; bgId < sDynaHighWater; bgId++) {

        if (!(colCtx->dyna.bgActorFlags[bgId] & BGACTOR_IN_USE)) {
            continue;
        }
        BgCheck_DrawBgActor(play, colCtx, bgId);
    }
}

/**
 * Draw a static poly
 */
void BgCheck_DrawStaticPoly(PlayState* play, CollisionContext* colCtx, CollisionPoly* poly, u8 r, u8 g, u8 b) {
    Vec3f vA;
    Vec3f vB;
    Vec3f vC;
    f32 nx;
    f32 ny;
    f32 nz;

    BgCheck_Vec3sToVec3f(COLPOLY_VTX_INDEX(poly->flags_vIA) + colCtx->colHeader->vtxList, &vA);
    BgCheck_Vec3sToVec3f(COLPOLY_VTX_INDEX(poly->flags_vIB) + colCtx->colHeader->vtxList, &vB);
    BgCheck_Vec3sToVec3f(poly->vIC + colCtx->colHeader->vtxList, &vC);
    if (AREG(26) != 0) {
        nx = COLPOLY_GET_NORMAL(poly->normal.x);
        ny = COLPOLY_GET_NORMAL(poly->normal.y);
        nz = COLPOLY_GET_NORMAL(poly->normal.z);
        vA.x += AREG(26) * nx;
        vA.y += AREG(26) * ny;
        vA.z += AREG(26) * nz;
        vB.x += AREG(26) * nx;
        vB.y += AREG(26) * ny;
        vB.z += AREG(26) * nz;
        vC.x += AREG(26) * nx;
        vC.y += AREG(26) * ny;
        vC.z += AREG(26) * nz;
    }
    Collider_DrawPoly(play->state.gfxCtx, &vA, &vB, &vC, r, g, b);
}

/**
 * Draw a list of static polys, specified by `ssList`
 */
void BgCheck_DrawStaticPolyList(PlayState* play, CollisionContext* colCtx, SSList* ssList, u8 r, u8 g, u8 b) {
    SSNode* curNode;
    CollisionPoly* polyList = colCtx->colHeader->polyList;
    s16 curPolyId;

    if (ssList->head != SS_NULL) {
        curNode = &colCtx->polyNodes.tbl[ssList->head];
        while (true) {
            curPolyId = curNode->polyId;
            BgCheck_DrawStaticPoly(play, colCtx, &polyList[curPolyId], r, g, b);
            if (curNode->next == SS_NULL) {
                break;
            }
            curNode = &colCtx->polyNodes.tbl[curNode->next];
        }
    }
}

/**
 * Draw scene collision
 */
void BgCheck_DrawStaticCollision(PlayState* play, CollisionContext* colCtx) {
    Player* player = GET_PLAYER(play);
    StaticLookup* lookup = BgCheck_GetNearestStaticLookup(colCtx, colCtx->lookupTbl, &player->actor.world.pos);

    if (AREG(23) != 0) {
        BgCheck_DrawStaticPolyList(play, colCtx, &lookup->floor, 0, 0, 255);
    }
    if (AREG(22) != 0) {
        BgCheck_DrawStaticPolyList(play, colCtx, &lookup->wall, 0, 255, 0);
    }
    if (AREG(21) != 0) {
        BgCheck_DrawStaticPolyList(play, colCtx, &lookup->ceiling, 255, 0, 0);
    }
}
#endif
