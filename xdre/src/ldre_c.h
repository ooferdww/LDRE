#ifndef __LDRE_C_H
#define __LDRE_C_H

#include "m_fixed.h"
#include "sim_move.h"

#ifdef __cplusplus
extern "C" {
#endif

extern int M_CheckParm(const char *check);

int playeringameGet(int plr);
void playeringameSet(int plr, int val);

void x_setLinedefCheck(int linedef);
void x_setSectorCheck(int sector);
void x_setThingCheck(int index);

int x_getRngIndex(void);
void x_setAngleType(int type);
unsigned int x_getAngle(short type);
double x_getXPos(void);
double x_getYPos(void);
double x_getZPos(void);
double x_getPrevXPos(void);
double x_getPrevYPos(void);
double x_getPrevZPos(void);
double x_getXMom(void);
double x_getYMom(void);

int x_GetCompatibility(void);
void x_SetCompatibility(int compatflags);
void x_getOptions(int options[]);
void x_changeOptions(int options[]);
void x_initHeader(unsigned char* demo_p);
int x_initSize(void);

void x_clearMapSavepoints(void);
void x_clearUserSavepoint(void);
void x_clearAllSavepoints(void);
void x_invalidateSavepointsFrom(int tic);
int x_getSavepointTic(int dest);
int x_getCoarseSavepointTic(int dest);
int x_setSavepoint(int isUserSave);
int x_loadSavepoint(int dest);
void x_setLocalSavepointSlots(int slots);
int x_getLocalSavepointSlots(void);
void x_setIterAnchorInterval(int tics);
int x_getIterAnchorInterval(void);
void x_setSavepointsPaused(int paused);
int x_getSavepointsPaused(void);
int x_getMaxExportableSavepointTic(void);
int x_exportSavepoints(const char* filepath, uint64_t hashLo, uint64_t hashHi, int maxTic);
int x_importSavepoints(const char* filepath,
                       int (*verifyHashFn)(int maxTic, uint64_t fileHashLo, uint64_t fileHashHi),
                       char* errBuf, size_t errBufSize);
void x_setSavepointSessionHash(uint64_t hash64);

void x_shutdown(void);
void x_initLongticsDefault(void);
int x_getLevelStartTic(void);

int x_getBlockmapGrid(void);
void x_setBlockmapGrid(int enabled);
int x_getThingHealth(void);
void x_setThingHealth(int enabled);
int x_getThingIndex(void);
void x_setThingIndex(int enabled);

typedef struct {
    int valid;
    int map;
    int leveltime;
    int32_t x_fixed;
    int32_t y_fixed;
    int32_t z_fixed;
    int32_t floorz_fixed;
    int32_t prev_x_fixed;
    int32_t prev_y_fixed;
    int32_t momx_fixed;
    int32_t momy_fixed;
    int32_t momz_fixed;
    int32_t pre_slide_momx_fixed;
    int32_t pre_slide_momy_fixed;
    uint32_t angle_bam;
    int is_airborne;
    int slide_count;
    int slide_line;
    double wall_angle_deg;
} xTelemetrySample_t;

void x_resetTelemetryTicCounters(void);
void x_syncPrevPlayerPos(void);
void x_getTelemetrySample(xTelemetrySample_t *out);

typedef struct {
    SimMapSnapshot snap;
    SimVertex*     v_buf;
    SimLine*       l_buf;
    SimSector*     s_buf;
    SimSubsector*  ss_buf;
    SimNode*       n_buf;
    int32_t*       bmap_buf;
    int32_t*       blump_buf;
    SimSolidThing* th_buf;
} xSimMapOwner_t;

int  x_buildSimMapSnapshot(xSimMapOwner_t* owner);
void x_freeSimMapSnapshot(xSimMapOwner_t* owner);
int  x_captureSimPlayerState(SimPlayerState* out);
void x_syncSimMapSectors(xSimMapOwner_t* owner);

#ifdef __cplusplus
}
#endif

#endif /* __LDRE_C_H */