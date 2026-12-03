/* LDRE: C code
 * Authors: RamboBones, xepop, vita, almostmatt1, ooferdww */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "ldre_c.h"
#include "doomtype.h"
#include "doomdata.h"
#include "d_ticcmd.h"
#include "doomstat.h"
#include "m_random.h"
#include "d_player.h"
#include "g_game.h"
#include "lprintf.h"
#include "p_saveg.h"
#include "p_map.h"
#include "p_mobj.h"
#include "r_draw.h"
#include "r_main.h"
#include "s_sound.h"
#include "p_tick.h"
#include "p_setup.h"
#include "dsda/args.h"
#include "dsda/skill_info.h"
#include "d_main.h"
#include "smooth.h"
#include "r_fps.h"
#include "tables.h"
#include "r_defs.h"
#include "m_bbox.h"
#include "p_maputl.h"

#ifndef MAXPLAYERS
#define MAXPLAYERS 4
#endif

#define XDRE_SAVEGAMESIZE (16 * 1024 * 1024)

extern int numvertexes;
extern vertex_t* vertexes;
extern int numsubsectors;
extern subsector_t* subsectors;
extern int numnodes;
extern node_t* nodes;
extern int bmapwidth;
extern int bmapheight;
extern fixed_t bmaporgx;
extern fixed_t bmaporgy;
extern int* blockmap;
extern int* blockmaplump;
extern int ldre_last_slide_line;
extern int ldre_slide_count;
extern fixed_t ldre_pre_slide_momx;
extern fixed_t ldre_pre_slide_momy;

extern int xdre_draw_blockmap;
extern int xdre_draw_thing_health;
extern int xdre_draw_thing_index;
extern void G_XDRE_SetDemoOptions(int no_monsters, int respawn, int fast);
extern void RecalculateDrawnSubsectors(void);
extern int totalleveltimes;
extern dboolean setsizeneeded;
extern byte* savebuffer;
extern void P_SetSaveBuffer(byte *buf, int size);
extern byte* demobuffer;
extern dboolean respawnmonsters;
extern ticcmd_t netcmds[4];

extern int basetic;

extern int numsectors; 
extern sector_t* sectors; 
int secID = 0;
int xSectorInfo[3];

extern thinker_t thinkerclasscap[];
void P_MobjThinker(mobj_t *mobj);
int thingID = 0;
int xThingInfo[8];

extern int numlines;
extern line_t* lines;
int xLineId = 0;
extern int xLineCrossed;
int xLineVertexes[2][2];

float angles = 16384.0f;

typedef struct {
    int tic;
    int lmp_tic;
    byte* save;
    size_t size;
    size_t capacity;
} xSavepoint_t;

#define MAXSSP 100

static xSavepoint_t savepoints[MAXSSP];

int x_longtics = 0;
int usedHeader = 1;

static int local_compatflags = 0;

int playeringameGet(int plr) {
    if (plr < 0 || plr > 3)
        return 0;

    return playeringame[plr];
}

void playeringameSet(int plr, int val) {
    if (plr < 0 || plr > 3)
        return;

    playeringame[plr] = (val == 0) ? 0 : 1;
}

void x_setLinedefCheck(int linedef) {
    if (linedef == -1)
        linedef = xLineId;

    xLineId = -1;
    xLineVertexes[0][0] = 0;
    xLineVertexes[0][1] = 0;
    xLineVertexes[1][0] = 0;
    xLineVertexes[1][1] = 0;

    if (gamestate != GS_LEVEL || !lines || numlines <= 0)
        return;

    if (linedef >= 0 && linedef < numlines) {
        if (lines[linedef].v1 && lines[linedef].v2) {
            xLineId = linedef;
            xLineVertexes[0][0] = lines[linedef].v1->x;
            xLineVertexes[0][1] = lines[linedef].v1->y;
            xLineVertexes[1][0] = lines[linedef].v2->x;
            xLineVertexes[1][1] = lines[linedef].v2->y;
        }
    }
}

void x_setSectorCheck(int sector) {
    int i;

    if (sector == -1)
        sector = secID;

    secID = -1;
    for (i = 0; i < 3; ++i) {
        xSectorInfo[i] = 0;
    }

    if (gamestate != GS_LEVEL || !sectors || numsectors <= 0)
        return;

    if (sector >= 0 && sector < numsectors) {
        secID = sector;
        xSectorInfo[0] = sectors[sector].floorheight;
        xSectorInfo[1] = sectors[sector].ceilingheight;
        xSectorInfo[2] = sectors[sector].special;
    }
}

void x_setThingCheck(int index) {
    int i = 0;
    thinker_t *th;
    mobj_t *target_mo = NULL;

    if (index == -1)
        index = thingID;

    thingID = -1;
    for (i = 0; i < 8; ++i) {
        xThingInfo[i] = 0;
    }

    if (index < 0 || gamestate != GS_LEVEL)
        return;

    /* active console/display player */
    if (index == 0) {
        if (players[displayplayer].mo) {
            target_mo = players[displayplayer].mo;
            thingID = 0;
        }
    } else {
        /* scan thru non-player mobj */
        i = 1;
        for (th = thinkercap.next; th != &thinkercap; th = th->next) {
            if ((void*)th->function == (void*)P_MobjThinker) {
                mobj_t *mo = (mobj_t *)th;
                if (mo->player)
                    continue; /* Skip player mobjs in this list */

                if (i == index) {
                    target_mo = mo;
                    thingID = index;
                    break;
                }
                ++i;
            }
        }
    }

    if (target_mo) {
        xThingInfo[0] = target_mo->x;
        xThingInfo[1] = target_mo->y;
        xThingInfo[2] = target_mo->z;
        xThingInfo[3] = target_mo->radius;
        xThingInfo[4] = target_mo->tics;
        xThingInfo[5] = target_mo->health;
        xThingInfo[6] = target_mo->reactiontime;
        xThingInfo[7] = target_mo->threshold;
    }
}

int x_getRngIndex(void) {
    return rng.rndindex;
}

double x_getXPos(void) {
    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0.0;
    return players[displayplayer].mo->x / (double)FRACUNIT;
}

double x_getYPos(void) {
    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0.0;
    return players[displayplayer].mo->y / (double)FRACUNIT;
}

double x_getZPos(void) {
    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0.0;
    return players[displayplayer].mo->z / (double)FRACUNIT;
}

double x_getPrevXPos(void) {
    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0.0;
    return players[displayplayer].mo->PrevX / (double)FRACUNIT;
}

double x_getPrevYPos(void) {
    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0.0;
    return players[displayplayer].mo->PrevY / (double)FRACUNIT;
}

double x_getPrevZPos(void) {
    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0.0;
    return players[displayplayer].mo->PrevZ / (double)FRACUNIT;
}

double x_getXMom(void) {
    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0.0;
    return players[displayplayer].mo->momx / (double)FRACUNIT;
}

double x_getYMom(void) {
    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0.0;
    return players[displayplayer].mo->momy / (double)FRACUNIT;
}

void x_setAngleType(int type) {
    switch (type) {
        case 0: angles = 16384.0f; break;
        case 1: angles = 2048.0f;  break;
        case 2: angles = 90.0f;    break;
        case 3: angles = 64.0f;    break;
        default: angles = 64.0f;   break;
    }
}

unsigned int x_getAngle(short type) {
    (void)type;
    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0;

    return (unsigned int)(players[displayplayer].mo->angle * (angles / ANG90));
}

int x_GetCompatibility(void) {
    return local_compatflags;
}

void x_SetCompatibility(int compatflags) {
    local_compatflags = compatflags;
}

void x_getOptions(int options[]) {
    int i;

    options[0] = compatibility_level;
    options[1] = gameskill + 1;
    options[2] = gameepisode;
    options[3] = gamemap;
    options[4] = deathmatch;
    options[5] = respawnparm || clrespawnparm || dsda_Flag(dsda_arg_respawn);
    options[6] = fastparm || clfastparm || dsda_Flag(dsda_arg_fast);
    options[7] = nomonsters || clnomonsters || dsda_Flag(dsda_arg_nomonsters);
    options[8] = consoleplayer;
    options[9] = 0;

    for (i = 0; i < 4; i++) {
        options[9] += (playeringameGet(i) << i);
    }

    options[10] = monsters_remember;
    options[11] = variable_friction;
    options[12] = weapon_recoil;
    options[13] = allow_pushers;
    options[14] = player_bobbing;
    options[15] = demo_insurance;
    options[16] = rngseed;
    options[17] = monster_infighting;
    options[18] = dogs;
    options[19] = distfriend;
    options[20] = monster_backing;
    options[21] = monster_avoid_hazards;
    options[22] = monster_friction;
    options[23] = help_friends;
    options[24] = dog_jumping;
    options[25] = monkeys;
    options[26] = x_GetCompatibility();
    options[27] = x_longtics;
}

void x_changeOptions(int options[]) {
    dboolean plr_active[4];
    int lastplayer = 0;
    int i;

    compatibility_level = options[0];
    gameskill     = options[1] - 1;
    gameepisode   = options[2];
    gamemap       = options[3];
    deathmatch    = options[4];
    respawnparm   = options[5];
    fastparm      = options[6];
    nomonsters    = options[7];
    displayplayer = consoleplayer = options[8];

    G_XDRE_SetDemoOptions(nomonsters, respawnparm, fastparm);

    dboolean any_active = false;
    for (i = 0; i < 4; i++) {
        plr_active[i] = (options[9] & (1 << i)) ? true : false;
        if (plr_active[i]) {
            lastplayer = i;
            any_active = true;
        }
    }

    /* player 0 must be active if mask is empty */
    if (!any_active) {
        plr_active[0] = true;
        lastplayer = 0;
    }

    int active_players = 0;
    for (i = 0; i < 4; i++) {
        playeringameSet(i, plr_active[i]);
        if (plr_active[i])
            active_players++;
    }
    netgame = (active_players > 1 || solo_net) ? true : false;

    if (!plr_active[consoleplayer]) {
        displayplayer = consoleplayer = lastplayer;
    }

    monsters_remember     = options[10];
    variable_friction     = options[11];
    weapon_recoil         = options[12];
    allow_pushers         = options[13];
    player_bobbing        = options[14];
    demo_insurance        = options[15];
    rngseed               = (unsigned int)options[16];
    monster_infighting    = options[17];
    dogs                  = options[18];
    distfriend            = options[19];
    monster_backing       = options[20];
    monster_avoid_hazards = options[21];
    monster_friction      = options[22];
    help_friends          = options[23];
    dog_jumping           = options[24];
    monkeys               = options[25];
    x_SetCompatibility(options[26]);
    x_longtics            = options[27];
    usedHeader            = true;

    /* reinit compat table */
    G_Compatibility();
	
    /* re-seed prng if seed was set */
    if (compatibility_level >= boom_compatibility_compatibility) {
        M_ClearRandom();
    }
}

void x_initHeader(unsigned char* demo_p) {
    int i;

    /* gskill */
    if (gameskill < 0 || gameskill > 4) {
        gameskill = 3;
    }
	
	/* enforce ep/map with null protection */
    if (gameepisode <= 0) {
        gameepisode = 1;
    }
    if (gamemap <= 0) {
        gamemap = 1;
    }

    /* failed dog fix */
    dogs = 0;

    /* force shorttics unless specified otherwise in header editor */
        longtics = x_longtics;

    if (mbf_features) {
        unsigned char v = 0;
        switch(compatibility_level) {
            case mbf_compatibility:      v = 203; break;
            case prboom_2_compatibility: v = 210; break;
            case prboom_3_compatibility: v = 211; break;
            case prboom_4_compatibility: v = 212; break;
            case prboom_5_compatibility: v = 213; break;
            case prboom_6_compatibility: v = 214; break;
            case mbf21_compatibility:    v = 221; break;
            default:                     v = 221; break;
        }
        *demo_p++ = v;
        *demo_p++ = 0x1d;
        *demo_p++ = 'M';
        *demo_p++ = 'B';
        *demo_p++ = 'F';
        *demo_p++ = 0xe6;
        *demo_p++ = '\0';

        if (!mbf21) {
            *demo_p++ = 0;
        }

        *demo_p++ = gameskill;
        *demo_p++ = gameepisode;
        *demo_p++ = gamemap;
        *demo_p++ = deathmatch;
        *demo_p++ = consoleplayer;

        demo_p = G_WriteOptions(demo_p);

        for (i = 0; i < MAXPLAYERS; i++) {
            *demo_p++ = playeringame[i];
        }
        for (; i < 32; i++) {
            *demo_p++ = 0;
        }
    } else if (compatibility_level >= boom_compatibility_compatibility) {
        byte v = 202, c = 0;
        switch (compatibility_level) {
            case boom_compatibility_compatibility: v = 202; c = 1; break;
            case boom_201_compatibility:           v = 201; c = 0; break;
            case boom_202_compatibility:           v = 202; c = 0; break;
            default:                               v = 202; c = 0; break;
        }
        *demo_p++ = v;
        *demo_p++ = 0x1d;
        *demo_p++ = 'B';
        *demo_p++ = 'o';
        *demo_p++ = 'o';
        *demo_p++ = 'm';
        *demo_p++ = 0xe6;
        *demo_p++ = c;

        *demo_p++ = gameskill;
        *demo_p++ = gameepisode;
        *demo_p++ = gamemap;
        *demo_p++ = deathmatch;
        *demo_p++ = consoleplayer;

        demo_p = G_WriteOptions(demo_p);

        for (i = 0; i < MAXPLAYERS; i++) {
            *demo_p++ = playeringame[i];
        }
        for (; i < 32; i++) {
            *demo_p++ = 0;
        }
    } else {
        unsigned char v = 109;

        if (longtics) {
            v = 111;
        } else {
            switch (compatibility_level) {
                case doom_1666_compatibility: v = 106; break;
                case tasdoom_compatibility:   v = 110; break;
                default:                      v = 109; break;
            }
        }
        *demo_p++ = v;
        *demo_p++ = gameskill;
        *demo_p++ = gameepisode;
        *demo_p++ = gamemap;
        *demo_p++ = deathmatch;
        *demo_p++ = respawnparm;
        *demo_p++ = fastparm;
        *demo_p++ = nomonsters;
        *demo_p++ = consoleplayer;
                
        for (i = 0; i < 4; i++) {
            *demo_p++ = playeringame[i];
        }
    }
}

void x_clearMapSavepoints(void) {
    int i;
    for (i = 1; i < MAXSSP; ++i) {
        if (savepoints[i].save) {
            free(savepoints[i].save);
            savepoints[i].save = NULL;
        }
        savepoints[i].tic = 0;
        savepoints[i].lmp_tic = 0;
        savepoints[i].size = 0;
        savepoints[i].capacity = 0;
    }
}

void x_clearUserSavepoint(void) {
    savepoints[0].tic = 0;
    savepoints[0].size = 0;
}

void x_clearAllSavepoints(void) {
    x_clearUserSavepoint();
    x_clearMapSavepoints();
    save_p = savebuffer = NULL;
}

void x_invalidateSavepointsFrom(int tic) {
    int i;

    if (savepoints[0].tic >= tic) {
        x_clearUserSavepoint();
    }

    for (i = 1; i < MAXSSP; ++i) {
        if (savepoints[i].save && savepoints[i].tic >= tic) {
            free(savepoints[i].save);
            savepoints[i].save = NULL;
            savepoints[i].tic = 0;
            savepoints[i].lmp_tic = 0;
            savepoints[i].size = 0;
            savepoints[i].capacity = 0;
        }
    }
}

static int x_getSavepointIndex(int dest) {
    int index = -1;
    int savetic = 0;
    int map = gamemap;

    if (map > MAXSSP - 1)
        map = MAXSSP - 1;

    if (savepoints[0].save && savepoints[0].tic < dest) {
        index = 0;
        savetic = savepoints[0].tic;
    }

    for (; map > 0; --map) {
        if (savetic <= savepoints[map].tic && savepoints[map].tic < dest) {
            index = map;
            break;
        }
    }

    return index;
}

int x_getSavepointTic(int dest) {
    int index = x_getSavepointIndex(dest);
    if (index < 0)
        return 0;
    return savepoints[index].tic;
}

int x_setSavepoint(int isUserSave) {
    int map = gamemap;
    int i;
    int tic_diff;

    if (gamestate != GS_LEVEL || gameaction != ga_nothing) {
        save_p = savebuffer = NULL;
        return 1;
    }

    if (map < 0)
        map = 0;
    else if (map >= MAXSSP)
        map = MAXSSP - 1;

    /* user and auto at slot 0 */
    if (leveltime != 1 || isUserSave != 0)
        map = 0;

    if (!savepoints[map].save) {
        savepoints[map].save = (byte*)malloc(XDRE_SAVEGAMESIZE);
        if (!savepoints[map].save)
            return 1;
        savepoints[map].capacity = XDRE_SAVEGAMESIZE;
    }

    savepoints[map].tic = gametic;
    if (map > 0) {
        extern unsigned int x_getCurrentLmpTic(void);
        savepoints[map].lmp_tic = (int)x_getCurrentLmpTic();
    }

    /* pass full buffer to avoid overloading CheckSaveGame */
    P_SetSaveBuffer(savepoints[map].save, (int)savepoints[map].capacity);

    *save_p++ = (byte)compatibility_level;
    *save_p++ = (byte)gameskill;
    *save_p++ = (byte)gameepisode;
    *save_p++ = (byte)gamemap;

    for (i = 0; i < 4; ++i) {
        *save_p++ = (byte)playeringame[i];
    }

    *save_p++ = (idmusnum > 0 && idmusnum < 255) ? (byte)idmusnum : 0;
    save_p = G_WriteOptions(save_p);

    memcpy(save_p, &leveltime, sizeof(leveltime));
    save_p += sizeof(leveltime);

    memcpy(save_p, &totalleveltimes, sizeof(totalleveltimes));
    save_p += sizeof(totalleveltimes);

    tic_diff = gametic - basetic;
    memcpy(save_p, &tic_diff, sizeof(tic_diff));
    save_p += sizeof(tic_diff);

    /* dsda_archiveall ripoff */
    P_ArchiveACS();
    P_ArchivePlayers();
    P_ThinkerToIndex();
    P_ArchiveWorld();
    P_ArchivePolyobjs();
    P_ArchiveThinkers();
    P_ArchiveScripts();
    P_ArchiveSounds();
    P_ArchiveAmbientSound();
    P_ArchiveMisc();
    P_IndexToThinker();
    P_ArchiveRNG();
    P_ArchiveMap();

    *save_p++ = 0xe6;

    /* update pointer if realloc was called */
    savepoints[map].save = savebuffer;
    savepoints[map].size = (size_t)(save_p - savebuffer);
    if (savepoints[map].size > savepoints[map].capacity) {
        savepoints[map].capacity = savepoints[map].size;
    }

    save_p = savebuffer = NULL;
    return 0;
}

int x_loadSavepoint(int dest) {
    int i;
    int map;
    byte *src;
    int saved_idmus;
    int tic_diff;
    dboolean saved_playeringame[MAX_MAXPLAYERS];

    map = x_getSavepointIndex(dest);
    if (map < 0 || map >= MAXSSP || !savepoints[map].save) {
        save_p = savebuffer = NULL;
        return 1;
    }

    /* read params from savebuffer header */
    src = savepoints[map].save;

    gametic = savepoints[map].tic;
    gameaction = ga_nothing;

    compatibility_level = *src++;
    gameskill   = *src++;
    gameepisode = *src++;
    gamemap     = *src++;

    /* read 4 players in game */
    for (i = 0; i < 4; ++i) {
        saved_playeringame[i] = *src++;
    }
    for (i = 4; i < g_maxplayers; ++i) {
        saved_playeringame[i] = 0;
    }

    saved_idmus = *src++;
    if (saved_idmus == 0 || saved_idmus == 255)
        saved_idmus = -1;

    src = (byte *)G_ReadOptions(src);
    G_XDRE_SetDemoOptions(nomonsters, respawnparm, fastparm);

    /* init level state */
    idmusnum = -1;
    G_InitNew(gameskill, gameepisode, gamemap, false);
	
	/* enforce ldre longtics */
    if (usedHeader) {
        longtics = x_longtics;
    }

     /* g_initnew resets playeringame to 0. we must restore
     * the active player mask before calling p_unarchiveplayers or
     * we'll get savepoint desync across players */
    for (i = 0; i < g_maxplayers; ++i) {
        playeringame[i] = saved_playeringame[i];
    }

    /* neutralize screen wipe */
    wipegamestate = GS_LEVEL;

    /* restore music */
    if (saved_idmus != -1) {
        idmusnum = saved_idmus;
        S_ChangeMusic(idmusnum, 1);
    }

    /* attach buffer w size */
    P_SetSaveBuffer(savepoints[map].save, savepoints[map].size);
    save_p = src;

    memcpy(&leveltime, save_p, sizeof(leveltime));
    save_p += sizeof(leveltime);

    memcpy(&totalleveltimes, save_p, sizeof(totalleveltimes));
    save_p += sizeof(totalleveltimes);

    memcpy(&tic_diff, save_p, sizeof(tic_diff));
    save_p += sizeof(tic_diff);
    basetic = gametic - tic_diff;

    gamestate = GS_LEVEL;

    /* dsda_archiveall ripoff */
    P_MapStart();
    P_UnArchiveACS();
    P_UnArchivePlayers();
    P_UnArchiveWorld();
    P_UnArchivePolyobjs();
    P_UnArchiveThinkers();
    P_UnArchiveScripts();
    P_UnArchiveSounds();
    P_UnArchiveAmbientSound();
    P_UnArchiveMisc();
    P_UnArchiveRNG();
    P_UnArchiveMap();
    P_MapEnd();

    /* clear pending commands and zero out excmd_t to not
     * get memory corruption */
    for (i = 0; i < 4; ++i) {
        memset(&netcmds[i], 0, sizeof(ticcmd_t));
        if (playeringame[i]) {
            memset(&players[i].cmd, 0, sizeof(ticcmd_t));
        }
    }

    R_ActivateSectorInterpolations();
    R_SmoothPlaying_Reset(NULL);

    RecalculateDrawnSubsectors();

    if (*save_p != 0xe6) {
        I_Error("x_loadSavepoint: Corrupt savepoint buffer on map %d (found 0x%02x, expected 0xe6)", map, *save_p);
    }

    if (setsizeneeded)
        R_ExecuteSetViewSize();

    R_FillBackScreen();
    save_p = savebuffer = NULL;
    return 0;
}

void x_initLongticsDefault(void) {
    x_longtics = dsda_Flag(dsda_arg_longtics);
    longtics = x_longtics;
    usedHeader = true;
}

int x_getLevelStartTic(void) {
    extern int totalleveltimes;

    /* if no prior level times exist, we're on the first level */
    if (totalleveltimes == 0)
        return 0;

    int map = gamemap;
    if (map <= 0 || map >= MAXSSP)
        return 0;

    /* check if any previous map recorded a savepoint */
    dboolean has_prior_map = false;
    for (int m = 1; m < map; ++m) {
        if (savepoints[m].save && savepoints[m].tic > 0) {
            has_prior_map = true;
            break;
        }
    }

    if (!has_prior_map)
        return 0;

    /* Direct lookup in the map savepoint array */
    if (savepoints[map].save && savepoints[map].lmp_tic > 0)
        return savepoints[map].lmp_tic;

    /* fallback: search backwards for the nearest recorded map boundary */
    for (int m = map; m > 0; --m) {
        if (savepoints[m].save && savepoints[m].lmp_tic > 0)
            return savepoints[m].lmp_tic;
    }

    return 0;
}

int x_getBlockmapGrid(void) {
    return xdre_draw_blockmap;
}

void x_setBlockmapGrid(int enabled) {
    xdre_draw_blockmap = enabled ? 1 : 0;
}

int x_getThingHealth(void) {
    return xdre_draw_thing_health;
}

void x_setThingHealth(int enabled) {
    xdre_draw_thing_health = enabled ? 1 : 0;
}

int x_getThingIndex(void) {
    return xdre_draw_thing_index;
}

void x_setThingIndex(int enabled) {
    xdre_draw_thing_index = enabled ? 1 : 0;
}

void x_resetTelemetryTicCounters(void) {
    ldre_last_slide_line = -1;
    ldre_slide_count = 0;
    ldre_pre_slide_momx = 0;
    ldre_pre_slide_momy = 0;
}

void x_getTelemetrySample(xTelemetrySample_t *out) {
    mobj_t *mo;
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->slide_line = -1;

    if (gamestate != GS_LEVEL || !players[displayplayer].mo)
        return;

    mo = players[displayplayer].mo;
    out->valid = 1;
    out->map = gamemap;
    out->leveltime = leveltime;
    out->x_fixed = mo->x;
    out->y_fixed = mo->y;
    out->z_fixed = mo->z;
    out->floorz_fixed = mo->floorz;
    out->prev_x_fixed = mo->PrevX;
    out->prev_y_fixed = mo->PrevY;
    out->momx_fixed = mo->momx;
    out->momy_fixed = mo->momy;
    out->momz_fixed = mo->momz;
    out->pre_slide_momx_fixed = ldre_pre_slide_momx;
    out->pre_slide_momy_fixed = ldre_pre_slide_momy;
    out->angle_bam = mo->angle;
    out->is_airborne = (mo->z > mo->floorz) ? 1 : 0;
    out->slide_count = ldre_slide_count;
    out->slide_line = ldre_last_slide_line;

    if (ldre_last_slide_line >= 0 && ldre_last_slide_line < numlines && lines) {
        double dx = lines[ldre_last_slide_line].dx / (double)FRACUNIT;
        double dy = lines[ldre_last_slide_line].dy / (double)FRACUNIT;
        double deg = atan2(dy, dx) * (180.0 / 3.14159265358979323846);
        if (deg < 0.0) deg += 360.0;
        out->wall_angle_deg = deg;
    }
}

int x_buildSimMapSnapshot(xSimMapOwner_t* owner) {
    int i;
    int lump_len = 0;
    int max_off = 0;
    thinker_t* th;
    int thing_count = 0;

    if (!owner) return 0;
    memset(owner, 0, sizeof(*owner));

    if (gamestate != GS_LEVEL || !lines || !sectors || !subsectors || !blockmap || !blockmaplump)
        return 0;

    /* vertices */
    if (numvertexes > 0 && vertexes) {
        owner->v_buf = (SimVertex*)malloc(sizeof(SimVertex) * (size_t)numvertexes);
        if (!owner->v_buf) goto fail;
        for (i = 0; i < numvertexes; ++i) {
            owner->v_buf[i].x = vertexes[i].x;
            owner->v_buf[i].y = vertexes[i].y;
        }
        owner->snap.vertices = owner->v_buf;
        owner->snap.num_vertices = numvertexes;
    }

    /* sectors */
    if (numsectors > 0) {
        owner->s_buf = (SimSector*)malloc(sizeof(SimSector) * (size_t)numsectors);
        if (!owner->s_buf) goto fail;
        for (i = 0; i < numsectors; ++i) {
            owner->s_buf[i].floorheight   = sectors[i].floorheight;
            owner->s_buf[i].ceilingheight = sectors[i].ceilingheight;
            owner->s_buf[i].special       = sectors[i].special;
        }
        owner->snap.sectors = owner->s_buf;
        owner->snap.num_sectors = numsectors;
    }

    /* linedefs */
    if (numlines > 0) {
        owner->l_buf = (SimLine*)malloc(sizeof(SimLine) * (size_t)numlines);
        if (!owner->l_buf) goto fail;
        for (i = 0; i < numlines; ++i) {
            const line_t* ld = &lines[i];
            SimLine* dst = &owner->l_buf[i];
            dst->v1_x = ld->v1 ? ld->v1->x : 0;
            dst->v1_y = ld->v1 ? ld->v1->y : 0;
            dst->v2_x = ld->v2 ? ld->v2->x : 0;
            dst->v2_y = ld->v2 ? ld->v2->y : 0;
            dst->dx   = ld->dx;
            dst->dy   = ld->dy;
            dst->bbox[SIM_BOXTOP]    = ld->bbox[BOXTOP];
            dst->bbox[SIM_BOXBOTTOM] = ld->bbox[BOXBOTTOM];
            dst->bbox[SIM_BOXLEFT]   = ld->bbox[BOXLEFT];
            dst->bbox[SIM_BOXRIGHT]  = ld->bbox[BOXRIGHT];
            dst->flags       = (uint32_t)ld->flags;
            dst->slopetype   = (int32_t)ld->slopetype;
            dst->frontsector = ld->frontsector ? (int32_t)(ld->frontsector - sectors) : -1;
            dst->backsector  = ld->backsector  ? (int32_t)(ld->backsector  - sectors) : -1;
            dst->special     = ld->special;
        }
        owner->snap.lines = owner->l_buf;
        owner->snap.num_lines = numlines;
    }

    /* subsectors */
    if (numsubsectors > 0) {
        owner->ss_buf = (SimSubsector*)malloc(sizeof(SimSubsector) * (size_t)numsubsectors);
        if (!owner->ss_buf) goto fail;
        for (i = 0; i < numsubsectors; ++i) {
            owner->ss_buf[i].sector = subsectors[i].sector
                ? (int32_t)(subsectors[i].sector - sectors) : 0;
        }
        owner->snap.subsectors = owner->ss_buf;
        owner->snap.num_subsectors = numsubsectors;
    }

    /* bsp nodes */
    if (numnodes > 0 && nodes) {
        owner->n_buf = (SimNode*)malloc(sizeof(SimNode) * (size_t)numnodes);
        if (!owner->n_buf) goto fail;
        for (i = 0; i < numnodes; ++i) {
            const node_t* nd = &nodes[i];
            SimNode* dst = &owner->n_buf[i];
            dst->x  = nd->x;
            dst->y  = nd->y;
            dst->dx = nd->dx;
            dst->dy = nd->dy;
            memcpy(dst->bbox, nd->bbox, sizeof(dst->bbox));
            dst->children[0] = (uint32_t)nd->children[0];
            dst->children[1] = (uint32_t)nd->children[1];
        }
        owner->snap.nodes = owner->n_buf;
        owner->snap.num_nodes = numnodes;
    }

    /* blockmap */
    owner->snap.bmaporgx   = bmaporgx;
    owner->snap.bmaporgy   = bmaporgy;
    owner->snap.bmapwidth  = bmapwidth;
    owner->snap.bmapheight = bmapheight;

    if (bmapwidth > 0 && bmapheight > 0) {
        int total_cells = bmapwidth * bmapheight;
        owner->bmap_buf = (int32_t*)malloc(sizeof(int32_t) * (size_t)total_cells);
        if (!owner->bmap_buf) goto fail;
        for (i = 0; i < total_cells; ++i) {
            owner->bmap_buf[i] = (int32_t)blockmap[i];
            if (blockmap[i] > max_off) max_off = blockmap[i];
        }
        /* scan past max_off until terminating with -1 to find max length */
        lump_len = max_off;
        while (blockmaplump[lump_len] != -1) {
            ++lump_len;
        }
        ++lump_len; /* include final -1 */

        owner->blump_buf = (int32_t*)malloc(sizeof(int32_t) * (size_t)lump_len);
        if (!owner->blump_buf) goto fail;
        for (i = 0; i < lump_len; ++i) {
            owner->blump_buf[i] = (int32_t)blockmaplump[i];
        }
        owner->snap.blockmap         = owner->bmap_buf;
        owner->snap.blockmaplump     = owner->blump_buf;
        owner->snap.blockmaplump_len = lump_len;
    }

    /* solid things (MF_SOLID) */
    for (th = thinkercap.next; th != &thinkercap; th = th->next) {
        if ((void*)th->function == (void*)P_MobjThinker) {
            const mobj_t* mo = (const mobj_t*)th;
            if (!mo->player &&
                (mo->flags & MF_SOLID) &&
                !(mo->flags & (MF_NOBLOCKMAP | MF_SPECIAL | MF_NOCLIP))) {
                ++thing_count;
            }
        }
    }

    if (thing_count > 0) {
        int idx = 0;
        owner->th_buf = (SimSolidThing*)malloc(sizeof(SimSolidThing) * (size_t)thing_count);
        if (!owner->th_buf) goto fail;
        for (th = thinkercap.next; th != &thinkercap; th = th->next) {
            if ((void*)th->function == (void*)P_MobjThinker) {
                const mobj_t* mo = (const mobj_t*)th;
                if (!mo->player &&
                    (mo->flags & MF_SOLID) &&
                    !(mo->flags & (MF_NOBLOCKMAP | MF_SPECIAL | MF_NOCLIP))) {
                    owner->th_buf[idx].x       = mo->x;
                    owner->th_buf[idx].y       = mo->y;
                    owner->th_buf[idx].z       = mo->z;
                    owner->th_buf[idx].radius  = mo->radius;
                    owner->th_buf[idx].height  = mo->height;
                    owner->th_buf[idx].block_x = (mo->x - bmaporgx) >> MAPBLOCKSHIFT;
                    owner->th_buf[idx].block_y = (mo->y - bmaporgy) >> MAPBLOCKSHIFT;
                    ++idx;
                }
            }
        }
        owner->snap.things     = owner->th_buf;
        owner->snap.num_things = thing_count;
    }

    /* lookup tables */
    owner->snap.finesine   = (const int32_t*)finesine;
    owner->snap.tantoangle = (const uint32_t*)tantoangle;

    return 1;

fail:
    x_freeSimMapSnapshot(owner);
    return 0;
}

void x_freeSimMapSnapshot(xSimMapOwner_t* owner) {
    if (!owner) return;
    free(owner->v_buf);
    free(owner->l_buf);
    free(owner->s_buf);
    free(owner->ss_buf);
    free(owner->n_buf);
    free(owner->bmap_buf);
    free(owner->blump_buf);
    free(owner->th_buf);
    memset(owner, 0, sizeof(*owner));
}

int x_captureSimPlayerState(SimPlayerState* out) {
    const mobj_t* mo;
    if (!out || gamestate != GS_LEVEL || !players[displayplayer].mo)
        return 0;

    mo = players[displayplayer].mo;
    memset(out, 0, sizeof(*out));
    out->x            = mo->x;
    out->y            = mo->y;
    out->z            = mo->z;
    out->momx         = mo->momx;
    out->momy         = mo->momy;
    out->momz         = mo->momz;
    out->floorz       = mo->floorz;
    out->ceilingz     = mo->ceilingz;
    out->dropoffz     = mo->dropoffz;
    out->angle        = mo->angle;
    out->radius       = mo->radius;
    out->height       = mo->height;
    out->reactiontime = mo->reactiontime;
    out->onground     = (mo->z <= mo->floorz) ? 1 : 0;
    out->justattacked = (mo->flags & MF_JUSTATTACKED) ? 1 : 0;
    return 1;
}

void x_syncSimMapSectors(xSimMapOwner_t* owner) {
    int i;
    if (!owner || !owner->s_buf || !sectors || gamestate != GS_LEVEL)
        return;
    for (i = 0; i < owner->snap.num_sectors && i < numsectors; ++i) {
        owner->s_buf[i].floorheight   = sectors[i].floorheight;
        owner->s_buf[i].ceilingheight = sectors[i].ceilingheight;
    }
}
