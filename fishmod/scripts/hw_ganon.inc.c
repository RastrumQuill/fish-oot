// The scene walk's hang on the console, on its own (29 November: "RCP is HUNG UP" as the walk left Ganondorf's room
// at the end of his introduction, frame 25,700 of the whole walk; ares runs through it). hw_scenes over three scenes:
// Lake Hylia, Ganondorf's room, and one after it. Built several ways (as shipped, without the strips, without the
// texture pack, with the game's own microcode) to see which of them the console hangs on: releases/notes-fixab.md.
#define FISHMOD_SWEEP_ONLY ENTR_LAKE_HYLIA_0, ENTR_GANONDORF_BOSS_0, ENTR_MIDOS_HOUSE_0
#include "hw_scenes.inc.c"
