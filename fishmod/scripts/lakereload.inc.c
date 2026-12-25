// Lake Hylia loaded, loaded again, left and come back to, for memory kept from one scene to the next (the relit
// terrain's buffers: fishmod.c, Fishmod_RelitForget). fishmod/tools/exact_check.py's logs run here too.
// Build: fishmod/build.sh --script lakereload --hw --texpack --colpack --meshpack --gcc-all
#define FISHMOD_AUDLOG 1
#define FISHMOD_AUDWORLD 1
#define FISHMOD_AUDWORLD_FRAMES 200
#define FISHMOD_AUDWORLD_ENTRANCES ENTR_LAKE_HYLIA_0, ENTR_LAKE_HYLIA_0, ENTR_HYRULE_FIELD_0, ENTR_LAKE_HYLIA_0
#define FISHMOD_SCRIPT_ENTRANCE ENTR_HYRULE_FIELD_0
#define FISHMOD_SCRIPT_ADULT 0
static Vec3f sScriptStartPos = { 0.0f, 0.0f, 0.0f };
static s16 sScriptStartYaw = 0;
static FishmodAutoplayStep sScriptSteps[] = {
    { 30, 0, 0, 0 },
    { 30, 0, 0, 80 },
    { 30, 0, 0, -80 },
};
