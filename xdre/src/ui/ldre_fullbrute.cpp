/* LDRE: Full brute-force dialog
 * Author(s): ooferdww */

#include "ldre_mainwindow.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

static std::string FbGetExeDir() {
#ifdef _WIN32
    char path[MAX_PATH] = "";
    if (GetModuleFileNameA(NULL, path, MAX_PATH) > 0) {
        char* lastSlash = std::strrchr(path, '\\');
        if (!lastSlash) lastSlash = std::strrchr(path, '/');
        if (lastSlash) {
            *(lastSlash + 1) = '\0';
            return std::string(path);
        }
    }
#else
    char path[4096] = "";
    ssize_t len = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (len > 0) {
        path[len] = '\0';
        char* lastSlash = std::strrchr(path, '/');
        if (lastSlash) {
            *(lastSlash + 1) = '\0';
            return std::string(path);
        }
    }
#endif
    return "";
}

static std::string FbGetWorkDir() {
    std::string base = FbGetExeDir();
    return base.empty() ? "bf" : (base + "bf");
}

static void FbCreateDir(const std::string& path) {
#ifdef _WIN32
    CreateDirectoryA(path.c_str(), NULL);
#else
    mkdir(path.c_str(), 0755);
#endif
}

static bool FbDeleteDirRecursive(const std::string& path) {
#ifdef _WIN32
    std::string searchPath = path + "\\*.*";
    WIN32_FIND_DATAA fd;
    HANDLE hFind = FindFirstFileA(searchPath.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return false;

    bool allDeleted = true;
    do {
        if (std::strcmp(fd.cFileName, ".") != 0 && std::strcmp(fd.cFileName, "..") != 0) {
            std::string itemPath = path + "\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!FbDeleteDirRecursive(itemPath)) allDeleted = false;
            } else {
                SetFileAttributesA(itemPath.c_str(), FILE_ATTRIBUTE_NORMAL);
                bool deleted = false;
                for (int attempt = 0; attempt < 10; ++attempt) {
                    if (DeleteFileA(itemPath.c_str())) { deleted = true; break; }
                    Sleep(50);
                }
                if (!deleted) allDeleted = false;
            }
        }
    } while (FindNextFileA(hFind, &fd));
    FindClose(hFind);

    if (allDeleted) {
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (RemoveDirectoryA(path.c_str())) return true;
            Sleep(50);
        }
    }
    return false;
#else
    DIR* dir = opendir(path.c_str());
    if (!dir) return false;
    bool allDeleted = true;
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
        if (std::strcmp(entry->d_name, ".") == 0 || std::strcmp(entry->d_name, "..") == 0) continue;
        std::string itemPath = path + "/" + entry->d_name;
        struct stat st;
        if (stat(itemPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            if (!FbDeleteDirRecursive(itemPath)) allDeleted = false;
        } else {
            if (unlink(itemPath.c_str()) != 0) allDeleted = false;
        }
    }
    closedir(dir);
    return allDeleted ? (rmdir(path.c_str()) == 0) : false;
#endif
}

struct FbTicItem {
    int ticNumber = 0;
    std::string runStr = "0:0";
    std::string strafeStr = "0:0";
    std::string turnStr = "0:0";
    int fire = 0;   // 0: no, 1: yes
    int use = 0;    // 0: no, 1: yes
    int weapon = 0; // 0: none

    int runSize = 1;
    int strafeSize = 1;
    int turnSize = 1;
    std::vector<int> runFactors;
    std::vector<int> strafeFactors;
    std::vector<int> turnFactors;
};

struct FbCheckItem {
    bool active = false;
    int op = 0; // 0:=, 1:!=, 2:>=, 3:>, 4:<=, 5:<, 6:Min, 7:Max, 8:acap
    std::string val = "0";
};

struct FbSourceTicSnapshot {
    int run = 0;
    int strafe = 0;
    int turn = 0;
};

struct FbWinCmd {
    int frame = -1;
    int forwardmove = 0;
    int sidemove = 0;
    int angleturn = 0;
    unsigned int buttons = 0;
};

struct FbTask {
    int taskIndex = 0;
    std::string command;
};

struct FbWorker {
    int taskIndex = 0;
#ifdef _WIN32
    HANDLE hProcess = nullptr;
    HANDLE hThread = nullptr;
    DWORD pid = 0;
#else
    pid_t pid = 0;
#endif
};

struct FullBruteforceRuntime {
    // persistent config across dialog open/close
    std::vector<FbTicItem> tics;
    int selectedTic = -1;
    int initialTic = 0;
    int targetTic = 0;
    int autoRangePreset = 3;
    bool autoFireEnabled = false;
    int autoFireStartTic = 0;
    int autoFireGap = 1;

    std::string exePath =
#ifdef _WIN32
        "dsda-doom.exe";
#else
        "dsda-doom";
#endif
    std::string iwadPath;
    std::string pwadPath;
    std::string demoPath;
    std::string extraArgs = "-bf_quiet -nosound -nomusic -nojoy -geom 320x240";
    int threadGoal = 8;
    bool nomo = false;

    FbCheckItem chkSpeed, chkDamage, chkX, chkY, chkZ, chkMomX, chkMomY, chkRng, chkAngle, chkItem, chkLinedef, chkUse;
    int chkAngleType = 3;
    int chkItemMode = 0;
    int chkItemIndex = 0;
    int chkLinedefType = 0;

    // capture fresh snapshot of demo tics each time the dialog opens
    std::vector<FbSourceTicSnapshot> sourceTicSnapshot;

    // background worker sync
    std::thread supervisorThread;
    std::mutex stateMutex;
    std::mutex cleanupMutex;
    std::atomic<bool> isRunning{false};
    std::atomic<bool> abortRequested{false};
    std::atomic<int> completedTasks{0};
    std::atomic<int> totalTasks{0};
    std::atomic<bool> uiDirty{false};
    std::atomic<bool> pendingApply{false};

    std::string statusMessage;
    std::string resultDetails;
    int pendingBaseTic = -1;
    std::vector<FbWinCmd> pendingWinCmds;

    // active widget IDs
    bool syncingFields = false;
    int ticListId = 0;
    int ticIdxInputId = 0, runInputId = 0, strafeInputId = 0, turnInputId = 0;
    int fireComboId = 0, useComboId = 0;
    int targetTicInputId = 0;
    int speedChkId = 0, speedOpId = 0, speedValId = 0;
    int damageChkId = 0, damageOpId = 0, damageValId = 0;
    int xChkId = 0, xOpId = 0, xValId = 0;
    int yChkId = 0, yOpId = 0, yValId = 0;
    int zChkId = 0, zOpId = 0, zValId = 0;
    int momXChkId = 0, momXOpId = 0, momXValId = 0;
    int momYChkId = 0, momYOpId = 0, momYValId = 0;
    int rngChkId = 0, rngOpId = 0, rngValId = 0;
    int angleChkId = 0, angleOpId = 0, angleUnitId = 0, angleValId = 0;
    int itemChkId = 0, itemModeId = 0, itemIdxId = 0;
    int linedefChkId = 0, linedefTypeId = 0, linedefValId = 0;
    int useChkId = 0;
    int autoFireStartId = 0, autoFireGapId = 0;
    int progressBarId = 0;
    int startCancelBtnId = 0;
    int statusLabelId = 0;
    int logViewId = 0;
};

static std::pair<int, int> FbParseRange(const std::string& str, int minLimit, int maxLimit) {
    if (str.empty()) return {0, 0};
    auto colon = str.find(':');
    int low = 0, high = 0;
    try {
        if (colon == std::string::npos) {
            low = high = std::stoi(str);
        } else {
            low = std::stoi(str.substr(0, colon));
            high = std::stoi(str.substr(colon + 1));
        }
    } catch (...) {
        return {0, 0};
    }
    low = (std::max)(minLimit, (std::min)(maxLimit, low));
    high = (std::max)(minLimit, (std::min)(maxLimit, high));
    return {low, high};
}

static std::string FbCalcAutoRange(int centerVal, int rangeRadius, int minBound, int maxBound) {
    int fromVal = centerVal + rangeRadius;
    int toVal = centerVal - rangeRadius;
    int high = (std::max)(fromVal, toVal);
    int low  = (std::min)(fromVal, toVal);
    int offset = 0;
    if (high > maxBound) offset = high - maxBound;
    else if (low < minBound) offset = low - minBound;
    fromVal = (std::max)(minBound, (std::min)(maxBound, fromVal - offset));
    toVal   = (std::max)(minBound, (std::min)(maxBound, toVal - offset));
    return std::to_string(fromVal) + ":" + std::to_string(toVal);
}

static std::vector<int> FbGetFactors(int rangeSize, int maxThreads) {
    std::vector<int> factors;
    if (rangeSize < 2) return factors;
    int limit = (std::min)(rangeSize, maxThreads);
    for (int i = 2; i <= limit; ++i) factors.push_back(i);
    return factors;
}

static bool FbBacktrack(const std::vector<std::vector<int>>& input,
                        std::vector<std::pair<int, int>>& current,
                        int index, int product, int target,
                        std::vector<std::pair<int, int>>& out) {
    if (product == target) { out = current; return true; }
    if (index >= static_cast<int>(input.size()) || product > target || target % product != 0) return false;
    if (FbBacktrack(input, current, index + 1, product, target, out)) return true;
    for (int factor : input[index]) {
        if (product * factor <= target && (target % (product * factor) == 0)) {
            current.push_back({factor, index});
            if (FbBacktrack(input, current, index + 1, product * factor, target, out)) return true;
            current.pop_back();
        }
    }
    return false;
}

static std::vector<std::vector<std::string>> FbProduceRangeIncrements(
    const std::vector<std::pair<int, int>>& winningPairs,
    const std::vector<FbTicItem>& tics) {
    std::vector<int> lowerVals, rangeSizes;
    for (const auto& tic : tics) {
        auto r = FbParseRange(tic.runStr, -128, 127);
        auto s = FbParseRange(tic.strafeStr, -128, 127);
        auto t = FbParseRange(tic.turnStr, -128, 127);
        lowerVals.push_back((std::min)(r.first, r.second));
        lowerVals.push_back((std::min)(s.first, s.second));
        lowerVals.push_back((std::min)(t.first, t.second));
        rangeSizes.push_back(std::abs(r.first - r.second) + 1);
        rangeSizes.push_back(std::abs(s.first - s.second) + 1);
        rangeSizes.push_back(std::abs(t.first - t.second) + 1);
    }
    std::vector<int> splitFactors(rangeSizes.size(), 1);
    for (const auto& pair : winningPairs) {
        if (pair.second >= 0 && pair.second < static_cast<int>(splitFactors.size())) {
            splitFactors[pair.second] = pair.first;
        }
    }
    std::vector<std::vector<std::string>> increments(rangeSizes.size());
    for (size_t i = 0; i < rangeSizes.size(); ++i) {
        int factor = splitFactors[i], rSize = rangeSizes[i], lVal = lowerVals[i];
        if (factor > 1) {
            int q = rSize / factor, rem = rSize % factor, curr = lVal;
            for (int j = 0; j < factor; ++j) {
                int sz = (j < rem) ? (q + 1) : q;
                increments[i].push_back(std::to_string(curr) + ":" + std::to_string(curr + sz - 1));
                curr += sz;
            }
        } else {
            increments[i].push_back(std::to_string(lVal) + ":" + std::to_string(lVal + rSize - 1));
        }
    }
    return increments;
}

static std::vector<std::vector<std::string>> FbProduceFinalCombinations(
    const std::vector<std::vector<std::string>>& increments, int taskCount) {
    std::vector<std::vector<std::string>> out;
    std::vector<int> indices(increments.size(), 0);
    for (int i = 0; i < taskCount; ++i) {
        std::vector<std::string> combo;
        for (size_t j = 0; j < increments.size(); ++j) combo.push_back(increments[j][indices[j]]);
        out.push_back(std::move(combo));
        for (size_t j = 0; j < increments.size(); ++j) {
            indices[j]++;
            if (indices[j] < static_cast<int>(increments[j].size())) break;
            indices[j] = 0;
        }
    }
    return out;
}

#ifndef _WIN32
static std::vector<std::string> FbSplitCommandLinePosix(const std::string& cmd) {
    std::vector<std::string> args;
    std::string current;
    bool inQuotes = false;
    for (char c : cmd) {
        if (c == '"') {
            inQuotes = !inQuotes;
        } else if (!inQuotes && std::isspace(static_cast<unsigned char>(c))) {
            if (!current.empty()) { args.push_back(current); current.clear(); }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) args.push_back(current);
    return args;
}
#endif

static int FbGetSelectedComplevel() {
    static const int kAllowed[] = {2, 3, 4, 9, 11, 21};
    int opts[28] = {0};
    xdre::getOptions(opts);
    for (int cl : kAllowed) {
        if (opts[0] == cl) return cl;
    }
    return 2;
}

static void FbRunSupervisor(std::shared_ptr<FullBruteforceRuntime> rt,
                            std::vector<FbTicItem> ticsSnapshot,
                            int movementLimit,
                            int complevel,
                            std::string trackedLinedefStr) {
#ifdef _WIN32
    SetEnvironmentVariableA("SDL_VIDEODRIVER", "dummy");
    SetEnvironmentVariableA("SDL_AUDIODRIVER", "dummy");
#else
    setenv("SDL_VIDEODRIVER", "dummy", 1);
    setenv("SDL_AUDIODRIVER", "dummy", 1);
#endif

    auto SetStatus = [&](const std::string& msg) {
        std::lock_guard<std::mutex> lk(rt->stateMutex);
        rt->statusMessage = msg;
        rt->uiDirty.store(true, std::memory_order_release);
    };

    auto CleanupWorkDir = [&]() {
        std::lock_guard<std::mutex> lk(rt->cleanupMutex);
        FbDeleteDirRecursive(FbGetWorkDir());
    };

    std::sort(ticsSnapshot.begin(), ticsSnapshot.end(), [](const FbTicItem& a, const FbTicItem& b) {
        return a.ticNumber < b.ticNumber;
    });

    int numWorkers = (std::max)(1, rt->threadGoal);
    int runMinLim    = (movementLimit == 0) ? -128 : -50;
    int runMaxLim    = (movementLimit == 0) ?  127 :  50;
    int strafeMinLim = (movementLimit == 0) ? -128 : (movementLimit == 1 ? -50 : 0);
    int strafeMaxLim = (movementLimit == 0) ?  127 : (movementLimit == 1 ?  50 : 0);

    std::vector<std::vector<int>> factorTree;
    long long totalCombinations = 1;
    for (auto& tic : ticsSnapshot) {
        auto r = FbParseRange(tic.runStr, runMinLim, runMaxLim);
        auto s = FbParseRange(tic.strafeStr, strafeMinLim, strafeMaxLim);
        auto t = FbParseRange(tic.turnStr, -128, 127);
        tic.runStr = std::to_string(r.first) + ":" + std::to_string(r.second);
        tic.strafeStr = (movementLimit == 2) ? "0:0" : (std::to_string(s.first) + ":" + std::to_string(s.second));
        tic.turnStr = std::to_string(t.first) + ":" + std::to_string(t.second);

        tic.runSize    = std::abs(r.first - r.second) + 1;
        tic.strafeSize = (movementLimit == 2) ? 1 : (std::abs(s.first - s.second) + 1);
        tic.turnSize   = std::abs(t.first - t.second) + 1;

        tic.runFactors    = FbGetFactors(tic.runSize, numWorkers * 4);
        tic.strafeFactors = FbGetFactors(tic.strafeSize, numWorkers * 4);
        tic.turnFactors   = FbGetFactors(tic.turnSize, numWorkers * 4);

        factorTree.push_back(tic.runFactors);
        factorTree.push_back(tic.strafeFactors);
        factorTree.push_back(tic.turnFactors);

        totalCombinations *= (std::max)(1, tic.runSize);
        totalCombinations *= (std::max)(1, tic.strafeSize);
        totalCombinations *= (std::max)(1, tic.turnSize);
    }

    int targetMultiplier = 16;
    if (totalCombinations < static_cast<long long>(numWorkers) * targetMultiplier) {
        targetMultiplier = (std::max)(1, static_cast<int>(totalCombinations / numWorkers));
    }
    int desiredTarget = numWorkers * targetMultiplier;
    int bestFoundSlices = 1;
    std::vector<std::pair<int, int>> cur, winningPairs;
    bool matchFound = false;

    for (int mult = targetMultiplier; mult >= 1 && !matchFound; --mult) {
        int baseCand = numWorkers * mult;
        for (int delta = 0; delta <= 2; ++delta) {
            int testSlices = baseCand - delta;
            if (testSlices < 1) continue;
            cur.clear();
            if (FbBacktrack(factorTree, cur, 0, 1, testSlices, winningPairs)) {
                bestFoundSlices = testSlices;
                matchFound = true;
                break;
            }
        }
    }
    if (!matchFound) {
        for (int t = desiredTarget; t >= 1; --t) {
            int rem = t % numWorkers;
            if (rem == 0 || rem <= 2 || (numWorkers - rem) <= 2) {
                cur.clear();
                if (FbBacktrack(factorTree, cur, 0, 1, t, winningPairs)) {
                    bestFoundSlices = t;
                    break;
                }
            }
        }
    }

    auto increments = FbProduceRangeIncrements(winningPairs, ticsSnapshot);
    auto finalCombinations = FbProduceFinalCombinations(increments, bestFoundSlices);

    int baseTic = ticsSnapshot.empty() ? 0 : ticsSnapshot.front().ticNumber;
    int endTic  = ticsSnapshot.empty() ? 0 : ticsSnapshot.back().ticNumber;

    std::string bfDir = FbGetWorkDir();
    FbCreateDir(bfDir);

    int actualWorkers = (std::min)(numWorkers, static_cast<int>(finalCombinations.size()));
    std::vector<std::ofstream> queueFiles(actualWorkers);
    for (int w = 0; w < actualWorkers; ++w) {
        queueFiles[w].open(bfDir + "/brs_queue_" + std::to_string(w) + ".txt", std::ios::out | std::ios::trunc);
    }

    for (size_t i = 0; i < finalCombinations.size(); ++i) {
        int targetWorker = static_cast<int>(i % actualWorkers);
        std::string sliceLine;
        size_t comboIdx = 0;
        for (size_t f = 0; f < ticsSnapshot.size(); ++f) {
            int frameOffset = ticsSnapshot[f].ticNumber - baseTic;
            std::string rS = finalCombinations[i][comboIdx++];
            std::string sS = finalCombinations[i][comboIdx++];
            std::string tS = finalCombinations[i][comboIdx++];
            sliceLine += "bf.frame " + std::to_string(frameOffset) + " " + rS + " " + sS + " " + tS;
            std::string flags;
            if (ticsSnapshot[f].fire == 1) flags += "a";
            if (ticsSnapshot[f].use == 1)  flags += "u";
            if (!flags.empty()) sliceLine += " " + flags;
            if (ticsSnapshot[f].weapon > 0) sliceLine += " c" + std::to_string(ticsSnapshot[f].weapon);
            if (f + 1 < ticsSnapshot.size()) sliceLine += "; ";
        }
        queueFiles[targetWorker] << sliceLine << "\n";
    }
    for (int w = 0; w < actualWorkers; ++w) queueFiles[w].close();

    // build condition string
    std::vector<std::string> condTokens;
    auto AppendCond = [&](const FbCheckItem& c, const char* name) {
        if (!c.active) return;
        const char* opStr = "==";
        if (c.op == 1) opStr = "!=";
        else if (c.op == 2) opStr = ">=";
        else if (c.op == 3) opStr = ">";
        else if (c.op == 4) opStr = "<=";
        else if (c.op == 5) opStr = "<";
        else if (c.op == 6) opStr = "min";
        else if (c.op == 7) opStr = "max";
        else if (c.op == 8) opStr = "acap";
        if (c.op == 6 || c.op == 7) condTokens.push_back(std::string(name) + " " + opStr);
        else condTokens.push_back(std::string(name) + " " + opStr + " " + c.val);
    };

    AppendCond(rt->chkSpeed, "spd");
    AppendCond(rt->chkDamage, "dmg");
    AppendCond(rt->chkX, "x");
    AppendCond(rt->chkY, "y");
    AppendCond(rt->chkZ, "z");
    AppendCond(rt->chkMomX, "vx");
    AppendCond(rt->chkMomY, "vy");
    AppendCond(rt->chkUse, "use");
    AppendCond(rt->chkRng, "rng");

    if (rt->chkAngle.active) {
        const char* angNames[] = {"ang_lt", "ang_fa", "ang_deg", "ang_ba"};
        int idx = (rt->chkAngleType >= 0 && rt->chkAngleType < 4) ? rt->chkAngleType : 0;
        AppendCond(rt->chkAngle, angNames[idx]);
    }
    if (rt->chkItem.active) {
        const char* itemCodes[] = {
            "rkc", "ykc", "bkc", "rsk", "ysk", "bsk",
            "f", "p", "sg", "cg", "rl", "pg", "bfg", "cs", "ssg"
        };
        if (rt->chkItemIndex >= 0 && rt->chkItemIndex < 15) {
            std::string prefix = (rt->chkItemMode == 0) ? "have " : "lack ";
            condTokens.push_back(prefix + itemCodes[rt->chkItemIndex]);
        }
    }
    if (rt->chkLinedef.active && !rt->chkLinedef.val.empty()) {
        std::string lType = (rt->chkLinedefType == 0) ? "act " : "skip ";
        condTokens.push_back(lType + rt->chkLinedef.val);
    }

    std::string condStr;
    for (size_t c = 0; c < condTokens.size(); ++c) {
        condStr += condTokens[c];
        if (c + 1 < condTokens.size()) condStr += ", ";
    }
    if (condStr.empty()) {
        int trackedLine = -1;
        try { trackedLine = std::stoi(trackedLinedefStr); } catch (...) {}
        condStr = (trackedLine > 0) ? ("act " + std::to_string(trackedLine)) : "spd max";
    }

    auto IsRelativePath = [](const std::string& p) -> bool {
#ifdef _WIN32
        return (p.find(":\\") == std::string::npos && p.find(":/") == std::string::npos);
#else
        return (!p.empty() && p[0] != '/');
#endif
    };

    int maxTargetTic = (std::max)(endTic, rt->targetTic);
    int totalDepth = (maxTargetTic - baseTic) + 1;

    std::vector<FbTask> taskQueue;
    for (int w = 0; w < actualWorkers; ++w) {
        std::string exePath = rt->exePath;
        if (IsRelativePath(exePath)) exePath = FbGetExeDir() + exePath;
        std::string cmd = "\"" + exePath + "\" ";

        if (!rt->iwadPath.empty()) {
            std::string iwad = IsRelativePath(rt->iwadPath) ? (FbGetExeDir() + rt->iwadPath) : rt->iwadPath;
            cmd += "-iwad \"" + iwad + "\" ";
        }
        if (!rt->pwadPath.empty()) {
            if (rt->pwadPath.front() == '"' || rt->pwadPath.find(' ') != std::string::npos) {
                cmd += "-file " + rt->pwadPath + " ";
            } else {
                std::string pwad = IsRelativePath(rt->pwadPath) ? (FbGetExeDir() + rt->pwadPath) : rt->pwadPath;
                cmd += "-file \"" + pwad + "\" ";
            }
        }
        if (!rt->extraArgs.empty()) cmd += rt->extraArgs + " ";

        cmd += "-recordfromto \"" + rt->demoPath + "\" \"outputdemo" + std::to_string(w) + ".lmp\" ";
        cmd += "-skiptic " + std::to_string(baseTic + 100000) + " ";
        cmd += "-bf_start_tic " + std::to_string(baseTic) + " ";

        if (rt->extraArgs.find("-complevel") == std::string::npos &&
            rt->extraArgs.find("-cl") == std::string::npos) {
            cmd += "-complevel " + std::to_string(complevel) + " ";
        }

        cmd += "-bf_queue \"brs_queue_" + std::to_string(w) + ".txt\" ";
        cmd += "-quit_after_brute_force -command \"";
        if (rt->nomo) cmd += "bf.nomo; ";

        for (int t = baseTic; t <= maxTargetTic; ++t) {
            bool modulated = false;
            for (const auto& item : ticsSnapshot) {
                if (item.ticNumber == t) { modulated = true; break; }
            }
            if (!modulated) cmd += "bf.keep " + std::to_string(t - baseTic) + "; ";
        }
        cmd += "bf.start " + std::to_string(totalDepth) + " " + condStr + "\"";
        taskQueue.push_back({w, std::move(cmd)});
    }

    bool isMinSearch = false, isMaxSearch = false, isAcapSearch = false;
    double acapTarget = 0.0;
    auto ParseAcapVal = [](const std::string& str) -> double {
        auto slash = str.find('/');
        if (slash != std::string::npos) {
            long long intPart = std::stoll(str.substr(0, slash));
            unsigned long long fracPart = std::stoull(str.substr(slash + 1));
            double mag = static_cast<double>(std::llabs(intPart)) + (static_cast<double>(fracPart) / 65536.0);
            return (!str.empty() && str[0] == '-') ? -mag : mag;
        }
        return std::stod(str);
    };

    for (const auto* item : {&rt->chkSpeed, &rt->chkDamage, &rt->chkX, &rt->chkY, &rt->chkZ,
                             &rt->chkMomX, &rt->chkMomY, &rt->chkRng, &rt->chkAngle}) {
        if (item->active) {
            if (item->op == 6) isMinSearch = true;
            if (item->op == 7) isMaxSearch = true;
            if (item->op == 8) {
                isAcapSearch = true;
                try { acapTarget = ParseAcapVal(item->val); } catch (...) { acapTarget = 0.0; }
            }
        }
    }
    bool isOptimization = (isMinSearch || isMaxSearch || isAcapSearch);
    double bestTargetValue = isMinSearch ? (std::numeric_limits<double>::max)() : -(std::numeric_limits<double>::max)();
    double bestAcapDiff = (std::numeric_limits<double>::max)();
    int winningTaskIndex = -1;

    rt->totalTasks.store(static_cast<int>(taskQueue.size()), std::memory_order_release);
    rt->completedTasks.store(0, std::memory_order_release);
    SetStatus("Running (0 / " + std::to_string(taskQueue.size()) + " tasks complete)...");

    int concurrentLimit = (std::min)(actualWorkers, static_cast<int>(taskQueue.size()));
    std::vector<FbWorker> activeWorkers;

    while ((!taskQueue.empty() || !activeWorkers.empty()) && !rt->abortRequested.load(std::memory_order_acquire)) {
        while (static_cast<int>(activeWorkers.size()) < concurrentLimit && !taskQueue.empty() && !rt->abortRequested.load(std::memory_order_acquire)) {
            FbTask task = std::move(taskQueue.back());
            taskQueue.pop_back();
            std::string logName = bfDir + "/process_output" + std::to_string(task.taskIndex) + ".txt";
#ifdef _WIN32
            SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
            HANDLE hLog = CreateFileA(logName.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            STARTUPINFOA si{};
            PROCESS_INFORMATION pi{};
            si.cb = sizeof(si);
            si.dwFlags |= STARTF_USESTDHANDLES;
            si.hStdOutput = hLog;
            si.hStdError = hLog;
            si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

            std::vector<char> cmdBuf(task.command.begin(), task.command.end());
            cmdBuf.push_back('\0');
            if (CreateProcessA(NULL, cmdBuf.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, bfDir.c_str(), &si, &pi)) {
                activeWorkers.push_back({task.taskIndex, pi.hProcess, pi.hThread, pi.dwProcessId});
            }
            if (hLog != INVALID_HANDLE_VALUE) CloseHandle(hLog);
#else
            std::vector<std::string> argStrings = FbSplitCommandLinePosix(task.command);
            if (!argStrings.empty()) {
                pid_t pid = fork();
                if (pid == 0) {
                    if (chdir(bfDir.c_str()) != 0) _exit(127);
                    int logFd = open(logName.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
                    if (logFd >= 0) {
                        dup2(logFd, STDOUT_FILENO);
                        dup2(logFd, STDERR_FILENO);
                        close(logFd);
                    }
                    std::vector<char*> argv;
                    argv.reserve(argStrings.size() + 1);
                    for (auto& s : argStrings) argv.push_back(&s[0]);
                    argv.push_back(nullptr);
                    execvp(argv[0], argv.data());
                    _exit(127);
                } else if (pid > 0) {
                    activeWorkers.push_back({task.taskIndex, pid});
                }
            }
#endif
        }

        for (size_t i = 0; i < activeWorkers.size(); ) {
            bool finished = false;
            int taskIdx = activeWorkers[i].taskIndex;
#ifdef _WIN32
            DWORD exitCode = 0;
            if (GetExitCodeProcess(activeWorkers[i].hProcess, &exitCode) && exitCode != STILL_ACTIVE) {
                finished = true;
                CloseHandle(activeWorkers[i].hProcess);
                CloseHandle(activeWorkers[i].hThread);
            }
#else
            int status = 0;
            if (waitpid(activeWorkers[i].pid, &status, WNOHANG) > 0) {
                finished = true;
            }
#endif
            if (finished) {
                activeWorkers.erase(activeWorkers.begin() + i);
                int done = rt->completedTasks.fetch_add(1, std::memory_order_acq_rel) + 1;

                std::ifstream f(bfDir + "/process_output" + std::to_string(taskIdx) + ".txt");
                std::string line;
                bool taskSucceeded = false;
                double taskBestVal = isMinSearch ? (std::numeric_limits<double>::max)() : -(std::numeric_limits<double>::max)();
                bool foundCandidate = false;

                while (std::getline(f, line)) {
                    auto pos = line.find("New best:");
                    if (pos != std::string::npos) {
                        taskSucceeded = true;
                        auto eqPos = line.find('=', pos);
                        if (eqPos != std::string::npos) {
                            try {
                                double val = std::stod(line.substr(eqPos + 1));
                                if (isAcapSearch) {
                                    double diff = std::abs(val - acapTarget);
                                    if (diff < bestAcapDiff) { bestAcapDiff = diff; taskBestVal = val; foundCandidate = true; }
                                } else if (isMinSearch && val < taskBestVal) { taskBestVal = val; foundCandidate = true; }
                                else if (isMaxSearch && val > taskBestVal)   { taskBestVal = val; foundCandidate = true; }
                            } catch (...) {}
                        }
                    } else if (line.find("complete (SUCCESS)") != std::string::npos) {
                        taskSucceeded = true;
                    }
                }

                if (isOptimization) {
                    if (foundCandidate && (isAcapSearch || (isMinSearch && taskBestVal < bestTargetValue) || (isMaxSearch && taskBestVal > bestTargetValue))) {
                        bestTargetValue = taskBestVal;
                        winningTaskIndex = taskIdx;
                        std::lock_guard<std::mutex> lk(rt->stateMutex);
                        rt->resultDetails = "Best so far: " + std::to_string(bestTargetValue) + " (worker " + std::to_string(taskIdx) + ")\n";
                    }
                    SetStatus("Running (" + std::to_string(done) + " / " + std::to_string(rt->totalTasks.load()) + " tasks complete)...");
                } else if (taskSucceeded && winningTaskIndex < 0) {
                    winningTaskIndex = taskIdx;
                    taskQueue.clear();
                    for (auto& w : activeWorkers) {
#ifdef _WIN32
                        TerminateProcess(w.hProcess, 0);
                        WaitForSingleObject(w.hProcess, 500);
                        CloseHandle(w.hProcess);
                        CloseHandle(w.hThread);
#else
                        kill(w.pid, SIGKILL);
                        waitpid(w.pid, nullptr, 0);
#endif
                    }
                    activeWorkers.clear();
                    break;
                } else {
                    SetStatus("Running (" + std::to_string(done) + " / " + std::to_string(rt->totalTasks.load()) + " tasks complete)...");
                }
            } else {
                ++i;
            }
        }

        if (!isOptimization && winningTaskIndex >= 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    for (auto& w : activeWorkers) {
#ifdef _WIN32
        TerminateProcess(w.hProcess, 0);
        WaitForSingleObject(w.hProcess, 2000);
        CloseHandle(w.hProcess);
        CloseHandle(w.hThread);
#else
        kill(w.pid, SIGKILL);
        waitpid(w.pid, nullptr, 0);
#endif
    }
    activeWorkers.clear();

    if (rt->abortRequested.load(std::memory_order_acquire)) {
        CleanupWorkDir();
        SetStatus("Search aborted by user.");
    } else if (winningTaskIndex >= 0) {
        std::string winLogPath = bfDir + "/process_output" + std::to_string(winningTaskIndex) + ".txt";
        std::vector<FbWinCmd> parsedCmds;
        {
            std::ifstream logIn(winLogPath);
            std::string line;
            while (std::getline(logIn, line)) {
                auto pos = line.find("BF_WIN_CMD ");
                if (pos != std::string::npos) {
                    int frame = 0, fwd = 0, str = 0, turn = 0;
                    unsigned int btns = 0;
                    if (std::sscanf(line.c_str() + pos + 11, "%d: %d %d %d %u", &frame, &fwd, &str, &turn, &btns) == 5) {
                        if (frame >= 0 && frame < totalDepth) {
                            if (static_cast<int>(parsedCmds.size()) <= frame) parsedCmds.resize(frame + 1);
                            parsedCmds[frame] = {frame, fwd, str, turn, btns};
                        }
                    }
                }
            }
        }
        CleanupWorkDir();

        std::ostringstream summary;
        summary << "Winning inputs starting at tic " << baseTic << ":\n";
        for (const auto& c : parsedCmds) {
            if (c.frame >= 0) {
                summary << "  Tic " << (baseTic + c.frame)
                        << ": F=" << c.forwardmove
                        << " S=" << c.sidemove
                        << " T=" << ((c.angleturn + 128) >> 8)
                        << " B=" << c.buttons << "\n";
            }
        }
        {
            std::lock_guard<std::mutex> lk(rt->stateMutex);
            rt->resultDetails += summary.str();
            rt->statusMessage = "Search complete: solution found (worker " + std::to_string(winningTaskIndex) + ").";
            if (!parsedCmds.empty()) {
                rt->pendingBaseTic = baseTic;
                rt->pendingWinCmds = std::move(parsedCmds);
                rt->pendingApply.store(true, std::memory_order_release);
            }
        }
    } else {
        CleanupWorkDir();
        SetStatus("Search finished: no matching condition found.");
    }

#ifdef _WIN32
    SetEnvironmentVariableA("SDL_VIDEODRIVER", NULL);
    SetEnvironmentVariableA("SDL_AUDIODRIVER", NULL);
#else
    unsetenv("SDL_VIDEODRIVER");
    unsetenv("SDL_AUDIODRIVER");
#endif

    rt->isRunning.store(false, std::memory_order_release);
    rt->uiDirty.store(true, std::memory_order_release);
}

void LdreMainWindow::CleanupFullBruteforce() {
    if (!m_fbRuntime) return;
    m_fbRuntime->abortRequested.store(true, std::memory_order_release);
    if (m_fbRuntime->supervisorThread.joinable()) {
        m_fbRuntime->supervisorThread.join();
    }
}

void LdreMainWindow::PollBackgroundTasks() {
    PollSegmentReload();
    if (!m_fbRuntime) return;
    if (!m_fbRuntime->uiDirty.exchange(false, std::memory_order_acq_rel)) return;

    // apply winning inputs on the main UI thread if ready
    if (m_fbRuntime->pendingApply.exchange(false, std::memory_order_acq_rel)) {
        std::vector<FbWinCmd> winCmds;
        int baseTic = -1;
        {
            std::lock_guard<std::mutex> lk(m_fbRuntime->stateMutex);
            winCmds = std::move(m_fbRuntime->pendingWinCmds);
            baseTic = m_fbRuntime->pendingBaseTic;
            m_fbRuntime->pendingBaseTic = -1;
        }

        int opts[28] = {0};
        xdre::getOptions(opts);
        bool isLongtics = (opts[27] != 0);
        int maxListIndex = static_cast<int>(xdre::getTiclistSize()) - 1;

        for (const auto& wc : winCmds) {
            if (wc.frame < 0) continue;
            int ticIdx = baseTic + wc.frame;
            if (ticIdx < 0 || ticIdx > maxListIndex) continue;

            int cur = static_cast<int>(xdre::getCurrentTic());
            if (ticIdx != cur) xdre::seekDemo(ticIdx - cur);

            unsigned char existingBtns = 0;
            auto existingRange = xdre::getTicDataRange(ticIdx, ticIdx);
            if (!existingRange.empty()) existingBtns = existingRange[0].buttons;

            xdre::run(static_cast<signed char>(wc.forwardmove));
            xdre::strafe(static_cast<signed char>(wc.sidemove));
            if (isLongtics) xdre::turn(static_cast<signed short>(wc.angleturn));
            else xdre::turn(static_cast<signed short>(static_cast<signed char>((wc.angleturn + 128) >> 8)));

            if (((wc.buttons & 1) != 0) != ((existingBtns & 1) != 0)) xdre::toggleFire();
            if (((wc.buttons & 2) != 0) != ((existingBtns & 2) != 0)) xdre::toggleUse();
            if (wc.buttons & 4) xdre::changeWeapon(static_cast<char>(((wc.buttons >> 3) & 7) + 1));
        }

        if (baseTic >= 0 && baseTic < static_cast<int>(m_ticMomentumValid.size())) {
            std::fill(m_ticMomentumValid.begin() + baseTic, m_ticMomentumValid.end(), 0);
        }

        int destTic = (m_fbRuntime->targetTic >= 0) ? m_fbRuntime->targetTic : m_fbRuntime->initialTic;
        int targetIdx = (std::min)(destTic, maxListIndex);
        int curTic = static_cast<int>(xdre::getCurrentTic());
        if (targetIdx >= 0 && targetIdx != curTic) xdre::seekDemo(targetIdx - curTic);
        RefreshFromSimulation();
    }

    // update FullBruteforce dialog widgets if the window is currently open
    auto it = m_dialogs.find(DialogId::FullBruteforce);
    if (it != m_dialogs.end() && it->second && it->second->IsOpen()) {
        auto* dlgPtr = it->second.get();
        bool running = m_fbRuntime->isRunning.load(std::memory_order_acquire);
        int done = m_fbRuntime->completedTasks.load(std::memory_order_acquire);
        int total = m_fbRuntime->totalTasks.load(std::memory_order_acquire);
        float prog = (total > 0) ? (static_cast<float>(done) / static_cast<float>(total)) : 0.0f;

        std::string statusCopy, logCopy;
        {
            std::lock_guard<std::mutex> lk(m_fbRuntime->stateMutex);
            statusCopy = m_fbRuntime->statusMessage;
            logCopy = m_fbRuntime->resultDetails;
        }

        dlgPtr->SetProgressBar(m_fbRuntime->progressBarId, running ? prog : (done > 0 && done >= total ? 1.0f : 0.0f));
        dlgPtr->SetWidgetText(m_fbRuntime->startCancelBtnId, running ? "Cancel Search" : "Start Search");
        dlgPtr->SetWidgetText(m_fbRuntime->statusLabelId, statusCopy);
        dlgPtr->SetLogText(m_fbRuntime->logViewId, logCopy);
    }
}

void LdreMainWindow::OpenFullBruteforceDialog() {
    if (!m_fbRuntime) {
        m_fbRuntime = std::make_shared<FullBruteforceRuntime>();
        m_fbRuntime->iwadPath = m_iwadPath;
        m_fbRuntime->pwadPath = m_pwadPath;
        int hw = static_cast<int>(std::thread::hardware_concurrency());
        if (hw < 1) hw = 8;
        m_fbRuntime->threadGoal = (m_fbThreadGoal > 0) ? m_fbThreadGoal : hw;
    }

    auto rt = m_fbRuntime;
    rt->initialTic   = static_cast<int>(xdre::getCurrentTic());
    rt->targetTic    = rt->initialTic;
    rt->chkAngleType = (std::max)(0, (std::min)(3, m_selectedAngleType));

    // reset tic snapshot
    rt->sourceTicSnapshot.clear();
    int totalDemoTics = static_cast<int>(xdre::getTiclistSize());
    if (totalDemoTics > 0) {
        rt->sourceTicSnapshot.reserve(static_cast<size_t>(totalDemoTics));
        for (int t = 0; t < totalDemoTics; ++t) {
            rt->sourceTicSnapshot.push_back({
                xdre::getTicRun(t),
                xdre::getTicStrafe(t),
                xdre::getTicTurn(t)
            });
        }
    }

    auto dlg = std::make_unique<lynxui::NativeWindow>();
    const float fs = m_win.FontScale();
    const int dlgW = static_cast<int>(std::lround(710 * fs));
    const int dlgH = static_cast<int>(std::lround(825 * fs));

    if (!dlg->CreateRelativeTo(m_win, "Full Brute-force", dlgW, dlgH, 40, 20, false)) {
        return;
    }

    lynxui::NativeWindow* dlgPtr = dlg.get();
    const int pad       = static_cast<int>(std::lround(12 * fs));
    const int rowH      = static_cast<int>(std::lround(18 * fs));
    const int ctrlH     = static_cast<int>(std::lround(22 * fs));
    const int rightEdge = dlgW - pad;
    int y = static_cast<int>(std::lround(10 * fs));

    auto AddSeparator = [&]() {
        y += static_cast<int>(std::lround(4 * fs));
        lynxui::Widget sep{};
        sep.type = lynxui::WidgetType::Separator;
        sep.rect = {pad, y, rightEdge - pad, 1};
        dlg->AddWidget(sep);
        y += static_cast<int>(std::lround(7 * fs));
    };

    auto SetInputSafe = [dlgPtr](int id, const std::string& val, bool enabled) {
        if (!dlgPtr) return;
        if (auto* w = dlgPtr->FindWidget(id)) {
            w->enabled = enabled;
            w->input.buffer = val;
            w->input.caret = val.size();
            w->input.selAnchor = val.size();
            dlgPtr->InvalidateRectRegion(w->rect);
        }
    };

    auto SyncSelectedTic = [rt, dlgPtr, SetInputSafe]() {
        if (!dlgPtr) return;
        rt->syncingFields = true;
        if (rt->selectedTic >= 0 && rt->selectedTic < static_cast<int>(rt->tics.size())) {
            const auto& t = rt->tics[rt->selectedTic];
            SetInputSafe(rt->ticIdxInputId, std::to_string(t.ticNumber), true);
            SetInputSafe(rt->runInputId, t.runStr, true);
            SetInputSafe(rt->strafeInputId, t.strafeStr, true);
            SetInputSafe(rt->turnInputId, t.turnStr, true);
            if (auto* fw = dlgPtr->FindWidget(rt->fireComboId)) { fw->enabled = true; fw->combo.selectedIndex = t.fire; dlgPtr->InvalidateRectRegion(fw->rect); }
            if (auto* uw = dlgPtr->FindWidget(rt->useComboId))  { uw->enabled = true; uw->combo.selectedIndex = t.use;  dlgPtr->InvalidateRectRegion(uw->rect); }
        } else {
            SetInputSafe(rt->ticIdxInputId, "", false);
            SetInputSafe(rt->runInputId, "", false);
            SetInputSafe(rt->strafeInputId, "", false);
            SetInputSafe(rt->turnInputId, "", false);
            if (auto* fw = dlgPtr->FindWidget(rt->fireComboId)) { fw->enabled = false; dlgPtr->InvalidateRectRegion(fw->rect); }
            if (auto* uw = dlgPtr->FindWidget(rt->useComboId))  { uw->enabled = false; dlgPtr->InvalidateRectRegion(uw->rect); }
        }
        dlgPtr->SyncListBox(rt->ticListId, static_cast<int>(rt->tics.size()), rt->selectedTic, true);
        rt->syncingFields = false;
    };

    // tics and conditions row
    const int topY   = y;
    const int leftW  = static_cast<int>(std::lround(315 * fs));
    const int rightX = pad + leftW + static_cast<int>(std::lround(14 * fs));
    const int rightW = rightEdge - rightX;

    int ly = topY;
    {
        lynxui::Widget hdr{};
        hdr.type = lynxui::WidgetType::Label;
        hdr.rect = {pad, ly, leftW, ctrlH};
        hdr.text = "Tics to Brute-force";
        hdr.hasCustomTextColor = true;
        hdr.textColor = {120, 200, 255, 255};
        dlg->AddWidget(hdr);
        ly += ctrlH + 4;

        int btnW = static_cast<int>(std::lround(82 * fs));
        lynxui::Widget addBtn{};
        addBtn.type = lynxui::WidgetType::Button;
        addBtn.rect = {pad, ly, btnW, ctrlH};
        addBtn.text = "Add Tic";
        addBtn.on_click = [rt, SyncSelectedTic](int) {
            FbTicItem item{};
            int startTic = static_cast<int>(xdre::getCurrentTic());
            int maxTic = (std::max)(0, static_cast<int>(xdre::getTiclistSize()) - 1);
            startTic = (std::max)(0, (std::min)(startTic, maxTic));

            if (rt->tics.empty()) {
                item.ticNumber = startTic;
            } else {
                int candidate = startTic;
                for (; candidate >= 0; --candidate) {
                    bool exists = false;
                    for (const auto& t : rt->tics) if (t.ticNumber == candidate) { exists = true; break; }
                    if (!exists) break;
                }
                if (candidate < 0) {
                    for (candidate = startTic + 1; candidate <= maxTic; ++candidate) {
                        bool exists = false;
                        for (const auto& t : rt->tics) if (t.ticNumber == candidate) { exists = true; break; }
                        if (!exists) break;
                    }
                }
                item.ticNumber = (candidate >= 0 && candidate <= maxTic) ? candidate : 0;
            }
            rt->tics.push_back(item);
            std::sort(rt->tics.begin(), rt->tics.end(), [](const FbTicItem& a, const FbTicItem& b) {
                return a.ticNumber < b.ticNumber;
            });
            for (int i = 0; i < static_cast<int>(rt->tics.size()); ++i) {
                if (rt->tics[i].ticNumber == item.ticNumber) { rt->selectedTic = i; break; }
            }
            SyncSelectedTic();
        };
        dlg->AddWidget(addBtn);

        lynxui::Widget remBtn{};
        remBtn.type = lynxui::WidgetType::Button;
        remBtn.rect = {pad + btnW + 6, ly, btnW, ctrlH};
        remBtn.text = "Remove";
        remBtn.on_click = [rt, SyncSelectedTic](int) {
            if (rt->selectedTic >= 0 && rt->selectedTic < static_cast<int>(rt->tics.size())) {
                rt->tics.erase(rt->tics.begin() + rt->selectedTic);
                if (rt->selectedTic >= static_cast<int>(rt->tics.size())) rt->selectedTic = static_cast<int>(rt->tics.size()) - 1;
                SyncSelectedTic();
            }
        };
        dlg->AddWidget(remBtn);
        ly += ctrlH + 5;

        int listH = static_cast<int>(std::lround(145 * fs));
        lynxui::Widget lb{};
        lb.type = lynxui::WidgetType::ListBox;
        lb.rect = {pad, ly, leftW, listH};
        lb.listBox.showHeader = false;
        lb.listBox.showIndexColumn = false;
        lb.listBox.followCurrent = false;
        lb.listBox.invertWheelScrub = false;
        lb.listBox.scrollbarVisible = true;
        lb.listBox.scrollbarWidth = 10;
        lb.listBox.get_row_text = [rt](int row) -> std::string {
            if (row < 0 || row >= static_cast<int>(rt->tics.size())) return "";
            const auto& t = rt->tics[row];
            return "Tic " + std::to_string(t.ticNumber) + " (R:" + t.runStr + " S:" + t.strafeStr + " T:" + t.turnStr + ")";
        };
        lb.listBox.on_select_row = [rt, SyncSelectedTic](int row) {
            if (row >= 0 && row < static_cast<int>(rt->tics.size())) {
                rt->selectedTic = row;
                SyncSelectedTic();
            }
        };
        rt->ticListId = dlg->AddWidget(lb);
        ly += listH + 6;

        int lblW  = dlg->MeasureText("Tic Index:") + static_cast<int>(std::lround(8 * fs));
        int inpW  = static_cast<int>(std::lround(82 * fs));
        int col2X = pad + lblW + inpW + 12;
        int lbl2W = dlg->MeasureText("Strafe:") + static_cast<int>(std::lround(8 * fs));

        auto AddLabel = [&](int x, int yPos, int w, const char* txt) {
            lynxui::Widget l{};
            l.type = lynxui::WidgetType::Label;
            l.rect = {x, yPos, w, ctrlH};
            l.text = txt;
            dlg->AddWidget(l);
        };

        AddLabel(pad, ly, lblW, "Tic Index:");
        {
            lynxui::Widget inp{};
            inp.type = lynxui::WidgetType::TextInput;
            inp.rect = {pad + lblW + 4, ly, inpW, ctrlH};
            inp.enabled = false;
            inp.input.digitsOnly = true;
            inp.input.on_change = [rt, dlgPtr](const std::string& s) {
                if (rt->syncingFields || rt->selectedTic < 0 || rt->selectedTic >= static_cast<int>(rt->tics.size())) return;
                if (s.empty() || s == "-") return;
                try {
                    rt->tics[rt->selectedTic].ticNumber = (std::max)(0, std::stoi(s));
                    if (dlgPtr) dlgPtr->InvalidateListBoxRow(rt->ticListId, rt->selectedTic);
                } catch (...) {}
            };
            rt->ticIdxInputId = dlg->AddWidget(inp);
        }
        ly += ctrlH + 4;

        AddLabel(pad, ly, lblW, "Run:");
        {
            lynxui::Widget inp{};
            inp.type = lynxui::WidgetType::TextInput;
            inp.rect = {pad + lblW + 4, ly, inpW, ctrlH};
            inp.enabled = false;
            inp.input.on_change = [rt, dlgPtr](const std::string& s) {
                if (rt->syncingFields || rt->selectedTic < 0 || rt->selectedTic >= static_cast<int>(rt->tics.size())) return;
                rt->tics[rt->selectedTic].runStr = s;
                if (dlgPtr) dlgPtr->InvalidateListBoxRow(rt->ticListId, rt->selectedTic);
            };
            rt->runInputId = dlg->AddWidget(inp);
        }

        AddLabel(col2X, ly, lbl2W, "Strafe:");
        {
            lynxui::Widget inp{};
            inp.type = lynxui::WidgetType::TextInput;
            inp.rect = {col2X + lbl2W + 4, ly, inpW, ctrlH};
            inp.enabled = false;
            inp.input.on_change = [rt, dlgPtr](const std::string& s) {
                if (rt->syncingFields || rt->selectedTic < 0 || rt->selectedTic >= static_cast<int>(rt->tics.size())) return;
                rt->tics[rt->selectedTic].strafeStr = s;
                if (dlgPtr) dlgPtr->InvalidateListBoxRow(rt->ticListId, rt->selectedTic);
            };
            rt->strafeInputId = dlg->AddWidget(inp);
        }
        ly += ctrlH + 4;

        AddLabel(pad, ly, lblW, "Turn:");
        {
            lynxui::Widget inp{};
            inp.type = lynxui::WidgetType::TextInput;
            inp.rect = {pad + lblW + 4, ly, inpW, ctrlH};
            inp.enabled = false;
            inp.input.on_change = [rt, dlgPtr](const std::string& s) {
                if (rt->syncingFields || rt->selectedTic < 0 || rt->selectedTic >= static_cast<int>(rt->tics.size())) return;
                rt->tics[rt->selectedTic].turnStr = s;
                if (dlgPtr) dlgPtr->InvalidateListBoxRow(rt->ticListId, rt->selectedTic);
            };
            rt->turnInputId = dlg->AddWidget(inp);
        }
        ly += ctrlH + 4;

        AddLabel(pad, ly, lblW, "Fire:");
        {
            lynxui::Widget cb{};
            cb.type = lynxui::WidgetType::ComboBox;
            cb.rect = {pad + lblW + 4, ly, static_cast<int>(std::lround(72 * fs)), ctrlH};
            cb.enabled = false;
            cb.combo.items = {"No", "Yes"};
            cb.combo.on_select = [rt](int idx, const std::string&) {
                if (rt->selectedTic >= 0 && rt->selectedTic < static_cast<int>(rt->tics.size())) {
                    rt->tics[rt->selectedTic].fire = idx;
                }
            };
            rt->fireComboId = dlg->AddWidget(cb);
        }

        AddLabel(col2X, ly, lbl2W, "Use:");
        {
            lynxui::Widget cb{};
            cb.type = lynxui::WidgetType::ComboBox;
            cb.rect = {col2X + lbl2W + 4, ly, static_cast<int>(std::lround(72 * fs)), ctrlH};
            cb.enabled = false;
            cb.combo.items = {"No", "Yes"};
            cb.combo.on_select = [rt](int idx, const std::string&) {
                if (rt->selectedTic >= 0 && rt->selectedTic < static_cast<int>(rt->tics.size())) {
                    rt->tics[rt->selectedTic].use = idx;
                }
            };
            rt->useComboId = dlg->AddWidget(cb);
        }
        ly += ctrlH + 4;
    }

    int ry = topY;
    {
        const char* clearText = "Clear All";
        const char* tgtTitle  = "Conditions to match on tic:";
        int clearW  = dlg->MeasureText(clearText) + static_cast<int>(std::lround(18 * fs));
        int tgtLblW = dlg->MeasureText(tgtTitle) + static_cast<int>(std::lround(8 * fs));
        int tgtInpX = rightX + tgtLblW + 4;
        int tgtInpW = (std::max)(48, rightEdge - clearW - 8 - tgtInpX);

        lynxui::Widget tgtLbl{};
        tgtLbl.type = lynxui::WidgetType::Label;
        tgtLbl.rect = {rightX, ry, tgtLblW, ctrlH};
        tgtLbl.text = tgtTitle;
        tgtLbl.hasCustomTextColor = true;
        tgtLbl.textColor = {120, 200, 255, 255};
        dlg->AddWidget(tgtLbl);

        lynxui::Widget tgtInp{};
        tgtInp.type = lynxui::WidgetType::TextInput;
        tgtInp.rect = {tgtInpX, ry, tgtInpW, ctrlH};
        tgtInp.input.digitsOnly = true;
        tgtInp.input.buffer = std::to_string(rt->targetTic);
        tgtInp.input.caret = tgtInp.input.buffer.size();
        tgtInp.input.selAnchor = tgtInp.input.caret;
        tgtInp.input.on_change = [rt](const std::string& s) {
            if (s.empty() || s == "-") return;
            try { rt->targetTic = (std::max)(0, std::stoi(s)); } catch (...) {}
        };
        rt->targetTicInputId = dlg->AddWidget(tgtInp);

        lynxui::Widget clearBtn{};
        clearBtn.type = lynxui::WidgetType::Button;
        clearBtn.rect = {rightEdge - clearW, ry, clearW, ctrlH};
        clearBtn.text = clearText;
        clearBtn.on_click = [this, rt, dlgPtr, SetInputSafe, SyncSelectedTic](int) {
            rt->tics.clear();
            rt->selectedTic    = -1;
            rt->targetTic      = rt->initialTic;
            rt->chkAngleType   = (std::max)(0, (std::min)(3, m_selectedAngleType));
            rt->chkItemMode    = 0;
            rt->chkItemIndex   = 0;
            rt->chkLinedefType = 0;

            rt->chkSpeed   = FbCheckItem{};
            rt->chkDamage  = FbCheckItem{};
            rt->chkX       = FbCheckItem{};
            rt->chkY       = FbCheckItem{};
            rt->chkZ       = FbCheckItem{};
            rt->chkMomX    = FbCheckItem{};
            rt->chkMomY    = FbCheckItem{};
            rt->chkRng     = FbCheckItem{};
            rt->chkAngle   = FbCheckItem{};
            rt->chkItem    = FbCheckItem{};
            rt->chkLinedef = FbCheckItem{};
            rt->chkUse     = FbCheckItem{};

            SyncSelectedTic();

            if (!dlgPtr) return;
            SetInputSafe(rt->targetTicInputId, std::to_string(rt->targetTic), true);

            auto ResetCheckRow = [dlgPtr, SetInputSafe](int chkId, int opId, int valId) {
                if (auto* cw = dlgPtr->FindWidget(chkId)) {
                    cw->checked = false;
                    dlgPtr->InvalidateRectRegion(cw->rect);
                }
                if (auto* ow = dlgPtr->FindWidget(opId)) {
                    ow->combo.selectedIndex = 0;
                    dlgPtr->InvalidateRectRegion(ow->rect);
                }
                if (valId > 0) {
                    SetInputSafe(valId, "0", true);
                }
            };

            ResetCheckRow(rt->speedChkId, rt->speedOpId, rt->speedValId);
            ResetCheckRow(rt->damageChkId, rt->damageOpId, rt->damageValId);
            ResetCheckRow(rt->xChkId, rt->xOpId, rt->xValId);
            ResetCheckRow(rt->yChkId, rt->yOpId, rt->yValId);
            ResetCheckRow(rt->zChkId, rt->zOpId, rt->zValId);
            ResetCheckRow(rt->momXChkId, rt->momXOpId, rt->momXValId);
            ResetCheckRow(rt->momYChkId, rt->momYOpId, rt->momYValId);
            ResetCheckRow(rt->rngChkId, rt->rngOpId, rt->rngValId);
            ResetCheckRow(rt->angleChkId, rt->angleOpId, rt->angleValId);
            ResetCheckRow(rt->linedefChkId, rt->linedefTypeId, rt->linedefValId);

            if (auto* uw = dlgPtr->FindWidget(rt->angleUnitId)) {
                uw->combo.selectedIndex = rt->chkAngleType;
                dlgPtr->InvalidateRectRegion(uw->rect);
            }
            if (auto* icw = dlgPtr->FindWidget(rt->itemChkId)) {
                icw->checked = false;
                dlgPtr->InvalidateRectRegion(icw->rect);
            }
            if (auto* imw = dlgPtr->FindWidget(rt->itemModeId)) {
                imw->combo.selectedIndex = 0;
                dlgPtr->InvalidateRectRegion(imw->rect);
            }
            if (auto* iiw = dlgPtr->FindWidget(rt->itemIdxId)) {
                iiw->combo.selectedIndex = 0;
                dlgPtr->InvalidateRectRegion(iiw->rect);
            }
            if (auto* usew = dlgPtr->FindWidget(rt->useChkId)) {
                usew->checked = false;
                dlgPtr->InvalidateRectRegion(usew->rect);
            }
        };
        dlg->AddWidget(clearBtn);
        ry += ctrlH + 5;

        const std::vector<std::string> ops8 = {"=", "!=", ">=", ">", "<=", "<", "Min", "Max"};
        const std::vector<std::string> ops9 = {"=", "!=", ">=", ">", "<=", "<", "Min", "Max", "acap"};

        int chkW  = static_cast<int>(std::lround(96 * fs));
        int opW   = static_cast<int>(std::lround(66 * fs));
        int valX  = rightX + chkW + opW + 8;
        int valW  = (std::max)(60, rightEdge - valX);
        int stepY = ctrlH + 3;

        auto AddCheckRow = [&](const char* label, FbCheckItem FullBruteforceRuntime::*member, bool allowAcap,
                               int& outChkId, int& outOpId, int& outValId) {
            auto& item = (*rt).*member;
            lynxui::Widget chk{};
            chk.type = lynxui::WidgetType::CheckBox;
            chk.rect = {rightX, ry, chkW, ctrlH};
            chk.text = label;
            chk.checked = item.active;
            chk.on_toggle = [rt, member](int, bool v) { ((*rt).*member).active = v; };
            outChkId = dlg->AddWidget(chk);

            lynxui::Widget opCb{};
            opCb.type = lynxui::WidgetType::ComboBox;
            opCb.rect = {rightX + chkW + 4, ry, opW, ctrlH};
            opCb.combo.items = allowAcap ? ops9 : ops8;
            opCb.combo.selectedIndex = item.op;
            opCb.combo.on_select = [rt, member](int idx, const std::string&) { ((*rt).*member).op = idx; };
            outOpId = dlg->AddWidget(opCb);

            lynxui::Widget valInp{};
            valInp.type = lynxui::WidgetType::TextInput;
            valInp.rect = {valX, ry, valW, ctrlH};
            valInp.input.buffer = item.val;
            valInp.input.caret = item.val.size();
            valInp.input.selAnchor = item.val.size();
            valInp.input.on_change = [rt, member](const std::string& s) { ((*rt).*member).val = s; };
            outValId = dlg->AddWidget(valInp);

            ry += stepY;
        };

        AddCheckRow("Speed", &FullBruteforceRuntime::chkSpeed, false, rt->speedChkId, rt->speedOpId, rt->speedValId);
        AddCheckRow("Damage", &FullBruteforceRuntime::chkDamage, false, rt->damageChkId, rt->damageOpId, rt->damageValId);
        AddCheckRow("X Pos", &FullBruteforceRuntime::chkX, true, rt->xChkId, rt->xOpId, rt->xValId);
        AddCheckRow("Y Pos", &FullBruteforceRuntime::chkY, true, rt->yChkId, rt->yOpId, rt->yValId);
        AddCheckRow("Z Pos", &FullBruteforceRuntime::chkZ, false, rt->zChkId, rt->zOpId, rt->zValId);
        AddCheckRow("X Mom", &FullBruteforceRuntime::chkMomX, false, rt->momXChkId, rt->momXOpId, rt->momXValId);
        AddCheckRow("Y Mom", &FullBruteforceRuntime::chkMomY, false, rt->momYChkId, rt->momYOpId, rt->momYValId);
        AddCheckRow("RNG Index", &FullBruteforceRuntime::chkRng, false, rt->rngChkId, rt->rngOpId, rt->rngValId);

        // angle check
        {
            lynxui::Widget chk{};
            chk.type = lynxui::WidgetType::CheckBox;
            chk.rect = {rightX, ry, chkW, ctrlH};
            chk.text = "Angle";
            chk.checked = rt->chkAngle.active;
            chk.on_toggle = [rt](int, bool v) { rt->chkAngle.active = v; };
            rt->angleChkId = dlg->AddWidget(chk);

            lynxui::Widget opCb{};
            opCb.type = lynxui::WidgetType::ComboBox;
            opCb.rect = {rightX + chkW + 4, ry, opW, ctrlH};
            opCb.combo.items = ops9;
            opCb.combo.selectedIndex = rt->chkAngle.op;
            opCb.combo.on_select = [rt](int idx, const std::string&) { rt->chkAngle.op = idx; };
            rt->angleOpId = dlg->AddWidget(opCb);

            int unitW = static_cast<int>(std::lround(58 * fs));
            lynxui::Widget unitCb{};
            unitCb.type = lynxui::WidgetType::ComboBox;
            unitCb.rect = {valX, ry, unitW, ctrlH};
            unitCb.combo.items = {"LT", "FA", "Deg", "BA"};
            unitCb.combo.selectedIndex = rt->chkAngleType;
            unitCb.combo.on_select = [rt](int idx, const std::string&) { rt->chkAngleType = idx; };
            rt->angleUnitId = dlg->AddWidget(unitCb);

            int vx = valX + unitW + 4;
            lynxui::Widget valInp{};
            valInp.type = lynxui::WidgetType::TextInput;
            valInp.rect = {vx, ry, (std::max)(44, rightEdge - vx), ctrlH};
            valInp.input.buffer = rt->chkAngle.val;
            valInp.input.caret = rt->chkAngle.val.size();
            valInp.input.selAnchor = rt->chkAngle.val.size();
            valInp.input.on_change = [rt](const std::string& s) { rt->chkAngle.val = s; };
            rt->angleValId = dlg->AddWidget(valInp);
            ry += stepY;
        }

        // item check
        {
            lynxui::Widget chk{};
            chk.type = lynxui::WidgetType::CheckBox;
            chk.rect = {rightX, ry, chkW, ctrlH};
            chk.text = "Item";
            chk.checked = rt->chkItem.active;
            chk.on_toggle = [rt](int, bool v) { rt->chkItem.active = v; };
            rt->itemChkId = dlg->AddWidget(chk);

            lynxui::Widget modeCb{};
            modeCb.type = lynxui::WidgetType::ComboBox;
            modeCb.rect = {rightX + chkW + 4, ry, opW, ctrlH};
            modeCb.combo.items = {"have", "lack"};
            modeCb.combo.selectedIndex = rt->chkItemMode;
            modeCb.combo.on_select = [rt](int idx, const std::string&) { rt->chkItemMode = idx; };
            rt->itemModeId = dlg->AddWidget(modeCb);

            lynxui::Widget itemCb{};
            itemCb.type = lynxui::WidgetType::ComboBox;
            itemCb.rect = {valX, ry, valW, ctrlH};
            itemCb.combo.items = {
                "Red Card (rkc)", "Yellow Card (ykc)", "Blue Card (bkc)",
                "Red Skull (rsk)", "Yellow Skull (ysk)", "Blue Skull (bsk)",
                "Fist (f)", "Pistol (p)", "Shotgun (sg)", "Chaingun (cg)",
                "Rocket L. (rl)", "Plasma (pg)", "BFG (bfg)", "Chainsaw (cs)", "SSG (ssg)"
            };
            itemCb.combo.selectedIndex = rt->chkItemIndex;
            itemCb.combo.on_select = [rt](int idx, const std::string&) { rt->chkItemIndex = idx; };
            rt->itemIdxId = dlg->AddWidget(itemCb);
            ry += stepY;
        }

        // linedef check
        {
            lynxui::Widget chk{};
            chk.type = lynxui::WidgetType::CheckBox;
            chk.rect = {rightX, ry, chkW, ctrlH};
            chk.text = "Linedef";
            chk.checked = rt->chkLinedef.active;
            chk.on_toggle = [rt](int, bool v) { rt->chkLinedef.active = v; };
            rt->linedefChkId = dlg->AddWidget(chk);

            lynxui::Widget typeCb{};
            typeCb.type = lynxui::WidgetType::ComboBox;
            typeCb.rect = {rightX + chkW + 4, ry, opW, ctrlH};
            typeCb.combo.items = {"act", "skip"};
            typeCb.combo.selectedIndex = rt->chkLinedefType;
            typeCb.combo.on_select = [rt](int idx, const std::string&) { rt->chkLinedefType = idx; };
            rt->linedefTypeId = dlg->AddWidget(typeCb);

            lynxui::Widget idInp{};
            idInp.type = lynxui::WidgetType::TextInput;
            idInp.rect = {valX, ry, valW, ctrlH};
            idInp.input.digitsOnly = true;
            idInp.input.buffer = rt->chkLinedef.val;
            idInp.input.caret = rt->chkLinedef.val.size();
            idInp.input.selAnchor = rt->chkLinedef.val.size();
            idInp.input.on_change = [rt](const std::string& s) { rt->chkLinedef.val = s; };
            rt->linedefValId = dlg->AddWidget(idInp);
            ry += stepY;
        }

        // used switch/door check
        {
            lynxui::Widget chk{};
            chk.type = lynxui::WidgetType::CheckBox;
            chk.rect = {rightX, ry, rightW, ctrlH};
            chk.text = "Used Switch/Door";
            chk.checked = rt->chkUse.active;
            chk.on_toggle = [rt](int, bool v) {
                rt->chkUse.active = v;
                if (v) { rt->chkUse.op = 0; rt->chkUse.val = "1"; }
            };
            rt->useChkId = dlg->AddWidget(chk);
            ry += stepY;
        }
    }
    y = (std::max)(ly, ry);
    AddSeparator();

    // auto range row
    {
        lynxui::Widget hdr{};
        hdr.type = lynxui::WidgetType::Label;
        hdr.rect = {pad, y, rightEdge - pad, rowH};
        hdr.text = "Auto-Range Configuration";
        hdr.hasCustomTextColor = true;
        hdr.textColor = {120, 200, 255, 255};
        dlg->AddWidget(hdr);
        y += rowH + 4;

        const char* appBtnText = "Apply Auto-Ranges to Tics";
        int preLblW = dlg->MeasureText("Preset:") + static_cast<int>(std::lround(8 * fs));
        int preCbW  = static_cast<int>(std::lround(160 * fs));
        int appBtnW = dlg->MeasureText(appBtnText) + static_cast<int>(std::lround(22 * fs));

        lynxui::Widget preLbl{};
        preLbl.type = lynxui::WidgetType::Label;
        preLbl.rect = {pad, y, preLblW, ctrlH};
        preLbl.text = "Preset:";
        dlg->AddWidget(preLbl);

        lynxui::Widget preCb{};
        preCb.type = lynxui::WidgetType::ComboBox;
        preCb.rect = {pad + preLblW + 4, y, preCbW, ctrlH};
        preCb.combo.items = {
            "Same as source", "1", "2", "3", "4", "5",
            "Max Range (Pseudo)", "Max Range (True)",
            "lynx 1 (3 tics)", "lynx 2 (3 tics)", "lynx 3 (8-10 tics)"
        };
        preCb.combo.selectedIndex = rt->autoRangePreset;
        preCb.combo.on_select = [rt](int idx, const std::string&) { rt->autoRangePreset = idx; };
        dlg->AddWidget(preCb);

        lynxui::Widget appBtn{};
        appBtn.type = lynxui::WidgetType::Button;
        appBtn.rect = {pad + preLblW + preCbW + 10, y, appBtnW, ctrlH};
        appBtn.text = appBtnText;
        appBtn.on_click = [this, rt, SyncSelectedTic](int) {
            int runMax    = (m_movementLimit == 0) ? 127 : 50;
            int runMin    = (m_movementLimit == 0) ? -128 : -50;
            int strafeMax = (m_movementLimit == 0) ? 127 : (m_movementLimit == 1 ? 50 : 0);
            int strafeMin = (m_movementLimit == 0) ? -128 : (m_movementLimit == 1 ? -50 : 0);
            int turnMax = 127, turnMin = -128;

            auto GetSnapshotTic = [rt](int tTic) -> FbSourceTicSnapshot {
                if (tTic >= 0 && tTic < static_cast<int>(rt->sourceTicSnapshot.size())) {
                    return rt->sourceTicSnapshot[static_cast<size_t>(tTic)];
                }
                return {xdre::getTicRun(tTic), xdre::getTicStrafe(tTic), xdre::getTicTurn(tTic)};
            };

            std::sort(rt->tics.begin(), rt->tics.end(), [](const FbTicItem& a, const FbTicItem& b) {
                return a.ticNumber < b.ticNumber;
            });

            for (auto& item : rt->tics) {
                int tTic = item.ticNumber;
                FbSourceTicSnapshot src = GetSnapshotTic(tTic);

                if (rt->autoRangePreset == 0) {
                    item.runStr    = std::to_string((std::max)(runMin, (std::min)(runMax, src.run)));
                    item.strafeStr = std::to_string((std::max)(strafeMin, (std::min)(strafeMax, src.strafe)));
                    item.turnStr   = std::to_string((std::max)(turnMin, (std::min)(turnMax, src.turn)));
                } else if (rt->autoRangePreset >= 1 && rt->autoRangePreset <= 5) {
                    int rad = rt->autoRangePreset;
                    item.runStr    = FbCalcAutoRange(src.run, rad, runMin, runMax);
                    item.strafeStr = FbCalcAutoRange(src.strafe, rad, strafeMin, strafeMax);
                    item.turnStr   = FbCalcAutoRange(src.turn, rad, turnMin, turnMax);
                } else if (rt->autoRangePreset == 6) {
                    item.runStr    = std::to_string(runMax) + ":" + std::to_string(runMin);
                    item.strafeStr = std::to_string(strafeMax) + ":" + std::to_string(strafeMin);
                    item.turnStr   = "64:-63";
                } else if (rt->autoRangePreset == 7) {
                    item.runStr    = std::to_string(runMax) + ":" + std::to_string(runMin);
                    item.strafeStr = std::to_string(strafeMax) + ":" + std::to_string(strafeMin);
                    item.turnStr   = "127:-128";
                } else if (rt->autoRangePreset == 8) {
                    int rLo = (std::max)(runMin, src.run - 1), rHi = (std::min)(runMax, src.run + 1);
                    int sLo = (std::max)(strafeMin, src.strafe - 1), sHi = (std::min)(strafeMax, src.strafe + 1);
                    item.runStr    = std::to_string((src.run == runMax) ? rHi : rLo) + ":" + std::to_string((src.run == runMax) ? rLo : rHi);
                    item.strafeStr = std::to_string((src.strafe == strafeMax) ? sHi : sLo) + ":" + std::to_string((src.strafe == strafeMax) ? sLo : sHi);
                    item.turnStr   = FbCalcAutoRange(src.turn, 8, turnMin, turnMax);
                } else if (rt->autoRangePreset == 9) {
                    item.runStr    = FbCalcAutoRange(src.run, 1, runMin, runMax);
                    item.strafeStr = FbCalcAutoRange(src.strafe, 1, strafeMin, strafeMax);
                    item.turnStr   = FbCalcAutoRange(src.turn, 6, turnMin, turnMax);
                } else if (rt->autoRangePreset == 10) {
                    item.runStr    = std::to_string((std::max)(runMin, (std::min)(runMax, src.run)));
                    item.strafeStr = std::to_string((std::max)(strafeMin, (std::min)(strafeMax, src.strafe)));
                    item.turnStr   = FbCalcAutoRange(src.turn, 1, turnMin, turnMax);
                }

                if (rt->autoFireEnabled) {
                    long long tn = static_cast<long long>(item.ticNumber);
                    long long stT = static_cast<long long>(rt->autoFireStartTic);
                    long long gap = (std::max)(1LL, static_cast<long long>(rt->autoFireGap));
                    item.fire = (tn >= stT && ((tn - stT) % gap == 0)) ? 1 : 0;
                }
            }
            SyncSelectedTic();
        };
        dlg->AddWidget(appBtn);

        const char* limitLabels[] = {"(Limit: None (Turbo))", "(Limit: Non-Turbo)", "(Limit: Stroller)"};
        int limIdx = (m_movementLimit >= 0 && m_movementLimit <= 2) ? m_movementLimit : 1;
        int limX = pad + preLblW + preCbW + appBtnW + 18;
        lynxui::Widget limLbl{};
        limLbl.type = lynxui::WidgetType::Label;
        limLbl.rect = {limX, y, (std::max)(80, rightEdge - limX), ctrlH};
        limLbl.text = limitLabels[limIdx];
        limLbl.hasCustomTextColor = true;
        limLbl.textColor = {165, 172, 185, 255};
        dlg->AddWidget(limLbl);
        y += ctrlH + 5;

        // auto-fire
        int afX = pad;
        lynxui::Widget afChk{};
        afChk.type = lynxui::WidgetType::CheckBox;
        afChk.rect = {afX, y, static_cast<int>(std::lround(135 * fs)), ctrlH};
        afChk.text = "Auto-Fire (gap)";
        afChk.checked = rt->autoFireEnabled;
        afChk.on_toggle = [rt, dlgPtr](int, bool v) {
            rt->autoFireEnabled = v;
            if (dlgPtr) {
                dlgPtr->SetWidgetEnabled(rt->autoFireStartId, v);
                dlgPtr->SetWidgetEnabled(rt->autoFireGapId, v);
            }
        };
        dlg->AddWidget(afChk);
        afX += static_cast<int>(std::lround(145 * fs));

        int stLblW = dlg->MeasureText("Start Tic:") + static_cast<int>(std::lround(8 * fs));
        lynxui::Widget stLbl{};
        stLbl.type = lynxui::WidgetType::Label;
        stLbl.rect = {afX, y, stLblW, ctrlH};
        stLbl.text = "Start Tic:";
        dlg->AddWidget(stLbl);
        afX += stLblW + 4;

        lynxui::Widget stInp{};
        stInp.type = lynxui::WidgetType::TextInput;
        stInp.rect = {afX, y, static_cast<int>(std::lround(72 * fs)), ctrlH};
        stInp.enabled = rt->autoFireEnabled;
        stInp.input.digitsOnly = true;
        stInp.input.buffer = std::to_string(rt->autoFireStartTic);
        stInp.input.caret = stInp.input.buffer.size();
        stInp.input.selAnchor = stInp.input.caret;
        stInp.input.on_change = [rt](const std::string& s) {
            if (s.empty() || s == "-") return;
            try { rt->autoFireStartTic = (std::max)(0, std::stoi(s)); } catch (...) {}
        };
        rt->autoFireStartId = dlg->AddWidget(stInp);
        afX += static_cast<int>(std::lround(84 * fs));

        int gapLblW = dlg->MeasureText("Gap:") + static_cast<int>(std::lround(8 * fs));
        lynxui::Widget gapLbl{};
        gapLbl.type = lynxui::WidgetType::Label;
        gapLbl.rect = {afX, y, gapLblW, ctrlH};
        gapLbl.text = "Gap:";
        dlg->AddWidget(gapLbl);
        afX += gapLblW + 4;

        lynxui::Widget gapInp{};
        gapInp.type = lynxui::WidgetType::TextInput;
        gapInp.rect = {afX, y, static_cast<int>(std::lround(72 * fs)), ctrlH};
        gapInp.enabled = rt->autoFireEnabled;
        gapInp.input.digitsOnly = true;
        gapInp.input.buffer = std::to_string(rt->autoFireGap);
        gapInp.input.caret = gapInp.input.buffer.size();
        gapInp.input.selAnchor = gapInp.input.caret;
        gapInp.input.on_change = [rt](const std::string& s) {
            if (s.empty() || s == "-") return;
            try { rt->autoFireGap = (std::max)(1, std::stoi(s)); } catch (...) {}
        };
        rt->autoFireGapId = dlg->AddWidget(gapInp);
        y += ctrlH + 3;
    }
    AddSeparator();

    // worker settings row
    {
        lynxui::Widget hdr{};
        hdr.type = lynxui::WidgetType::Label;
        hdr.rect = {pad, y, rightEdge - pad, rowH};
        hdr.text = "Worker Settings";
        hdr.hasCustomTextColor = true;
        hdr.textColor = {120, 200, 255, 255};
        dlg->AddWidget(hdr);
        y += rowH + 4;

        int maxThreads = static_cast<int>(std::thread::hardware_concurrency());
        if (maxThreads < 1) maxThreads = 16;
        maxThreads = (std::max)(maxThreads, rt->threadGoal);

        int lblW = static_cast<int>(std::lround(96 * fs));
        int fldX = pad + lblW + 6;
        int fldW = rightEdge - fldX;

        lynxui::Widget thrLbl{};
        thrLbl.type = lynxui::WidgetType::Label;
        thrLbl.rect = {pad, y, lblW, ctrlH};
        thrLbl.text = "CPU Workers:";
        dlg->AddWidget(thrLbl);

        lynxui::Widget thrSl{};
        thrSl.type = lynxui::WidgetType::Slider;
        thrSl.rect = {fldX, y, fldW, ctrlH};
        thrSl.slider.minVal = 1;
        thrSl.slider.maxVal = maxThreads;
        thrSl.slider.value = rt->threadGoal;
        thrSl.slider.on_change = [this, rt](int v) {
            rt->threadGoal = v;
            m_fbThreadGoal = v;
        };
        dlg->AddWidget(thrSl);
        y += ctrlH + 4;

        auto AddPathRow = [&](const char* label, std::string FullBruteforceRuntime::*member) {
            lynxui::Widget l{};
            l.type = lynxui::WidgetType::Label;
            l.rect = {pad, y, lblW, ctrlH};
            l.text = label;
            dlg->AddWidget(l);

            lynxui::Widget inp{};
            inp.type = lynxui::WidgetType::TextInput;
            inp.rect = {fldX, y, fldW, ctrlH};
            inp.input.buffer = (*rt).*member;
            inp.input.caret = inp.input.buffer.size();
            inp.input.selAnchor = inp.input.caret;
            inp.input.on_change = [rt, member](const std::string& s) { (*rt).*member = s; };
            dlg->AddWidget(inp);
            y += ctrlH + 4;
        };

        AddPathRow("DSDA Exe:", &FullBruteforceRuntime::exePath);
        AddPathRow("IWAD Path:", &FullBruteforceRuntime::iwadPath);
        AddPathRow("PWAD Path:", &FullBruteforceRuntime::pwadPath);
        AddPathRow("Extra Args:", &FullBruteforceRuntime::extraArgs);

        lynxui::Widget nomoChk{};
        nomoChk.type = lynxui::WidgetType::CheckBox;
        nomoChk.rect = {pad, y, static_cast<int>(std::lround(220 * fs)), ctrlH};
        nomoChk.text = "DSDA NoMo mode (-nomo)";
        nomoChk.checked = rt->nomo;
        nomoChk.on_toggle = [rt](int, bool v) { rt->nomo = v; };
        dlg->AddWidget(nomoChk);
        y += ctrlH + 3;
    }
    AddSeparator();

    // exec+status row
    {
        lynxui::Widget pb{};
        pb.type = lynxui::WidgetType::ProgressBar;
        pb.rect = {pad, y, rightEdge - pad, static_cast<int>(std::lround(10 * fs))};
        pb.progress = 0.0f;
        rt->progressBarId = dlg->AddWidget(pb);
        y += static_cast<int>(std::lround(15 * fs));

        int startW = dlg->MeasureText("Cancel Search") + static_cast<int>(std::lround(26 * fs));
        int closeW = dlg->MeasureText("Close") + static_cast<int>(std::lround(26 * fs));

        lynxui::Widget startBtn{};
        startBtn.type = lynxui::WidgetType::Button;
        startBtn.rect = {pad, y, startW, ctrlH + 2};
        startBtn.text = rt->isRunning.load() ? "Cancel Search" : "Start Search";
        startBtn.on_click = [this, rt, dlgPtr](int) {
            if (!dlgPtr) return;
            if (rt->isRunning.load(std::memory_order_acquire)) {
                rt->abortRequested.store(true, std::memory_order_release);
                dlgPtr->SetWidgetText(rt->statusLabelId, "Aborting search...");
                return;
            }
            if (rt->tics.empty()) {
                dlgPtr->SetWidgetText(rt->statusLabelId, "Add at least one tic first.");
                return;
            }
            if (rt->supervisorThread.joinable()) rt->supervisorThread.join();

            std::string tempDemo = FbGetExeDir() + "brs_temp_input.lmp";
            FILE* f = std::fopen(tempDemo.c_str(), "wb");
            if (f) {
                xdre::save(f);
                std::fclose(f);
                rt->demoPath = tempDemo;
            }

            rt->abortRequested.store(false, std::memory_order_release);
            rt->isRunning.store(true, std::memory_order_release);
            rt->completedTasks.store(0, std::memory_order_release);
            rt->totalTasks.store(0, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lk(rt->stateMutex);
                rt->statusMessage = "Partitioning ranges...";
                rt->resultDetails.clear();
            }
            dlgPtr->SetWidgetText(rt->startCancelBtnId, "Cancel Search");
            dlgPtr->SetWidgetText(rt->statusLabelId, "Partitioning ranges...");
            dlgPtr->SetLogText(rt->logViewId, "");
            dlgPtr->SetProgressBar(rt->progressBarId, 0.0f);

            int cl = FbGetSelectedComplevel();
            rt->supervisorThread = std::thread(FbRunSupervisor, rt, rt->tics, m_movementLimit, cl, std::string(m_linedefInput));
        };
        rt->startCancelBtnId = dlg->AddWidget(startBtn);

        lynxui::Widget closeBtn{};
        closeBtn.type = lynxui::WidgetType::Button;
        closeBtn.rect = {pad + startW + 8, y, closeW, ctrlH + 2};
        closeBtn.text = "Close";
        closeBtn.on_click = [dlgPtr](int) {
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(closeBtn);

        int stX = pad + startW + closeW + 16;
        lynxui::Widget stLbl{};
        stLbl.type = lynxui::WidgetType::Label;
        stLbl.rect = {stX, y, (std::max)(80, rightEdge - stX), ctrlH + 2};
        {
            std::lock_guard<std::mutex> lk(rt->stateMutex);
            stLbl.text = rt->statusMessage;
        }
        rt->statusLabelId = dlg->AddWidget(stLbl);
        y += ctrlH + 4;
        AddSeparator();

        int logLblW  = dlg->MeasureText("Results / Log:") + static_cast<int>(std::lround(8 * fs));
        int copyBtnW = dlg->MeasureText("Copy Log") + static_cast<int>(std::lround(22 * fs));

        lynxui::Widget logLbl{};
        logLbl.type = lynxui::WidgetType::Label;
        logLbl.rect = {pad, y, logLblW, ctrlH};
        logLbl.text = "Results / Log:";
        dlg->AddWidget(logLbl);

        lynxui::Widget copyBtn{};
        copyBtn.type = lynxui::WidgetType::Button;
        copyBtn.rect = {pad + logLblW + 6, y, copyBtnW, ctrlH};
        copyBtn.text = "Copy Log";
        copyBtn.on_click = [rt](int) {
            std::lock_guard<std::mutex> lk(rt->stateMutex);
            if (!rt->resultDetails.empty()) {
                lynxui::NativeWindow::SetClipboardText(rt->resultDetails);
            }
        };
        dlg->AddWidget(copyBtn);
        y += ctrlH + 5;

        int logH = (std::max)(80, dlgH - y - pad);
        lynxui::Widget lv{};
        lv.type = lynxui::WidgetType::LogView;
        lv.rect = {pad, y, rightEdge - pad, logH};
        lv.logView.selectable = true;
        lv.logView.emptyPlaceholder = "Idle - awaiting search output...";
        rt->logViewId = dlg->AddWidget(lv);
        {
            std::lock_guard<std::mutex> lk(rt->stateMutex);
            if (!rt->resultDetails.empty()) dlg->SetLogText(rt->logViewId, rt->resultDetails);
        }
    }

    SyncSelectedTic();
    dlg->Show(true);
    m_dialogs[DialogId::FullBruteforce] = std::move(dlg);
}
