/*
 * File: z_en_weather_tag.c
 * Overlay: ovl_En_Weather_Tag
 * Description: Proximity Activated Weather Effects
 */

#include "z_en_weather_tag.h"
#include "fishmod.h"

#include "printf.h"
#include "regs.h"
#include "stack_pad.h"
#include "terminal.h"
#include "translation.h"
#include "versions.h"
#include "z_lib.h"
#include "debug_display.h"
#include "play_state.h"
#include "player.h"
#include "save.h"

#define FLAGS ACTOR_FLAG_UPDATE_CULLING_DISABLED

void EnWeatherTag_Init(Actor* thisx, PlayState* play);
void EnWeatherTag_Destroy(Actor* thisx, PlayState* play);
void EnWeatherTag_Update(Actor* thisx, PlayState* play);
void EnWeatherTag_WholeScene(EnWeatherTag* this, PlayState* play);
static void EnWeatherTag_SetWholeScene(EnWeatherTag* this, PlayState* play, s32 type);
static u8 sWholeSoundOn; // fishmod

void EnWeatherTag_DisabledCloudyHyruleMarket(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_EnabledCloudyHyruleMarket(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_DisabledCloudyLonLonRanch(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_EnabledCloudyLonLonRanch(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_DisabledCloudySnow(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_EnabledCloudySnow(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_DisabledRainLakeHylia(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_EnabledRainLakeHylia(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_DisabledCloudyDeathMountain(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_EnabledCloudyDeathMountain(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_DisabledCloudyRainThunderKakariko(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_EnabledCloudyRainThunderKakariko(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_SetSandstormIntensity(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_DisabledRainThunder(EnWeatherTag* this, PlayState* play);
void EnWeatherTag_EnabledRainThunder(EnWeatherTag* this, PlayState* play);

#define WEATHER_TAG_RANGE100(x) ((x >> 8) * 100.0f)

ActorProfile En_Weather_Tag_Profile = {
    /**/ ACTOR_EN_WEATHER_TAG,
    /**/ ACTORCAT_PROP,
    /**/ FLAGS,
    /**/ OBJECT_GAMEPLAY_KEEP,
    /**/ sizeof(EnWeatherTag),
    /**/ EnWeatherTag_Init,
    /**/ EnWeatherTag_Destroy,
    /**/ EnWeatherTag_Update,
    /**/ NULL,
};

void EnWeatherTag_SetupAction(EnWeatherTag* this, EnWeatherTagActionFunc actionFunc) {
    this->actionFunc = actionFunc;
}

void EnWeatherTag_Destroy(Actor* thisx, PlayState* play) {
}

void EnWeatherTag_Init(Actor* thisx, PlayState* play) {
    EnWeatherTag* this = (EnWeatherTag*)thisx;

    this->actor.flags &= ~ACTOR_FLAG_ATTENTION_ENABLED;

    switch (PARAMS_GET_U(this->actor.params, 0, 4)) {
        case EN_WEATHER_TAG_TYPE_CLOUDY_MARKET:
            PRINTF("\n\n");
            PRINTF(VT_FGCOL(YELLOW) T("☆☆☆☆☆ （;o;) くらいよー ☆☆☆☆☆ \n", "☆☆☆☆☆ (;o;) About that much ☆☆☆☆☆ \n")
                       VT_RST);
            EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudyHyruleMarket);
            break;
        case EN_WEATHER_TAG_TYPE_CLOUDY_LON_LON_RANCH:
            PRINTF("\n\n");
            PRINTF(VT_FGCOL(YELLOW) T("☆☆☆☆☆ くもり (._.) あーあ 憂鬱 ☆☆☆☆☆ \n",
                                      "☆☆☆☆☆ Cloudy (._.) Ah Melancholy ☆☆☆☆☆ \n") VT_RST);
            if (Flags_GetEventChkInf(EVENTCHKINF_EPONA_OBTAINED)) {
                Actor_Kill(&this->actor);
            }
            EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudyLonLonRanch);
            break;
        case EN_WEATHER_TAG_TYPE_SNOW_ZORAS_DOMAIN:
            PRINTF("\n\n");
            PRINTF(VT_FGCOL(YELLOW) T("☆☆☆☆☆ ゆきがふるー あなたはこないー (._.) ☆☆☆☆☆ \n",
                                      "☆☆☆☆☆ The snow is falling... You're not coming... (._.) ☆☆☆☆☆ \n") VT_RST);

            if (GET_EVENTCHKINF(EVENTCHKINF_4A)) {
                Actor_Kill(&this->actor);
            }
            EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudySnow);
            break;
        case EN_WEATHER_TAG_TYPE_RAIN_LAKE_HYLIA:
            PRINTF("\n\n");
            PRINTF(VT_FGCOL(YELLOW) T("☆☆☆☆☆ わわわわー なーがーさーきーはー (^o^) ☆☆☆☆☆ \n",
                                      "☆☆☆☆☆ Waaaa- Na-ga-sa-ki wa- (^o^) ☆☆☆☆☆ \n") VT_RST);

            if (GET_EVENTCHKINF(EVENTCHKINF_4A)) {
                Actor_Kill(&this->actor);
            }
            EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledRainLakeHylia);
            break;
        case EN_WEATHER_TAG_TYPE_CLOUDY_DEATH_MOUNTAIN:
            PRINTF("\n\n");
            PRINTF(VT_FGCOL(YELLOW)
                       T("☆☆☆☆☆ くもり (._.) あーあ 憂鬱 ☆☆☆☆☆ \n", "☆☆☆☆☆ Cloudy (._.) Ah Melancholy ☆☆☆☆☆") VT_RST);
            if (GET_EVENTCHKINF(EVENTCHKINF_49)) {
                Actor_Kill(&this->actor);
            }
            EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudyDeathMountain);
            break;
        case EN_WEATHER_TAG_TYPE_THUNDERSTORM_KAKARIKO:
            PRINTF("\n\n");
            PRINTF(VT_FGCOL(YELLOW) T("☆☆☆☆☆ くもり雨雷 (;O;) うおお 憂鬱 ☆☆☆☆☆ \n",
                                      "☆☆☆☆☆ Cloudy with rain and thunder (;O;) Wow, I'm depressed ☆☆☆☆☆ \n") VT_RST);

            if (!GET_EVENTCHKINF(EVENTCHKINF_48) || !GET_EVENTCHKINF(EVENTCHKINF_49) ||
                !GET_EVENTCHKINF(EVENTCHKINF_4A) || CHECK_QUEST_ITEM(QUEST_MEDALLION_SHADOW)) {
                Actor_Kill(&this->actor);
            }
            EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudyRainThunderKakariko);
            break;
        case EN_WEATHER_TAG_TYPE_SANDSTORM_INTENSITY:
            PRINTF("\n\n");
            PRINTF(VT_FGCOL(YELLOW) T("☆☆☆☆☆ 砂漠が濃くなります ☆☆☆☆☆ \n", "☆☆☆☆☆ The desert becomes thicker ☆☆☆☆☆ \n")
                       VT_RST);
            EnWeatherTag_SetupAction(this, EnWeatherTag_SetSandstormIntensity);
            break;
        case EN_WEATHER_TAG_TYPE_THUNDERSTORM_GRAVEYARD:
            PRINTF("\n\n");
            PRINTF(VT_FGCOL(YELLOW) T("☆☆☆☆☆ わわわわー なーがーさーきーはー (^o^) ☆☆☆☆☆ \n",
                                      "☆☆☆☆☆ Waaaa- Na-ga-sa-ki wa- (^o^) ☆☆☆☆☆ \n") VT_RST);

            EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledRainThunder);
            break;
    }
    // fishmod: a weather the game gives the whole scene here (not one it has just removed: Actor_Kill takes effect at
    // the frame's end, so the setup above still ran)
    if ((this->actor.update != NULL) && (PARAMS_GET_U(this->actor.params, 0, 4) <= EN_WEATHER_TAG_TYPE_THUNDERSTORM_KAKARIKO) &&
        Fishmod_WeatherWholeScene(play->sceneId, PARAMS_GET_U(this->actor.params, 0, 4))) {
        EnWeatherTag_SetWholeScene(this, play, PARAMS_GET_U(this->actor.params, 0, 4));
    }
}

u8 WeatherTag_CheckEnableWeatherEffect(EnWeatherTag* this, PlayState* play, u8 skyboxConfig, u8 changeSkyboxNextConfig,
                                       u8 lightConfig, u8 changeLightNextConfig, u16 changeDuration, u8 weatherMode) {
    STACK_PAD(s32);
    u8 ret = false;
    Player* player = GET_PLAYER(play);

    if (Actor_WorldDistXZToActor(&player->actor, &this->actor) < WEATHER_TAG_RANGE100(this->actor.params)) {
        if ((play->envCtx.lightMode != LIGHT_MODE_TIME) || !gSkyboxIsChanging ||
            (play->skyboxId != SKYBOX_NORMAL_SKY && play->envCtx.lightConfig == play->envCtx.changeLightNextConfig)) {
            gInterruptSongOfStorms = true;
            if (play->envCtx.stormRequest == STORM_REQUEST_NONE &&
                ((play->envCtx.lightMode != LIGHT_MODE_TIME) ||
                 (play->envCtx.lightConfig != 1 && !play->envCtx.changeLightEnabled))) {
#if OOT_VERSION >= PAL_1_0
                gInterruptSongOfStorms = false;
#endif
                if (gWeatherMode != weatherMode) {
                    // fishmod: the day's cloudy sky is already up: blend on from it, not from a clear sky (the
                    // sky jumped to clear and clouded over again on walking in)
                    if (Fishmod_WeatherRolled() != FISHMOD_WEATHER_CLEAR) {
                        skyboxConfig = play->envCtx.skyboxConfig;
                        lightConfig = play->envCtx.lightConfig;
                    }
#if OOT_VERSION < PAL_1_0
                    gInterruptSongOfStorms = false;
#endif
                    gWeatherMode = weatherMode;
                    if (play->envCtx.stormRequest == STORM_REQUEST_NONE) {
                        play->envCtx.changeSkyboxState = CHANGE_SKYBOX_REQUESTED;
                        play->envCtx.skyboxConfig = skyboxConfig;
                        play->envCtx.changeSkyboxNextConfig = changeSkyboxNextConfig;
                        play->envCtx.changeSkyboxTimer = changeDuration;
                        play->envCtx.changeLightEnabled = true;
                        play->envCtx.lightConfig = lightConfig;
                        play->envCtx.changeLightNextConfig = changeLightNextConfig;
                        gLightConfigAfterUnderwater = changeLightNextConfig;
                        play->envCtx.changeDuration = changeDuration;
                        play->envCtx.changeLightTimer = play->envCtx.changeDuration;
                    }
                }
                ret = true;
            }
        } else {
            if (gTimeSpeed != 0) {
                gSaveContext.save.dayTime += 20;
            }
        }
    }

    return ret;
}

u8 WeatherTag_CheckRestoreWeather(EnWeatherTag* this, PlayState* play, u8 skyboxConfig, u8 changeSkyboxNextConfig,
                                  u8 lightConfig, u8 changeLightNextConfig, u16 changeDuration) {
    STACK_PAD(s32);
    u8 ret = false;
    Player* player = GET_PLAYER(play);

    if ((WEATHER_TAG_RANGE100(this->actor.params) + 100.0f) < Actor_WorldDistXZToActor(&player->actor, &this->actor)) {
        if ((play->envCtx.lightMode != LIGHT_MODE_TIME) || !gSkyboxIsChanging ||
            (play->skyboxId != SKYBOX_NORMAL_SKY && play->envCtx.lightConfig == play->envCtx.changeLightNextConfig)) {
            gInterruptSongOfStorms = true;
            if ((play->envCtx.stormRequest == STORM_REQUEST_NONE) &&
                ((play->envCtx.lightMode != LIGHT_MODE_TIME) ||
                 (play->envCtx.lightConfig != 1 && !play->envCtx.changeLightEnabled))) {
                gInterruptSongOfStorms = false;
                gWeatherMode = WEATHER_MODE_CLEAR;
                Fishmod_WeatherHandBack(play);
                // fishmod: back to the day's weather, not to a clear sky (its cloudy sky and darker light)
                if (Fishmod_WeatherRolled() != FISHMOD_WEATHER_CLEAR) {
                    changeSkyboxNextConfig = 1;
                    changeLightNextConfig = 2;
                }
                play->envCtx.changeSkyboxState = CHANGE_SKYBOX_REQUESTED;
                play->envCtx.skyboxConfig = skyboxConfig;
                play->envCtx.changeSkyboxNextConfig = changeSkyboxNextConfig;
                play->envCtx.changeSkyboxTimer = changeDuration;
                play->envCtx.changeLightEnabled = true;
                play->envCtx.lightConfig = lightConfig;
                play->envCtx.changeLightNextConfig = changeLightNextConfig;
                gLightConfigAfterUnderwater = changeLightNextConfig;
                play->envCtx.changeDuration = changeDuration;
                play->envCtx.changeLightTimer = play->envCtx.changeDuration;

                ret = true;
            }
        } else if (gTimeSpeed != 0) {
            gSaveContext.save.dayTime += 20;
        }
    }
    return ret;
}

void EnWeatherTag_DisabledCloudyHyruleMarket(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckEnableWeatherEffect(this, play, 0, 1, 0, 3, 60, WEATHER_MODE_CLOUDY_CONFIG3)) {
        EnWeatherTag_SetupAction(this, EnWeatherTag_EnabledCloudyHyruleMarket);
    }
}

void EnWeatherTag_EnabledCloudyHyruleMarket(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckRestoreWeather(this, play, 1, 0, 3, 0, 60)) {
        EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudyHyruleMarket);
    }
}

void EnWeatherTag_DisabledCloudyLonLonRanch(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckEnableWeatherEffect(this, play, 0, 1, 0, 2, 100, WEATHER_MODE_CLOUDY_CONFIG2)) {
        EnWeatherTag_SetupAction(this, EnWeatherTag_EnabledCloudyLonLonRanch);
    }
}

void EnWeatherTag_EnabledCloudyLonLonRanch(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckRestoreWeather(this, play, 1, 0, 2, 0, 100)) {
        EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudyLonLonRanch);
    }
}

void EnWeatherTag_DisabledCloudyDeathMountain(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckEnableWeatherEffect(this, play, 0, 1, 0, 2, 60, WEATHER_MODE_CLOUDY_CONFIG2)) {
        EnWeatherTag_SetupAction(this, EnWeatherTag_EnabledCloudyDeathMountain);
    }
}

void EnWeatherTag_EnabledCloudyDeathMountain(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckRestoreWeather(this, play, 1, 0, 2, 0, 60)) {
        EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudyLonLonRanch);
    }
}

void EnWeatherTag_DisabledCloudySnow(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckEnableWeatherEffect(this, play, 0, 1, 0, 2, 60, WEATHER_MODE_SNOW)) {
        play->envCtx.precipitation[PRECIP_SNOW_MAX] = 64;
        // fishmod: the day's own rain gives way to the snow
        if (Fishmod_WeatherRolled() == FISHMOD_WEATHER_RAIN) {
            Environment_StopStormNatureAmbience(play);
            play->envCtx.precipitation[PRECIP_RAIN_MAX] = 0;
        }
        EnWeatherTag_SetupAction(this, EnWeatherTag_EnabledCloudySnow);
    }
}

void EnWeatherTag_EnabledCloudySnow(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckRestoreWeather(this, play, 1, 0, 2, 0, 60)) {
        play->envCtx.precipitation[PRECIP_SNOW_MAX] = 0;
        // fishmod: and comes back after it, its sound with it
        if (Fishmod_WeatherRolled() == FISHMOD_WEATHER_RAIN) {
            play->envCtx.precipitation[PRECIP_RAIN_MAX] = 20;
            Fishmod_WeatherRainSound();
        }
        EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudySnow);
    }
}

void EnWeatherTag_DisabledRainLakeHylia(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckEnableWeatherEffect(this, play, 0, 1, 0, 2, 100, WEATHER_MODE_RAIN)) {
        Environment_PlayStormNatureAmbience(play);
        play->envCtx.precipitation[PRECIP_RAIN_MAX] = 25;
        EnWeatherTag_SetupAction(this, EnWeatherTag_EnabledRainLakeHylia);
    }
}

/** fishmod: a weather over the whole scene: its rain's sound started once the scene's running, then nothing. */
void EnWeatherTag_WholeScene(EnWeatherTag* this, PlayState* play) {
    if (!sWholeSoundOn) {
        if (play->envCtx.precipitation[PRECIP_RAIN_MAX] > 0) {
            Environment_PlayStormNatureAmbience(play);
        }
        sWholeSoundOn = true;
    }
}

/*
 * fishmod: the weather's one owner (Fishmod_WeatherWholeScene, fishmod.c): where the game's weather covers the whole
 * scene (the drained lake's rain, the frozen Zora's Domain and Fountain, Lon Lon Ranch's clouds), it's there from the
 * moment Link arrives, the sky's textures loaded for it at once (no streaming over a drawn sky); elsewhere it's a zone,
 * blending from and back to the day's weather (WeatherTag_CheckEnableWeatherEffect, WeatherTag_CheckRestoreWeather).
 */
static void EnWeatherTag_SetWholeScene(EnWeatherTag* this, PlayState* play, s32 type) {
    static const u8 sMode[] = { WEATHER_MODE_CLOUDY_CONFIG3, WEATHER_MODE_CLOUDY_CONFIG2, WEATHER_MODE_SNOW,
                                WEATHER_MODE_RAIN,           WEATHER_MODE_CLOUDY_CONFIG2, WEATHER_MODE_HEAVY_RAIN };
    static const u8 sLight[] = { 3, 2, 2, 2, 2, 4 };
    EnvironmentContext* env = &play->envCtx;

    gWeatherMode = sMode[type];
    env->skyboxConfig = env->changeSkyboxNextConfig = 1;
    env->lightConfig = env->changeLightNextConfig = sLight[type];
    gLightConfigAfterUnderwater = sLight[type];
    if (type == EN_WEATHER_TAG_TYPE_SNOW_ZORAS_DOMAIN) {
        env->precipitation[PRECIP_SNOW_MAX] = env->precipitation[PRECIP_SNOW_CUR] = 64;
        env->precipitation[PRECIP_RAIN_MAX] = env->precipitation[PRECIP_RAIN_CUR] = 0; // (no rain of the day's in it)
    } else if (type == EN_WEATHER_TAG_TYPE_RAIN_LAKE_HYLIA) {
        env->precipitation[PRECIP_RAIN_MAX] = env->precipitation[PRECIP_RAIN_CUR] = 25;
    } else if (type == EN_WEATHER_TAG_TYPE_THUNDERSTORM_KAKARIKO) {
        env->precipitation[PRECIP_RAIN_MAX] = env->precipitation[PRECIP_RAIN_CUR] = 30;
        env->lightningState = LIGHTNING_ON;
    }
    Fishmod_WeatherSetScene(play, (env->precipitation[PRECIP_RAIN_MAX] > 0) ? FISHMOD_WEATHER_RAIN
                                                                            : FISHMOD_WEATHER_OVERCAST);
    Skybox_FishmodReload(play);
    sWholeSoundOn = false;
    EnWeatherTag_SetupAction(this, EnWeatherTag_WholeScene);
}

void EnWeatherTag_EnabledRainLakeHylia(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckRestoreWeather(this, play, 1, 0, 2, 0, 100)) {
        // fishmod: the day's own rain keeps falling (its sound with it)
        if (Fishmod_WeatherRolled() == FISHMOD_WEATHER_RAIN) {
            play->envCtx.precipitation[PRECIP_RAIN_MAX] = 20;
        } else {
            Environment_StopStormNatureAmbience(play);
            play->envCtx.precipitation[PRECIP_RAIN_MAX] = 0;
        }
        EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledRainLakeHylia);
    }
}

void EnWeatherTag_DisabledCloudyRainThunderKakariko(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckEnableWeatherEffect(this, play, 0, 1, 0, 4, 100, WEATHER_MODE_HEAVY_RAIN)) {
        Environment_PlayStormNatureAmbience(play);
        play->envCtx.lightningState = LIGHTNING_ON;
        play->envCtx.precipitation[PRECIP_RAIN_MAX] = 30;
        EnWeatherTag_SetupAction(this, EnWeatherTag_EnabledCloudyRainThunderKakariko);
    }
}

void EnWeatherTag_EnabledCloudyRainThunderKakariko(EnWeatherTag* this, PlayState* play) {
    if (WeatherTag_CheckRestoreWeather(this, play, 1, 0, 4, 0, 100)) {
        play->envCtx.lightningState = LIGHTNING_LAST;
        // fishmod: the day's own rain keeps falling (its sound with it)
        if (Fishmod_WeatherRolled() == FISHMOD_WEATHER_RAIN) {
            play->envCtx.precipitation[PRECIP_RAIN_MAX] = 20;
        } else {
            Environment_StopStormNatureAmbience(play);
            play->envCtx.precipitation[PRECIP_RAIN_MAX] = 0;
        }
        EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledCloudyRainThunderKakariko);
    }
}

void EnWeatherTag_SetSandstormIntensity(EnWeatherTag* this, PlayState* play) {
    Player* player = GET_PLAYER(play);

    if (Actor_WorldDistXZToActor(&player->actor, &this->actor) < WEATHER_TAG_RANGE100(this->actor.params)) {
        Math_SmoothStepToS(&play->envCtx.adjFogNear, -80, 1, 2, 1);
        Math_SmoothStepToS(&play->envCtx.adjZFar, -2000, 1, 50, 1);
    } else {
        Math_SmoothStepToS(&play->envCtx.adjFogNear, 0, 1, 1, 1);
        Math_SmoothStepToS(&play->envCtx.adjZFar, 0, 1, 25, 1);
    }
}

void EnWeatherTag_DisabledRainThunder(EnWeatherTag* this, PlayState* play) {
    Player* player = GET_PLAYER(play);

    if (Actor_WorldDistXZToActor(&player->actor, &this->actor) < WEATHER_TAG_RANGE100(this->actor.params)) {
        Environment_PlayStormNatureAmbience(play);
        play->envCtx.lightningState = LIGHTNING_ON;
        play->envCtx.precipitation[PRECIP_RAIN_MAX] = 25;
        EnWeatherTag_SetupAction(this, EnWeatherTag_EnabledRainThunder);
    }
}

void EnWeatherTag_EnabledRainThunder(EnWeatherTag* this, PlayState* play) {
    Player* player = GET_PLAYER(play);

    if ((WEATHER_TAG_RANGE100(this->actor.params) + 10.0f) < Actor_WorldDistXZToActor(&player->actor, &this->actor)) {
        play->envCtx.lightningState = LIGHTNING_LAST;
        // fishmod: the day's own rain keeps falling (its sound with it)
        if (Fishmod_WeatherRolled() == FISHMOD_WEATHER_RAIN) {
            play->envCtx.precipitation[PRECIP_RAIN_MAX] = 20;
        } else {
            Environment_StopStormNatureAmbience(play);
            play->envCtx.precipitation[PRECIP_RAIN_MAX] = 0;
            play->envCtx.precipitation[PRECIP_RAIN_CUR] = 10;
        }
        EnWeatherTag_SetupAction(this, EnWeatherTag_DisabledRainThunder);
    }
}

void EnWeatherTag_Update(Actor* thisx, PlayState* play) {
    EnWeatherTag* this = (EnWeatherTag*)thisx;

    this->actionFunc(this, play);

    if (DEBUG_FEATURES && BREG(0) != 0) {
        DebugDisplay_AddObject(this->actor.world.pos.x, this->actor.world.pos.y, this->actor.world.pos.z,
                               this->actor.world.rot.x, this->actor.world.rot.y, this->actor.world.rot.z, 1.0f, 1.0f,
                               1.0f, 255, 0, 255, 255, 4, play->state.gfxCtx);
    }
}
