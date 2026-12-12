/* LDRE: C backend
 * Author(s): RamboBones, xepop, vita, almostmatt1, ooferdww */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <lz4.h>

#ifdef __AVX2__
#include <immintrin.h>
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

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
#include "p_spec.h"
#include "p_map.h"
#include "p_mobj.h"
#include "r_draw.h"
#include "r_main.h"
#include "s_sound.h"
#include "p_tick.h"
#include "p_setup.h"
#include "dsda/args.h"
#include "dsda/skill_info.h"
#include "dsda/messenger.h"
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

#define XDRE_INIT_SAVEGAMESIZE 0x20000
#define XDRE_REGION_SLOTS      256
#define XDRE_MAX_REGIONS       512
#define ITER_KEYFRAME_STRIDE   16   /* 1 keyframe + 15 xor deltas, slot 0 of every region is always a keyframe */
#define XDRE_SAVE_RAM_BUDGET   (3ULL * 1024ULL * 1024ULL * 1024ULL) /* 3 GB */
#define XDRE_MAX_LOCAL_SLOTS   100

#define LDSP_MAGIC_LEN 8
static const char LDSP_MAGIC[LDSP_MAGIC_LEN] = {'L','D','S','P','V','2','\0','\0'};
#define LDSP_VERSION 2u
#define LDSP_MAX_COMP_BYTES (64u * 1024u * 1024u)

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
    int map;
    byte* save;       /* lz4 compressed payload (keyframe or intraregion xor delta) */
    size_t comp_size;
    size_t raw_size;
    int is_delta;     /* 1 if xor-diffed against preceding slot in the same region */
    uint64_t disk_offset; /* byte offset inside reg->temp_path when spilled */
} xSavepoint_t;

typedef struct {
    xSavepoint_t slots[XDRE_REGION_SLOTS];
    int count;
    int min_tic;
    int max_tic;
    int on_disk;          /* 1 if payloads are currently evicted from ram */
    int disk_valid;       /* 1 if temp_path already holds an exact copy of slots[0..count-1] */
    uint32_t region_id;   /* unique monotonic id for temp_path filename */
    size_t comp_bytes;
    uint64_t last_use;
    char temp_path[512];
} xSaveRegion_t;

typedef struct {
    char     magic[LDSP_MAGIC_LEN];
    uint32_t version;
    int32_t  compat_level;
    int32_t  max_tic;
    uint64_t hash_lo;
    uint64_t hash_hi;
    int32_t  map_count;
    int32_t  iter_count;
    int32_t  reserved0;
    int32_t  reserved1;
} xLdspHeader_t;

typedef struct {
    int32_t  slot_index;
    int32_t  tic;
    int32_t  lmp_tic;
    int32_t  map;
    uint32_t comp_size;
    uint32_t raw_size;
    int32_t  is_delta;
    int32_t  reserved1;
} xLdspSlotHeader_t;

#define MAXSSP 100

static xSavepoint_t savepoints[MAXSSP];
static xSavepoint_t s_local_slots[XDRE_MAX_LOCAL_SLOTS];
static int s_local_count = 0;
static int s_local_slot_limit = 10;
static xSaveRegion_t* s_regions[XDRE_MAX_REGIONS];
static int s_region_count = 0;
static size_t s_resident_bytes = 0;
static uint64_t s_region_lru_clock = 1;
static uint32_t s_next_region_id = 1;
static uint64_t s_session_hash = 0;

static int savepoints_paused = 0;
static int iter_anchor_interval = 200;

static byte* s_loadRawBuf = NULL;
static size_t s_loadRawCap = 0;
static int s_cachedMapSlot = -1;
static int s_cachedMapTic = 0;

static byte* s_serRawBuf = NULL;
static size_t s_serRawCap = 0;

static byte* s_compScratchBuf = NULL;
static size_t s_compScratchCap = 0;
static void* s_lz4State = NULL;

static byte* s_iterPrevRaw = NULL;
static size_t s_iterPrevRawSize = 0;
static size_t s_iterPrevRawCap = 0;
static int s_iterPrevReg = -1;
static int s_iterPrevSlot = -1;

static byte* s_scratchXor = NULL;
static size_t s_scratchXorCap = 0;

void x_setSavepointSessionHash(uint64_t hash64) {
    s_session_hash = hash64;
}

static void x_freeSaveSlot(xSavepoint_t* sp);

void x_setLocalSavepointSlots(int slots) {
    if (slots < 1) slots = 1;
    if (slots > XDRE_MAX_LOCAL_SLOTS) slots = XDRE_MAX_LOCAL_SLOTS;
    s_local_slot_limit = slots;
    if (s_local_count > s_local_slot_limit) {
        int drop = s_local_count - s_local_slot_limit;
        int i;
        for (i = 0; i < drop; ++i) {
            x_freeSaveSlot(&s_local_slots[i]);
        }
        memmove(&s_local_slots[0], &s_local_slots[drop],
                sizeof(xSavepoint_t) * (size_t)s_local_slot_limit);
        memset(&s_local_slots[s_local_slot_limit], 0,
               sizeof(xSavepoint_t) * (size_t)drop);
        s_local_count = s_local_slot_limit;
    }
}

int x_getLocalSavepointSlots(void) {
    return s_local_slot_limit;
}

void x_setIterAnchorInterval(int tics) {
    if (tics < 40) tics = 40;
    if (tics > 5000) tics = 5000;
    iter_anchor_interval = tics;
}

int x_getIterAnchorInterval(void) {
    return iter_anchor_interval;
}

void x_setSavepointsPaused(int paused) {
    savepoints_paused = paused ? 1 : 0;
}

int x_getSavepointsPaused(void) {
    return savepoints_paused;
}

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

static void x_freeSaveSlot(xSavepoint_t* sp) {
    if (!sp) return;
    if (sp >= &savepoints[0] && sp < &savepoints[MAXSSP]) {
        int idx = (int)(sp - &savepoints[0]);
        if (idx == s_cachedMapSlot) {
            s_cachedMapSlot = -1;
            s_cachedMapTic = 0;
        }
    }
    if (sp->save) {
        free(sp->save);
        sp->save = NULL;
    }
    sp->tic = 0;
    sp->lmp_tic = 0;
    sp->map = 0;
    sp->comp_size = 0;
    sp->raw_size = 0;
    sp->is_delta = 0;
}

static void x_buildRegionTempPath(uint32_t regionId, char* outPath, size_t outSize) {
    char baseDir[384];
#ifdef _WIN32
    DWORD len = GetTempPathA((DWORD)sizeof(baseDir), baseDir);
    if (len == 0 || len >= sizeof(baseDir) - 32) {
        snprintf(baseDir, sizeof(baseDir), ".");
    }
    snprintf(outPath, outSize, "%s\\ldre_sp_cache", baseDir);
    _mkdir(outPath);
    snprintf(outPath, outSize, "%s\\ldre_sp_cache\\%016llx_%04u.ldrg",
             baseDir, (unsigned long long)s_session_hash, (unsigned)regionId);
#else
    snprintf(baseDir, sizeof(baseDir), "/tmp/ldre_sp_cache");
    mkdir(baseDir, 0755);
    snprintf(outPath, outSize, "%s/%016llx_%04u.ldrg",
             baseDir, (unsigned long long)s_session_hash, (unsigned)regionId);
#endif
}

static void x_deleteRegionTempFile(xSaveRegion_t* reg) {
    if (reg && reg->temp_path[0] != '\0') {
        remove(reg->temp_path);
        reg->temp_path[0] = '\0';
    }
    if (reg) {
        reg->on_disk = 0;
        reg->disk_valid = 0;
    }
}

static void x_freeRegion(xSaveRegion_t* reg) {
    int i;
    if (!reg) return;
    if (!reg->on_disk && s_resident_bytes >= reg->comp_bytes) {
        s_resident_bytes -= reg->comp_bytes;
    } else if (!reg->on_disk) {
        s_resident_bytes = 0;
    }
    for (i = 0; i < reg->count; ++i) {
        free(reg->slots[i].save);
        reg->slots[i].save = NULL;
    }
    x_deleteRegionTempFile(reg);
    free(reg);
}

static int x_spillRegionToDisk(int regIdx) {
    if (regIdx < 0 || regIdx >= s_region_count) return 0;
    xSaveRegion_t* reg = s_regions[regIdx];
    if (!reg || reg->on_disk || reg->count <= 0) return 1;

    /* already on disk and unmodified, just drop ram payloads without disk i/o */
    if (reg->disk_valid && reg->temp_path[0] != '\0') {
        int i;
        for (i = 0; i < reg->count; ++i) {
            free(reg->slots[i].save);
            reg->slots[i].save = NULL;
        }
        if (s_resident_bytes >= reg->comp_bytes) {
            s_resident_bytes -= reg->comp_bytes;
        } else {
            s_resident_bytes = 0;
        }
        reg->on_disk = 1;
        return 1;
    }

    char path[512];
    x_buildRegionTempPath(reg->region_id, path, sizeof(path));

    FILE* f = fopen(path, "wb");
    if (!f) return 0;

    int i;
    uint64_t curOffset = 0;
    for (i = 0; i < reg->count; ++i) {
        xSavepoint_t* sp = &reg->slots[i];
        sp->disk_offset = curOffset;
        if (!sp->save || sp->comp_size == 0 ||
            fwrite(sp->save, 1, sp->comp_size, f) != sp->comp_size) {
            fclose(f);
            remove(path);
            return 0;
        }
        curOffset += (uint64_t)sp->comp_size;
    }

    if (fclose(f) != 0) {
        remove(path);
        return 0;
    }

    /* disk write succeeded? safe to free ram payloads */
    for (i = 0; i < reg->count; ++i) {
        free(reg->slots[i].save);
        reg->slots[i].save = NULL;
    }
    if (s_resident_bytes >= reg->comp_bytes) {
        s_resident_bytes -= reg->comp_bytes;
    } else {
        s_resident_bytes = 0;
    }
    snprintf(reg->temp_path, sizeof(reg->temp_path), "%s", path);
    reg->on_disk = 1;
	reg->disk_valid = 1;
    return 1;
}

static void x_enforceRamBudget(int protectedRegIdx) {
    while (s_resident_bytes > XDRE_SAVE_RAM_BUDGET) {
        int victim = -1;
        uint64_t oldestUse = UINT64_MAX;
        int i;
        for (i = 0; i < s_region_count; ++i) {
            if (i == protectedRegIdx) continue;
            xSaveRegion_t* r = s_regions[i];
            if (r && !r->on_disk && r->count > 0 && r->last_use < oldestUse) {
                oldestUse = r->last_use;
                victim = i;
            }
        }
        if (victim < 0) break;
        if (!x_spillRegionToDisk(victim)) break;
    }
}

static int x_loadRegionFromDisk(int regIdx) {
    if (regIdx < 0 || regIdx >= s_region_count) return 0;
    xSaveRegion_t* reg = s_regions[regIdx];
    if (!reg) return 0;
    if (!reg->on_disk) {
        reg->last_use = ++s_region_lru_clock;
        return 1;
    }
    if (reg->temp_path[0] == '\0') return 0;

    FILE* f = fopen(reg->temp_path, "rb");
    if (!f) return 0;

    byte** staged = (byte**)calloc((size_t)reg->count, sizeof(byte*));
    if (!staged) { fclose(f); return 0; }

    int ok = 1;
    int i;
    for (i = 0; i < reg->count; ++i) {
        size_t sz = reg->slots[i].comp_size;
        if (sz == 0 || sz > LDSP_MAX_COMP_BYTES) { ok = 0; break; }
        staged[i] = (byte*)malloc(sz);
        if (!staged[i] || fread(staged[i], 1, sz, f) != sz) {
            ok = 0;
            break;
        }
    }
    fclose(f);

    if (!ok) {
        for (i = 0; i < reg->count; ++i) free(staged[i]);
        free(staged);
        return 0;
    }

    for (i = 0; i < reg->count; ++i) {
        reg->slots[i].save = staged[i];
    }
    free(staged);

    reg->on_disk = 0;
    reg->last_use = ++s_region_lru_clock;
    s_resident_bytes += reg->comp_bytes;
    x_enforceRamBudget(regIdx);
    return 1;
}

void x_clearMapSavepoints(void) {
    int i;
    for (i = 1; i < MAXSSP; ++i) {
        x_freeSaveSlot(&savepoints[i]);
    }
}

static void x_clearLocalSavepoints(void) {
    int i;
    for (i = 0; i < s_local_count; ++i) {
        x_freeSaveSlot(&s_local_slots[i]);
    }
    s_local_count = 0;
}

void x_clearUserSavepoint(void) {
    int i;
    x_freeSaveSlot(&savepoints[0]);
    x_clearLocalSavepoints();
    for (i = 0; i < s_region_count; ++i) {
        x_freeRegion(s_regions[i]);
        s_regions[i] = NULL;
    }
    s_region_count = 0;
    s_resident_bytes = 0;

    s_iterPrevReg = -1;
    s_iterPrevSlot = -1;
    s_iterPrevRawSize = 0;
}

void x_clearAllSavepoints(void) {
    x_clearUserSavepoint();
    x_clearMapSavepoints();
    free(s_loadRawBuf);
    s_loadRawBuf = NULL;
    s_loadRawCap = 0;
    free(s_serRawBuf);
    s_serRawBuf = NULL;
    s_serRawCap = 0;
    free(s_compScratchBuf);
    s_compScratchBuf = NULL;
    s_compScratchCap = 0;
    free(s_lz4State);
    s_lz4State = NULL;
    save_p = savebuffer = NULL;
	free(s_iterPrevRaw);
    s_iterPrevRaw = NULL;
    s_iterPrevRawSize = 0;
    s_iterPrevRawCap = 0;
    s_iterPrevReg = -1;
    s_iterPrevSlot = -1;
    free(s_scratchXor);
    s_scratchXor = NULL;
    s_scratchXorCap = 0;
}

void x_invalidateSavepointsFrom(int tic) {
    int i;

    if (savepoints[0].tic >= tic) {
        x_freeSaveSlot(&savepoints[0]);
    }

    for (i = 1; i < MAXSSP; ++i) {
        if (savepoints[i].save && savepoints[i].tic >= tic) {
            x_freeSaveSlot(&savepoints[i]);
        }
    }

    while (s_region_count > 0) {
        xSaveRegion_t* reg = s_regions[s_region_count - 1];
        if (!reg || reg->count <= 0 || reg->min_tic >= tic) {
            x_freeRegion(reg);
            s_regions[s_region_count - 1] = NULL;
            --s_region_count;
            continue;
        }
        if (reg->max_tic >= tic) {
            /* partially truncate tail of this region */
            if (reg->on_disk) {
                if (!x_loadRegionFromDisk(s_region_count - 1)) {
                    x_freeRegion(reg);
                    s_regions[s_region_count - 1] = NULL;
                    --s_region_count;
                    continue;
                }
                x_deleteRegionTempFile(reg);
            }
            while (reg->count > 0 && reg->slots[reg->count - 1].tic >= tic) {
                int idx = reg->count - 1;
                size_t sz = reg->slots[idx].comp_size;
                free(reg->slots[idx].save);
                reg->slots[idx].save = NULL;
                if (reg->comp_bytes >= sz) reg->comp_bytes -= sz;
                if (s_resident_bytes >= sz) s_resident_bytes -= sz;
                reg->count--;
            }
            if (reg->count == 0) {
                x_freeRegion(reg);
                s_regions[s_region_count - 1] = NULL;
                --s_region_count;
            } else {
                reg->max_tic = reg->slots[reg->count - 1].tic;
            }
        }
        break;
    }
	
    while (s_local_count > 0 && s_local_slots[s_local_count - 1].tic >= tic) {
        x_freeSaveSlot(&s_local_slots[s_local_count - 1]);
        --s_local_count;
    }

    s_iterPrevReg = -1;
    s_iterPrevSlot = -1;
    s_iterPrevRawSize = 0;
}

static int x_findBestIterSavepoint(int dest, int* outRegIdx, int* outSlotIdx) {
    int r, s;
    if (s_region_count <= 0)
        return 0;
    for (r = s_region_count - 1; r >= 0; --r) {
        xSaveRegion_t* reg = s_regions[r];
        if (!reg || reg->count <= 0 || reg->min_tic > dest) continue;
        for (s = reg->count - 1; s >= 0; --s) {
            if (reg->slots[s].tic <= dest) {
                if (outRegIdx) *outRegIdx = r;
                if (outSlotIdx) *outSlotIdx = s;
                return 1;
            }
        }
    }
    return 0;
}

static int x_getSavepointIndex(int dest) {
    int index = -1;
    int savetic = 0;
    int map = gamemap;

    if (map > MAXSSP - 1)
        map = MAXSSP - 1;

    if (savepoints[0].save && savepoints[0].tic <= dest) {
        index = 0;
        savetic = savepoints[0].tic;
    }

    for (; map > 0; --map) {
        if (savetic <= savepoints[map].tic && savepoints[map].tic <= dest) {
            index = map;
            break;
        }
    }
    return index;
}

static int x_findBestLocalSavepoint(int dest) {
    int i;
    if (s_local_count <= 0)
        return -1;
    for (i = s_local_count - 1; i >= 0; --i) {
        if (s_local_slots[i].save && s_local_slots[i].tic <= dest) {
            return i;
        }
    }
    return -1;
}

int x_getCoarseSavepointTic(int dest) {
    int bestTic = 0;
    int baseIdx = x_getSavepointIndex(dest);
    if (baseIdx >= 0 && savepoints[baseIdx].tic > bestTic) {
        bestTic = savepoints[baseIdx].tic;
    }
    int rIdx = -1, sIdx = -1;
    if (x_findBestIterSavepoint(dest, &rIdx, &sIdx)) {
        int t = s_regions[rIdx]->slots[sIdx].tic;
        if (t > bestTic) bestTic = t;
    }
    return bestTic;
}

int x_getSavepointTic(int dest) {
    int bestTic = x_getCoarseSavepointTic(dest);
    int localIdx = x_findBestLocalSavepoint(dest);
    if (localIdx >= 0 && s_local_slots[localIdx].tic > bestTic) {
        bestTic = s_local_slots[localIdx].tic;
    }
    return bestTic;
}

/* exclude the highest savepoint so tail edits don't invalidate exported files
 * tailor-made for me actually lol */
static int x_computeExportCutoffTic(void) {
    int highest = 0;
    if (s_region_count > 0 && s_regions[s_region_count - 1] &&
        s_regions[s_region_count - 1]->max_tic > highest) {
        highest = s_regions[s_region_count - 1]->max_tic;
    }
    if (savepoints[0].save && savepoints[0].tic > highest) {
        highest = savepoints[0].tic;
    }
    return highest;
}

int x_getMaxExportableSavepointTic(void) {
    int cutoff = x_computeExportCutoffTic();
    int maxTic = 0;
    int i, r, s;

    for (i = 0; i < MAXSSP; ++i) {
        if (savepoints[i].save && (cutoff == 0 || savepoints[i].tic < cutoff)) {
            if (savepoints[i].tic > maxTic) maxTic = savepoints[i].tic;
        }
    }
    for (r = 0; r < s_region_count; ++r) {
        xSaveRegion_t* reg = s_regions[r];
        if (!reg) continue;
        for (s = 0; s < reg->count; ++s) {
            if (reg->slots[s].tic < cutoff && reg->slots[s].tic > maxTic) {
                maxTic = reg->slots[s].tic;
            }
        }
    }
    return maxTic;
}

static int x_writeSlotToFile(FILE* f, int slotIndex, const xSavepoint_t* sp, const byte* payload) {
    xLdspSlotHeader_t sh;
    memset(&sh, 0, sizeof(sh));
    sh.slot_index = slotIndex;
    sh.tic        = sp->tic;
    sh.lmp_tic    = sp->lmp_tic;
    sh.map        = sp->map;
    sh.comp_size  = (uint32_t)sp->comp_size;
    sh.raw_size   = (uint32_t)sp->raw_size;
    sh.is_delta   = sp->is_delta;

    if (fwrite(&sh, sizeof(sh), 1, f) != 1) return 0;
    if (sp->comp_size > 0 && fwrite(payload, 1, sp->comp_size, f) != sp->comp_size) return 0;
    return 1;
}

int x_exportSavepoints(const char* filepath, uint64_t hashLo, uint64_t hashHi, int maxTic) {
    if (!filepath || filepath[0] == '\0' || maxTic <= 0) return 0;

    int cutoff = x_computeExportCutoffTic();
    int mapCount = 0, iterCount = 0;
    int i, r, s;

    for (i = 0; i < MAXSSP; ++i) {
        if (savepoints[i].save && savepoints[i].comp_size > 0 &&
            (cutoff == 0 || savepoints[i].tic < cutoff)) {
            ++mapCount;
        }
    }
    for (r = 0; r < s_region_count; ++r) {
        xSaveRegion_t* reg = s_regions[r];
        if (!reg) continue;
        for (s = 0; s < reg->count; ++s) {
            if (reg->slots[s].comp_size > 0 && reg->slots[s].tic < cutoff) {
                ++iterCount;
            }
        }
    }

    if (mapCount + iterCount == 0) return 0;

    FILE* f = fopen(filepath, "wb");
    if (!f) return 0;

    xLdspHeader_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, LDSP_MAGIC, LDSP_MAGIC_LEN);
    hdr.version      = LDSP_VERSION;
    hdr.compat_level = compatibility_level;
    hdr.max_tic      = maxTic;
    hdr.hash_lo      = hashLo;
    hdr.hash_hi      = hashHi;
    hdr.map_count    = mapCount;
    hdr.iter_count   = iterCount;

    if (fwrite(&hdr, sizeof(hdr), 1, f) != 1) { fclose(f); return 0; }

    for (i = 0; i < MAXSSP; ++i) {
        if (savepoints[i].save && savepoints[i].comp_size > 0 &&
            (cutoff == 0 || savepoints[i].tic < cutoff)) {
            if (!x_writeSlotToFile(f, i, &savepoints[i], savepoints[i].save)) { fclose(f); return 0; }
        }
    }

    /* stream both resident and spilled regions into unified ldsp file */
    byte* tmpBuf = NULL;
    size_t tmpCap = 0;

    for (r = 0; r < s_region_count; ++r) {
        xSaveRegion_t* reg = s_regions[r];
        if (!reg || reg->count <= 0) continue;

        FILE* rf = NULL;
        if (reg->on_disk) {
            rf = fopen(reg->temp_path, "rb");
            if (!rf) { free(tmpBuf); fclose(f); return 0; }
        }

        for (s = 0; s < reg->count; ++s) {
            const xSavepoint_t* sp = &reg->slots[s];
            const byte* payload = sp->save;
            if (reg->on_disk) {
                if (sp->comp_size > tmpCap) {
                    byte* grown = (byte*)realloc(tmpBuf, sp->comp_size);
                    if (!grown) { free(tmpBuf); fclose(rf); fclose(f); return 0; }
                    tmpBuf = grown;
                    tmpCap = sp->comp_size;
                }
                if (fread(tmpBuf, 1, sp->comp_size, rf) != sp->comp_size) {
                    free(tmpBuf); fclose(rf); fclose(f); return 0;
                }
                payload = tmpBuf;
            }
            if (sp->comp_size > 0 && sp->tic < cutoff) {
                if (!payload || !x_writeSlotToFile(f, 0, sp, payload)) {
                    free(tmpBuf); if (rf) fclose(rf); fclose(f); return 0;
                }
            }
        }
        if (rf) fclose(rf);
    }

    free(tmpBuf);
    fclose(f);
    return 1;
}

static int x_readSlotFromFile(FILE* f, xSavepoint_t* dst, int* outSlotIndex) {
    xLdspSlotHeader_t sh;
    if (fread(&sh, sizeof(sh), 1, f) != 1) return 0;
    if (sh.comp_size == 0 || sh.comp_size > LDSP_MAX_COMP_BYTES) return 0;
    if (sh.raw_size == 0 || sh.raw_size > (uint32_t)LZ4_MAX_INPUT_SIZE) return 0;
    if (sh.tic < 0) return 0;

    byte* buf = (byte*)malloc(sh.comp_size);
    if (!buf) return 0;
    if (fread(buf, 1, sh.comp_size, f) != sh.comp_size) {
        free(buf);
        return 0;
    }

    dst->tic       = sh.tic;
    dst->lmp_tic   = sh.lmp_tic;
    dst->map       = sh.map;
    dst->save      = buf;
    dst->comp_size = sh.comp_size;
    dst->raw_size  = sh.raw_size;
    dst->is_delta  = sh.is_delta ? 1 : 0;
    if (outSlotIndex) *outSlotIndex = sh.slot_index;
    return 1;
}

int x_importSavepoints(const char* filepath,
                       int (*verifyHashFn)(int maxTic, uint64_t fileHashLo, uint64_t fileHashHi),
                       char* errBuf, size_t errBufSize) {
    if (errBuf && errBufSize > 0) errBuf[0] = '\0';
    if (!filepath || filepath[0] == '\0' || !verifyHashFn) {
        if (errBuf && errBufSize > 0) snprintf(errBuf, errBufSize, "Invalid arguments.");
        return 0;
    }

    FILE* f = fopen(filepath, "rb");
    if (!f) {
        if (errBuf && errBufSize > 0) snprintf(errBuf, errBufSize, "Failed to open savepoint file.");
        return 0;
    }

    xLdspHeader_t hdr;
    if (fread(&hdr, sizeof(hdr), 1, f) != 1 ||
        memcmp(hdr.magic, LDSP_MAGIC, LDSP_MAGIC_LEN) != 0 ||
        hdr.version != LDSP_VERSION) {
        fclose(f);
        if (errBuf && errBufSize > 0) snprintf(errBuf, errBufSize, "Not a valid LDRE v2 savepoint file.");
        return 0;
    }

    if (hdr.compat_level != compatibility_level ||
        hdr.max_tic <= 0 ||
        !verifyHashFn(hdr.max_tic, hdr.hash_lo, hdr.hash_hi)) {
        fclose(f);
        if (errBuf && errBufSize > 0) snprintf(errBuf, errBufSize, "Savepoint file is invalid for the current demo.");
        return 0;
    }

    int maxTotalIter = XDRE_MAX_REGIONS * XDRE_REGION_SLOTS;
    if (hdr.map_count < 0 || hdr.map_count > MAXSSP ||
        hdr.iter_count < 0 || hdr.iter_count > maxTotalIter) {
        fclose(f);
        if (errBuf && errBufSize > 0) snprintf(errBuf, errBufSize, "Corrupt savepoint counts in file.");
        return 0;
    }

    xSavepoint_t* tmpMap = (xSavepoint_t*)calloc(MAXSSP, sizeof(xSavepoint_t));
    if (!tmpMap) {
        fclose(f);
        if (errBuf && errBufSize > 0) snprintf(errBuf, errBufSize, "Out of memory.");
        return 0;
    }

    int ok = 1;
    int i;
    for (i = 0; i < hdr.map_count && ok; ++i) {
        xSavepoint_t sp;
        int idx = -1;
        memset(&sp, 0, sizeof(sp));
        if (!x_readSlotFromFile(f, &sp, &idx) || idx < 0 || idx >= MAXSSP) {
            free(sp.save);
            ok = 0;
            break;
        }
        if (tmpMap[idx].save) free(tmpMap[idx].save);
        tmpMap[idx] = sp;
    }

    if (!ok) {
        for (i = 0; i < MAXSSP; ++i) free(tmpMap[i].save);
        free(tmpMap);
        fclose(f);
        if (errBuf && errBufSize > 0) snprintf(errBuf, errBufSize, "Corrupt or truncated savepoint file.");
        return 0;
    }

    /* commit map savepoints and stream iterative savepoints into regions (auto spilling > 3 gb) */
    x_clearUserSavepoint();
    x_clearMapSavepoints();
    memcpy(savepoints, tmpMap, sizeof(xSavepoint_t) * MAXSSP);
    free(tmpMap);

    for (i = 0; i < hdr.iter_count; ++i) {
        xSavepoint_t sp;
        memset(&sp, 0, sizeof(sp));
        if (!x_readSlotFromFile(f, &sp, NULL)) {
            ok = 0;
            break;
        }

        if (s_region_count == 0 || s_regions[s_region_count - 1]->count >= XDRE_REGION_SLOTS) {
            if (s_region_count >= XDRE_MAX_REGIONS) {
                free(sp.save);
                break;
            }
            xSaveRegion_t* nr = (xSaveRegion_t*)calloc(1, sizeof(xSaveRegion_t));
            if (!nr) { free(sp.save); ok = 0; break; }
            nr->region_id = s_next_region_id++;
            nr->min_tic = sp.tic;
            nr->max_tic = sp.tic;
            nr->last_use = ++s_region_lru_clock;
            s_regions[s_region_count++] = nr;
        }

        int curRegIdx = s_region_count - 1;
        xSaveRegion_t* reg = s_regions[curRegIdx];
        if (reg->count == 0 && sp.is_delta) {
            free(sp.save);
            ok = 0;
            break;
        }
        reg->slots[reg->count++] = sp;
        reg->max_tic = sp.tic;
        reg->comp_bytes += sp.comp_size;
        reg->last_use = ++s_region_lru_clock;
        s_resident_bytes += sp.comp_size;

        if (s_resident_bytes > XDRE_SAVE_RAM_BUDGET) {
            x_enforceRamBudget(curRegIdx);
        }
    }

    fclose(f);

    if (!ok) {
        x_clearUserSavepoint();
        x_clearMapSavepoints();
        if (errBuf && errBufSize > 0) snprintf(errBuf, errBufSize, "Corrupt or truncated savepoint file.");
        return 0;
    }

    s_cachedMapSlot = -1;
    s_cachedMapTic = 0;
    return 1;
}

static size_t x_serializeCurrentState(byte** outBuf) {
    int i;
    int tic_diff;
    if (!s_serRawBuf) {
        s_serRawBuf = (byte*)malloc(XDRE_INIT_SAVEGAMESIZE);
        if (!s_serRawBuf) return 0;
        s_serRawCap = XDRE_INIT_SAVEGAMESIZE;
    }

    P_SetSaveBuffer(s_serRawBuf, (int)s_serRawCap);

    *save_p++ = (byte)compatibility_level;
    *save_p++ = (byte)gameskill;
    *save_p++ = (byte)gameepisode;
    *save_p++ = (byte)gamemap;

    for (i = 0; i < 4; ++i) {
        *save_p++ = (byte)playeringame[i];
    }
    *save_p++ = (byte)(netgame ? 1 : 0);
    *save_p++ = (byte)deathmatch;

    *save_p++ = (idmusnum > 0 && idmusnum < 255) ? (byte)idmusnum : 0;
    save_p = G_WriteOptions(save_p);

    memcpy(save_p, &leveltime, sizeof(leveltime));
    save_p += sizeof(leveltime);

    memcpy(save_p, &totalleveltimes, sizeof(totalleveltimes));
    save_p += sizeof(totalleveltimes);

    tic_diff = gametic - basetic;
    memcpy(save_p, &tic_diff, sizeof(tic_diff));
    save_p += sizeof(tic_diff);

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

    CheckSaveGame(1);
    *save_p++ = 0xe6;

    size_t rawSize = (size_t)(save_p - savebuffer);
    s_serRawBuf = savebuffer;
    if (rawSize > s_serRawCap) {
        s_serRawCap = rawSize;
    }
    *outBuf = s_serRawBuf;
    save_p = savebuffer = NULL;
    return rawSize;
}

static int x_storeCompressedSlot(xSavepoint_t* slot, const byte* payload, size_t rawSize, int isDelta) {
    if (!slot || !payload || rawSize == 0 || rawSize > (size_t)LZ4_MAX_INPUT_SIZE) return 0;

    int bound = LZ4_compressBound((int)rawSize);
    if (bound <= 0) return 0;

    if ((size_t)bound > s_compScratchCap) {
        byte* grown = (byte*)realloc(s_compScratchBuf, (size_t)bound);
        if (!grown) return 0;
        s_compScratchBuf = grown;
        s_compScratchCap = (size_t)bound;
    }
    if (!s_lz4State) {
        s_lz4State = malloc((size_t)LZ4_sizeofState());
        if (!s_lz4State) return 0;
    }

    int accel = isDelta ? 2 : 1;
    int compLen = LZ4_compress_fast_extState(s_lz4State, (const char*)payload, (char*)s_compScratchBuf,
                                             (int)rawSize, bound, accel);
    if (compLen <= 0) return 0;

    byte* compBuf = (byte*)malloc((size_t)compLen);
    if (!compBuf) return 0;
    memcpy(compBuf, s_compScratchBuf, (size_t)compLen);

    x_freeSaveSlot(slot);
    slot->save = compBuf;
    slot->comp_size = (size_t)compLen;
    slot->raw_size = rawSize;
    slot->is_delta = isDelta;
    return 1;
}

static void x_xorBuffers(byte* dst, const byte* a, const byte* b, size_t aLen, size_t bLen) {
    size_t common = (aLen < bLen) ? aLen : bLen;
    size_t i = 0;
#ifdef __AVX2__
    for (; i + 32 <= common; i += 32) {
        __m256i va = _mm256_loadu_si256((const __m256i*)(a + i));
        __m256i vb = _mm256_loadu_si256((const __m256i*)(b + i));
        _mm256_storeu_si256((__m256i*)(dst + i), _mm256_xor_si256(va, vb));
    }
#endif
    for (; i + sizeof(uint64_t) <= common; i += sizeof(uint64_t)) {
        uint64_t va, vb, vx;
        memcpy(&va, a + i, sizeof(uint64_t));
        memcpy(&vb, b + i, sizeof(uint64_t));
        vx = va ^ vb;
        memcpy(dst + i, &vx, sizeof(uint64_t));
    }
    for (; i < common; ++i) {
        dst[i] = a[i] ^ b[i];
    }
    if (aLen > common) {
        memcpy(dst + common, a + common, aLen - common);
    }
}

/* reconstruct reg->slots[targetSlot] into s_loadRawBuf
 * works for both ram-resident and disk spilled regions (direct fseek on spilled regions) */
static int x_reconstructRegionSlot(int regIdx, int targetSlot, byte** outRaw, size_t* outSize) {
    if (regIdx < 0 || regIdx >= s_region_count) return 0;
    xSaveRegion_t* reg = s_regions[regIdx];
    if (!reg || targetSlot < 0 || targetSlot >= reg->count) return 0;

    int startSlot = targetSlot;
    while (startSlot > 0 && reg->slots[startSlot].is_delta) {
        --startSlot;
    }
    if (reg->slots[startSlot].is_delta) return 0;

    size_t maxRaw = 0;
    size_t maxComp = 0;
    int k;
    for (k = startSlot; k <= targetSlot; ++k) {
        if (reg->slots[k].raw_size > maxRaw) maxRaw = reg->slots[k].raw_size;
        if (reg->slots[k].comp_size > maxComp) maxComp = reg->slots[k].comp_size;
    }
    if (maxRaw == 0 || maxComp == 0) return 0;

    if (maxRaw > s_loadRawCap) {
        byte* grown = (byte*)realloc(s_loadRawBuf, maxRaw);
        if (!grown) return 0;
        s_loadRawBuf = grown;
        s_loadRawCap = maxRaw;
    }
    if (maxRaw > s_scratchXorCap) {
        byte* grown = (byte*)realloc(s_scratchXor, maxRaw);
        if (!grown) return 0;
        s_scratchXor = grown;
        s_scratchXorCap = maxRaw;
    }

    FILE* rf = NULL;
    if (reg->on_disk) {
        if (reg->temp_path[0] == '\0') return 0;
        if (maxComp > s_compScratchCap) {
            byte* grown = (byte*)realloc(s_compScratchBuf, maxComp);
            if (!grown) return 0;
            s_compScratchBuf = grown;
            s_compScratchCap = maxComp;
        }
        rf = fopen(reg->temp_path, "rb");
        if (!rf) return 0;
#ifdef _WIN32
        if (_fseeki64(rf, (__int64)reg->slots[startSlot].disk_offset, SEEK_SET) != 0) {
            fclose(rf);
            return 0;
        }
#else
        if (fseeko(rf, (off_t)reg->slots[startSlot].disk_offset, SEEK_SET) != 0) {
            fclose(rf);
            return 0;
        }
#endif
    }

    const byte* baseComp = reg->slots[startSlot].save;
    if (reg->on_disk) {
        if (fread(s_compScratchBuf, 1, reg->slots[startSlot].comp_size, rf) != reg->slots[startSlot].comp_size) {
            fclose(rf);
            return 0;
        }
        baseComp = s_compScratchBuf;
    }
    if (!baseComp) { if (rf) fclose(rf); return 0; }

    int destLen = LZ4_decompress_safe((const char*)baseComp, (char*)s_loadRawBuf,
                                      (int)reg->slots[startSlot].comp_size, (int)reg->slots[startSlot].raw_size);
    if (destLen != (int)reg->slots[startSlot].raw_size) {
        if (rf) fclose(rf);
        return 0;
    }
    size_t curLen = (size_t)destLen;

    for (k = startSlot + 1; k <= targetSlot; ++k) {
        const xSavepoint_t* ds = &reg->slots[k];
        const byte* slotComp = ds->save;
        if (reg->on_disk) {
            if (fread(s_compScratchBuf, 1, ds->comp_size, rf) != ds->comp_size) {
                fclose(rf);
                return 0;
            }
            slotComp = s_compScratchBuf;
        }
        if (!slotComp) { if (rf) fclose(rf); return 0; }

        int dLen = LZ4_decompress_safe((const char*)slotComp, (char*)s_scratchXor,
                                       (int)ds->comp_size, (int)ds->raw_size);
        if (dLen != (int)ds->raw_size) {
            if (rf) fclose(rf);
            return 0;
        }

        if (ds->is_delta) {
            x_xorBuffers(s_loadRawBuf, s_scratchXor, s_loadRawBuf, ds->raw_size, curLen);
        } else {
            memcpy(s_loadRawBuf, s_scratchXor, ds->raw_size);
        }
        curLen = ds->raw_size;
    }

    if (rf) fclose(rf);
    reg->last_use = ++s_region_lru_clock;
    *outRaw = s_loadRawBuf;
    *outSize = curLen;
    return 1;
}

int x_setSavepoint(int isUserSave) {
    int map = gamemap;
    byte* rawBuf = NULL;
    size_t rawSize = 0;

    if ((savepoints_paused && isUserSave != 1) ||
        gamestate != GS_LEVEL || gameaction != ga_nothing || !players[consoleplayer].mo) {
        save_p = savebuffer = NULL;
        return 1;
    }

    /* fine 20 tic local cache (ram only) */
    if (isUserSave == 2) {
        /* annex previous window if we jumped to a different tic region */
        if (s_local_count > 0) {
            int firstTic = s_local_slots[0].tic;
            int lastTic  = s_local_slots[s_local_count - 1].tic;
            if (gametic < firstTic || (gametic - lastTic) > iter_anchor_interval ||
                s_local_slots[s_local_count - 1].map != gamemap) {
                x_clearLocalSavepoints();
            } else {
                while (s_local_count > 0 && s_local_slots[s_local_count - 1].tic >= gametic) {
                    x_freeSaveSlot(&s_local_slots[s_local_count - 1]);
                    --s_local_count;
                }
            }
        }
        rawSize = x_serializeCurrentState(&rawBuf);
        if (!rawBuf || rawSize == 0) return 1;

        if (s_local_count >= s_local_slot_limit) {
            int drop = (s_local_count - s_local_slot_limit) + 1;
            int keep = s_local_count - drop;
            int k;
            for (k = 0; k < drop; ++k) {
                x_freeSaveSlot(&s_local_slots[k]);
            }
            if (keep > 0) {
                memmove(&s_local_slots[0], &s_local_slots[drop],
                        sizeof(xSavepoint_t) * (size_t)keep);
            }
            memset(&s_local_slots[keep], 0, sizeof(xSavepoint_t) * (size_t)drop);
            s_local_count = keep;
        }

        xSavepoint_t* sp = &s_local_slots[s_local_count];
        memset(sp, 0, sizeof(*sp));
        if (!x_storeCompressedSlot(sp, rawBuf, rawSize, 0)) {
            return 1;
        }
        sp->tic = gametic;
        sp->map = gamemap;
        s_local_count++;
        return 0;
    }

    if (map < 0)
        map = 0;
    else if (map >= MAXSSP)
        map = MAXSSP - 1;

    /* level-start checkpoints always live in savepoints[1..99] */
    if (leveltime == 1 && isUserSave == 0) {
        rawSize = x_serializeCurrentState(&rawBuf);
        if (!rawBuf || rawSize == 0) return 1;

        if (!x_storeCompressedSlot(&savepoints[map], rawBuf, rawSize, 0)) {
            return 1;
        }
        savepoints[map].tic = gametic;
        {
            extern unsigned int x_getCurrentLmpTic(void);
            savepoints[map].lmp_tic = (int)x_getCurrentLmpTic();
        }
        return 0;
    }

    /* region based intraregion xor delta + lz4 keyframes */
    if (isUserSave == 0) {
        if (s_region_count > 0 && s_regions[s_region_count - 1]->max_tic >= gametic) {
            x_invalidateSavepointsFrom(gametic);
        }

        rawSize = x_serializeCurrentState(&rawBuf);
        if (!rawBuf || rawSize == 0) return 1;

        if (s_region_count == 0 || s_regions[s_region_count - 1]->count >= XDRE_REGION_SLOTS) {
            if (s_region_count >= XDRE_MAX_REGIONS) {
                /* drop oldest region if even 131,072 savepoints is exceeded */
                x_freeRegion(s_regions[0]);
                memmove(&s_regions[0], &s_regions[1], sizeof(xSaveRegion_t*) * (size_t)(s_region_count - 1));
                s_regions[s_region_count - 1] = NULL;
                s_region_count--;
            }
            xSaveRegion_t* nr = (xSaveRegion_t*)calloc(1, sizeof(xSaveRegion_t));
            if (!nr) return 1;
            nr->region_id = s_next_region_id++;
            nr->min_tic = gametic;
            nr->max_tic = gametic;
            nr->last_use = ++s_region_lru_clock;
            s_regions[s_region_count++] = nr;
        }

        int curRegIdx = s_region_count - 1;
        xSaveRegion_t* reg = s_regions[curRegIdx];
        if (reg->on_disk && !x_loadRegionFromDisk(curRegIdx)) {
            return 1;
        }
        if (reg->disk_valid) {
            x_deleteRegionTempFile(reg);
        }

        int slotIdx = reg->count;
        int makeDelta = (slotIdx > 0 &&
                         (slotIdx % ITER_KEYFRAME_STRIDE) != 0 &&
                         reg->slots[slotIdx - 1].map == gamemap);

        if (makeDelta && (s_iterPrevReg != curRegIdx || s_iterPrevSlot != slotIdx - 1)) {
            byte* prevPtr = NULL;
            size_t prevLen = 0;
            if (x_reconstructRegionSlot(curRegIdx, slotIdx - 1, &prevPtr, &prevLen) && prevPtr && prevLen > 0) {
                if (prevLen > s_iterPrevRawCap) {
                    byte* grown = (byte*)realloc(s_iterPrevRaw, prevLen);
                    if (grown) { s_iterPrevRaw = grown; s_iterPrevRawCap = prevLen; }
                }
                if (s_iterPrevRaw && s_iterPrevRawCap >= prevLen) {
                    memcpy(s_iterPrevRaw, prevPtr, prevLen);
                    s_iterPrevRawSize = prevLen;
                    s_iterPrevReg = curRegIdx;
                    s_iterPrevSlot = slotIdx - 1;
                } else {
                    makeDelta = 0;
                }
            } else {
                makeDelta = 0;
            }
        }

        const byte* compressSrc = rawBuf;
        int isDelta = 0;
        if (makeDelta && s_iterPrevRaw && s_iterPrevRawSize > 0) {
            if (rawSize > s_scratchXorCap) {
                byte* grown = (byte*)realloc(s_scratchXor, rawSize);
                if (grown) { s_scratchXor = grown; s_scratchXorCap = rawSize; }
            }
            if (s_scratchXor && s_scratchXorCap >= rawSize) {
                x_xorBuffers(s_scratchXor, rawBuf, s_iterPrevRaw, rawSize, s_iterPrevRawSize);
                compressSrc = s_scratchXor;
                isDelta = 1;
            }
        }

        xSavepoint_t* sp = &reg->slots[slotIdx];
        memset(sp, 0, sizeof(*sp));
        if (!x_storeCompressedSlot(sp, compressSrc, rawSize, isDelta)) {
            return 1;
        }
        sp->tic = gametic;
        sp->map = gamemap;
        reg->count++;
        reg->max_tic = gametic;
        reg->comp_bytes += sp->comp_size;
        reg->last_use = ++s_region_lru_clock;
        s_resident_bytes += sp->comp_size;

        if (rawSize > s_iterPrevRawCap) {
            byte* grown = (byte*)realloc(s_iterPrevRaw, rawSize);
            if (grown) { s_iterPrevRaw = grown; s_iterPrevRawCap = rawSize; }
        }
        if (s_iterPrevRaw && s_iterPrevRawCap >= rawSize) {
            memcpy(s_iterPrevRaw, rawBuf, rawSize);
            s_iterPrevRawSize = rawSize;
            s_iterPrevReg = curRegIdx;
            s_iterPrevSlot = slotIdx;
        }

        if (s_resident_bytes > XDRE_SAVE_RAM_BUDGET) {
            x_enforceRamBudget(curRegIdx);
        }
        return 0;
    }

    /* standard single-slot user / auto savepoint in savepoints[0] */
    rawSize = x_serializeCurrentState(&rawBuf);
    if (!rawBuf || rawSize == 0) return 1;

    if (!x_storeCompressedSlot(&savepoints[0], rawBuf, rawSize, 0)) {
        return 1;
    }
    savepoints[0].tic = gametic;
    return 0;
}

int x_loadSavepoint(int dest) {
    int i;
    int map;
    int regIdx = -1, slotIdx = -1;
    int useIter = 0;
    int loadedTic = 0;
    byte* rawBuf = NULL;
    size_t rawSize = 0;
    byte *src;
    int saved_idmus;
    int tic_diff;
    dboolean saved_playeringame[MAX_MAXPLAYERS];

    map = x_getSavepointIndex(dest);
    int hasIter  = x_findBestIterSavepoint(dest, &regIdx, &slotIdx);
    int localIdx = x_findBestLocalSavepoint(dest);

    int mapTic   = (map >= 0 && savepoints[map].save) ? savepoints[map].tic : -1;
    int iterTic  = hasIter ? s_regions[regIdx]->slots[slotIdx].tic : -1;
    int localTic = (localIdx >= 0 && s_local_slots[localIdx].save) ? s_local_slots[localIdx].tic : -1;

    if (localTic >= iterTic && localTic >= mapTic && localIdx >= 0) {
        const xSavepoint_t* lsp = &s_local_slots[localIdx];
        if (lsp->raw_size > s_loadRawCap) {
            byte* grown = (byte*)realloc(s_loadRawBuf, lsp->raw_size);
            if (grown) { s_loadRawBuf = grown; s_loadRawCap = lsp->raw_size; }
        }
        if (s_loadRawBuf && s_loadRawCap >= lsp->raw_size) {
            int destLen = LZ4_decompress_safe((const char*)lsp->save, (char*)s_loadRawBuf,
                                              (int)lsp->comp_size, (int)lsp->raw_size);
            if (destLen == (int)lsp->raw_size) {
                useIter = 1;
                loadedTic = localTic;
                rawBuf = s_loadRawBuf;
                rawSize = (size_t)destLen;
            }
        }
    }

    if (!useIter && iterTic >= mapTic && hasIter) {
        if (x_reconstructRegionSlot(regIdx, slotIdx, &rawBuf, &rawSize) &&
            rawBuf && rawSize > 0) {
            useIter = 1;
            loadedTic = iterTic;
        }
    }

    if (!useIter) {
        if (map < 0 || map >= MAXSSP || !savepoints[map].save) {
            save_p = savebuffer = NULL;
            return 1;
        }
        loadedTic = savepoints[map].tic;
        if (s_cachedMapSlot == map && s_cachedMapTic == loadedTic &&
            s_loadRawBuf && s_loadRawCap >= savepoints[map].raw_size) {
            rawBuf = s_loadRawBuf;
            rawSize = savepoints[map].raw_size;
        } else {
            if (savepoints[map].raw_size > s_loadRawCap) {
                byte* grown = (byte*)realloc(s_loadRawBuf, savepoints[map].raw_size);
                if (!grown) {
                    save_p = savebuffer = NULL;
                    return 1;
                }
                s_loadRawBuf = grown;
                s_loadRawCap = savepoints[map].raw_size;
            }
            int destLen = LZ4_decompress_safe((const char*)savepoints[map].save, (char*)s_loadRawBuf,
                                              (int)savepoints[map].comp_size, (int)savepoints[map].raw_size);
            if (destLen != (int)savepoints[map].raw_size) {
                s_cachedMapSlot = -1;
                s_cachedMapTic = 0;
                save_p = savebuffer = NULL;
                return 1;
            }
            s_cachedMapSlot = map;
            s_cachedMapTic = loadedTic;
            rawBuf = s_loadRawBuf;
            rawSize = (size_t)destLen;
        }
    } else {
        s_cachedMapSlot = -1;
        s_cachedMapTic = 0;
    }

    /* read params from reconstructed savebuffer header */
    src = rawBuf;

    int prev_compat  = compatibility_level;
    int prev_skill   = gameskill;
    int prev_episode = gameepisode;
    int prev_map     = gamemap;
    dboolean prev_netgame = netgame;
    int prev_deathmatch   = deathmatch;
    dboolean same_level_loaded = (sectors != NULL && lines != NULL);

    gametic = loadedTic;
    gameaction = ga_nothing;

    compatibility_level = *src++;
    gameskill   = *src++;
    gameepisode = *src++;
    gamemap     = *src++;

    /* read 4 players in game + multiplayer flags */
    for (i = 0; i < 4; ++i) {
        saved_playeringame[i] = *src++;
    }
    for (i = 4; i < g_maxplayers; ++i) {
        saved_playeringame[i] = 0;
    }
    dboolean saved_netgame = (*src++ != 0);
    int saved_deathmatch   = *src++;

    same_level_loaded = same_level_loaded &&
        (prev_compat == compatibility_level &&
         prev_skill == gameskill &&
         prev_episode == gameepisode &&
         prev_map == gamemap &&
         prev_netgame == saved_netgame &&
         prev_deathmatch == saved_deathmatch);

    saved_idmus = *src++;
    if (saved_idmus == 0 || saved_idmus == 255)
        saved_idmus = -1;

    src = (byte *)G_ReadOptions(src);
    G_XDRE_SetDemoOptions(nomonsters, respawnparm, fastparm);

    /* restore player mask and netgame before G_InitNew so P_SetupLevel spawns the right players */
    for (i = 0; i < g_maxplayers; ++i) {
        playeringame[i] = saved_playeringame[i];
    }
    netgame = saved_netgame;
    deathmatch = saved_deathmatch;

    /* only reload static level geometry from wad when crossing maps;
     * within the same map, P_UnArchiveWorld + P_UnArchiveThinkers restore all dynamic state directly */
    if (!same_level_loaded) {
        idmusnum = -1;
        G_InitNew(gameskill, gameepisode, gamemap, false);
    } else {
        P_RemoveAllActiveCeilings();
        P_RemoveAllActivePlats();
        memset(buttonlist, 0, sizeof(buttonlist));
    }

    /* enforce ldre longtics */
    if (usedHeader) {
        longtics = x_longtics;
    }

    /* restore active player mask again before P_UnArchivePlayers */
    for (i = 0; i < g_maxplayers; ++i) {
        playeringame[i] = saved_playeringame[i];
    }
    netgame = saved_netgame;
    deathmatch = saved_deathmatch;

    /* neutralize screen wipe */
    wipegamestate = GS_LEVEL;

    /* restore music only on level change */
    if (!same_level_loaded && saved_idmus != -1) {
        idmusnum = saved_idmus;
        S_ChangeMusic(idmusnum, 1);
    }

    /* attach buffer w size */
    P_SetSaveBuffer(rawBuf, (int)rawSize);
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

    dsda_InitMessenger();
    x_syncPrevPlayerPos();
    R_ActivateSectorInterpolations();
    R_SmoothPlaying_Reset(NULL);

    RecalculateDrawnSubsectors();

    if (*save_p != 0xe6) {
        I_Error("x_loadSavepoint: Corrupt savepoint buffer (found 0x%02x, expected 0xe6)", *save_p);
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

void x_syncPrevPlayerPos(void) {
    int i;
    if (gamestate != GS_LEVEL) return;
    for (i = 0; i < 4; ++i) {
        if (playeringame[i] && players[i].mo) {
            players[i].mo->PrevX = players[i].mo->x;
            players[i].mo->PrevY = players[i].mo->y;
            players[i].mo->PrevZ = players[i].mo->z;
        }
    }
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
            owner->s_buf[i].friction      = sectors[i].friction;
            owner->s_buf[i].movefactor    = sectors[i].movefactor;
            owner->s_buf[i].special       = sectors[i].special;
            owner->s_buf[i].has_friction  = (sectors[i].flags & SECF_FRICTION) ? 1 : 0;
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

    /* complevel physics flags (0 = vanilla cl2/3/4) */
    owner->snap.compat_flags = SIM_COMPAT_NONE;
    if (!demo_compatibility) {
        owner->snap.compat_flags |= SIM_COMPAT_SLIDE_ANGLE_FIX;
    }
    if (!comp[comp_moveblock]) {
        owner->snap.compat_flags |= SIM_COMPAT_NEG_HALFSTEP;
    }
    if (mbf_features) {
        owner->snap.compat_flags |= SIM_COMPAT_UNSTUCK;
    }
    if (variable_friction && !compatibility) {
        owner->snap.compat_flags |= SIM_COMPAT_VAR_FRICTION;
    }
    if ((!demo_compatibility && !mbf21) || (mbf21 && skipblstart)) {
        owner->snap.compat_flags |= SIM_COMPAT_SKIP_BLSTART;
    }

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
