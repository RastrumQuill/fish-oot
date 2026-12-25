#!/usr/bin/env python3
"""Places habitat props across a scene by rules (fishmod/docs/v5-plan.md, phase 3), at build time.

Real lakes band from shore to deep (emergent reeds, floating-leaved lilies, submerged weed, a weed edge at the drop
-off, then bare bottom: fishmod/docs/research/visual-references.md); the zones (fishmod/data/<scene>_zones.json) add
their own props (rocks at the points and ruins, wood in the coves and under the bridges, pebbles at the inflow).
Density is patchy (value noise) and plants grow in clusters, so it never looks like a grid.

Output: a list of instances (prop, position, yaw, scale, tint), used by the game's scatter (baked into chunks of
pre-transformed geometry, like vanilla's static scenery) and by the preview renders.

Usage: fishmod/tools/gen_scatter.py --preview DIR     write top-down and oblique preview renders
"""
import argparse
import importlib.util
import json
import math
import re
import os
import random
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_profile  # noqa: E402
import numpy as np  # noqa: E402
import prop_kinds as pk  # noqa: E402

ROOT = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", ".."))


def load_tool(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(ROOT, "fishmod", "tools", name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def scene_caustic_fade():
    """(from, to): the depths over which the lake bed's caustics fade out (tools/meshpack.py draws the bed)."""
    spec = importlib.util.spec_from_file_location("meshpack", os.path.join(ROOT, "tools", "meshpack.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.CAUSTIC_FROM, mod.CAUSTIC_TO


gw = load_tool("gen_watermap")

SCENES = {"SCENE_LAKE_HYLIA": "overworld/spot06"}
STEP = 36  # candidate spacing (world units), jittered


class Noise:
    """Smooth value noise for patchy density."""

    def __init__(self, seed, scale):
        self.rnd = random.Random(seed)
        self.seed = seed
        self.scale = scale
        self.cache = {}

    def lattice(self, i, j):
        k = (i, j)
        if k not in self.cache:
            # from the seed and the cell only (not the object's address or Python's hashing), so every build places
            # the same props
            self.cache[k] = random.Random((self.seed * 73856093) ^ (i * 19349663) ^ (j * 83492791)).random()
        return self.cache[k]

    def __call__(self, x, z):
        gx, gz = x / self.scale, z / self.scale
        i, j = math.floor(gx), math.floor(gz)
        fx, fz = gx - i, gz - j
        fx, fz = fx * fx * (3 - 2 * fx), fz * fz * (3 - 2 * fz)
        a = self.lattice(i, j) * (1 - fx) + self.lattice(i + 1, j) * fx
        b = self.lattice(i, j + 1) * (1 - fx) + self.lattice(i + 1, j + 1) * fx
        return a * (1 - fz) + b * fz


def in_zone(zone, x, z):
    """How far inside a zone the point is: 1 at the middle, 0 at the edge and outside (zones blend)."""
    sh = zone["shape"]
    if isinstance(sh, str):
        return 0.0
    if sh[0] == "circle":
        d = math.hypot(x - sh[1], z - sh[2]) / sh[3]
    else:
        ax, az, bx, bz, r = sh[1:]
        vx, vz = bx - ax, bz - az
        t = max(0.0, min(1.0, ((x - ax) * vx + (z - az) * vz) / (vx * vx + vz * vz)))
        d = math.hypot(x - (ax + vx * t), z - (az + vz * t)) / r
    return max(0.0, 1.0 - d) ** 0.7


# Rules: prop -> (depth range (units below the surface), base chance, zone boosts {zone id: extra chance},
# cluster size range, scale range, needs steep slope)
RULES = {
    "reed_clump": ((-6, 28), 0.02, {13: 0.5, 4: 0.35, 6: 0.15, 11: 0.1}, (2, 6), (0.8, 1.3), False),
    # the Fishing Pond's own reed (one tall see-through card, swaying), in stands along the reed banks
    "pond_reed": ((-6, 30), 0.02, {13: 0.55, 4: 0.45, 11: 0.12, 6: 0.12, 2: 0.1}, (4, 9), (0.75, 1.0), False),
    "cattails": ((-4, 22), 0.02, {13: 0.25, 4: 0.25, 11: 0.1}, (2, 5), (0.8, 1.2), False),
    "lily_pad": ((18, 130), 0.012, {4: 0.95, 13: 0.5, 11: 0.12, 6: 0.1}, (3, 8), (0.45, 0.85), False),
    "float_leaves": ((12, 70), 0.01, {4: 0.15, 13: 0.15, 12: 0.06}, (1, 2), (0.9, 1.3), False),
    # (the bed plants: fewer clumps, more and bigger plants in each, so beds read as beds with sand between them)
    "grass_tuft": ((4, 260), 0.035, {3: 0.04, 12: 0.05, 6: 0.05, 11: 0.05}, (4, 8), (1.0, 1.8), False),
    "ribbon_weed": ((25, 220), 0.02, {6: 0.13, 12: 0.13, 11: 0.09, 3: 0.035, 1: 0.09}, (5, 9), (1.0, 1.6), False),
    "broadleaf": ((20, 160), 0.018, {4: 0.045, 12: 0.085, 13: 0.085}, (3, 6), (0.85, 1.25), False),
    "bush_weed": ((60, 290), 0.014, {12: 0.042, 6: 0.042, 7: 0.07}, (3, 5), (0.9, 1.35), False),
    "tall_weed": ((110, 340), 0.0, {}, (3, 7), (0.8, 1.3), True),
    "rock": ((-10, 600), 0.006, {5: 0.35, 14: 0.12, 1: 0.25, 9: 0.1}, (1, 4), (0.15, 0.6), False),
    "pebble_patch": ((8, 60), 0.0, {1: 0.4, 3: 0.05, 15: 0.05}, (1, 3), (0.6, 1.2), False),
    # Wood: the lake's one tree is the dead tree on the main island, so wood is only what has fallen from it, in the
    # water round the island (zone 16); no drowned or fallen trees
    "sunken_log": ((6, 260), 0.0, {16: 0.3}, (1, 1), (0.4, 0.65), False),
    "branch": ((6, 260), 0.0, {16: 0.45}, (1, 2), (0.5, 0.9), False),
    "rush_tuft": ((-4, 20), 0.01, {13: 0.1, 4: 0.1, 6: 0.1, 11: 0.1}, (2, 5), (0.8, 1.3), False),
    "iris": ((-4, 18), 0.015, {4: 0.2, 13: 0.2, 6: 0.08, 11: 0.06}, (2, 4), (0.8, 1.2), False),
    "marigold": ((-6, 8), 0.01, {4: 0.12, 13: 0.12, 11: 0.08}, (1, 3), (0.8, 1.2), False),
    "big_pondweed": ((30, 180), 0.01, {12: 0.12, 6: 0.12, 4: 0.1}, (2, 4), (0.8, 1.3), False),
    "spatterdock": ((15, 80), 0.0, {4: 0.2, 13: 0.2, 6: 0.08}, (2, 5), (0.8, 1.3), False),
    "kelp_frond": ((150, 420), 0.0, {7: 0.1, 9: 0.05}, (3, 6), (1.0, 1.4), True),
    "vine_strand": ((60, 260), 0.01, {12: 0.06, 6: 0.06, 10: 0.06}, (2, 4), (0.8, 1.3), False),
    "vine_curtain": ((20, 200), 0.0, {14: 0.08, 15: 0.06, 2: 0.06}, (1, 3), (0.8, 1.2), False),
    "bank_roots": ((0, 60), 0.0, {10: 0.05, 11: 0.05, 6: 0.05, 13: 0.04}, (1, 2), (0.8, 1.3), True),
    "fan_weed": ((300, 1100), 0.0, {9: 0.3, 8: 0.01}, (1, 3), (0.8, 1.4), False),
    "boulder": ((-20, 700), 0.0, {5: 0.06, 14: 0.08, 7: 0.03, 1: 0.03, 9: 0.05}, (1, 2), (0.9, 2.2), False),
    "old_posts": ((5, 200), 0.0, {2: 0.08}, (1, 2), (0.8, 1.2), False),  # old pilings by the lab's shore
    "leaf_litter": ((10, 120), 0.005, {11: 0.05, 13: 0.04, 4: 0.04}, (1, 1), (0.8, 1.3), False),
}
# The plants that stand out of the water (reeds, rushes, cattails, irises, marigolds): only where they'd grow, their
# feet in at least this much water, and no cliff or wall rising out of it near them (the ground within EMERGENT_CLEAR
# no higher than EMERGENT_WALL over the surface, less nearer in proportion)
EMERGENT = ("reed_clump", "pond_reed", "cattails", "rush_tuft", "iris", "marigold")
EMERGENT_MIN_DEPTH = 3
EMERGENT_CLEAR = 180
EMERGENT_WALL = 70
# How tall each underwater kind is at scale 1 (gen_habitat.py): scaled down where the water is shallower, so nothing
# meant to be under water pokes out of it. Emergent kinds (reeds, rushes) are meant to stand above it.
HEIGHT = dict(pk.HEIGHT)


def _model_tops():
    """Each generated kind's real top at scale 1: the highest vertex of any of its models (gen_habitat.py wrote them,
    before this runs). prop_kinds.json's heights are the cards' nominal size and fall short of some models (the grass
    tuft: 16 there, 23 in its model), and those poked out of the shallows."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "src", "fishmod_data",
                        "fishmod_props.inc.c")
    tops = {}
    if not os.path.exists(path):
        return tops
    text = open(path).read()
    for m in re.finditer(r"Vtx gFishmodProp_(\w+?)DL(?:Far|FarH|Low|Alt)?Vtx\[\d+\] = \{(.*?)\};", text, re.S):
        ys = [int(v) for v in re.findall(r"VTX\(\s*-?\d+,\s*(-?\d+),", m.group(2))]
        if ys:
            tops[m.group(1)] = max(tops.get(m.group(1), 0), max(ys))
    return tops


for _k, _top in _model_tops().items():
    if _k in HEIGHT:
        HEIGHT[_k] = max(HEIGHT[_k], _top)
# How far apart a clump's plants are scattered (the rest: 14): tight, so a clump reads as one plant mass
CLUSTER_SPREAD = pk.field("cluster_spread")
# The bed plants are lushest where the camera spends its time, the shallows by the shores, and thin out toward the
# deep middle, which is mostly seen far off through the surface: their chance, by depth below the surface
BED_KINDS = pk.flagged("bed")


def depth_lushness(depth):
    if depth <= 140:
        return 1.2
    if depth <= 320:
        return 1.2 - 0.5 * (depth - 140) / 180
    return 0.7


# how far a prop spreads from its middle (patches spread wider): the bed is checked all round it
FOOTPRINT = pk.field("footprint")
# props that lie along the bed, tilted to its slope: half their length (along the model's x) and half their width
TILTED = pk.field("tilted")
# short plants that lean with the slope they grow on (their footprint's edges on the bed), up to SLOPE_MAX
SLOPED = pk.flagged("sloped")
SLOPE_MAX = math.radians(25)
# Rocks (all one vanilla model) get variety for free: stretched along each axis by a hash of where they stand (the
# game computes the same, fishmod_scatter.c Scatter_RockStretch: no per-prop data) and tilted a little at random
ROCK_KINDS = pk.flagged("rock")
ROCK_TILT = math.radians(12)
ROCK_RADIUS = 66  # the vanilla rock's reach from its middle at scale 1


def rock_stretch(x, z):
    """(x, y, z) stretch of the rock standing at integer (x, z), as Scatter_RockStretch."""
    m = 0xFFFFFFFF
    h = ((x & m) * 0x9E3779B1 & m) ^ ((z & m) * 0x85EBCA77 & m)
    h ^= h >> 15
    h = (h * 0x2C1B3C6D) & m
    h ^= h >> 12
    return (0.75 + (h & 0xFF) * (0.6 / 255.0), 0.5 + ((h >> 8) & 0xFF) * (0.3 / 255.0),
            0.75 + ((h >> 16) & 0xFF) * (0.6 / 255.0))


def lie_on_bed(floor_at, x, z, surface, here, yaw, half_len, half_wid):
    """Where a long prop rests and how it tilts: the bed under both ends and both sides. Returns (y, (tilt about its
    width, tilt about its length)) in radians, as the game builds the matrix (fishmod_scatter.c)."""
    c, s = math.cos(yaw), math.sin(yaw)
    ax, az = c, -s  # the model's x axis, turned (its length)
    bx, bz = s, c   # the model's z axis, turned (its width)
    ends = [floor_at(x + ax * d, z + az * d, surface) for d in (-half_len, half_len)]
    sides = [floor_at(x + bx * d, z + bz * d, surface) for d in (-half_wid, half_wid)]
    ends = [here if e is None else e for e in ends]
    sides = [here if e is None else e for e in sides]
    tz = math.atan2(ends[1] - ends[0], 2 * half_len)
    tx = -math.atan2(sides[1] - sides[0], 2 * half_wid)
    clamp = math.radians(40)
    return (min(ends + [here]) + (sum(ends) / 2 - min(ends + [here])) * 0.8,
            (max(-clamp, min(clamp, tx)), max(-clamp, min(clamp, tz))))


FLAT_KINDS = pk.flagged("flat")  # flat on the bed
FLOATING = pk.flagged("on_surface")  # sit on the surface, not the bed
# Leaves floating on the surface lie side by side, not on top of each other: each one's round footprint (radius,
# and its centre's offset in the model: vanilla's lily pad sits off its origin) at scale 1, and how far apart a
# cluster's leaves are scattered. Two may touch, overlapping a little at the edges, no more.
FLOAT_SPACE = pk.field("float_space")
FLOAT_SPREAD = pk.field("float_spread")
FLOAT_OVERLAP = 0.95


# the layout: one of many the rules can make (chosen by eye from several: the fullest)
SEED = 4


def place(scene, seed=SEED):
    folder = SCENES[scene]
    d = os.path.join(gw.SCENES, folder)
    vtx = gw.parse_vtx(gw.one(d, "*_VtxList.inc.c"))
    finder = gw.FloorFinder(gw.parse_floors(gw.one(d, "*_PolyList.inc.c"), vtx))
    boxes = gw.parse_waterboxes(gw.one(d, "*_WaterBoxes.inc.c"))
    zones = json.load(open(os.path.join(ROOT, "fishmod", "data", scene.lower().replace("scene_", "") + "_zones.json")))
    zones = zones["zones"]
    rnd = random.Random(seed)
    patch = {k: Noise(seed * 31 + i, 420.0) for i, k in enumerate(RULES)}

    # places kept clear of props (a zone's "exclude" shapes: rect x0 z0 x1 z1, or circle x z r)
    excludes = [sh for zn in zones for sh in zn.get("exclude", [])]

    def excluded(x, z):
        for sh in excludes:
            if sh[0] == "rect" and sh[1] <= x <= sh[3] and sh[2] <= z <= sh[4]:
                return True
            if sh[0] == "circle" and (x - sh[1]) ** 2 + (z - sh[2]) ** 2 <= sh[3] ** 2:
                return True
        return False

    def surface_at(x, z):
        return next((b["y"] for b in boxes if b["xMin"] <= x <= b["xMin"] + b["xLen"] and
                     b["zMin"] <= z <= b["zMin"] + b["zLen"]), None)

    def floor_at(x, z, surf):
        return finder.floor(int(x), int(z), surf + 60)

    wall_cache = {}

    def shore_wall(x, z, surf):
        """Ground rising steeply out of the water nearby: anywhere within EMERGENT_CLEAR the ground stands more than
        EMERGENT_WALL over the surface (a cliff or a wall, not a shelving bank), by 32-unit cell."""
        key = (int(x // 32), int(z // 32))
        if key not in wall_cache:
            hit = False
            for r in (60, 120, EMERGENT_CLEAR):
                for i in range(8):
                    a = i * math.pi / 4
                    g = finder.floor(int(x + math.cos(a) * r), int(z + math.sin(a) * r), surf + 2000)
                    if g is not None and g - surf > EMERGENT_WALL * r / EMERGENT_CLEAR:
                        hit = True
                        break
                if hit:
                    break
            wall_cache[key] = hit
        return wall_cache[key]

    out = []
    # the floating leaves placed so far, by 64-unit cell: (centre x, centre z, radius)
    floats = {}

    def leaf_circle(kind, x, z, yaw, scale):
        r, ox, oz = FLOAT_SPACE[kind]
        c, s_ = math.cos(yaw), math.sin(yaw)
        # as the game turns the model: x' = x cos + z sin, z' = -x sin + z cos
        return (x + (ox * c + oz * s_) * scale, z + (-ox * s_ + oz * c) * scale, r * scale)

    def leaf_free(circle):
        cx, cz, r = circle
        gx, gz = int(cx // 64), int(cz // 64)
        for ix in range(gx - 2, gx + 3):
            for iz in range(gz - 2, gz + 3):
                for ox, oz, orr in floats.get((ix, iz), ()):
                    if (cx - ox) ** 2 + (cz - oz) ** 2 < ((r + orr) * FLOAT_OVERLAP) ** 2:
                        return False
        return True

    xs = [b["xMin"] for b in boxes] + [b["xMin"] + b["xLen"] for b in boxes]
    zs = [b["zMin"] for b in boxes] + [b["zMin"] + b["zLen"] for b in boxes]
    for gz in range(min(zs), max(zs), STEP):
        for gx in range(min(xs), max(xs), STEP):
            x = gx + rnd.uniform(0, STEP)
            z = gz + rnd.uniform(0, STEP)
            surf = surface_at(x, z)
            if surf is None:
                continue
            f = floor_at(x, z, surf)
            if f is None:
                continue
            depth = surf - f
            # slope: how fast the floor falls nearby
            fs = [floor_at(x + dx, z + dz, surf) for dx, dz in ((24, 0), (-24, 0), (0, 24), (0, -24))]
            fs = [v for v in fs if v is not None]
            slope = (max(fs) - min(fs)) / 48.0 if fs else 0.0
            zin = {zn["id"]: in_zone(zn, x, z) for zn in zones}
            # the beach and the dock stay open for fishing (sand, not reeds)
            open_shore = max(zin.get(3, 0.0), zin.get(15, 0.0))
            for kind, (drange, base, boosts, cluster, scale, steep) in RULES.items():
                if not (drange[0] <= depth <= drange[1]):
                    continue
                chance = base + sum(b * zin.get(zid, 0.0) for zid, b in boosts.items())
                if kind in EMERGENT:
                    # where they'd grow: their feet in water (not on the bank), a soft shelving shore, not at the foot
                    # of a cliff or a wall (the far bank under the cliffs had stands of them against the rock)
                    if depth < EMERGENT_MIN_DEPTH or shore_wall(x, z, surf):
                        # (not skipped: its own number is still drawn. But a cluster that no longer grows draws none of
                        # its plants' numbers, so everything placed after it moves, and thin_beds.py's list with it)
                        chance = 0.0
                    chance *= 1.0 - min(1.0, open_shore * 3.0)
                    # standing out of the water only on gentle banks: at the foot of a cliff or the island's steep
                    # shelf they read as grass stuck on the wall
                    chance *= max(0.0, min(1.0, (0.6 - slope) / 0.3))
                if steep:
                    chance += 0.35 * max(0.0, min(1.0, (slope - 0.6) / 0.8))
                if kind in BED_KINDS:
                    chance *= depth_lushness(depth)
                # patchy: dense in some places, none in others (thick beds, open sand between; softer than before so the shallows
                # aren't bare in places)
                chance *= max(0.0, patch[kind](x, z) * 2.2 - 0.6)
                if rnd.random() >= chance:
                    continue
                n = rnd.randint(*cluster)
                spread = FLOAT_SPREAD.get(kind, CLUSTER_SPREAD.get(kind, 14.0))
                # a clump's own colour (each plant varies a little round it): beds vary clump to clump, like real ones
                clump_tint = rnd.uniform(0.88, 1.1)
                if kind in FLOAT_SPACE:
                    n *= 6  # leaves that would overlap are skipped: more tries, so the bed still fills in
                for k in range(n):
                    px = x + (rnd.gauss(0, spread) if k else 0)
                    pz = z + (rnd.gauss(0, spread) if k else 0)
                    ps = surface_at(px, pz)
                    if ps is None or excluded(px, pz):
                        continue
                    pf = floor_at(px, pz, ps)
                    if pf is None:
                        continue
                    pd = ps - pf
                    if not (drange[0] - 4 <= pd <= drange[1] + 10):
                        continue
                    # open water above the bed: not under an overhang, inside a bank or beside a waterfall (the
                    # bridges are the exception)
                    top = finder.floor(int(px), int(pz), 100000)
                    if top is not None and top > pf + 4 and max(zin.get(5, 0.0), zin.get(10, 0.0)) == 0.0:
                        continue
                    # flat patches (pebbles, leaf litter) only on flat ground, not hanging over an edge
                    if kind in FLAT_KINDS:
                        r = 50 * scale[1]
                        tol = 6
                        corners = [floor_at(px + dx, pz + dz, ps) for dx, dz in ((r, 0), (-r, 0), (0, r), (0, -r))]
                        if any(c is None or abs(c - pf) > tol for c in corners):
                            continue
                    y = (ps + 1) if kind in FLOATING else pf  # floating: a unit above the water, not z-fighting it
                    sc = rnd.uniform(*scale)
                    yaw = rnd.uniform(0, 2 * math.pi)
                    tilt = (0.0, 0.0)
                    lift = 0.0  # how far a tilted rock's raised edge comes up, per unit of scale
                    if kind in ROCK_KINDS:
                        st = rock_stretch(int(px), int(pz))
                        # (its own random numbers, by where it stands: the scatter's sequence, and so every other prop,
                        # stays as it was)
                        trnd = random.Random(int(px) * 100003 + int(pz))
                        tilt = (trnd.uniform(-ROCK_TILT, ROCK_TILT), trnd.uniform(-ROCK_TILT, ROCK_TILT))
                        lift = ROCK_RADIUS * max(st[0], st[2]) * math.sin(max(abs(tilt[0]), abs(tilt[1])))
                    if kind in HEIGHT:
                        # stay a little under the surface (rocks and logs may show in the shallows), all over the
                        # prop's footprint: on a slope a patch's shallow side is what pokes out
                        shallowest = pf
                        r = FOOTPRINT.get(kind, 20)
                        for fx, fz in ((r, 0), (-r, 0), (0, r), (0, -r)):
                            fy = floor_at(px + fx, pz + fz, ps)
                            if fy is not None:
                                shallowest = max(shallowest, fy)
                        room = (ps - shallowest) - (2 if kind in ("rock", "boulder", "sunken_log", "branch") else 8)
                        sc = min(sc, room / HEIGHT[kind])
                        if sc < 0.35:
                            continue
                        if kind in ROCK_KINDS:
                            # stretched taller or tilted: smaller, to stay as far under the surface (never dropped, so
                            # which props are placed doesn't change)
                            sc = min(sc, room / (HEIGHT[kind] * st[1] + lift))
                    if kind in ROCK_KINDS:
                        y = pf - lift * sc * 0.6  # sunk so the raised edge doesn't float off the bed
                    if kind in TILTED:
                        # lying along the bed: tilted to its slope along the length and across it
                        y, tilt = lie_on_bed(floor_at, px, pz, ps, pf, yaw, TILTED[kind][0] * sc, TILTED[kind][1] * sc)
                        if max(abs(tilt[0]), abs(tilt[1])) > math.radians(25):
                            continue  # too steep: it would have rolled further down
                    if kind in SLOPED:
                        r = FOOTPRINT.get(kind, 20) * sc
                        y, tilt = lie_on_bed(floor_at, px, pz, ps, pf, yaw, r, r)
                        tilt = tuple(max(-SLOPE_MAX, min(SLOPE_MAX, t)) for t in tilt)
                    if kind in HEIGHT and kind not in ROCK_KINDS and kind not in TILTED:
                        # the top where it really ends up: its model's top, leaning with any tilt (its footprint's
                        # edge raised too), under the surface above it with a margin; smaller, or not at all
                        tl = max(abs(tilt[0]), abs(tilt[1]))
                        per = HEIGHT[kind] * math.cos(tl) + FOOTPRINT.get(kind, 20) * math.sin(tl)
                        room = ps - y - 8
                        if per * sc > room:
                            sc = room / per
                            if sc < 0.35:
                                continue
                    if kind in FLOAT_SPACE:
                        circle = leaf_circle(kind, px, pz, yaw, sc)
                        if not leaf_free(circle):
                            continue  # it would lie on top of another leaf
                        floats.setdefault((int(circle[0] // 64), int(circle[1] // 64)), []).append(circle)
                    out.append({"kind": kind, "x": px, "y": y, "z": pz, "yaw": yaw, "tilt": tilt,
                                "scale": sc, "tint": clump_tint * rnd.uniform(0.95, 1.04)})
                break  # one rule per candidate: keeps kinds from stacking on one spot
    BED[:] = [surface_at, floor_at]
    return out


# Moss mats (gen_habitat.py mesh_moss_patch: a low dome, its rim sunk in the sand): their own pass with their own
# random numbers, so changing them never moves anything else. On the bed in the shallows, in clusters, tilted to the
# bed's slope; not where the bed bends too much for a flat mat (it would float at one edge).
MOSS = {"depth": (6, 260), "base": 0.1, "boosts": {4: 0.08, 12: 0.08, 13: 0.08, 6: 0.07, 11: 0.07, 1: 0.07, 3: 0.03},
        "cluster": (1, 3), "scale": (0.75, 1.15), "spread": 55.0, "radius": 60.0}


BED = []  # (surface_at, floor_at) of the last place(), for the thinning pass


def moss_fit(floor_at, px, pz, ps, pf, yaw, sc):
    """(y, tilt) of a moss mat lying on the bed here, or None where it can't: too steep, or the bed bends more than
    3 units under its rim (a mat can't bend, so not over bumps or hollows)."""
    r = MOSS["radius"] * sc * 0.8
    y, tilt = lie_on_bed(floor_at, px, pz, ps, pf, yaw, r, r)
    if max(abs(tilt[0]), abs(tilt[1])) > math.radians(25):
        return None
    c, s_ = math.cos(yaw), math.sin(yaw)
    for ang in range(0, 360, 45):
        a = math.radians(ang)
        lx, lz = math.cos(a) * r, math.sin(a) * r
        wx, wz = px + lx * c + lz * s_, pz - lx * s_ + lz * c
        fy = floor_at(wx, wz, ps)
        if fy is None or abs(fy - (y + lx * math.tan(tilt[1]) - lz * math.tan(tilt[0]))) > 3.0:
            return None
    return y, tilt


# An even cap on how thick a bed gets: per 120-unit cell, the plants' cards times their height (what the console pays
# for, per scanline per card) no more than DENSITY_CAP: trims only the thickest tenth of the West weed flat (its
# 90th percentile ~916; 600 thinned beds that already held). Over it, plants turn to moss mats (by a hash, so
# the same ones every time), cheapest look first: the ones with most cards and height go.
DENSITY_CAP = 900.0
DENSITY_CELL = 120
# (the bed plants; the tall accents, already a third, are left alone: where they grow the views hold easily)
CAP_CARDS = {"grass_tuft": 4, "broadleaf": 2, "bush_weed": 4, "big_pondweed": 2, "ribbon_weed": 3}


def density_capped(instances):
    cells = {}
    for p in instances:
        if p["kind"] in CAP_CARDS:
            cells.setdefault((int(p["x"] // DENSITY_CELL), int(p["z"] // DENSITY_CELL)), []).append(p)
    turn = set()
    for key, ps in cells.items():
        load = sum(CAP_CARDS[p["kind"]] * HEIGHT.get(p["kind"], 40) * p["scale"] for p in ps)
        for p in sorted(ps, key=lambda p: spot_hash(p["x"], p["z"], 3)):
            if load <= DENSITY_CAP:
                break
            load -= CAP_CARDS[p["kind"]] * HEIGHT.get(p["kind"], 40) * p["scale"]
            turn.add(id(p))
    if not turn or not BED:
        return instances
    surface_at, floor_at = BED
    out = []
    for p in instances:
        if id(p) not in turn:
            out.append(p)
    print(f"density cap: {len(turn)} plants gone")
    return out


THIN = os.path.join(ROOT, "fishmod", "data", "lake_hylia_thin.json")
THIN_FOUND_MIN = 0.95  # the share of its plants that must still be where the list says


def thin_list(instances):
    """The plants thin_beds.py picked to go (where the console needs it): {(kind, x, z)}. The list goes by position: if
    the layout has changed since and its plants aren't there any more, the build stops (it would thin nothing, and say
    nothing)."""
    if not os.path.exists(THIN) or not BED:
        return set()
    picked = {(o["kind"], o["x"], o["z"]) for o in json.load(open(THIN))["drop"]}
    found = picked & {(p["kind"], int(p["x"]), int(p["z"])) for p in instances}
    print(f"thin_beds.py's list: {len(found)} of its {len(picked)} plants found")
    if len(found) < THIN_FOUND_MIN * len(picked):
        raise SystemExit(f"gen_scatter.py: {os.path.relpath(THIN, ROOT)} was made for another layout: only {len(found)} "
                         f"of its {len(picked)} plants are where it says. Delete it, run gen_scatter.py --c, then "
                         "thin_beds.py --views 150 --limit 46, then gen_scatter.py --c again")
    return found


def place_moss(seed, rnd_state, surface_at, floor_at, zones, excluded, boxes):
    rnd = random.Random(seed * 1000 + 77)
    noise = Noise(seed * 31 + 999, 420.0)
    out = []
    xs = [b["xMin"] for b in boxes] + [b["xMin"] + b["xLen"] for b in boxes]
    zs = [b["zMin"] for b in boxes] + [b["zMin"] + b["zLen"] for b in boxes]
    for gz in range(min(zs), max(zs), STEP):
        for gx in range(min(xs), max(xs), STEP):
            x, z = gx + rnd.uniform(0, STEP), gz + rnd.uniform(0, STEP)
            chance_roll = rnd.random()
            surf = surface_at(x, z)
            if surf is None:
                continue
            f = floor_at(x, z, surf)
            if f is None or not (MOSS["depth"][0] <= surf - f <= MOSS["depth"][1]):
                continue
            chance = MOSS["base"] + sum(b * in_zone(zn, x, z) for zn in zones for zid, b in MOSS["boosts"].items()
                                        if zn["id"] == zid)
            chance *= max(0.0, noise(x, z) * 2.2 - 0.6)
            if chance_roll >= chance:
                continue
            for k in range(rnd.randint(*MOSS["cluster"])):
                px = x + (rnd.gauss(0, MOSS["spread"]) if k else 0)
                pz = z + (rnd.gauss(0, MOSS["spread"]) if k else 0)
                sc = rnd.uniform(*MOSS["scale"])
                yaw = rnd.uniform(0, 2 * math.pi)
                ps = surface_at(px, pz)
                if ps is None or excluded(px, pz):
                    continue
                pf = floor_at(px, pz, ps)
                if pf is None or not (MOSS["depth"][0] - 4 <= ps - pf <= MOSS["depth"][1] + 10):
                    continue
                fit = moss_fit(floor_at, px, pz, ps, pf, yaw, sc)
                if fit is None:
                    continue
                y, tilt = fit
                out.append({"kind": "moss_patch", "x": px, "y": y, "z": pz, "yaw": yaw, "tilt": tilt, "scale": sc,
                            "tint": rnd.uniform(0.9, 1.08)})
    return out


# Tall plants as accents (step 3 of the frame-rate plan, fishmod/docs/history/opt-plan-hw.md): the console pays per scanline
# per card, so the tall kinds are kept to a third, and the eelgrass keeps its beds' edges while the middles turn to
# low plants (grass, broadleaf), with the moss between. Decided after placement, by a hash of where each prop stands,
# so the rest of the layout stays exactly as placed.
ACCENT_KEEP = {"kelp_frond": 1 / 3, "tall_weed": 1 / 3, "vine_strand": 1 / 3}
RIBBON_KEEP_EDGE, RIBBON_KEEP_INSIDE = 0.5, 0.17


def spot_hash(x, z, salt=0):
    h = ((int(x) * 73856093) ^ (int(z) * 19349663) ^ (salt * 83492791)) & 0xFFFFFFFF
    h ^= h >> 13
    h = (h * 0x5BD1E995) & 0xFFFFFFFF
    h ^= h >> 15
    return (h & 0xFFFF) / 65536.0


# The rocks, reworked after placing (their own random numbers: every other prop stays where it was, and so does
# thin_beds.py's list): fewer, bigger, flatter. A cluster of rocks becomes one broad rock covering it, a share of the
# small loose ones go, and none may hang over a drop (OoT's collision lets Link walk through an overhang), nor reach
# the surface. Plants inside a rock that grew are taken out.
ROCK_TOP = 56          # the vanilla rock's top at scale 1, before its stretch
ROCK_MERGE = 20        # rocks this close to a bigger one (edge to edge) join it
ROCK_GROUP_MAX = 4     # at most this many rocks become one
ROCK_SCALE_MAX = 3.2   # (the scale is kept in 64ths of a byte)
ROCK_SMALL = 0.45      # a lone rock smaller than this is a pebble: a share of them go
ROCK_SMALL_KEEP = 0.6
ROCK_BURY = 0.8        # the bumps under a rock (beyond its slope) may bury at most this share of its height
ROCK_SLOPE_MAX = math.radians(28)  # a rock rests on a slope up to this; steeper and it would have rolled
ROCK_JITTER = math.radians(5)      # and lies a little askew


def rock_reach(x, z, sc):
    st = rock_stretch(int(x), int(z))
    return ROCK_RADIUS * max(st[0], st[2]) * sc


def rock_fit(r, floor_at, surface_at):
    """Settle a rock on the bed where it stands: tilted to the bed's slope (up to ROCK_SLOPE_MAX, a little jitter),
    then lowered to the lowest bump under it, so its edge never hangs over a drop (OoT lets Link walk through an
    overhang); smaller until it stays under the surface and the bumps don't bury most of it. None where nothing fits
    (the top of a drop-off, a wall)."""
    x, z = r["x"], r["z"]
    ps = surface_at(x, z)
    if ps is None:
        return None
    pf = floor_at(x, z, ps)
    if pf is None:
        return None
    st = rock_stretch(int(x), int(z))
    trnd = random.Random(int(x) * 100003 + int(z))
    jitter = (trnd.uniform(-ROCK_JITTER, ROCK_JITTER), trnd.uniform(-ROCK_JITTER, ROCK_JITTER))
    yaw = r["yaw"]
    c, s_ = math.cos(yaw), math.sin(yaw)
    sc = r["scale"]
    while sc >= 0.35:
        reach = rock_reach(x, z, sc) * 0.85
        y, tilt = lie_on_bed(floor_at, x, z, ps, pf, yaw, reach, reach)
        if max(abs(tilt[0]), abs(tilt[1])) > ROCK_SLOPE_MAX:
            sc *= 0.85
            continue  # too steep to rest on
        tilt = (tilt[0] + jitter[0], tilt[1] + jitter[1])
        res = []
        for ang in range(0, 360, 30):
            a = math.radians(ang)
            lx, lz = math.cos(a) * reach, math.sin(a) * reach
            fy = floor_at(x + lx * c + lz * s_, z - lx * s_ + lz * c, ps)
            if fy is None:
                res = None
                break
            res.append(fy - (y + lx * math.tan(tilt[1]) - lz * math.tan(tilt[0])))
        if res is not None:
            height = ROCK_TOP * st[1] * sc
            y += min(min(res), 0.0) - 1  # down to the lowest bump: nothing under its edge falls away
            relief = max(res) - min(min(res), 0.0)
            if y + height + reach * math.sin(max(abs(tilt[0]), abs(tilt[1]))) <= ps - 2 and relief <= ROCK_BURY * height:
                return dict(r, y=y, scale=sc, tilt=tilt)
        sc *= 0.85
    return None


def rocks_reworked(instances):
    surface_at, floor_at = BED
    rocks = [p for p in instances if p["kind"] in ROCK_KINDS]
    rest = [p for p in instances if p["kind"] not in ROCK_KINDS]
    rocks.sort(key=lambda p: -p["scale"])
    used = [False] * len(rocks)
    merged = []
    for i, r in enumerate(rocks):
        if used[i]:
            continue
        used[i] = True
        group = [r]
        # the nearest few rocks touching this one (the biggest left), not the ones touching those: one broad rock, not
        # a reef, and a field of rocks stays a field of (fewer, broader) rocks
        near = sorted((math.hypot(o["x"] - r["x"], o["z"] - r["z"]), j) for j, o in enumerate(rocks) if not used[j])
        for d, j in near[:ROCK_GROUP_MAX - 1]:
            o = rocks[j]
            if d < rock_reach(r["x"], r["z"], r["scale"]) + rock_reach(o["x"], o["z"], o["scale"]) + ROCK_MERGE:
                used[j] = True
                group.append(o)
        if len(group) == 1:
            hrnd = random.Random(int(r["x"]) * 7919 + int(r["z"]))
            if r["scale"] < ROCK_SMALL and hrnd.random() > ROCK_SMALL_KEEP:
                continue  # a lone pebble: most go
            merged.append(dict(r, merged=False))
            continue
        # one broad, flat rock over the group: at its middle (weighted by size), covering about as much ground
        wsum = sum(g["scale"] ** 2 for g in group)
        cx = sum(g["x"] * g["scale"] ** 2 for g in group) / wsum
        cz = sum(g["z"] * g["scale"] ** 2 for g in group) / wsum
        spread = max(math.hypot(g["x"] - cx, g["z"] - cz) + rock_reach(g["x"], g["z"], g["scale"]) for g in group)
        st = rock_stretch(int(cx), int(cz))
        # about as much ground as the group covered, and no less than its rocks' area together
        sc = max(spread * 0.8 / (ROCK_RADIUS * max(st[0], st[2])), math.sqrt(wsum))
        sc = min(ROCK_SCALE_MAX, sc)
        biggest = group[0]
        merged.append(dict(biggest, kind="boulder", x=cx, z=cz, scale=max(sc, biggest["scale"]), merged=True,
                           group=group))
    out_rocks = []
    for r in merged:
        f = rock_fit(r, floor_at, surface_at)
        if r.get("merged") and (f is None or f["scale"] < r["scale"] * 0.7):
            # the bed there won't take one broad rock: the cluster's own rocks, each settled where it stood
            for g in r["group"]:
                gf = rock_fit(dict(g, merged=False), floor_at, surface_at)
                if gf is not None:
                    out_rocks.append(gf)
            continue
        if f is not None:
            f.pop("group", None)
            out_rocks.append(f)
    # plants inside a rock go (only those under a rock that grew or moved: the rest stood as they always have)
    keep = []
    for p in rest:
        inside = False
        if p["kind"] not in FLOATING:
            for r in out_rocks:
                if r.get("merged") and math.hypot(p["x"] - r["x"], p["z"] - r["z"]) < rock_reach(r["x"], r["z"], r["scale"]) * 0.75:
                    inside = True
                    break
        if not inside:
            keep.append(p)
    print(f"rocks: {len(rocks)} placed, {len(out_rocks)} after the rework "
          f"({sum(1 for r in out_rocks if r.get('merged'))} broad ones from clusters); "
          f"{len(rest) - len(keep)} plants inside them gone")
    for r in out_rocks:
        r.pop("merged", None)
    return keep + out_rocks


def accents(instances):
    grid = {}
    for p in instances:
        if p["kind"] in BED_KINDS:
            grid.setdefault((int(p["x"] // 100), int(p["z"] // 100)), []).append(p)

    def neighbours(p):
        gx, gz = int(p["x"] // 100), int(p["z"] // 100)
        return sum(1 for ix in (gx - 1, gx, gx + 1) for iz in (gz - 1, gz, gz + 1) for q in grid.get((ix, iz), ())
                   if q is not p and (q["x"] - p["x"]) ** 2 + (q["z"] - p["z"]) ** 2 < 100 * 100)

    ribbon = [p for p in instances if p["kind"] == "ribbon_weed"]
    counts = {id(p): neighbours(p) for p in ribbon}
    median = sorted(counts.values())[len(counts) // 2] if counts else 0
    out = []
    for p in instances:
        k = p["kind"]
        h = spot_hash(p["x"], p["z"], 1)
        if k in ACCENT_KEEP:
            if h < ACCENT_KEEP[k]:
                out.append(p)
            continue
        if k == "vine_curtain":
            # a spatterdock in its place: its pads alone on the surface (the hanging roots under them taken out:
            # they read as a vine curtain, not as roots)
            out.append(dict(p, kind="spatterdock", scale=1.0, tilt=(0.0, 0.0)))
            continue
        if k == "ribbon_weed":
            edge = counts[id(p)] < median
            if h < (RIBBON_KEEP_EDGE if edge else RIBBON_KEEP_INSIDE):
                out.append(p)
            elif not edge:
                h2 = spot_hash(p["x"], p["z"], 2)
                if h2 < 0.5:
                    out.append(dict(p, kind="grass_tuft", scale=min(max(p["scale"], 1.0), 1.5)))
                elif h2 < 0.75:
                    out.append(dict(p, kind="broadleaf", scale=min(max(p["scale"] * 0.8, 0.85), 1.15)))
            continue
        out.append(p)
    return out


def preview(scene, instances, outdir):
    from PIL import Image, ImageDraw
    ss = load_tool("style_sheet")
    zm = load_tool("zone_map")
    os.makedirs(outdir, exist_ok=True)
    folder, (x0, x1, z0, z1), _ = zm.SCENES[scene]
    colours = {"pond_reed": (240, 240, 120), "reed_clump": (220, 220, 80), "cattails": (200, 160, 60), "lily_pad": (60, 220, 60),
               "float_leaves": (120, 255, 120), "grass_tuft": (90, 140, 60), "ribbon_weed": (40, 120, 40),
               "broadleaf": (150, 200, 60), "bush_weed": (30, 90, 30), "tall_weed": (10, 60, 20),
               "rock": (200, 200, 200), "pebble_patch": (230, 210, 160), "sunken_log": (120, 70, 30),
               "branch": (150, 100, 60), "stump": (100, 60, 30),
               "old_posts": (180, 140, 100), "leaf_litter": (170, 90, 40), "boulder": (240, 240, 240)}
    s = 0.12
    img = Image.new("RGB", (int((x1 - x0) * s), int((z1 - z0) * s)), (30, 50, 70))
    d = ImageDraw.Draw(img)
    for it in instances:
        px, pz = (it["x"] - x0) * s, (it["z"] - z0) * s
        d.point((px, pz), fill=colours[it["kind"]])
    img.save(os.path.join(outdir, "scatter_top.png"))

    # oblique views of a few areas, rendered with the props' real meshes
    pad = ss.load_vanilla("gFishingLilyPadModel", "gFishingLilyPadTex.rgba16.png", 32, 32)
    rock = ss.load_vanilla("gFishingRockModel", "gFishingRockTex.rgba16.png", 32, 32)
    meshes = {k: ss.load_obj(k) for k in RULES if k not in ("lily_pad", "rock", "boulder", "pond_reed")}
    meshes["pond_reed"] = ss.load_vanilla("gFishingReedModel", "gFishingLilyPadTex.rgba16.png", 32, 32)
    meshes["lily_pad"] = pad
    meshes["rock"] = rock
    meshes["boulder"] = rock
    views = {"north_beach": (-650, 3500), "pond_cove": (1650, 4350), "west_flat": (-3900, 5600),
             "island": (-900, 7150), "dropoff": (-1500, 5200)}
    for name, (cx, cz) in views.items():
        near = [it for it in instances if abs(it["x"] - cx) < 420 and abs(it["z"] - cz) < 420]
        models = []
        for it in near:
            m = meshes[it["kind"]]
            models.append(m.moved((it["x"], it["y"], it["z"]), it["scale"], it["yaw"]))
        if not models:
            continue
        lo, hi = ss.bounds(models)
        cy = (lo[1] + hi[1]) / 2
        im = ss.render(models, 640, 400, (cx + 380, cy + 330, cz + 520), (cx, cy - 40, cz), 50)
        im.save(os.path.join(outdir, f"scatter_{name}.png"))


CHUNK = 384


def write_c(scene, instances, gone=()):
    """The scene's props for the game: src/fishmod_data/fishmod_sc_<scene folder>.c (generated at build time from
    the extracted scene, not committed). gone: the plants thin_beds.py's list leaves out. They draw no random
    number below, so taking a plant of a patch kind off or onto the list changes which clumps after it are kept: the
    layout as it is was looked at and kept with this list (fishmod/docs/test5-remaining.md: beds much thinner are too
    bare). After making the list again, look at the beds, and check them with section_budget.py --seed 11."""
    gh = load_tool("gen_habitat")
    kinds = pk.GAME
    folder = SCENES[scene]
    base = os.path.basename(folder)
    d = os.path.join(gw.SCENES, folder)
    boxes = gw.parse_waterboxes(gw.one(d, "*_WaterBoxes.inc.c"))
    rnd = random.Random(7)
    props = []
    for it in instances:
        kind = {"boulder": "rock"}.get(it["kind"], it["kind"])
        if (it["kind"], int(it["x"]), int(it["z"])) in gone:
            continue
        x, z = it["x"], it["z"]
        if kind in ROCK_KINDS:
            # (a rock is made for its whole-unit place, and sorted again by it below: in whole units from here, so it
            # can't change chunk between the two sorts)
            x, z = int(x), int(z)
        # patch kinds are several clumps per mesh: keep one in that many
        if kind in gh.PATCH and rnd.random() >= 1.0 / gh.PATCH[kind]:
            continue
        props.append((x, it["y"], z, kind, it["yaw"], it["scale"], it["tint"], it.get("tilt", (0.0, 0.0))))
        if kind == "lily_pad" and rnd.random() < 0.15:
            # a flower on some of the pads, near the pad's middle (vanilla's pad sits off its origin)
            r, cx, cz = FLOAT_SPACE["lily_pad"]
            c, sn = math.cos(it["yaw"]), math.sin(it["yaw"])
            ox = (cx * c + cz * sn) * it["scale"] + rnd.uniform(-4, 4)
            oz = (-cx * sn + cz * c) * it["scale"] + rnd.uniform(-4, 4)
            for part in ("lily_flower", "lily_centre"):
                props.append((it["x"] + ox, it["y"] + 0.5, it["z"] + oz, part, it["yaw"], 1.0, 1.0, (0.0, 0.0)))
    x0 = int(min(p[0] for p in props)) - 1
    z0 = int(min(p[2] for p in props)) - 1
    w = int((max(p[0] for p in props) - x0) // CHUNK) + 1
    h = int((max(p[2] for p in props) - z0) // CHUNK) + 1

    def chunk_of(p):
        return int((p[2] - z0) // CHUNK) * w + int((p[0] - x0) // CHUNK)

    props.sort(key=lambda p: (chunk_of(p), kinds.index(p[3])))
    starts = []
    i = 0
    for c in range(w * h):
        starts.append(i)
        while i < len(props) and chunk_of(props[i]) == c:
            i += 1
    starts.append(len(props))

    def level_at(p):
        """the level of the water box the prop stands in, by its whole-unit place (as the game finds it)"""
        px, pz = int(p[0]), int(p[2])
        return next((b["y"] for b in boxes if b["xMin"] <= px <= b["xMin"] + b["xLen"] and
                     b["zMin"] <= pz <= b["zMin"] + b["zLen"]), -32768)

    # (a chunk's surface: the highest over its props, where two water boxes meet in it)
    surfaces = [max([level_at(p) for p in props[starts[c]:starts[c + 1]]] or [-32768]) for c in range(w * h)]
    n = len(props)
    # the rocks: each its own mesh, made for where it lies (rock_mesh.py), its list's index in its prop's yaw; in the
    # lake's shallows the bed's caustics on it too (rock_lit: tools/meshpack.py's fade, the same steps by depth)
    import rock_mesh
    finder = gw.FloorFinder(gw.parse_floors(gw.one(d, "*_PolyList.inc.c"), gw.parse_vtx(gw.one(d, "*_VtxList.inc.c"))))
    rock_vtx, rock_dls = [], []  # (words), (prefix, nverts, faces, vertex word offset)
    out_props = []
    caustic_from, caustic_to = scene_caustic_fade()
    for x, y, z, kind, yaw, scale, tint, tilt in props:
        if kind in ROCK_KINDS:
            xi, yi, zi = int(x), int(y), int(z)
            sq = max(1, min(255, int(scale * 64)))
            vs, uvs, cs, faces = rock_mesh.make(xi, yi, zi, sq / 64.0, finder)
            surf = level_at((x, y, z))
            top = yi + max(v[1] for v in vs)
            if top > surf:
                sys.exit(f"gen_scatter: the rock at ({xi}, {yi}, {zi}) reaches {top - surf:.0f} above the water")
            depth = surf - yi
            step = 4
            if scene == "SCENE_LAKE_HYLIA" and depth >= 0:
                f = min(max((depth - caustic_from) / float(caustic_to - caustic_from), 0.0), 1.0)
                step = int(round(f * 4))
            prefix = []
            if step < 4:
                kind = "rock_lit"
                # its step of the fade: a call to the game's list for that step (a token here: the game puts in the
                # list's address when it loads the rocks, fishmod_scatter.c sRockStep)
                prefix = [(rock_mesh.G_RDPPIPESYNC << 24, 0), (rock_mesh.G_DL << 24, rock_mesh.STEP_TOKEN | step)]
            else:
                kind = "rock"
            if len(rock_dls) > 255:
                sys.exit("gen_scatter: more than 256 rocks (a rock's index is its yaw byte)")
            yaw = len(rock_dls) / 256.0 * 2 * math.pi + 1e-6
            loads = rock_mesh.pack(len(vs), faces)
            rock_dls.append((prefix, loads, len(faces), len(rock_vtx),
                             [[tuple(vs[i][:3]) + (0, 0) + tuple(int(round(ch * 255)) for ch in cs[i]) for i in verts]
                              for verts, _ in loads]))
            for verts, _ in loads:
                for i in verts:
                    rock_vtx += rock_mesh.vtx_words(vs[i], uvs[i], cs[i])
            out_props.append((xi, yi, zi, kind, yaw, sq / 64.0, 1.0, (0.0, 0.0)))
        else:
            out_props.append((x, y, z, kind, yaw, scale, tint, tilt))
    # (sorted again: a rock may now be the other kind; each stays in its chunk, so the chunks' starts hold)
    props = sorted(out_props, key=lambda p: (chunk_of(p), kinds.index(p[3])))
    hdr = 0x2C
    o_start = hdr
    o_surf = o_start + 2 * (w * h + 1)
    o_boxes = o_surf + 2 * (w * h)  # (the water boxes: straight after the chunks' surfaces)
    o_props = o_boxes + 10 * len(boxes)
    o_rtab = (o_props + 12 * n + 3) & ~3
    o_rdata = (o_rtab + 4 * max(1, len(rock_dls)) + 7) & ~7
    # the data: the vertices, then the lists (their vertex loads by offset in the file: the game adds where it loaded)
    words = list(rock_vtx)
    table = []
    for prefix, loads, _, vw, vdata in rock_dls:
        table.append(o_rdata + 4 * len(words))
        words += rock_mesh.dl_words(loads, o_rdata + 4 * vw, prefix, vdata)
    if len(words) % 2:
        words.append(0)
    lines = ["// Generated by fishmod/tools/gen_scatter.py from the scene. Do not edit.",
             '#include "fishmod_scatter.h"', '#include "stddef.h"', "",
             "typedef struct {", "    FishmodScatterHeader header;", f"    u16 chunkStart[{w * h + 1}];",
             f"    s16 chunkSurface[{w * h}];", f"    FishmodScatterBox boxes[{len(boxes)}];", f"    FishmodProp props[{n}];",
             f"    u32 rockList[{max(1, len(rock_dls))}];"] + (
             [f"    u32 rockPad[{(o_rdata - o_rtab - 4 * max(1, len(rock_dls))) // 4}];"]
             if o_rdata > o_rtab + 4 * max(1, len(rock_dls)) else []) + [
             f"    u32 rockData[{max(2, len(words))}]; // (8-aligned in the file: the vertices' and lists' DMA)",
             f"}} FishmodScatter_{base};", "",
             "// (the offsets the header gives, as the compiler lays the struct out)",
             f"typedef char FishmodScatter_{base}_check[((offsetof(FishmodScatter_{base}, rockList) == {o_rtab}) && "
             f"(offsetof(FishmodScatter_{base}, rockData) == {o_rdata})) ? 1 : -1];", "",
             f"FishmodScatter_{base} gFishmodScatter_{base} = {{",
             f"    {{ FISHMOD_SCATTER_MAGIC, {x0}, {z0}, {CHUNK}, {w}, {h}, {n}, {o_start}, {o_surf}, {o_props}, "
             f"{o_rtab}, {len(rock_dls)}, {len(boxes)}, {o_rdata}, {len(words)} }},",
             "    { " + ", ".join(str(v) for v in starts) + " },",
             "    { " + ", ".join(str(v) for v in surfaces) + " },",
             "    { " + ", ".join(f"{{ {b['xMin']}, {b['zMin']}, {b['xMin'] + b['xLen']}, {b['zMin'] + b['zLen']}, {b['y']} }}"
                                  for b in boxes) + " },", "    {"]
    for x, y, z, kind, yaw, scale, tint, tilt in props:
        tx, tz = (int(round(t / (2 * math.pi) * 256)) for t in tilt)
        lines.append(f"        {{ {int(x)}, {int(y)}, {int(z)}, {kinds.index(kind)}, {int(yaw / (2 * math.pi) * 256) & 255}, "
                     f"{max(1, min(255, int(scale * 64)))}, {max(1, min(255, int(tint * 128)))}, {tx}, {tz} }},")
    lines += ["    },", "    { " + (", ".join(str(t) for t in table) or "0") + " },"]
    if o_rdata > o_rtab + 4 * max(1, len(rock_dls)):
        lines.append("    { 0 },")
    lines.append("    {")
    for i in range(0, len(words), 8):
        lines.append("        " + " ".join("0x%08X," % wd for wd in words[i:i + 8]))
    if not words:
        lines.append("        0,")
    lines += ["    },", "};", ""]
    os.makedirs(os.path.join(ROOT, "src", "fishmod_data"), exist_ok=True)
    with open(os.path.join(ROOT, "src", "fishmod_data", f"fishmod_sc_{base}.c"), "w") as f:
        f.write("\n".join(lines))
    lit = sum(1 for p in props if p[3] == "rock_lit")
    print(f"{scene}: {n} props in {w}x{h} chunks of {CHUNK}, {(o_rdata + 4 * len(words)) / 1024:.1f} KB; "
          f"{len(rock_dls)} rocks ({lit} with the caustics), {len(rock_vtx) // 4} vertices, "
          f"{sum(r[2] for r in rock_dls)} triangles")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scene", default="SCENE_LAKE_HYLIA")
    ap.add_argument("--preview", default=None)
    ap.add_argument("--c", action="store_true", help="write the game's data (src/fishmod_data/)")
    ap.add_argument("--unthinned", action="store_true", help="without the density cap and thin_beds.py's list (A/B)")
    args = ap.parse_args()
    inst = accents(rocks_reworked(place(args.scene)))
    # the profile's thinning (fishmod/data/profiles.json; --unthinned: none, for A/B)
    gone = set()
    if not args.unthinned and build_profile.load()["thinning"]:
        inst = density_capped(inst)
        gone = thin_list(inst)
    every = inst
    inst = [p for p in every if (p["kind"], int(p["x"]), int(p["z"])) not in gone]
    counts = {}
    for it in inst:
        counts[it["kind"]] = counts.get(it["kind"], 0) + 1
    print(f"{len(inst)} props:", ", ".join(f"{k} {v}" for k, v in sorted(counts.items(), key=lambda kv: -kv[1])))
    if args.preview:
        preview(args.scene, inst, args.preview)
    check_caps(inst)
    check_under(inst)
    if args.c:
        write_c(args.scene, every, gone)


def check_under(inst):
    """Nothing meant to be under water pokes out: every placed prop of a kind with a height (the emergent and floating
    kinds have none), its top (its model's, at its scale, leaning with its tilt) at least 4 under the surface above
    it. The build stops otherwise: a placement to fix."""
    surface_at = BED[0] if BED else None
    if surface_at is None:
        return
    bad = []
    for it in inst:
        k = it["kind"]
        if k not in HEIGHT or k in ROCK_KINDS or k in TILTED:
            continue
        ps = surface_at(it["x"], it["z"])
        if ps is None:
            bad.append((k, it["x"], it["z"], "no water"))
            continue
        tl = max(abs(it["tilt"][0]), abs(it["tilt"][1])) if it.get("tilt") else 0.0
        sc = int(it["scale"] * 64) / 64.0  # (as the game keeps it)
        top = it["y"] + sc * (HEIGHT[k] * math.cos(tl) + FOOTPRINT.get(k, 20) * math.sin(tl))
        if top > ps - 4:
            bad.append((k, round(it["x"]), round(it["z"]), round(top - ps, 1)))
    print(f"  props poking out of the water: {len(bad)}")
    if bad:
        for b in bad[:20]:
            print("   ", b)
        raise SystemExit("gen_scatter.py: props meant to be under water poke out of it (above)")


MAT_MAX = 256  # fishmod_scatter.c: material changes a frame at most
BAND_WIDTH = 100


def check_caps(inst):
    """The props the game draws are never thinned at run time: each frame's buffers must hold everything in reach, from
    anywhere. So the most props within their draw distance of any spot (in every direction: the view cone not counted),
    the most see-through ones, and the most material changes they could need (a kind's material once per 100-unit
    band, at most two tiers a band) must fit the profile's caps (fishmod_scatter.c: PROP_BUDGET, XLU_MAX, MAT_MAX), or
    the build stops: too many props is a placement to fix, not something to hide while playing."""
    prof = build_profile.load()
    reach = prof["draw"]
    if not inst:
        return
    xs = np.array([it["x"] for it in inst], float)
    zs = np.array([it["z"] for it in inst], float)
    def reach_of(kind):
        dist = pk.BY_NAME[kind].get("dist", "far")
        return reach.get(dist, reach["far"]) if isinstance(dist, str) else float(dist or reach["far"])
    d = np.array([reach_of(it["kind"]) for it in inst], float)
    xlu = np.array(["xlu" in pk.BY_NAME[it["kind"]].get("flags", []) for it in inst])
    names = sorted({it["kind"] for it in inst})
    kinds = np.array([names.index(it["kind"]) for it in inst])
    worst = {"props": (0, None), "see-through": (0, None), "materials": (0, None)}
    for x in np.arange(xs.min(), xs.max() + 1, 100.0):
        for z in np.arange(zs.min(), zs.max() + 1, 100.0):
            r2 = (xs - x) ** 2 + (zs - z) ** 2
            inside = r2 < d ** 2
            n = int(inside.sum())
            if n > worst["props"][0]:
                worst["props"] = (n, (int(x), int(z)))
            nx = int((inside & xlu).sum())
            if nx > worst["see-through"][0]:
                worst["see-through"] = (nx, (int(x), int(z)))
            bands = (np.sqrt(r2[inside]) // BAND_WIDTH).astype(int)
            mats = 2 * len(set(zip(bands.tolist(), kinds[inside].tolist())))
            if mats > worst["materials"][0]:
                worst["materials"] = (mats, (int(x), int(z)))
    caps = {"props": prof["prop_budget"], "see-through": prof["xlu_max"], "materials": MAT_MAX}
    for k, (n, at) in worst.items():
        print(f"  the most {k} in reach of one spot: {n} (at {at}), the cap {caps[k]}")
        if n > caps[k]:
            raise SystemExit(f"gen_scatter.py: {n} {k} within reach at {at}, over the cap of {caps[k]}: too many props "
                             "there to draw them all (thin the placement, or raise the cap with the memory for it)")


if __name__ == "__main__":
    main()
