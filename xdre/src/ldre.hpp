#ifndef __XDRE_HPP
#define __XDRE_HPP

#include <string>
#include <vector>
#include <functional>
#include <cstdio>

enum SpStyle {
    SP_NOSAVE = -1,
    SP_USER = 0,
    SP_START = 1,
    SP_AUTO = 2
};

struct BruteTic {
    unsigned int tic;
    int fire; //-1=no, 0=both, 1=yes
    int use; //-1=no, 0=both, 1=yes
    bool turnsAreAngles; // use absolute angles instead of turns
    std::vector<signed char> turnCmds;
    std::vector<signed char> runCmds;
    std::vector<signed char> strafeCmds;
};

struct BruteCheck {
    unsigned int tic;
    bool use;
    std::function<bool(int)> rngFunc;
    std::function<bool(int)> damageFunc;
    std::function<bool(double)> xPosFunc;
    std::function<bool(double)> yPosFunc;
    std::function<bool(double)> zPosFunc;
    std::function<bool(double)> xMomFunc;
    std::function<bool(double)> yMomFunc;
    std::function<bool(double)> speedFunc;
};

namespace xdre {
    //you better call this
    void init(int argc, char** argv);
    //
    bool bruteForce(std::vector<BruteTic> bruteTics, BruteCheck const& bruteCheck, bool const& abort);
    //does sdl events, mainly moving window and resize, maybe in future walkcam
    //currently shuts down whole program without asking anything if you close
    //xdre through sdl window
    void doSdlEvents();
    //better be in "wb"/"rb" mode
    bool save(std::FILE* file);
    bool load(std::FILE* file);
    void strafeFifty(signed char val);
    void setSavepoint();
    void unsetSavepoint();
    //goes fwd/bwd numTics
    void seekDemo(int numTics);
    void copyTic();
    void copyTicX(int val);
    void deleteTic();
    void deleteTicX(int val);
    void newTic();
    //changes displayplayer, does NOT change consoleplayer
    void changePlayerView(unsigned int plr);
    //set palette shit on/off (blood, pickups etc)
    void toggleBlood();
    void toggleFire();
    void toggleUse();
    void changeWeapon(char wpn);
    void getOptions(int array[]);
    void changeOptions(int options[]);
    //direction 0 is TL64, 1 is TR64, mode 0 is both, mode 1 is turn only, mode 2 is run cmds
    void transpose(bool direction, char mode = 0);
    void run(signed char val);
    void strafe(signed char val);
    void turn(signed short val);
    void setTurnStep(int step);
    void turnStepLeft();
    void turnStepRight();
	void runStepFwd();
    void runStepBwd();
    void strafeStepLeft();
    void strafeStepRight();

    void setSavepointStyle(int style);
    void setLocalSavepointSlots(int slots);
    int getLocalSavepointSlots();
    void setIterAnchorInterval(int tics);
    int getIterAnchorInterval();
	void setSavepointsPaused(bool paused);
    bool getSavepointsPaused();
	bool exportSavepoints(const char* filepath, std::string& outError);
    bool importSavepoints(const char* filepath, std::string& outError);

    void setLinedefCheck(int linedef);
    void setSectorCheck(int sector);
    void setThingCheck(int thing);

    std::string getTicString(unsigned int n);
    unsigned int getTiclistSize();
    int getRngIndex();
    double getXPos();
    double getYPos();
    double getZPos();
    double getXDist();
    double getYDist();
    double getZDist();
    double getXMom();
    double getYMom();
    double getDistanceMoved();
    double getDirectionMoved();
    void setAngleType(int type);
    unsigned short getAngle(short type);
    bool getUseSuccess();
    bool getLinedefCrossed();
    double getLinedefVertex(int v, int xy);
    double getSectorInfo(int field);
    double getThingInfo(int field);
    double getDistanceFromLine();
    int getDoneDamage();
    float getTime();
    unsigned int getCurrentTic();
    unsigned int getSavepointTic();
    int getSavepointStyle();
    bool getBlood();

    int getCurrentStrafe(int i, int listLength);
    int getCurrentRun(int i, int listLength);
    int getCurrentTurn(int i, int listLength);
	
	int getTicRun(int ticIndex);
    int getTicStrafe(int ticIndex);
    int getTicTurn(int ticIndex);
	
	struct TicData {
        signed char forwardmove = 0;
        signed char sidemove = 0;
        signed short angleturn = 0;
        unsigned char buttons = 0;
    };

    std::vector<TicData> getTicDataRange(int startTic, int endTic);
    bool appendTicsToEnd(const std::vector<TicData>& newTics);
	
	void setMovementLimit(int mode);
    int getMovementLimit();
	
	unsigned int getLevelStartTic();
	
	void toggleAutomap();
    bool getAutomapActive();
	void toggleAutomapFollow();
    bool getAutomapFollow();
	void panAutomap(int dx, int dy);
	void zoomAutomap(int direction);
	void toggleBlockmapGrid();
    bool getBlockmapGrid();
    void toggleThingHealth();
    bool getThingHealth();
    void toggleThingIndex();
    bool getThingIndex();
	
	bool exportTelemetryCSV(const char* filepath);
	std::string verifySimParity();
	
	struct WallrunSearchParams {
    int horizonTics      = 8;
    int beamWidth        = 5376;
    int setupNoSlideTics = 0;
    int attemptCount     = 1;
    bool noBackpedal     = false;
    int minTurn          = -32;
    int maxTurn          = 32;
    int weightProgress   = 16;
    int weightSpeed      = 24;
    int weightWallBonus  = 35;
    int weightPrior      = 100;
    bool snapZeroFrac    = false;
    int zeroFracAxis     = 0; /* 0 = auto (X or Y), 1 = X axis only, 2 = Y axis only */
    bool useTarget       = false;
    double targetX       = 0.0;
    double targetY       = 0.0;
    bool applyToDemo     = false;
	int numThreads = 0;
	int subpixelPrecision = 0; /* 0 = normal (4x4), 1 = high (1x1) */
};

struct WallrunChainCandidate {
    int attemptIndex     = 0;
    int beamRank         = 0;
    double startX        = 0.0;
    double startY        = 0.0;
    double endX          = 0.0;
    double endY          = 0.0;
    double startSpeed    = 0.0;
    double endSpeed      = 0.0;
    double endMomX       = 0.0;
    double endMomY       = 0.0;
    double netDist       = 0.0;
    long long score      = 0;
    int totalSlides      = 0;
    bool hasZeroFrac     = false;
    unsigned int baseTic = 0;
    double elapsedMs     = 0.0;
    uint64_t statesEval  = 0;
    std::string statusBanner;
    std::vector<TicData> cmds;
    mutable std::string traceLog; /* lazily formatted on demand so 2048+ rows load in <2 ms */
};

struct FastMoveTicSpec {
        int ticNumber = 0;
        int runStart = 0, runEnd = 0;
        int strafeStart = 0, strafeEnd = 0;
        int turnStart = 0, turnEnd = 0;
        unsigned char buttons = 0;
    };

    struct FastMoveCheck {
        bool active = false;
        int op = 0; /* 0:=, 1:!=, 2:>=, 3:>, 4:<=, 5:<, 6:Min, 7:Max, 8:acap */
        double val = 0.0;
    };

    struct FastMoveParams {
        int targetTic = 0;
        int angleType = 3; /* 0: LT, 1: FA, 2: deg, 3: BA */
        int numThreads = 0; /* 0 = auto (all cores), 1..32 = explicit thread count */
        FastMoveCheck speed;
        FastMoveCheck xPos;
        FastMoveCheck yPos;
        FastMoveCheck zPos;
        FastMoveCheck xMom;
        FastMoveCheck yMom;
        FastMoveCheck angle;
        bool checkUse = false;
    };

    struct FastMoveWinCmd {
        int frame = 0;
        int forwardmove = 0;
        int sidemove = 0;
        int angleturn = 0;
        unsigned int buttons = 0;
    };

    struct FastMoveResult {
        bool found = false;
        int baseTic = 0;
        double elapsedMs = 0.0;
        uint64_t evaluatedCombos = 0;
        double bestMetric = 0.0;
        std::string summary;
        std::vector<FastMoveWinCmd> winCmds;
    };

    FastMoveResult runFastMovementBruteForce(
        const std::vector<FastMoveTicSpec>& tics,
        const FastMoveParams& params
    );

std::string loadTelemetryPriorCSV(const char* filepath, bool resetExisting = false);
std::string getTelemetryPriorSummary();
void resetTelemetryPrior();
std::string runWallrunSearch(const WallrunSearchParams& params);
std::string runWallrunSearchMulti(const WallrunSearchParams& params, std::vector<WallrunChainCandidate>& outChains);
std::string getWallrunChainTrace(const WallrunChainCandidate& chain);
std::string polishWallrunChainZeroFrac(const WallrunSearchParams& params, WallrunChainCandidate& ioChain);
bool applyWallrunChainToDemo(const WallrunChainCandidate& chain);
std::string testWallrunSearch(int horizonTics, bool applyToDemo);
};


#endif // __XDRE_HPP
