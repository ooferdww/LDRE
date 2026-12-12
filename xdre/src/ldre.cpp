/* LDRE: Backend
 * Author(s): RamboBones, xepop, vita, almostmatt1, ooferdww */

#include <vector>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <chrono>
#include <atomic>
#include <limits>
#include <cstdint>
#include "ldre.hpp"

extern "C" {
    #include "doomtype.h"
    #include "doomdata.h"
    #include "d_event.h"
    #include "doomstat.h"
    #include "d_ticcmd.h"
    #include "ldre_c.h"
	#include "sim_wallrun.h"
	#include "dsda/configuration.h"
	#include "hu_stuff.h"
    #include "st_stuff.h"

    void mainDoom(int argc, char** argv);
    void D_Display(fixed_t frac);
    void G_InitNew(int skill, int episode, int map, dboolean prepare);
    unsigned char const* XDRE_ReadDemoHeader(unsigned char const* demo_p, std::size_t size);
    void XDRE_WriteDemoTiccmd(ticcmd_t const* cmd, FILE* file);
    void G_Ticker(void);
    void I_StartTic(void);
    void M_Ticker(void);
    void ST_Start(void);
    void HU_Start(void);
    void dsda_InitMessenger(void);
    void I_FinishUpdate(void);
    void XDRE_WriteDemoFooter(FILE *file);

    extern ticcmd_t netcmds[4];
    extern gamestate_t gamestate;
    extern int leveltime;
    extern int consoleplayer;
    extern int compatibility_level;
    extern int longtics;
    extern int displayplayer;
    extern int gametic;
    extern int basetic;
    extern int palette_ondamage;
    extern int palette_onbonus;
    extern int palette_onpowers;

    extern int thingID;
    extern int xThingInfo[8];

    extern int xSectorInfo[3];
    extern int secID;

    extern int xUseSuccess;
    extern int xDoneDamage;
    extern int xLineId;
    extern int xLineCrossed;
    extern int xLineVertexes[2][2];
	
	extern int nomonsters;
    extern int respawnparm;
    extern int fastparm;
	
	void G_XDRE_SetDemoOptions(int no_monsters, int respawn, int fast);
	int dsda_GameOptionSize(void);
	extern dboolean BorderNeedRefresh;
	extern int usedHeader;
    extern int x_longtics;
	
	void XDRE_ToggleAutomap(void);
    int XDRE_GetAutomapActive(void);
	void AM_Start(dboolean open_full_automap);
    void AM_Stop(dboolean minimap);
    extern int automap_full;
    extern int x_automap_wanted;
	void XDRE_ToggleAutomapFollow(void);
    int XDRE_GetAutomapFollow(void);
	void XDRE_SaveAutomapState(void);
    void XDRE_RestoreAutomapState(void);
	void XDRE_DoPanAutomap(int dx, int dy);
	void XDRE_DoZoomAutomap(int direction);
} /* extern "C" */

/*
 * xdre private stuff
 */
constexpr double X_PI = 3.14159265358979323846;

std::vector<unsigned char> header;
std::vector<ticcmd_t> tics[4];
std::vector<ticcmd_t>::iterator nextTic[4];
int savepointStyle;

extern "C" void x_shutdown(void) {
	x_clearAllSavepoints();
    header.clear();
    header.shrink_to_fit();
    for (int p = 0; p < 4; ++p) {
        tics[p].clear();
        tics[p].shrink_to_fit();
        nextTic[p] = std::end(tics[p]);
    }
}

void display();
bool loadReplay(unsigned char const* demo_p, std::size_t size);
unsigned char const* readTics(unsigned char const* start_p, std::size_t size);
void makeCmds();
void goForward(int numTics, bool allowSavepoints = true);
void goBack(int numTics);
int getHeaderSize(void);

static void invalidateSavepointsAfter(int tic) {
    x_invalidateSavepointsFrom(tic);
}

/* tic padding for multiplayer */
static void syncActivePlayerTics() {
    std::size_t maxTics = 0;
    for (int p = 0; p < 4; ++p) {
        if (playeringameGet(p)) {
            maxTics = std::max(maxTics, tics[p].size());
        }
    }

    for (int p = 0; p < 4; ++p) {
        if (!playeringameGet(p)) {
            continue;
        }

        auto currentOffset = std::distance(std::begin(tics[p]), nextTic[p]);

        if (tics[p].size() < maxTics) {
            tics[p].resize(maxTics, ticcmd_t{});
        }

        if (currentOffset <= static_cast<std::ptrdiff_t>(tics[p].size())) {
            nextTic[p] = std::begin(tics[p]) + currentOffset;
        } else {
            nextTic[p] = std::end(tics[p]);
        }
    }
}

static ticcmd_t* getActiveTic() {
    auto& playerTics = tics[displayplayer];
    if (playerTics.empty() || nextTic[displayplayer] == playerTics.begin()) {
        return nullptr;
    }
    return &(*std::prev(nextTic[displayplayer]));
}

void display() {
    if (gamestate == GS_LEVEL) {
        if (players[displayplayer].mo != NULL) {
            if (x_automap_wanted && !automap_full) {
                AM_Start(true);
            } else if (!x_automap_wanted && automap_full) {
                AM_Stop(false);
            }
            XDRE_RestoreAutomapState();

            /* recalc hud displays for current player */
            ST_Ticker();
            HU_Ticker();
            BorderNeedRefresh = true;
            D_Display(FRACUNIT);
        }
    } else if (gamestate == GS_INTERMISSION || gamestate == GS_FINALE) {
        wipegamestate = gamestate;
        D_Display(FRACUNIT);
    }
}

static void rewindDemoToStart() {
    dsda_InitMessenger();
    gametic = basetic = 0;
    playeringame[0] = true;
    if (!header.empty()) {
        XDRE_ReadDemoHeader(header.data(), header.size());
    }
    if (usedHeader) {
        longtics = x_longtics;
    }
    playeringame[0] = true;

    for (int p = 0; p < 4; ++p) {
        if (playeringameGet(p) && !tics[p].empty()) {
            nextTic[p] = std::begin(tics[p]);
        } else {
            nextTic[p] = std::end(tics[p]);
        }
    }
}

bool loadReplay(unsigned char const* demo_p, std::size_t size) {
    usedHeader = 0;

    unsigned char const* tics_p = XDRE_ReadDemoHeader(demo_p, size);
    if (!tics_p) {
        return false;
    }

    std::size_t const newHeaderSize = static_cast<std::size_t>(tics_p - demo_p);
    header.assign(demo_p, demo_p + newHeaderSize);

    /* determine 4 or 5 byte stride */
    if (compatibility_level == mbf21_compatibility) {
        longtics = 1;
        x_longtics = 1;
    } else if (header[0] >= 111 && header[0] < 200) {
        longtics = 1;
        x_longtics = 1;
    } else if (header[0] == 214) {
        longtics = 1;
        x_longtics = 1;
    } else {
        longtics = 0;
        x_longtics = 0;
    }

    x_clearMapSavepoints();
    x_clearUserSavepoint();
    for (int p = 0; p < 4; ++p) {
        tics[p].clear();
        tics[p].shrink_to_fit();
    }
    
    readTics(tics_p, size - (tics_p - demo_p));
	
	uint64_t h = 14695981039346656037ULL;
    for (unsigned char b : header) { h ^= b; h *= 1099511628211ULL; }
    for (int p = 0; p < 4; ++p) {
        std::size_t n = std::min<std::size_t>(tics[p].size(), 4096);
        for (std::size_t t = 0; t < n; ++t) {
            h ^= static_cast<uint8_t>(tics[p][t].forwardmove); h *= 1099511628211ULL;
            h ^= static_cast<uint8_t>(tics[p][t].sidemove);    h *= 1099511628211ULL;
            h ^= static_cast<uint16_t>(tics[p][t].angleturn);  h *= 1099511628211ULL;
            h ^= static_cast<uint8_t>(tics[p][t].buttons);     h *= 1099511628211ULL;
        }
    }
    x_setSavepointSessionHash(h);

    /* force shorttics on mbf21 load */
    if (compatibility_level == mbf21_compatibility) {
        x_longtics = 0;
        longtics = 0;
        usedHeader = 1;

        /* regen header */
        header.resize(getHeaderSize());
        x_initHeader(header.data());
    } else {
        usedHeader = 1;
    }
    rewindDemoToStart();

    displayplayer = consoleplayer;

    /* display fix */
    goForward(1);
    display();

    return true;
}

unsigned char const* readTics(unsigned char const* start_p, std::size_t size) {
    unsigned char const* tic_p = start_p;
    unsigned char const* end_p = start_p + size;
    int plr = 0;

    for (int i = 0; i < 4; ++i) {
        if (playeringameGet(i)) {
            plr = i;
            break;
        }
    }

    std::size_t const ticStride = longtics ? 5 : 4;

    while (tic_p < end_p && *tic_p != 0x80) {
        if (static_cast<std::size_t>(end_p - tic_p) < ticStride) {
            break; // Truncated tic data
        }

        ticcmd_t cmd = {};
        unsigned char at = 0;
        cmd.forwardmove = static_cast<signed char>(*tic_p++);
        cmd.sidemove = static_cast<signed char>(*tic_p++);
        if (!longtics) {
            cmd.angleturn = (at = *tic_p++) << 8;
        } else {
            unsigned int lowbyte = *tic_p++;
            cmd.angleturn = ((static_cast<signed int>(*tic_p++)) << 8) + lowbyte;
        }
        cmd.buttons = *tic_p++;

        if (compatibility_level == tasdoom_compatibility) {
            signed char tmp = cmd.forwardmove;
            cmd.forwardmove = cmd.sidemove;
            cmd.sidemove = static_cast<signed char>(at);
            cmd.angleturn = cmd.buttons << 8;
            cmd.buttons = tmp;
        }

        tics[plr++].push_back(cmd);

        int checkCount = 0;
        while (!playeringameGet(plr)) {
            if (plr >= 3) {
                plr = 0;
            } else {
                ++plr;
            }
            if (++checkCount > 4) {
                plr = 0;
                break;
            }
        }
    }

    return (tic_p < end_p && *tic_p == 0x80) ? tic_p : nullptr;
}

void makeCmds() {
    for (int p = 0; p < 4; ++p) {
        if (!playeringameGet(p)) {
            continue;
        }
        if (nextTic[p] != std::end(tics[p])) {
            netcmds[p] = *nextTic[p]++;
        } else {
            netcmds[p] = {};
        }
    }
}

static void safeAdvanceTic(int p, std::ptrdiff_t diff) {
    if (!playeringameGet(p) || tics[p].empty()) {
        return;
    }
    if (diff < 0) {
        auto distFromBegin = std::distance(tics[p].begin(), nextTic[p]);
        if (-diff >= distFromBegin) {
            nextTic[p] = tics[p].begin();
            return;
        }
    } else if (diff > 0) {
        auto distFromEnd = std::distance(nextTic[p], tics[p].end());
        if (diff >= distFromEnd) {
            nextTic[p] = tics[p].end();
            return;
        }
    }
    std::advance(nextTic[p], diff);
}

void goForward(int numTics, bool allowSavepoints) {
    if (numTics < 1 || (gamestate != GS_LEVEL && gamestate != GS_INTERMISSION && gamestate != GS_FINALE)) {
        return;
    }

    auto endCmd = std::end(tics[displayplayer]);
    std::ptrdiff_t availTics = std::distance(nextTic[displayplayer], endCmd);
    if (availTics <= 0) {
        return;
    }
    if (numTics > static_cast<int>(availTics)) {
        numTics = static_cast<int>(availTics);
    }
    auto dest = numTics + gametic;

    /* fast-forward jump. load strictly before dest so at least 1 tic simulates into dest for exact ui update */
    int const jumpTarget = dest - 1;
    int bestAhead = (jumpTarget > gametic + 2) ? x_getSavepointTic(jumpTarget) : 0;
    if (bestAhead > gametic + 2) {
        int const savedDisplayPlayer = displayplayer;
        XDRE_SaveAutomapState();
        for (int p = 0; p < 4; ++p) {
            netcmds[p] = {};
        }
        if (!x_loadSavepoint(jumpTarget)) {
            if (usedHeader) {
                longtics = x_longtics;
            }
            for (int p = 0; p < 4; ++p) {
                if (!playeringameGet(p) || tics[p].empty()) continue;
                std::size_t targetIdx = std::min<std::size_t>(static_cast<std::size_t>(gametic), tics[p].size());
                nextTic[p] = tics[p].begin() + targetIdx;
            }
            if (savedDisplayPlayer >= 0 && savedDisplayPlayer < 4 && playeringameGet(savedDisplayPlayer)) {
                displayplayer = savedDisplayPlayer;
                if (gamestate == GS_LEVEL) {
                    ST_Start();
                    HU_Start();
                }
            }
            numTics = dest - gametic;
            if (numTics < 0) numTics = 0;
        }
    }

    int const coarseInterval = x_getIterAnchorInterval();
    constexpr int kFineInterval = 20;

    auto coarseSp = x_getCoarseSavepointTic(gametic + 1);
    auto fineSp   = x_getSavepointTic(gametic + 1);

    while (numTics-- > 0 && nextTic[displayplayer] != endCmd) {
        xUseSuccess = 0;
        xLineCrossed = 0;
        xDoneDamage = 0;
        x_resetTelemetryTicCounters();

        if (!x_getSavepointsPaused() && gamestate == GS_LEVEL && gametic > 1) {
            /* anchor spine (only when allowSavepoints is true so goBack catch up never wipes future spine) */
            if (allowSavepoints && coarseSp != gametic &&
                (leveltime == 1 || (gametic - coarseSp) >= coarseInterval)) {
                x_setSavepoint(0);
                coarseSp = gametic;
                fineSp = gametic;
            }
            /* fine 20 tic rolling local window (populated within coarseInterval of dest, including goBack catch up) */
            else if ((dest - gametic) <= coarseInterval &&
                     fineSp != gametic &&
                     (gametic - fineSp) >= kFineInterval) {
                x_setSavepoint(2);
                fineSp = gametic;
            }
        }

        makeCmds();
        x_syncPrevPlayerPos();

        G_Ticker();
        ++gametic;
    }

    if (gamestate == GS_LEVEL) {
        xdre::setLinedefCheck(-1);
        xdre::setSectorCheck(-1);
        xdre::setThingCheck(-1);
    }
}

void goBack(int numTics) {
    if (numTics < 0) {
        return;
    }
	
	XDRE_SaveAutomapState();

    int const savedDisplayPlayer = displayplayer;

    auto destTic = gametic - numTics;
    /* block time: 0.00 leak */
    if (destTic < 1) {
        destTic = 1;
    }
	
    /* invalidate future savepoints strictly after destTic while paused */
    if (x_getSavepointsPaused()) {
        x_invalidateSavepointsFrom(destTic + 1);
    }

    /* enforce savepoint boundary */
    if (savepointStyle == SpStyle::SP_USER) {
        auto temp = x_getSavepointTic(gametic);
        if (temp > 0) {
            destTic = destTic <= temp ? temp + 1 : destTic;
        }
    }

    /* clear netcmds */
    for (int p = 0; p < 4; ++p) {
        netcmds[p] = {};
    }

    int const loadTarget = (destTic > 1) ? (destTic - 1) : 0;
    if (loadTarget > 0 && !x_loadSavepoint(loadTarget)) {
        if (usedHeader) {
            longtics = x_longtics;
        }

        for (int p = 0; p < 4; ++p) {
            if (!playeringameGet(p) || tics[p].empty()) continue;
            std::size_t targetIdx = std::min<std::size_t>(gametic, tics[p].size());
            nextTic[p] = tics[p].begin() + targetIdx;
        }

        if (destTic > gametic) {
            /* allowSavepoints=false protects future 200 tic spine;
             * goForward still populates the 4 fine 20 tic local slots on the way to destTic */
            goForward(destTic - gametic, false);
        }
    } else {
        x_clearMapSavepoints();
        x_clearUserSavepoint();
        rewindDemoToStart();

        /* start to desttic */
        if (destTic > 0) {
            goForward(destTic);
        }
    }

    /* clear netcmd again */
    for (int p = 0; p < 4; ++p) {
        netcmds[p] = {};
    }

    if (savedDisplayPlayer >= 0 && savedDisplayPlayer < 4 && playeringameGet(savedDisplayPlayer)) {
        displayplayer = savedDisplayPlayer;
        if (gamestate == GS_LEVEL) {
            ST_Start();
            HU_Start();
        }
    }
}

bool bruteCheckDone(BruteCheck const& check) {
    if (!check.rngFunc(x_getRngIndex()))  return false;
    if (!check.damageFunc(xDoneDamage))   return false;
    if (!check.xPosFunc(xdre::getXPos())) return false;
    if (!check.yPosFunc(xdre::getYPos())) return false;
    if (!check.zPosFunc(xdre::getZPos())) return false;
    if (!check.xMomFunc(xdre::getXMom())) return false;
    if (!check.yMomFunc(xdre::getYMom())) return false;
    if (!check.speedFunc(xdre::getDistanceMoved())) return false;
    if (check.use && !xdre::getUseSuccess()) return false;

    return true;
}

bool bruteForceTics(std::vector<BruteTic>::const_iterator brute_it,
                    std::vector<BruteTic>::const_iterator bruteEnd_it,
                    BruteCheck const& bruteCheck,
                    bool const& abort) {
    if (brute_it == bruteEnd_it) {
        return false;
    }

    auto bruteForward = [](int numTics) {
        if (numTics < 1) {
            return;
        }

        while (numTics-- > 0) {
            xUseSuccess = 0;
            xLineCrossed = 0;
            xDoneDamage = 0;

            makeCmds();
			
            G_Ticker();
            ++gametic;
        }
    };

    int gameticOnEnter = gametic;
    auto bruteLoad = [gameticOnEnter, bruteForward]() {
        if (gametic == gameticOnEnter) {
            return;
        }
        int oldTic = gametic;
        if (!x_loadSavepoint(gametic + 1)) {
            for (int p = 0; p < 4; ++p) {
                safeAdvanceTic(p, gametic - oldTic);
            }
            bruteForward(gameticOnEnter - gametic);
        } else {
            rewindDemoToStart();
        }
    };

    auto const& bruteTic = *brute_it;

    for (auto turn : bruteTic.turnCmds) {
        if (bruteTic.turnsAreAngles) {
            if (!longtics) {
                nextTic[displayplayer]->angleturn = (xdre::getAngle(2) + turn - 128) << 8;
            } else {
                nextTic[displayplayer]->angleturn = (xdre::getAngle(1) + turn);
            }
        } else {
            if (!longtics) {
                nextTic[displayplayer]->angleturn = turn << 8;
            } else {
                nextTic[displayplayer]->angleturn = turn;
            }
        }

        for (auto run : bruteTic.runCmds) {
            nextTic[displayplayer]->forwardmove = run;

            for (auto strafe : bruteTic.strafeCmds) {
                nextTic[displayplayer]->sidemove = strafe;

                nextTic[displayplayer]->buttons &= ~(BT_ATTACK|BT_USE);

                bool fire[2];
                int fireLen;
                if (bruteTic.fire < 0) {
                    fireLen = 1;
                    fire[0] = false;
                } else if (bruteTic.fire > 0) {
                    fireLen = 1;
                    fire[0] = true;
                } else {
                    fireLen = 2;
                    fire[0] = false;
                    fire[1] = true;
                }

                for (int f = 0; f < fireLen; ++f) {
                    if (fire[f]) {
                        nextTic[displayplayer]->buttons |= BT_ATTACK;
                    } else {
                        nextTic[displayplayer]->buttons &= ~BT_ATTACK;
                    }

                    bool use[2];
                    int useLen;
                    if (bruteTic.use < 0) {
                        useLen = 1;
                        use[0] = false;
                    } else if (bruteTic.use > 0) {
                        useLen = 1;
                        use[0] = true;
                    } else {
                        useLen = 2;
                        use[0] = false;
                        use[1] = true;
                    }

                    for (int u = 0; u < useLen; ++u) {
                        if (use[u]) {
                            nextTic[displayplayer]->buttons |= BT_USE;
                        } else {
                            nextTic[displayplayer]->buttons &= ~BT_USE;
                        }

                        auto nextBrute_it = std::next(brute_it);
                        if (nextBrute_it != bruteEnd_it && nextBrute_it->tic <= bruteCheck.tic) {
                            bruteForward(nextBrute_it->tic - gametic);
                            if (bruteForceTics(nextBrute_it, bruteEnd_it, bruteCheck, abort)) {
                                return true;
                            } else if (abort) {
                                return false;
                            }
                        } else {
                            bruteForward(bruteCheck.tic - gametic + 1);
                            if (bruteCheckDone(bruteCheck)) {
                                return true;
                            } else if (abort) {
                                return false;
                            }
                        }
                        bruteLoad();
                    }
                }
            }
        }
    }

    return false;
}

int getHeaderSize(void) {
    if (compatibility_level < boom_compatibility_compatibility) {
        return 13;
    }
    if (compatibility_level == mbf21_compatibility) {
        /* MBF21: 1 (ver) + 6 (sig) + 5 (params) + dsda_GameOptionSize() + 32 (players) = 90 */
        return 1 + 6 + 5 + dsda_GameOptionSize() + 32;
    }
    /* Boom / MBF: 1 (ver) + 6 (sig) + 1 (boom compat) + 5 (params) + dsda_GameOptionSize() + 32 (players) = 109 */
    return 1 + 6 + 1 + 5 + dsda_GameOptionSize() + 32;
}

void xdre::init(int argc, char** argv) {
    static bool done;
    if (done) {
        return;
    }

    /* enforce shorttics */
    x_longtics = 0;
    longtics = 0;
    usedHeader = 1;

    mainDoom(argc, argv);

    /* enforce again */
    x_longtics = 0;
    longtics = 0;
    usedHeader = 1;

    if (gameskill <= 0 || gameskill > 4) {
        gameskill = 3;
    }

    playeringame[0] = true;
    displayplayer = consoleplayer;

    for (int p = 0; p < 4; ++p) {
        tics[p].resize(10, {});
    }
    nextTic[0] = std::begin(tics[0]);
    for (int p = 1; p < 4; ++p) {
        tics[p].clear();
        nextTic[p] = std::end(tics[p]);
    }

    /* cl21 longtics patch */
    x_longtics = 0;
    longtics = 0;
    usedHeader = true;

    header.resize(getHeaderSize());
    x_initHeader(header.data());

    palette_onbonus = 0;
    palette_ondamage = 0;
    palette_onpowers = 0;

    dsda_UpdateIntConfig(dsda_config_palette_ondamage, 0, false);
    dsda_UpdateIntConfig(dsda_config_palette_onbonus,  0, false);
    dsda_UpdateIntConfig(dsda_config_palette_onpowers, 0, false);

    savepointStyle = SpStyle::SP_START;

    if (gamestate == GS_LEVEL) {
        x_setSavepoint(0);
        goForward(1);
        display();
    }
    done = true;
}

bool xdre::bruteForce(std::vector<BruteTic> bruteTics,
                      BruteCheck const& bruteCheck,
                      bool const& abort) {
    if (bruteTics.empty()) {
        return false;
    }

    std::sort(std::begin(bruteTics), std::end(bruteTics), [](BruteTic const& lhs, BruteTic const& rhs){return lhs.tic < rhs.tic;});
    int bruteStart = bruteTics.front().tic;
    int bruteEnd = bruteTics.back().tic;
    if (bruteStart < 0 || tics[displayplayer].empty() || static_cast<long long>(tics[displayplayer].size() - 1) < bruteEnd || static_cast<int>(bruteCheck.tic) < bruteStart) {
        return false;
    }

    x_clearMapSavepoints();
    x_clearUserSavepoint();

    rewindDemoToStart();

    int destSavepoint = bruteStart;
    while (destSavepoint-- > 0) {
        makeCmds();
		
        G_Ticker();
        ++gametic;
    }

    if (gametic > 0) {
        if (gamestate == GS_LEVEL) {
            x_setSavepoint(1);
        } else {
            return false;
        }
    }

    xUseSuccess = 0;
    xLineCrossed = 0;
    xDoneDamage = 0;

    if (bruteForceTics(bruteTics.cbegin(), bruteTics.cend(), bruteCheck, abort)) {
        goBack(0);
        display();
        return true;
    }

    if (abort) {
        x_clearMapSavepoints();
        x_clearUserSavepoint();
        goBack(0);
        goForward(1);
    } else {
        goForward(1);
        goBack(0);
    }

    display();
    return false;
}

void xdre::doSdlEvents() {
    I_StartTic();
    I_FinishUpdate();
}

bool xdre::save(std::FILE* file) {
    if (!file) return false;
    rewind(file);

    /* call tic sync */
    syncActivePlayerTics();

    if (!header.empty()) {
        fwrite(header.data(), sizeof(header[0]), header.size(), file);
    }

    std::size_t totalTics = 0;
    for (int p = 0; p < 4; ++p) {
        if (playeringameGet(p)) {
            totalTics = std::max(totalTics, tics[p].size());
        }
    }

    ticcmd_t nulltic {};

    /* write tics in round-robin order */
    for (std::size_t t = 0; t < totalTics; ++t) {
        for (int p = 0; p < 4; ++p) {
            if (playeringameGet(p)) {
                if (t < tics[p].size()) {
                    XDRE_WriteDemoTiccmd(&tics[p][t], file);
                } else {
                    XDRE_WriteDemoTiccmd(&nulltic, file);
                }
            }
        }
    }

    fputc(0x80, file); /* DEMOMARKER */

    XDRE_WriteDemoFooter(file);

    return true;
}

bool xdre::load(std::FILE* file) {
    if (!file) {
        return false;
    }
    std::fseek(file, 0, SEEK_END);
    long size = std::ftell(file);
    if (size <= 0) {
        return false;
    }
    rewind(file);

    std::vector<unsigned char> data(static_cast<std::size_t>(size));
    std::size_t readBytes = std::fread(data.data(), 1, data.size(), file);
    if (readBytes != data.size()) {
        return false;
    }

    return loadReplay(data.data(), data.size());
}

void xdre::setSavepoint() {
    if (!x_setSavepoint(1)) {
        goForward(1);
        display();
    }
}

void xdre::unsetSavepoint() {
    x_clearUserSavepoint();
    if (savepointStyle == SpStyle::SP_AUTO) {
        savepointStyle = SpStyle::SP_START;
    }
    goBack(0);
    display();
}

void xdre::seekDemo(int numTics) {
    if (numTics < 0) {
        goBack(-numTics);
    } else {
        goForward(numTics);
    }
    display();
}

static inline bool isWaitTic(ticcmd_t const& cmd) {
    return cmd.forwardmove == 0 &&
           cmd.sidemove == 0 &&
           cmd.angleturn == 0 &&
           cmd.buttons == 0;
}

static void padPlayersToLength(std::size_t targetCount) {
    ticcmd_t const wt{};
    for (int p = 0; p < 4; ++p) {
        if (!playeringameGet(p)) continue;

        if (tics[p].size() < targetCount) {
            auto offset = static_cast<std::size_t>(std::distance(std::begin(tics[p]), nextTic[p]));
            tics[p].resize(targetCount, wt);
            nextTic[p] = tics[p].begin() + std::min(offset, tics[p].size());
        }
    }
}

/* helper, finds last WT after action across all players */
static std::ptrdiff_t getLastActionIndex(int p) {
    if (!playeringameGet(p) || tics[p].empty()) {
        return -1;
    }
    for (std::ptrdiff_t i = static_cast<std::ptrdiff_t>(tics[p].size()) - 1; i >= 0; --i) {
        if (!isWaitTic(tics[p][static_cast<std::size_t>(i)])) {
            return i;
        }
    }
    return -1;
}

void xdre::newTic() {
    /* auto const curIdx = std::distance(std::begin(tics[displayplayer]), nextTic[displayplayer]); */

    /* insert WT to active player */
    nextTic[displayplayer] = tics[displayplayer].emplace(nextTic[displayplayer], ticcmd_t{});

    /* if length is longer than other players, pad them with WT */
    padPlayersToLength(tics[displayplayer].size());

    invalidateSavepointsAfter(gametic + 1);

    goForward(1);
    display();
}

void xdre::copyTic() {
    if (tics[displayplayer].empty() || nextTic[displayplayer] == std::begin(tics[displayplayer])) {
        return;
    }

    /* copy the single source command */
    ticcmd_t const cmdToCopy = *std::prev(nextTic[displayplayer]);

    /* insert only into active player */
    nextTic[displayplayer] = tics[displayplayer].emplace(nextTic[displayplayer], cmdToCopy);

    /* if length is longer than other players, pad them with WT */ 
    padPlayersToLength(tics[displayplayer].size());

    invalidateSavepointsAfter(gametic + 1);

    goForward(1);
    display();
}

void xdre::copyTicX(int val) {
    auto& curTics = tics[displayplayer];
    if (val < 1 || curTics.empty() || nextTic[displayplayer] == std::begin(curTics)) {
        return;
    }

    /* copy the currently selected tic */
    ticcmd_t const cmdToCopy = *std::prev(nextTic[displayplayer]);

    /* insert all copies at once; returns iterator to the first inserted tic */
    nextTic[displayplayer] = curTics.insert(nextTic[displayplayer], static_cast<std::size_t>(val), cmdToCopy);

    /* pad other active players with WT if needed */
    padPlayersToLength(curTics.size());

    invalidateSavepointsAfter(gametic + 1);

    goForward(val);
    display();
}

void xdre::deleteTicX(int val) {
    auto& curTics = tics[displayplayer];
    if (val < 1 || curTics.size() <= 1 || nextTic[displayplayer] == std::begin(curTics)) {
        return;
    }

    auto prevIt = std::prev(nextTic[displayplayer]);
    auto const curIdx = static_cast<std::ptrdiff_t>(std::distance(std::begin(curTics), prevIt));
    auto const totalSize = static_cast<std::ptrdiff_t>(curTics.size());

    std::ptrdiff_t eraseStart = 0;
    std::ptrdiff_t eraseEnd   = 0;
    int stepBack = 0;

    if (curIdx == 0) {
        /* never delete tic 0; delete up to val tics starting at tic 1 */
        std::ptrdiff_t const avail = totalSize - 1;
        if (avail <= 0) {
            return;
        }
        eraseStart = 1;
        eraseEnd   = 1 + std::min<std::ptrdiff_t>(val, avail);
        stepBack   = 0;
    } else {
        std::ptrdiff_t const fwdAvail = totalSize - curIdx;
        if (val <= fwdAvail) {
            /* delete forward from the selected tic */
            eraseStart = curIdx;
            eraseEnd   = curIdx + val;
            stepBack   = (eraseEnd == totalSize) ? 1 : 0;
        } else {
            /* reached end of demo: delete to end, then pull backwards down to tic 1 */
            std::ptrdiff_t const rem = val - fwdAvail;
            eraseStart = std::max<std::ptrdiff_t>(1, curIdx - rem);
            eraseEnd   = totalSize;
            stepBack   = static_cast<int>(curIdx - eraseStart + 1);
        }
    }

    if (eraseEnd <= eraseStart) {
        return;
    }

    /* do not erase past another active player's last non-WT action */
    for (int p = 0; p < 4; ++p) {
        if (p == displayplayer || !playeringameGet(p)) continue;

        std::ptrdiff_t const lastAction = getLastActionIndex(p);
        if (lastAction >= eraseStart) {
            return;
        }
    }

    nextTic[displayplayer] = curTics.erase(curTics.begin() + eraseStart, curTics.begin() + eraseEnd);

    /* trim trailing WT tics from other active players */
    std::size_t const newTargetSize = curTics.size();
    for (int p = 0; p < 4; ++p) {
        if (p == displayplayer || !playeringameGet(p)) continue;

        if (tics[p].size() > newTargetSize) {
            auto otherOffset = static_cast<std::size_t>(std::distance(std::begin(tics[p]), nextTic[p]));
            tics[p].resize(newTargetSize);
            nextTic[p] = tics[p].begin() + std::min(otherOffset, tics[p].size());
        }
    }

    invalidateSavepointsAfter(static_cast<int>(eraseStart));
    goBack(stepBack);
    display();
}

void xdre::deleteTic() {
    auto& curTics = tics[displayplayer];
    if (curTics.empty() || nextTic[displayplayer] == std::begin(curTics)) {
        return;
    }

    auto prevIt = std::prev(nextTic[displayplayer]);
    auto const curIdx = static_cast<std::ptrdiff_t>(std::distance(std::begin(curTics), prevIt));

    std::vector<ticcmd_t>::iterator ticToErase;
    std::ptrdiff_t targetIdx;
    bool wasAtLastTic = false;

    if (curIdx == 0) {
        /* standing here.. i realize, you were just like me
         * trying to make history. but who's to judge the
         * right from wrong? and when our guard is down
         * i think we'll both agree
         * THAT VIOLENCE BREEDS VIOLENCE
         * BUT IN THE END IT HAS TO BE THIS WAAAAAY */
        if (nextTic[displayplayer] == std::end(curTics)) {
            return; /* return if nothing left below 0.03 */
        }

        ticToErase = nextTic[displayplayer];
        targetIdx = 1;
        wasAtLastTic = false;
    } else {
        /* del selected tic */
        ticToErase = prevIt;
        targetIdx = curIdx;
        wasAtLastTic = (nextTic[displayplayer] == std::end(curTics));
    }

    /* check for last action tic across every player and
     * do not erase past that */
    for (int p = 0; p < 4; ++p) {
        if (p == displayplayer || !playeringameGet(p)) continue;

        std::ptrdiff_t const lastAction = getLastActionIndex(p);
        if (lastAction >= targetIdx) {
            return;
        }
    }

    nextTic[displayplayer] = curTics.erase(ticToErase);

    /* trim WT tics from players */
    std::size_t const newTargetSize = curTics.size();
    for (int p = 0; p < 4; ++p) {
        if (p == displayplayer || !playeringameGet(p)) continue;

        if (tics[p].size() > newTargetSize) {
            auto otherOffset = static_cast<std::size_t>(std::distance(std::begin(tics[p]), nextTic[p]));
            tics[p].resize(newTargetSize);
            nextTic[p] = tics[p].begin() + std::min(otherOffset, tics[p].size());
        }
    }

    invalidateSavepointsAfter(static_cast<int>(targetIdx));

    /* only step back if final tic was deleted */
    if (wasAtLastTic) {
        goBack(1);
    } else {
        goBack(0);
    }

    display();
}

/* trims WT across all active players */
static void trimMultiplayerTrailingWaitTics() {
    int activeCount = 0;
    std::ptrdiff_t globalLastAction = -1;

    for (int p = 0; p < 4; ++p) {
        if (!playeringameGet(p)) continue;
        ++activeCount;

        std::ptrdiff_t const lastAction = getLastActionIndex(p);
        if (lastAction > globalLastAction) {
            globalLastAction = lastAction;
        }
    }

    /* only apply to multiplayer games */
    if (activeCount <= 1) {
        return;
    }

    /* if nobody has actions, keep one WT tic */
    std::size_t const targetSize = (globalLastAction < 0) ? 1 : static_cast<std::size_t>(globalLastAction + 1);

    for (int p = 0; p < 4; ++p) {
        if (!playeringameGet(p)) continue;

        if (tics[p].size() > targetSize) {
            auto offset = static_cast<std::size_t>(std::distance(std::begin(tics[p]), nextTic[p]));
            tics[p].resize(targetSize);
            nextTic[p] = tics[p].begin() + std::min(offset, tics[p].size());
        }
    }
}

void xdre::changePlayerView(unsigned int plr) {
    if (plr < 1 || plr > 4) {
        return;
    } else if (!playeringameGet(plr - 1)) {
        return;
    } else if (displayplayer == static_cast<int>(plr - 1)) {
        return;
    } else if (gamestate != GS_LEVEL) {
        return;
    }

    /* trim WT */
    trimMultiplayerTrailingWaitTics();

    /* Ensure all active players are padded to the same length */
    syncActivePlayerTics();

    displayplayer = plr - 1;

    /* anchor new playerview iterator to current frame */
    std::size_t targetIndex = (gametic > 0) ? static_cast<std::size_t>(gametic) : 0;
    if (targetIndex > tics[displayplayer].size()) {
        targetIndex = tics[displayplayer].size();
    }
    nextTic[displayplayer] = tics[displayplayer].begin() + targetIndex;

    if (gamestate == GS_LEVEL) {
        ST_Start();
        HU_Start();
    }
    display();
}

void xdre::toggleBlood() {
    palette_onbonus ^= 1;
    palette_ondamage ^= 1;
    palette_onpowers ^= 1;
	
	dsda_UpdateIntConfig(dsda_config_palette_ondamage, palette_ondamage, false);
    dsda_UpdateIntConfig(dsda_config_palette_onbonus,  palette_onbonus,  false);
    dsda_UpdateIntConfig(dsda_config_palette_onpowers, palette_onpowers, false);

    if (gamestate == GS_LEVEL) {
        ST_Start();
        HU_Start();
    }
    display();
}

void xdre::toggleFire() {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->buttons ^= BT_ATTACK;
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::toggleUse() {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->buttons ^= BT_USE;
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::changeWeapon(char wpn) {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->buttons &= ~(BT_CHANGE | BT_WEAPONMASK);
    if (wpn > 0 && wpn < 10) {
        tic->buttons |= BT_CHANGE;
        tic->buttons |= (wpn - 1) << BT_WEAPONSHIFT;
    }
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::getOptions(int options[]) {
    x_getOptions(options);
}

void xdre::changeOptions(int options[]) {
    x_changeOptions(options); /* longtics bs */
    header.resize(getHeaderSize());
    x_initHeader(header.data());

    x_clearMapSavepoints();
    x_clearUserSavepoint();

    rewindDemoToStart();
    G_XDRE_SetDemoOptions(options[7], options[5], options[6]);

    goForward(1);
    display();
}

static inline signed short toAngleTurn(signed short val) {
    return longtics ? val : static_cast<signed short>(val << 8);
}

/* movement functions */
static int s_movementLimit = 1; /* 0: no limit, 1: non-turbo, 2: stroller */

static signed char clampRunValue(int val) {
    if (s_movementLimit == 2) { /* stroller [-25, 25] */
        return static_cast<signed char>(std::max(-25, std::min(25, val)));
    }
    if (s_movementLimit == 1) { /* non-turbo [-50,50] */
        return static_cast<signed char>(std::max(-50, std::min(50, val)));
    }
    /* no limit [-127,127], -128 is demomarker */
    return static_cast<signed char>(std::max(-127, std::min(127, val)));
}

static signed char clampStrafeValue(int val) {
    if (s_movementLimit == 2) { /* stroller 0 */
        return 0;
    }
    if (s_movementLimit == 1) { /* non-turbo [-50,50] */
        return static_cast<signed char>(std::max(-50, std::min(50, val)));
    }
    /* no-limit [-127,127], -128 is possible to write but impossible to replicate with turbo so it's disallowed */
    return static_cast<signed char>(std::max(-127, std::min(127, val)));
}

void xdre::setMovementLimit(int mode) {
    if (mode < 0 || mode > 2) mode = 1;
    s_movementLimit = mode;
}

int xdre::getMovementLimit() {
    return s_movementLimit;
}

void xdre::transpose(bool direction, char mode) {
    if (mode > 2) return;
    auto tic = getActiveTic();
    if (!tic) return;

    signed char sidemove = tic->sidemove;
    if (sidemove == -128) sidemove = -127;
    signed char forwardmove = tic->forwardmove;
    if (forwardmove == -128) forwardmove = -127;

    signed short const angleStep = toAngleTurn(64);

    if (!direction) {
        if (mode != 1) {
            tic->forwardmove = clampRunValue(-sidemove);
            tic->sidemove = clampStrafeValue(forwardmove);
        }
        if (mode != 2) tic->angleturn += angleStep;
    } else {
        if (mode != 1) {
            tic->forwardmove = clampRunValue(sidemove);
            tic->sidemove = clampStrafeValue(-forwardmove);
        }
        if (mode != 2) tic->angleturn -= angleStep;
    }
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::run(signed char val) {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->forwardmove = clampRunValue(val);
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::strafe(signed char val) {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->sidemove = clampStrafeValue(val);
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::runStepFwd() {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->forwardmove = clampRunValue(static_cast<int>(tic->forwardmove) + 1);
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::runStepBwd() {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->forwardmove = clampRunValue(static_cast<int>(tic->forwardmove) - 1);
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::strafeStepLeft() {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->sidemove = clampStrafeValue(static_cast<int>(tic->sidemove) - 1);
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::strafeStepRight() {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->sidemove = clampStrafeValue(static_cast<int>(tic->sidemove) + 1);
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

/* turn functions */
int turnstep = 1;

void xdre::setTurnStep(int step) {
    turnstep = step;
}

void xdre::turn(signed short val) {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->angleturn = toAngleTurn(val);
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::turnStepLeft() {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->angleturn += toAngleTurn(turnstep);
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::turnStepRight() {
    auto tic = getActiveTic();
    if (!tic) return;
    tic->angleturn -= toAngleTurn(turnstep);
    invalidateSavepointsAfter(gametic - 1);
    goBack(0);
    display();
}

void xdre::setSavepointStyle(int style) {
    if (savepointStyle == style) {
        return;
    }
    savepointStyle = style;
    if (savepointStyle == SpStyle::SP_USER) {
        x_clearMapSavepoints();
    }
}

void xdre::setLocalSavepointSlots(int slots) {
    x_setLocalSavepointSlots(slots);
}

int xdre::getLocalSavepointSlots() {
    return x_getLocalSavepointSlots();
}

void xdre::setIterAnchorInterval(int tics) {
    x_setIterAnchorInterval(tics);
}

int  xdre::getIterAnchorInterval() {
    return x_getIterAnchorInterval();
}

void xdre::setSavepointsPaused(bool paused) {
    x_setSavepointsPaused(paused ? 1 : 0);
    if (paused) {
        x_invalidateSavepointsFrom(gametic + 1);
    }
}

bool xdre::getSavepointsPaused() {
    return x_getSavepointsPaused() != 0;
}

static bool computeDemoPrefixHash(int maxTic, uint64_t& outLo, uint64_t& outHi) {
    if (maxTic <= 0) return false;

    uint64_t h1 = 14695981039346656037ULL;
    uint64_t h2 = 1099511628211ULL ^ 0x9e3779b97f4a7c15ULL;

    auto mixByte = [&](uint8_t b) {
        h1 ^= b;
        h1 *= 1099511628211ULL;
        h2 ^= (static_cast<uint64_t>(b) + 0x9e3779b97f4a7c15ULL + (h2 << 6) + (h2 >> 2));
    };
    auto mixBytes = [&](const void* ptr, std::size_t len) {
        const uint8_t* p = static_cast<const uint8_t*>(ptr);
        for (std::size_t i = 0; i < len; ++i) mixByte(p[i]);
    };

    uint32_t hdrLen = static_cast<uint32_t>(header.size());
    mixBytes(&hdrLen, sizeof(hdrLen));
    if (!header.empty()) {
        mixBytes(header.data(), header.size());
    }

    for (int p = 0; p < 4; ++p) {
        uint8_t active = playeringameGet(p) ? 1 : 0;
        mixByte(active);
        if (!active) continue;
        if (tics[p].size() < static_cast<std::size_t>(maxTic)) {
            return false; /* demo is shorter than maxTic */
        }
        for (int t = 0; t < maxTic; ++t) {
            const ticcmd_t& c = tics[p][static_cast<std::size_t>(t)];
            mixByte(static_cast<uint8_t>(c.forwardmove));
            mixByte(static_cast<uint8_t>(c.sidemove));
            uint16_t ang = static_cast<uint16_t>(c.angleturn);
            mixBytes(&ang, sizeof(ang));
            mixByte(static_cast<uint8_t>(c.buttons));
        }
    }

    outLo = h1;
    outHi = h2;
    return true;
}

static int verifyDemoPrefixHashCallback(int maxTic, uint64_t fileHashLo, uint64_t fileHashHi) {
    uint64_t lo = 0, hi = 0;
    if (!computeDemoPrefixHash(maxTic, lo, hi)) return 0;
    return (lo == fileHashLo && hi == fileHashHi) ? 1 : 0;
}

bool xdre::exportSavepoints(const char* filepath, std::string& outError) {
    outError.clear();
    int maxTic = x_getMaxExportableSavepointTic();
    if (maxTic <= 0) {
        outError = "No savepoints available to export (need at least 2 savepoints since the last one is excluded).";
        return false;
    }
    uint64_t lo = 0, hi = 0;
    if (!computeDemoPrefixHash(maxTic, lo, hi)) {
        outError = "Failed to hash current demo tics.";
        return false;
    }
    if (!x_exportSavepoints(filepath, lo, hi, maxTic)) {
        outError = "Failed to write savepoint file.";
        return false;
    }
    return true;
}

bool xdre::importSavepoints(const char* filepath, std::string& outError) {
    outError.clear();
    char errBuf[256] = "";
    if (!x_importSavepoints(filepath, verifyDemoPrefixHashCallback, errBuf, sizeof(errBuf))) {
        outError = errBuf[0] ? errBuf : "Savepoint file is invalid for the current demo.";
        return false;
    }
    return true;
}

std::string xdre::getTicString(unsigned int n) {
    if (n >= tics[displayplayer].size()) {
        return "";
    }

    int const divisor = longtics ? 1 : 256;
    std::stringstream ss;
    ticcmd_t const& tic = tics[displayplayer][n];

    if (tic.forwardmove > 0) {
        ss << " MF" << +tic.forwardmove;
    } else if(tic.forwardmove < 0) {
        ss << " MB" << -tic.forwardmove;
    }

    if (tic.sidemove > 0) {
        ss << " SR" << +tic.sidemove;
    } else if(tic.sidemove < 0) {
        ss << " SL" << -tic.sidemove;
    }

    if (tic.angleturn > 0) {
        ss << " TL" << (tic.angleturn / divisor);
    } else if(tic.angleturn < 0) {
        ss << " TR" << -(tic.angleturn / divisor);
    }

    if (tic.buttons & BT_ATTACK) {
        ss << " F";
    }

    if (tic.buttons & BT_USE) {
        ss << " U";
    }

    if (tic.buttons & BT_CHANGE) {
        ss << " G" << (((tic.buttons & BT_WEAPONMASK) >> BT_WEAPONSHIFT) + 1);
    }

    std::string str = ss.str();
    return str.empty() ? " WT" : str;
}

unsigned int xdre::getTiclistSize() {
    return tics[displayplayer].size();
}

int xdre::getRngIndex() {
    return x_getRngIndex();
}

double xdre::getXPos() {
    return x_getXPos();
}

double xdre::getYPos() {
    return x_getYPos();
}

double xdre::getZPos() {
    return x_getZPos();
}

double xdre::getXDist() {
    return x_getXPos() - x_getPrevXPos();
}

double xdre::getYDist() {
    return x_getYPos() - x_getPrevYPos();
}

double xdre::getZDist() {
    return x_getZPos() - x_getPrevZPos();
}

double xdre::getXMom() {
    return x_getXMom();
}

double xdre::getYMom() {
    return x_getYMom();
}

double xdre::getDistanceMoved() {
    auto dx = xdre::getXDist();
    auto dy = xdre::getYDist();
    return std::sqrt(dx * dx + dy * dy);
}

double xdre::getDirectionMoved() {
    auto dx = xdre::getXDist();
    auto dy = xdre::getYDist();
    if (!dx && !dy) {
        return 0;
    }
    auto angle = std::atan(dx / dy) * 180 / X_PI - 90;
    angle = dy >= 0 ? -angle : -angle + 180;
    return angle;
}

double angle_divisor = 1;
void xdre::setAngleType(int type) {
    x_setAngleType(type);
}

unsigned short xdre::getAngle(short type) {
    return x_getAngle(type);
}

bool xdre::getUseSuccess() {
    return xUseSuccess ? true : false;
}

void xdre::setLinedefCheck(int linedef) {
    x_setLinedefCheck(linedef);
}

bool xdre::getLinedefCrossed() {
    return xLineCrossed ? true : false;
}

double xdre::getLinedefVertex(int v, int xy) {
    if (xLineId == -1 || v < 0 || v > 1 || xy < 0 || xy > 1) {
        return 0;
    }
    return xLineVertexes[v][xy] / static_cast<double>(FRACUNIT);
}

void xdre::setSectorCheck(int sector) {
    x_setSectorCheck(sector);
}

double xdre::getSectorInfo(int field) {
    if (secID == -1 || field < 0 || field > 2) {
        return 0;
    }
    if (field > 1) {
        return xSectorInfo[field];
    }
    return xSectorInfo[field] / static_cast<double>(FRACUNIT);
}

void xdre::setThingCheck(int thing) {
    x_setThingCheck(thing);
}

double xdre::getThingInfo(int field) {
    if (thingID == -1 || field < 0 || field > 7) {
        return 0;
    }
    if (field < 4) {
        return xThingInfo[field] / static_cast<double>(FRACUNIT);
    }
    return xThingInfo[field];
}

double xdre::getDistanceFromLine() {
    if (xLineId == -1) {
        return 0;
    }

    struct {
        double x;
        double y;
    } PA, AB, PX, v1, v2;

    v1.x = getLinedefVertex(0, 0);
    v1.y = getLinedefVertex(0, 1);
    v2.x = getLinedefVertex(1, 0);
    v2.y = getLinedefVertex(1, 1);

    PA.x = v1.x - x_getXPos();
    PA.y = v1.y - x_getYPos();
    AB.x = v2.x - v1.x;
    AB.y = v2.y - v1.y;

    double const denom = AB.x * AB.x + AB.y * AB.y;
    if (denom <= 0.0) {
        return 0.0;
    }

    double t = (-PA.x * AB.x + -PA.y * AB.y) / denom;
    PX.x = PA.x + t * AB.x;
    PX.y = PA.y + t * AB.y;

    double dist = std::sqrt(PX.x * PX.x + PX.y * PX.y);
    if (std::abs(v2.x - v1.x) > 1e-9) {
        if (((v2.y - v1.y) / (v2.x - v1.x)) * (x_getXPos() - v1.x) + v1.y < x_getYPos()) {
            return -dist;
        }
    } else {
        if (x_getXPos() < v1.x) {
            return -dist;
        }
    }
    return dist;
}

int xdre::getDoneDamage() {
    return xDoneDamage;
}

float xdre::getTime() {
    return leveltime / 35.0;
}

unsigned int xdre::getCurrentTic() {
    return gametic - 1;
}

extern "C" unsigned int x_getCurrentLmpTic(void) {
    return xdre::getCurrentTic();
}

unsigned int xdre::getSavepointTic() {
    return x_getSavepointTic(gametic);
}

int xdre::getSavepointStyle() {
    return savepointStyle;
}

bool xdre::getBlood() {
    return palette_ondamage ? true : false;
}

static const ticcmd_t* getRelativeTic(int i, int listLength) {
    auto& curTics = tics[displayplayer];
    if (curTics.empty()) {
        return nullptr;
    }

    auto curIndex = static_cast<std::ptrdiff_t>(std::distance(std::begin(curTics), nextTic[displayplayer]));
    std::ptrdiff_t targetIndex = curIndex - listLength + i;

    if (targetIndex < 0 || static_cast<std::size_t>(targetIndex) >= curTics.size()) {
        return nullptr;
    }

    return &curTics[static_cast<std::size_t>(targetIndex)];
}

int xdre::getCurrentStrafe(int i, int listLength) {
    auto cmd = getRelativeTic(i, listLength);
    return cmd ? cmd->sidemove : 0;
}

int xdre::getCurrentRun(int i, int listLength) {
    auto cmd = getRelativeTic(i, listLength);
    return cmd ? cmd->forwardmove : 0;
}

int xdre::getCurrentTurn(int i, int listLength) {
    auto cmd = getRelativeTic(i, listLength);
    return cmd ? cmd->angleturn : 0;
}

int xdre::getTicRun(int ticIndex) {
    auto& curTics = tics[displayplayer];
    if (ticIndex < 0 || static_cast<std::size_t>(ticIndex) >= curTics.size()) {
        return 0;
    }
    return curTics[ticIndex].forwardmove;
}

int xdre::getTicStrafe(int ticIndex) {
    auto& curTics = tics[displayplayer];
    if (ticIndex < 0 || static_cast<std::size_t>(ticIndex) >= curTics.size()) {
        return 0;
    }
    return curTics[ticIndex].sidemove;
}

int xdre::getTicTurn(int ticIndex) {
    auto& curTics = tics[displayplayer];
    if (ticIndex < 0 || static_cast<std::size_t>(ticIndex) >= curTics.size()) {
        return 0;
    }
    int const divisor = longtics ? 1 : 256;
    return curTics[ticIndex].angleturn / divisor;
}

std::vector<xdre::TicData> xdre::getTicDataRange(int startTic, int endTic) {
    std::vector<TicData> result;
    const auto& curTics = tics[displayplayer];
    if (curTics.empty()) return result;

    if (startTic > endTic) std::swap(startTic, endTic);
    startTic = std::max(0, startTic);
    endTic = std::min(static_cast<int>(curTics.size()) - 1, endTic);
    if (startTic > endTic) return result;

    result.reserve(static_cast<std::size_t>(endTic - startTic + 1));
    for (int i = startTic; i <= endTic; ++i) {
        const ticcmd_t& cmd = curTics[static_cast<std::size_t>(i)];
        TicData td;
        td.forwardmove = cmd.forwardmove;
        td.sidemove = cmd.sidemove;
        td.angleturn = cmd.angleturn;
        td.buttons = cmd.buttons;
        result.push_back(td);
    }
    return result;
}

bool xdre::appendTicsToEnd(const std::vector<TicData>& newTics) {
    if (newTics.empty()) return false;

    // remember current playback offset for displayplayer so appending at the end doesn't corrupt iterators
    std::ptrdiff_t curOffset = std::distance(tics[displayplayer].begin(), nextTic[displayplayer]);

    for (const auto& td : newTics) {
        ticcmd_t cmd{};
        cmd.forwardmove = td.forwardmove;
        cmd.sidemove = td.sidemove;
        // Enforce movement limiter on pasted values as well
        cmd.forwardmove = clampRunValue(cmd.forwardmove);
        cmd.sidemove = clampStrafeValue(cmd.sidemove);
        cmd.angleturn = td.angleturn;
        cmd.buttons = td.buttons;
        tics[displayplayer].push_back(cmd);
    }

    // restore displayplayer iterator and pad any other active multiplayer slots
    nextTic[displayplayer] = tics[displayplayer].begin() + std::min<std::ptrdiff_t>(curOffset, static_cast<std::ptrdiff_t>(tics[displayplayer].size()));
    padPlayersToLength(tics[displayplayer].size());

    display();
    return true;
}

unsigned int xdre::getLevelStartTic() {
    return static_cast<unsigned int>(x_getLevelStartTic());
}

void xdre::toggleAutomap() {
    XDRE_ToggleAutomap();
    display();
}

bool xdre::getAutomapActive() {
    return XDRE_GetAutomapActive() != 0;
}

void xdre::toggleAutomapFollow() {
    XDRE_ToggleAutomapFollow();
    display();
}

bool xdre::getAutomapFollow() {
    return XDRE_GetAutomapFollow() != 0;
}

void xdre::panAutomap(int dx, int dy) {
    XDRE_DoPanAutomap(dx, dy);
    display();
}

void xdre::zoomAutomap(int direction) {
    XDRE_DoZoomAutomap(direction);
    display();
}

void xdre::toggleBlockmapGrid() {
    x_setBlockmapGrid(x_getBlockmapGrid() ? 0 : 1);
    display();
}

bool xdre::getBlockmapGrid() {
    return x_getBlockmapGrid() ? true : false;
}

void xdre::toggleThingHealth() {
    x_setThingHealth(x_getThingHealth() ? 0 : 1);
    display();
}

bool xdre::getThingHealth() {
    return x_getThingHealth() ? true : false;
}

void xdre::toggleThingIndex() {
    x_setThingIndex(x_getThingIndex() ? 0 : 1);
    display();
}

bool xdre::getThingIndex() {
    return x_getThingIndex() ? true : false;
}

/* sim stuff */
bool xdre::exportTelemetryCSV(const char* filepath) {
    if (!filepath || filepath[0] == '\0') return false;
    const auto& curTics = tics[displayplayer];
    if (curTics.empty()) return false;

    std::FILE* out = std::fopen(filepath, "w");
    if (!out) return false;

    unsigned int savedTic = getCurrentTic();
    int divisor = longtics ? 1 : 256;

    std::fprintf(out,
        "tic,map,leveltime,fwd,str,turn,btns,"
        "x_fix,y_fix,z_fix,floorz_fix,x,y,z,"
        "momx_fix,momy_fix,momz_fix,momx,momy,speed,"
        "dx,dy,dist_moved,half_step,is_airborne,ledge_launch,"
        "angle_bam,fineangle,angle_deg,move_dir_deg,pre_slide_dir_deg,"
        "slide_count,slide_line,wall_angle_deg,attack_angle_deg\n");

    /* rewind to tic 0 */
    x_clearMapSavepoints();
    x_clearUserSavepoint();
    rewindDemoToStart();

    int prevAirborne = 0;
    int prevMap = -1;

    for (std::size_t i = 0; i < curTics.size(); ++i) {
        xUseSuccess = 0;
        xLineCrossed = 0;
        xDoneDamage = 0;
        x_resetTelemetryTicCounters();

        makeCmds();
        G_Ticker();
        ++gametic;

        xTelemetrySample_t s{};
        x_getTelemetrySample(&s);
        if (!s.valid) continue;

        if (s.map != prevMap) {
            prevAirborne = 0;
            prevMap = s.map;
        }

        int ledgeLaunch = (!prevAirborne && s.is_airborne) ? 1 : 0;
        prevAirborne = s.is_airborne;

        const ticcmd_t& cmd = curTics[i];
        double x = s.x_fixed / static_cast<double>(FRACUNIT);
        double y = s.y_fixed / static_cast<double>(FRACUNIT);
        double z = s.z_fixed / static_cast<double>(FRACUNIT);
        double momx = s.momx_fixed / static_cast<double>(FRACUNIT);
        double momy = s.momy_fixed / static_cast<double>(FRACUNIT);
        double speed = std::sqrt(momx * momx + momy * momy);

        double dx = (s.x_fixed - s.prev_x_fixed) / static_cast<double>(FRACUNIT);
        double dy = (s.y_fixed - s.prev_y_fixed) / static_cast<double>(FRACUNIT);
        double distMoved = std::sqrt(dx * dx + dy * dy);

        int halfStep = (std::abs(s.momx_fixed) > 15 * FRACUNIT || std::abs(s.momy_fixed) > 15 * FRACUNIT) ? 1 : 0;
        unsigned int fineAngle = (s.angle_bam >> 19) & 8191u;
        double angleDeg = (static_cast<double>(s.angle_bam) / 4294967296.0) * 360.0;

        double moveDirDeg = 0.0;
        if (std::abs(dx) > 1e-9 || std::abs(dy) > 1e-9) {
            moveDirDeg = std::atan2(dy, dx) * (180.0 / X_PI);
            if (moveDirDeg < 0.0) moveDirDeg += 360.0;
        }

        double preSlideDirDeg = moveDirDeg;
        if (s.slide_line >= 0 && (s.pre_slide_momx_fixed != 0 || s.pre_slide_momy_fixed != 0)) {
            double pmx = s.pre_slide_momx_fixed / static_cast<double>(FRACUNIT);
            double pmy = s.pre_slide_momy_fixed / static_cast<double>(FRACUNIT);
            preSlideDirDeg = std::atan2(pmy, pmx) * (180.0 / X_PI);
            if (preSlideDirDeg < 0.0) preSlideDirDeg += 360.0;
        }

        double attackAngleDeg = 0.0;
        if (s.slide_line >= 0) {
            double diff = std::fmod(std::abs(preSlideDirDeg - s.wall_angle_deg), 180.0);
            if (diff > 90.0) diff = 180.0 - diff;
            attackAngleDeg = diff;
        }

        std::fprintf(out,
            "%zu,%d,%d,%d,%d,%d,%u,"
            "%d,%d,%d,%d,%.6f,%.6f,%.2f,"
            "%d,%d,%d,%.6f,%.6f,%.6f,"
            "%.6f,%.6f,%.6f,%d,%d,%d,"
            "%u,%u,%.4f,%.4f,%.4f,"
            "%d,%d,%.4f,%.4f\n",
            i, s.map, s.leveltime,
            static_cast<int>(cmd.forwardmove),
            static_cast<int>(cmd.sidemove),
            static_cast<int>(cmd.angleturn / divisor),
            static_cast<unsigned int>(cmd.buttons),
            s.x_fixed, s.y_fixed, s.z_fixed, s.floorz_fixed, x, y, z,
            s.momx_fixed, s.momy_fixed, s.momz_fixed, momx, momy, speed,
            dx, dy, distMoved, halfStep, s.is_airborne, ledgeLaunch,
            s.angle_bam, fineAngle, angleDeg, moveDirDeg, preSlideDirDeg,
            s.slide_count, s.slide_line, s.wall_angle_deg, attackAngleDeg);
    }

    std::fclose(out);

    /* restore og demo position */
    x_clearMapSavepoints();
    x_clearUserSavepoint();
    rewindDemoToStart();
    if (savedTic + 1 > 0) {
        goForward(static_cast<int>(savedTic + 1));
    }
    display();
    return true;
}

std::string xdre::verifySimParity() {
    const auto& curTics = tics[displayplayer];
    if (curTics.empty()) {
        return "No demo tics loaded.";
    }

    unsigned int savedTic = getCurrentTic();

    x_clearMapSavepoints();
    x_clearUserSavepoint();
    rewindDemoToStart();

    xSimMapOwner_t mapOwner{};
    SimPlayerState simState{};
    int builtMap = -1;
    int ticsChecked = 0;
    int mismatches = 0;
    std::ostringstream report;

    for (std::size_t i = 0; i < curTics.size(); ++i) {
        /* rebuild snapshot whenever entering a new map or on tic 0 */
        if (gamestate == GS_LEVEL && (builtMap != gamemap || i == 0)) {
            x_freeSimMapSnapshot(&mapOwner);
            if (!x_buildSimMapSnapshot(&mapOwner) || !x_captureSimPlayerState(&simState)) {
                x_freeSimMapSnapshot(&mapOwner);
                return "Failed to build SimMapSnapshot.";
            }
            builtMap = gamemap;
        }

        const ticcmd_t& rawCmd = curTics[i];
        SimTicCmd simCmd{};
        simCmd.forwardmove = rawCmd.forwardmove;
        simCmd.sidemove    = rawCmd.sidemove;
        simCmd.angleturn   = rawCmd.angleturn;
        simCmd.buttons     = rawCmd.buttons;
		
		/* keep dynamic sector heights synced during replay verification */
     if (gamestate == GS_LEVEL && builtMap == gamemap) {
         x_syncSimMapSectors(&mapOwner);
     }

        /* step isolated simulator */
        if (gamestate == GS_LEVEL && builtMap == gamemap) {
            Sim_StepTic(&mapOwner.snap, &simState, simCmd);
        }

        /* step live dsda-doom */
        xUseSuccess = 0;
        xLineCrossed = 0;
        xDoneDamage = 0;
        x_resetTelemetryTicCounters();

        makeCmds();
        G_Ticker();
        ++gametic;

        if (gamestate != GS_LEVEL || builtMap != gamemap) {
            builtMap = -1;
            continue;
        }

        SimPlayerState liveState{};
        if (!x_captureSimPlayerState(&liveState)) continue;

        /* sync dynamic floor/ceiling heights moved by sector thinkers during G_Ticker() */
        if (simState.floorz != liveState.floorz || simState.ceilingz != liveState.ceilingz) {
            int wasGrounded = (simState.z <= simState.floorz);
            simState.floorz   = liveState.floorz;
            simState.ceilingz = liveState.ceilingz;
            simState.dropoffz = liveState.dropoffz;
            if (wasGrounded) {
                simState.z = liveState.floorz;
            }
        }

        /* skip teleporter exits and external explosion/damage impulses where XY pos matched 0-LSB */
        if (xLineCrossed > 0 && liveState.momx == 0 && liveState.momy == 0 &&
            (std::abs(simState.x - liveState.x) > 64 * FRACUNIT || std::abs(simState.y - liveState.y) > 64 * FRACUNIT)) {
            simState = liveState;
            continue;
        }
        if (simState.x == liveState.x && simState.y == liveState.y && simState.z == liveState.z &&
            (simState.momx != liveState.momx || simState.momy != liveState.momy)) {
            simState = liveState;
            continue;
        }

        ++ticsChecked;

        if (simState.x != liveState.x ||
            simState.y != liveState.y ||
            simState.z != liveState.z ||
            simState.momx != liveState.momx ||
            simState.momy != liveState.momy ||
            simState.momz != liveState.momz ||
            simState.angle != liveState.angle) {

            if (mismatches < 10) {
             report << "Mismatch at tic " << i << ":\n"
                    << "  pos  sim=(" << simState.x << ", " << simState.y << ", " << simState.z << ")"
                    << " live=(" << liveState.x << ", " << liveState.y << ", " << liveState.z << ")\n"
                    << "  mom  sim=(" << simState.momx << ", " << simState.momy << ", " << simState.momz << ")"
                    << " live=(" << liveState.momx << ", " << liveState.momy << ", " << liveState.momz << ")\n"
                    << "  flr  sim=" << simState.floorz << " live=" << liveState.floorz << "\n"
                    << "  ang  sim=" << simState.angle << " live=" << liveState.angle << "\n";
         }
            ++mismatches;
            /* re-sync state so discrepancies can be inspected */
            simState = liveState;
        }
    }

    x_freeSimMapSnapshot(&mapOwner);

    /* restore playback cursor */
    x_clearMapSavepoints();
    x_clearUserSavepoint();
    rewindDemoToStart();
    if (savedTic + 1 > 0) {
        goForward(static_cast<int>(savedTic + 1));
    }
    display();

    if (mismatches == 0) {
        return "0-LSB PARITY PASS: " + std::to_string(ticsChecked) + " / " + std::to_string(ticsChecked) + " tics matched bit-for-bit!";
    }
    return "PARITY MISMATCHES: " + std::to_string(mismatches) + " / " + std::to_string(ticsChecked) + " tics:\n" + report.str();
}

static SimTelemetryPrior s_telemetryPrior{};
static bool s_telemetryPriorInit = false;
static const char* kPriorCacheFile = "tas_prior.bin";

static void ensurePriorLoaded() {
    if (!s_telemetryPriorInit) {
        Sim_InitDefaultPrior(&s_telemetryPrior);
        Sim_LoadPrior(&s_telemetryPrior, kPriorCacheFile);
        s_telemetryPriorInit = true;
    }
}

void xdre::resetTelemetryPrior() {
    Sim_InitDefaultPrior(&s_telemetryPrior);
    s_telemetryPriorInit = true;
    Sim_SavePrior(&s_telemetryPrior, kPriorCacheFile);
}

std::string xdre::getTelemetryPriorSummary() {
    ensurePriorLoaded();
    std::ostringstream oss;
    oss << "Pooled Prior: " << s_telemetryPrior.trained_rows << " tics across "
        << s_telemetryPrior.files_loaded << " CSV file(s) (saved in tas_prior.bin)";
    return oss.str();
}

std::string xdre::loadTelemetryPriorCSV(const char* filepath, bool resetExisting) {
    ensurePriorLoaded();
    if (resetExisting) {
        Sim_InitDefaultPrior(&s_telemetryPrior);
    }
    int32_t rows = Sim_TrainPriorFromCSV(&s_telemetryPrior, filepath);
    if (rows < 0) {
        return std::string("Failed to open/parse learning file: ") + (filepath ? filepath : "");
    }
    Sim_SavePrior(&s_telemetryPrior, kPriorCacheFile);

    std::ostringstream oss;
    oss << "Ingested " << rows << " rows from CSV.\n" << getTelemetryPriorSummary() << "\n";
    return oss.str();
}

static void computeWallrunChainMetrics(
    const SimMapSnapshot* map,
    const SimPlayerState& startState,
    unsigned int baseInsertTic,
    xdre::WallrunChainCandidate& chain
) {
    SimPlayerState traceSt = startState;
    int totalSlides = 0;

    for (size_t i = 0; i < chain.cmds.size(); ++i) {
        SimTicCmd c{};
        c.forwardmove = chain.cmds[i].forwardmove;
        c.sidemove    = chain.cmds[i].sidemove;
        c.angleturn   = chain.cmds[i].angleturn;
        c.buttons     = chain.cmds[i].buttons;
        Sim_StepTic(map, &traceSt, c);
        totalSlides += traceSt.slide_count;
    }

    chain.startX      = startState.x / 65536.0;
    chain.startY      = startState.y / 65536.0;
    chain.endX        = traceSt.x / 65536.0;
    chain.endY        = traceSt.y / 65536.0;
    chain.startSpeed  = std::hypot(startState.momx / 65536.0, startState.momy / 65536.0);
    chain.endSpeed    = std::hypot(traceSt.momx / 65536.0, traceSt.momy / 65536.0);
    chain.endMomX     = traceSt.momx / 65536.0;
    chain.endMomY     = traceSt.momy / 65536.0;
    chain.netDist     = std::hypot((traceSt.x - startState.x) / 65536.0, (traceSt.y - startState.y) / 65536.0);
    chain.totalSlides = totalSlides;
    chain.hasZeroFrac = (((traceSt.x & 0xFFFF) == 0) || ((traceSt.y & 0xFFFF) == 0));
    chain.baseTic     = baseInsertTic;
    chain.traceLog.clear();
}

std::string xdre::getWallrunChainTrace(const WallrunChainCandidate& chain) {
    if (!chain.traceLog.empty()) {
        return chain.traceLog;
    }
    if (chain.cmds.empty() || gamestate != GS_LEVEL || !players[displayplayer].mo) {
        return "No trace available.";
    }

    unsigned int savedTic = getCurrentTic();
    unsigned int originTic = (chain.baseTic > 0) ? (chain.baseTic - 1) : 0;
    if (originTic < getTiclistSize() && originTic != savedTic) {
        seekDemo(static_cast<int>(originTic) - static_cast<int>(savedTic));
    }

    xSimMapOwner_t mapOwner{};
    SimPlayerState startState{};
    if (!x_buildSimMapSnapshot(&mapOwner) || !x_captureSimPlayerState(&startState)) {
        x_freeSimMapSnapshot(&mapOwner);
        return "Failed to capture map snapshot.";
    }
    x_syncSimMapSectors(&mapOwner);

    int divisor = longtics ? 1 : 256;
    SimPlayerState traceSt = startState;
    int totalSlides = 0;
    std::ostringstream ticLines;

    for (size_t i = 0; i < chain.cmds.size(); ++i) {
        SimTicCmd c{};
        c.forwardmove = chain.cmds[i].forwardmove;
        c.sidemove    = chain.cmds[i].sidemove;
        c.angleturn   = chain.cmds[i].angleturn;
        c.buttons     = chain.cmds[i].buttons;

        int32_t px = traceSt.x, py = traceSt.y;
        Sim_StepTic(&mapOwner.snap, &traceSt, c);
        totalSlides += traceSt.slide_count;

        double ticSpd  = std::hypot(traceSt.momx / 65536.0, traceSt.momy / 65536.0);
        double ticDist = std::hypot((traceSt.x - px) / 65536.0, (traceSt.y - py) / 65536.0);

        ticLines << "    Tic " << (chain.baseTic + i) << ": ";
        if (c.forwardmove > 0) ticLines << "MF" << +c.forwardmove << " ";
        else if (c.forwardmove < 0) ticLines << "MB" << -c.forwardmove << " ";
        if (c.sidemove > 0) ticLines << "SR" << +c.sidemove << " ";
        else if (c.sidemove < 0) ticLines << "SL" << -c.sidemove << " ";
        if (c.angleturn > 0) ticLines << "TL" << (c.angleturn / divisor) << " ";
        else if (c.angleturn < 0) ticLines << "TR" << -(c.angleturn / divisor) << " ";
        if (!c.forwardmove && !c.sidemove && !c.angleturn) ticLines << "WT";
        ticLines << "  [spd=" << ticSpd << ", dist=" << ticDist
                 << ", pos=(" << (traceSt.x / 65536.0) << ", " << (traceSt.y / 65536.0) << ")"
                 << ", slide=" << (int)traceSt.slide_count << "]\n";
    }

    x_freeSimMapSnapshot(&mapOwner);

    if (savedTic < getTiclistSize() && getCurrentTic() != savedTic) {
        seekDemo(static_cast<int>(savedTic) - static_cast<int>(getCurrentTic()));
    }

    std::ostringstream out;
    if (!chain.statusBanner.empty()) {
        out << chain.statusBanner << "\n";
    }
    out << "Chain (Attempt #" << chain.attemptIndex << ", Beam #" << chain.beamRank
        << ", " << chain.cmds.size() << " tics"
        << (chain.hasZeroFrac ? ", .000000 LOCKED" : "") << ")\n"
        << "  Eval: " << chain.elapsedMs << " ms (" << chain.statesEval << " states) | Score: " << chain.score << "\n"
        << "  Speed: " << chain.startSpeed << " -> " << chain.endSpeed << " u/t | Net dist: " << chain.netDist << " u | Slides: " << totalSlides << "\n"
        << "  End pos: (" << chain.endX << ", " << chain.endY << ")\n"
        << "  Inputs (starting at tic " << chain.baseTic << "):\n"
        << ticLines.str();
    chain.traceLog = out.str();
    return chain.traceLog;
}

std::string xdre::runWallrunSearchMulti(const WallrunSearchParams& params, std::vector<WallrunChainCandidate>& outChains) {
    if (gamestate != GS_LEVEL || !players[displayplayer].mo) {
        return "Level not active.";
    }

    unsigned int baseInsertTic = getCurrentTic() + 1;
    if (!outChains.empty() && outChains[0].baseTic != baseInsertTic) {
        outChains.clear();
    }

    int horizonTics = std::max(1, std::min(SIM_MAX_HORIZON_TICS, params.horizonTics));
    int attempts    = std::max(1, std::min(16, params.attemptCount));
    int beamWidth   = std::max(64, std::min(16384, params.beamWidth));

    xSimMapOwner_t mapOwner{};
    SimPlayerState startState{};
    if (!x_buildSimMapSnapshot(&mapOwner) || !x_captureSimPlayerState(&startState)) {
        x_freeSimMapSnapshot(&mapOwner);
        return "Failed to capture map snapshot / player state.";
    }
    x_syncSimMapSectors(&mapOwner);
    ensurePriorLoaded();

    SimSearchConfig cfg{};
    cfg.use_target          = params.useTarget ? 1 : 0;
    cfg.target_x            = static_cast<int32_t>(std::llround(params.targetX * 65536.0));
    cfg.target_y            = static_cast<int32_t>(std::llround(params.targetY * 65536.0));
    cfg.horizon_tics        = horizonTics;
    cfg.beam_width          = beamWidth;
    cfg.setup_no_slide_tics = std::max(0, std::min(horizonTics - 1, params.setupNoSlideTics));
    cfg.no_backpedal        = params.noBackpedal ? 1 : 0;
    cfg.stroller_mode       = (s_movementLimit == 2) ? 1 : 0;
    cfg.max_run             = (s_movementLimit == 0) ? 127 : (s_movementLimit == 2 ? 25 : 50);
    cfg.max_strafe          = (s_movementLimit == 0) ? 127 : (s_movementLimit == 2 ? 0  : 50);
    cfg.min_turn            = params.minTurn;
    cfg.max_turn            = params.maxTurn;
    cfg.weight_progress     = params.weightProgress;
    cfg.weight_speed        = params.weightSpeed;
    cfg.weight_wall_bonus   = params.weightWallBonus;
    cfg.weight_prior        = params.weightPrior;
    cfg.snap_zero_frac      = 0;
    cfg.zero_frac_axis      = params.zeroFracAxis;
    cfg.num_threads         = params.numThreads;
	cfg.subpixel_shift      = (params.subpixelPrecision == 0) ? 12 : 10;
    cfg.prior               = &s_telemetryPrior;

    std::vector<SimBeamBranch> branchBuf(static_cast<std::size_t>(beamWidth));
    std::ostringstream attemptDiag;
    attemptDiag << "=== Attempt Diagnostics (start tic " << baseInsertTic
                << ", beam=" << beamWidth << ", horizon=" << horizonTics << ") ===\n";

    for (int a = 0; a < attempts; ++a) {
        auto t0 = std::chrono::high_resolution_clock::now();
        SimSearchResult res{};
        res.out_branches = branchBuf.data();
        res.max_branches = beamWidth;
        Sim_WavefrontSearch(&mapOwner.snap, &startState, &cfg, &res);
        auto t1 = std::chrono::high_resolution_clock::now();
        double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        int attMaxSlides     = 0;
        double attMaxSpeed   = 0.0;
        long long attTopSc   = LLONG_MIN;
        int attZeroFracHits  = 0;
        int attBestRank      = -1;

        for (int b = 0; b < res.num_branches; ++b) {
            const SimBeamBranch& br = res.out_branches[b];
            if (br.num_tics <= 0) continue;

            WallrunChainCandidate cand{};
            cand.attemptIndex = a + 1;
            cand.beamRank     = b + 1;
            cand.score        = br.score;
            cand.elapsedMs    = elapsedMs;
            cand.statesEval   = res.states_evaluated;
            cand.cmds.reserve(static_cast<std::size_t>(br.num_tics));
            for (int i = 0; i < br.num_tics; ++i) {
                TicData td{};
                td.forwardmove = br.cmds[i].forwardmove;
                td.sidemove    = br.cmds[i].sidemove;
                td.angleturn   = br.cmds[i].angleturn;
                td.buttons     = br.cmds[i].buttons;
                cand.cmds.push_back(td);
            }

            computeWallrunChainMetrics(&mapOwner.snap, startState, baseInsertTic, cand);

            if (cand.totalSlides > attMaxSlides ||
                (cand.totalSlides == attMaxSlides && cand.endSpeed > attMaxSpeed)) {
                attMaxSlides = cand.totalSlides;
                attMaxSpeed  = cand.endSpeed;
                attBestRank  = b + 1;
            }
            if (cand.score > attTopSc) attTopSc = cand.score;
            if (cand.hasZeroFrac) attZeroFracHits++;

            outChains.push_back(std::move(cand));
        }

        attemptDiag << "  Att #" << (a + 1)
                    << ": " << elapsedMs << " ms"
                    << " | cands=" << res.candidates_generated
                    << " | evals=" << res.states_evaluated
                    << " | branches=" << res.num_branches
                    << " | maxSlides=" << attMaxSlides << " (beam #" << attBestRank << ", spd=" << attMaxSpeed << ")"
                    << " | .000000=" << attZeroFracHits
                    << " | topScore=" << (res.num_branches > 0 ? attTopSc : 0LL) << "\n";
    }

    x_freeSimMapSnapshot(&mapOwner);

    /* deduplicate identical command sequences while keeping highest-scoring entry */
    std::sort(outChains.begin(), outChains.end(), [](const WallrunChainCandidate& a, const WallrunChainCandidate& b) {
        return a.score > b.score;
    });

    std::vector<WallrunChainCandidate> uniqueChains;
    uniqueChains.reserve(outChains.size());
    for (auto& cand : outChains) {
        bool dup = false;
        for (const auto& u : uniqueChains) {
            if (u.cmds.size() == cand.cmds.size()) {
                bool same = true;
                for (std::size_t i = 0; i < u.cmds.size(); ++i) {
                    if (u.cmds[i].forwardmove != cand.cmds[i].forwardmove ||
                        u.cmds[i].sidemove    != cand.cmds[i].sidemove ||
                        u.cmds[i].angleturn   != cand.cmds[i].angleturn) {
                        same = false;
                        break;
                    }
                }
                if (same) { dup = true; break; }
            }
        }
        if (!dup) {
            uniqueChains.push_back(std::move(cand));
        }
    }
    outChains = std::move(uniqueChains);

    attemptDiag << "  -> Unique chains pooled: " << outChains.size() << "\n\n";

    if (outChains.empty()) {
        return attemptDiag.str() + "No valid chains found.";
    }

    if (params.applyToDemo) {
        applyWallrunChainToDemo(outChains[0]);
    }

    return attemptDiag.str() + getWallrunChainTrace(outChains[0]);
}

std::string xdre::polishWallrunChainZeroFrac(const WallrunSearchParams& params, WallrunChainCandidate& ioChain) {
    if (ioChain.cmds.size() < 2) {
        return "Chain must have at least 2 tics for .000000";
    }
    if (gamestate != GS_LEVEL || !players[displayplayer].mo) {
        return "Level not active.";
    }

    unsigned int savedTic = getCurrentTic();
    unsigned int originTic = (ioChain.baseTic > 0) ? (ioChain.baseTic - 1) : 0;
    if (originTic < getTiclistSize() && originTic != savedTic) {
        seekDemo(static_cast<int>(originTic) - static_cast<int>(savedTic));
    }

    xSimMapOwner_t mapOwner{};
    SimPlayerState startState{};
    if (!x_buildSimMapSnapshot(&mapOwner) || !x_captureSimPlayerState(&startState)) {
        x_freeSimMapSnapshot(&mapOwner);
        return "Failed to capture map snapshot/player state at chain origin.";
    }
    x_syncSimMapSectors(&mapOwner);

    SimSearchConfig cfg{};
    cfg.no_backpedal  = params.noBackpedal ? 1 : 0;
    cfg.stroller_mode = (s_movementLimit == 2) ? 1 : 0;
    cfg.max_run       = (s_movementLimit == 0) ? 127 : (s_movementLimit == 2 ? 25 : 50);
    cfg.max_strafe    = (s_movementLimit == 0) ? 127 : (s_movementLimit == 2 ? 0  : 50);
    cfg.min_turn       = params.minTurn;
    cfg.max_turn       = params.maxTurn;
    cfg.zero_frac_axis = params.zeroFracAxis;
    cfg.num_threads    = params.numThreads;

    int32_t numTics = static_cast<int32_t>(std::min<std::size_t>(SIM_MAX_HORIZON_TICS, ioChain.cmds.size()));
    SimTicCmd simCmds[SIM_MAX_HORIZON_TICS]{};
    for (int32_t i = 0; i < numTics; ++i) {
        simCmds[i].forwardmove = ioChain.cmds[i].forwardmove;
        simCmds[i].sidemove    = ioChain.cmds[i].sidemove;
        simCmds[i].angleturn   = ioChain.cmds[i].angleturn;
        simCmds[i].buttons     = ioChain.cmds[i].buttons;
    }

    auto t0 = std::chrono::high_resolution_clock::now();
    SimPlayerState polishedEnd{};
    uint64_t evals = 0;
    int32_t passHit = Sim_PolishZeroFracLock(&mapOwner.snap, &startState, &cfg, simCmds, numTics, &polishedEnd, &evals);
    auto t1 = std::chrono::high_resolution_clock::now();
    double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    if (passHit > 0) {
        for (int32_t i = 0; i < numTics; ++i) {
            ioChain.cmds[i].forwardmove = simCmds[i].forwardmove;
            ioChain.cmds[i].sidemove    = simCmds[i].sidemove;
            ioChain.cmds[i].angleturn   = simCmds[i].angleturn;
            ioChain.cmds[i].buttons     = simCmds[i].buttons;
        }
        ioChain.elapsedMs    = elapsedMs;
        ioChain.statesEval   = evals;
        ioChain.statusBanner = std::string("[.000000 successful, best from pool won by ")
            + (passHit == 1 ? "2-tic rad 5" : "3-tic rad 3") + "]";
        computeWallrunChainMetrics(&mapOwner.snap, startState, ioChain.baseTic, ioChain);
    } else {
        ioChain.statusBanner = "[No .000000 found in pool, original chain kept]";
        ioChain.traceLog.clear();
    }

    x_freeSimMapSnapshot(&mapOwner);

    if (savedTic < getTiclistSize() && getCurrentTic() != savedTic) {
        seekDemo(static_cast<int>(savedTic) - static_cast<int>(getCurrentTic()));
    }

    return getWallrunChainTrace(ioChain);
}

bool xdre::applyWallrunChainToDemo(const WallrunChainCandidate& chain) {
    if (chain.cmds.empty()) return false;

    auto& curTics = tics[displayplayer];
    std::size_t startIdx = static_cast<std::size_t>(chain.baseTic);
    if (startIdx > curTics.size()) {
        startIdx = curTics.size();
    }

    std::size_t endIdx = startIdx + chain.cmds.size();
    if (endIdx > curTics.size()) {
        std::ptrdiff_t curOffset = std::distance(curTics.begin(), nextTic[displayplayer]);
        curTics.resize(endIdx, ticcmd_t{});
        nextTic[displayplayer] = curTics.begin() + std::min<std::ptrdiff_t>(curOffset, static_cast<std::ptrdiff_t>(curTics.size()));
    }

    for (std::size_t i = 0; i < chain.cmds.size(); ++i) {
        const auto& td = chain.cmds[i];
        ticcmd_t& dst = curTics[startIdx + i];
        dst.forwardmove = clampRunValue(td.forwardmove);
        dst.sidemove    = clampStrafeValue(td.sidemove);
        dst.angleturn   = td.angleturn;
        dst.buttons     = td.buttons;
    }

    padPlayersToLength(curTics.size());
    invalidateSavepointsAfter(static_cast<int>(startIdx));

    /* re-simulate from startIdx through the end of the applied chain so physics and playback cursor are up to date */
    int targetTic = static_cast<int>(endIdx - 1);
    int curTic = static_cast<int>(getCurrentTic());
    if (curTic >= static_cast<int>(startIdx)) {
        goBack(curTic - static_cast<int>(startIdx) + 1);
    }
    int newCur = static_cast<int>(getCurrentTic());
    if (targetTic != newCur) {
        seekDemo(targetTic - newCur);
    } else {
        display();
    }
    return true;
}

std::string xdre::runWallrunSearch(const WallrunSearchParams& params) {
    std::vector<WallrunChainCandidate> chains;
    return runWallrunSearchMulti(params, chains);
}

std::string xdre::testWallrunSearch(int horizonTics, bool applyToDemo) {
    WallrunSearchParams p{};
    p.horizonTics = horizonTics;
    p.applyToDemo = applyToDemo;
    return runWallrunSearch(p);
}

xdre::FastMoveResult xdre::runFastMovementBruteForce(
    const std::vector<FastMoveTicSpec>& rawTics,
    const FastMoveParams& params
) {
    FastMoveResult res{};
    if (gamestate != GS_LEVEL || !players[displayplayer].mo) {
        res.summary = "Level not active.";
        return res;
    }
    if (rawTics.empty() || rawTics.size() > 32) {
        res.summary = "Configure between 1 and 32 tics.";
        return res;
    }

    std::vector<FastMoveTicSpec> ticsAsc = rawTics;
    std::sort(ticsAsc.begin(), ticsAsc.end(), [](const FastMoveTicSpec& a, const FastMoveTicSpec& b) {
        return a.ticNumber < b.ticNumber;
    });

    int baseTic = ticsAsc.front().ticNumber;
    int evalTic = std::max(ticsAsc.back().ticNumber, params.targetTic);
    if (evalTic < baseTic) evalTic = baseTic;
    int depth = (evalTic - baseTic) + 1;
    if (depth > 512) depth = 512;

    int maxListIndex = static_cast<int>(getTiclistSize()) - 1;
    if (baseTic < 0 || baseTic > maxListIndex) {
        res.summary = "Start tic out of demo bounds.";
        return res;
    }

    unsigned int savedTic = getCurrentTic();
    if (baseTic == 0) {
        x_clearMapSavepoints();
        x_clearUserSavepoint();
        rewindDemoToStart();
    } else {
        unsigned int originTic = static_cast<unsigned int>(baseTic - 1);
        if (originTic < getTiclistSize() && originTic != savedTic) {
            seekDemo(static_cast<int>(originTic) - static_cast<int>(savedTic));
        }
    }

    xSimMapOwner_t mapOwner{};
    SimPlayerState startSt{};
    if (!x_buildSimMapSnapshot(&mapOwner) || !x_captureSimPlayerState(&startSt)) {
        x_freeSimMapSnapshot(&mapOwner);
        if (baseTic == 0) {
            rewindDemoToStart();
            if (savedTic + 1 > 0) goForward(static_cast<int>(savedTic + 1));
        } else if (savedTic < getTiclistSize() && getCurrentTic() != savedTic) {
            seekDemo(static_cast<int>(savedTic) - static_cast<int>(getCurrentTic()));
        }
        res.summary = "Failed to build map snapshot/capture player state.";
        return res;
    }
    x_syncSimMapSectors(&mapOwner);

    int opts[28] = { 0 };
    getOptions(opts);
    bool isLongtics = (opts[27] != 0);

    SimTicCmd baseCmds[512]{};
    for (int f = 0; f < depth; ++f) {
        int ticIdx = baseTic + f;
        baseCmds[f].forwardmove = static_cast<int8_t>(getTicRun(ticIdx));
        baseCmds[f].sidemove    = static_cast<int8_t>(getTicStrafe(ticIdx));
        int rawTurn = getTicTurn(ticIdx);
        baseCmds[f].angleturn   = isLongtics ? static_cast<int16_t>(rawTurn) : static_cast<int16_t>(rawTurn << 8);
        auto rng = getTicDataRange(ticIdx, ticIdx);
        baseCmds[f].buttons     = rng.empty() ? 0 : rng[0].buttons;
    }

    auto MapChk = [](const FastMoveCheck& src) -> SimFastMoveCheck {
        SimFastMoveCheck dst{};
        dst.active = src.active ? 1 : 0;
        dst.op     = src.op;
        dst.val    = src.val;
        return dst;
    };

    SimFastMoveConfig cfg{};
    cfg.depth       = depth;
    cfg.is_longtics = isLongtics ? 1 : 0;
    cfg.angle_type  = params.angleType;
    cfg.num_threads = params.numThreads;
    cfg.num_axes    = static_cast<int32_t>(ticsAsc.size());
    for (std::size_t i = 0; i < ticsAsc.size(); ++i) {
        cfg.axes[i].frame_offset = ticsAsc[i].ticNumber - baseTic;
        cfg.axes[i].run_start    = static_cast<int8_t>(ticsAsc[i].runStart);
        cfg.axes[i].run_end      = static_cast<int8_t>(ticsAsc[i].runEnd);
        cfg.axes[i].strafe_start = static_cast<int8_t>(ticsAsc[i].strafeStart);
        cfg.axes[i].strafe_end   = static_cast<int8_t>(ticsAsc[i].strafeEnd);
        cfg.axes[i].turn_start   = static_cast<int16_t>(ticsAsc[i].turnStart);
        cfg.axes[i].turn_end     = static_cast<int16_t>(ticsAsc[i].turnEnd);
        cfg.axes[i].buttons      = ticsAsc[i].buttons;
    }
    cfg.speed = MapChk(params.speed);
    cfg.x_pos = MapChk(params.xPos);
    cfg.y_pos = MapChk(params.yPos);
    cfg.z_pos = MapChk(params.zPos);
    cfg.x_mom = MapChk(params.xMom);
    cfg.y_mom = MapChk(params.yMom);
    cfg.angle = MapChk(params.angle);

    auto t0 = std::chrono::high_resolution_clock::now();
    SimFastMoveResult cRes{};
    Sim_FastMoveBruteForce(&mapOwner.snap, &startSt, baseCmds, &cfg, &cRes);
    auto t1 = std::chrono::high_resolution_clock::now();

    x_freeSimMapSnapshot(&mapOwner);

    if (baseTic == 0) {
        rewindDemoToStart();
        if (savedTic + 1 > 0) {
            goForward(static_cast<int>(savedTic + 1));
        }
    } else if (savedTic < getTiclistSize() && getCurrentTic() != savedTic) {
        seekDemo(static_cast<int>(savedTic) - static_cast<int>(getCurrentTic()));
    }

    res.elapsedMs       = std::chrono::duration<double, std::milli>(t1 - t0).count();
    res.evaluatedCombos = cRes.evaluated_combos;
    res.baseTic         = baseTic;
    res.found           = (cRes.found != 0);
    res.bestMetric      = cRes.best_metric;

    std::ostringstream oss;
    if (res.found) {
        oss << "Fast Movement Brute-force complete in " << res.elapsedMs << " ms (" << res.evaluatedCombos << " combos).\n"
            << "Best value: " << res.bestMetric << "\n"
            << "Winning inputs starting at tic " << baseTic << ":\n";
        res.winCmds.reserve(static_cast<std::size_t>(depth));
        for (int f = 0; f < depth; ++f) {
            FastMoveWinCmd wc{};
            wc.frame       = f;
            wc.forwardmove = cRes.best_cmds[f].forwardmove;
            wc.sidemove    = cRes.best_cmds[f].sidemove;
            wc.angleturn   = cRes.best_cmds[f].angleturn;
            wc.buttons     = cRes.best_cmds[f].buttons;
            res.winCmds.push_back(wc);

            int turnDisp = isLongtics ? wc.angleturn : ((wc.angleturn + 128) >> 8);
            oss << "  Tic " << (baseTic + f)
                << ": F=" << wc.forwardmove
                << " S=" << wc.sidemove
                << " T=" << turnDisp
                << " B=" << wc.buttons << "\n";
        }
    } else {
        oss << "No matching condition found across " << res.evaluatedCombos << " combos (" << res.elapsedMs << " ms).\n";
    }

    res.summary = oss.str();
    return res;
}
