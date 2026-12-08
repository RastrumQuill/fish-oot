// The showcase's cameras (fishmod/tools/showcase.sh), one per line: eye x, y, z, at x, y, z, title. Read by the
// mod's showcase script (showcase.inc.c) and the vanilla bench's view mode (vanilla/vbench.c, VBENCH_VIEW) alike.
// The water's surface is at y -1313. Cameras above the water only: from a free camera under it the unmodified game
// draws no underwater tint (that follows Link), so an under-the-water pair wouldn't be a fair before.
SHOWCASE_STOP(-700, -1200, 2900, -400, -1330, 3600, "North beach")
SHOWCASE_STOP(-3600, -1150, 5150, -3900, -1360, 5550, "West weed flat")
SHOWCASE_STOP(-150, -1100, 6500, -800, -1313, 7100, "Island shallows")
SHOWCASE_STOP(2000, -1150, 6300, 2350, -1340, 6750, "East weed flats")
SHOWCASE_STOP(-1700, -1150, 8250, -1850, -1300, 8750, "South reed bank")
SHOWCASE_STOP(2450, -1220, 5250, 2650, -1313, 5650, "East shore lilies")
SHOWCASE_STOP(-1800, -1000, 4600, -1100, -1313, 6400, "Toward the island from the lab")
