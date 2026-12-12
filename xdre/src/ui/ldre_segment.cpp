/* LDRE: Segmentation dialog
 * Author(s): ooferdww */

#include "ldre_mainwindow.hpp"
#include "lynxui_filebrowser.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct SegmentRuntime {
    std::mutex stateMutex;
    std::atomic<bool> pendingReload{false};
    std::atomic<uint64_t> launchGen{0};
    std::atomic<bool> autoLoadResult{true};
    std::string pendingReloadPath;
    int lastSkipTic = 0;

    std::string demoPath;
    std::string statusMessage;

    // active widget IDs
    int dirInputId = 0;
    int cfgInputId = 0;
    int cfgBrowseBtnId = 0;
    int statusLabelId = 0;
};

static std::string SegGetExeDir() {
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

static std::string SegGetOutputDir() {
    std::string base = SegGetExeDir();
    return base.empty() ? "dsda_segment_demos" : (base + "dsda_segment_demos");
}

static void SegCreateDir(const std::string& path) {
#ifdef _WIN32
    CreateDirectoryA(path.c_str(), NULL);
#else
    mkdir(path.c_str(), 0755);
#endif
}

static bool SegFileExists(const std::string& path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY));
#else
    struct stat st;
    return (stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode));
#endif
}

static bool SegIsRelativePath(const std::string& p) {
#ifdef _WIN32
    return (p.find(":\\") == std::string::npos && p.find(":/") == std::string::npos);
#else
    return (!p.empty() && p[0] != '/');
#endif
}

static int SegGetSelectedComplevel() {
    static const int kAllowed[] = {2, 3, 4, 9, 11, 21};
    int opts[28] = {0};
    xdre::getOptions(opts);
    for (int cl : kAllowed) {
        if (opts[0] == cl) return cl;
    }
    return 2;
}

static std::string SegFindLatestOutputDemo(const std::string& dir) {
    std::string bestPath;
    long long bestNum = -1;

    auto ConsiderFilename = [&](const std::string& name, const std::string& fullPath) {
        std::string lower = name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        if (lower == "output.lmp") {
            if (bestNum < 1) {
                bestNum = 1;
                bestPath = fullPath;
            }
            return;
        }

        if (lower.rfind("output-", 0) == 0 && lower.size() > 11 &&
            lower.substr(lower.size() - 4) == ".lmp") {
            std::string numPart = lower.substr(7, lower.size() - 11);
            bool allDigits = !numPart.empty();
            for (char c : numPart) {
                if (!std::isdigit(static_cast<unsigned char>(c))) {
                    allDigits = false;
                    break;
                }
            }
            if (allDigits) {
                try {
                    long long idx = std::stoll(numPart);
                    if (idx > bestNum) {
                        bestNum = idx;
                        bestPath = fullPath;
                    }
                } catch (...) {}
            }
        }
    };

#ifdef _WIN32
    std::string searchPattern = dir + "\\output*.lmp";
    WIN32_FIND_DATAA fd;
    HANDLE hFind = FindFirstFileA(searchPattern.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                ConsiderFilename(fd.cFileName, dir + "\\" + fd.cFileName);
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }
#else
    DIR* d = opendir(dir.c_str());
    if (d) {
        struct dirent* entry;
        while ((entry = readdir(d)) != nullptr) {
            std::string fullPath = dir + "/" + entry->d_name;
            struct stat st;
            if (stat(fullPath.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
                ConsiderFilename(entry->d_name, fullPath);
            }
        }
        closedir(d);
    }
#endif

    return bestPath;
}

#ifndef _WIN32
static std::vector<std::string> SegSplitCommandLinePosix(const std::string& cmd) {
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

void LdreMainWindow::CancelPendingSegmentReload() {
    if (!m_segmentRuntime) return;
    m_segmentRuntime->launchGen.fetch_add(1, std::memory_order_acq_rel);
    m_segmentRuntime->pendingReload.store(false, std::memory_order_release);
}

void LdreMainWindow::PollSegmentReload() {
    if (!m_segmentRuntime) return;
    m_segmentRuntime->autoLoadResult.store(m_segmentAutoLoadResult, std::memory_order_release);

    if (!m_segmentRuntime->pendingReload.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    std::string reloadPath;
    int skipTic = 0;
    {
        std::lock_guard<std::mutex> lk(m_segmentRuntime->stateMutex);
        reloadPath = m_segmentRuntime->pendingReloadPath;
        skipTic = m_segmentRuntime->lastSkipTic;
    }

    if (reloadPath.empty()) return;

    FILE* f = std::fopen(reloadPath.c_str(), "rb");
    if (f) {
        xdre::load(f);
        std::fclose(f);

        m_ticMomentumCache.clear();
        m_ticMomentumValid.clear();

        int currentTic = static_cast<int>(xdre::getCurrentTic());
        int maxListIndex = static_cast<int>(xdre::getTiclistSize()) - 1;
        int targetTic = (std::min)((std::max)(0, skipTic), maxListIndex);
        if (targetTic >= 0 && targetTic != currentTic) {
            xdre::seekDemo(targetTic - currentTic);
        }
        RefreshFromSimulation();
    }
}

void LdreMainWindow::OpenSegmentDialog() {
    if (!m_segmentRuntime) {
        m_segmentRuntime = std::make_shared<SegmentRuntime>();
    }

    auto rt = m_segmentRuntime;
    rt->autoLoadResult.store(m_segmentAutoLoadResult, std::memory_order_release);
    rt->lastSkipTic = static_cast<int>(xdre::getCurrentTic());
    rt->statusMessage.clear();

    // save current editor state as temporary input demo
    {
        std::string tempDemo = SegGetExeDir() + "segment_temp_input.lmp";
        FILE* f = std::fopen(tempDemo.c_str(), "wb");
        if (f) {
            xdre::save(f);
            std::fclose(f);
            rt->demoPath = tempDemo;
        }
    }

    auto dlg = std::make_unique<lynxui::NativeWindow>();
    const float fs = m_win.FontScale();
    const int dlgW = static_cast<int>(std::lround(635 * fs));
    const int dlgH = static_cast<int>(std::lround(292 * fs));

    if (!dlg->CreateRelativeTo(m_win, "Slow-motion/Segment", dlgW, dlgH, 70, 70, false)) {
        return;
    }

    lynxui::NativeWindow* dlgPtr = dlg.get();
    const int pad    = static_cast<int>(std::lround(14 * fs));
    const int labelW = static_cast<int>(std::lround(130 * fs));
    const int rowH   = static_cast<int>(std::lround(20 * fs));
    const int ctrlH  = static_cast<int>(std::lround(24 * fs));
    int y = static_cast<int>(std::lround(12 * fs));

    auto AddSeparator = [&]() {
        y += static_cast<int>(std::lround(4 * fs));
        lynxui::Widget sep{};
        sep.type = lynxui::WidgetType::Separator;
        sep.rect = {pad, y, dlgW - pad * 2, 1};
        dlg->AddWidget(sep);
        y += static_cast<int>(std::lround(8 * fs));
    };

    auto SetInputSafe = [dlgPtr](int id, const std::string& val) {
        if (!dlgPtr) return;
        if (auto* w = dlgPtr->FindWidget(id)) {
            w->input.buffer = val;
            w->input.caret = val.size();
            w->input.selAnchor = val.size();
            dlgPtr->InvalidateRectRegion(w->rect);
        }
    };

    auto SetStatus = [rt, dlgPtr](const std::string& msg) {
        rt->statusMessage = msg;
        if (dlgPtr) {
            dlgPtr->SetWidgetText(rt->statusLabelId, msg);
        }
    };

    const int browseW = dlg->MeasureText("Browse...") + static_cast<int>(std::lround(20 * fs));
    const int resetW  = dlg->MeasureText("Reset Default") + static_cast<int>(std::lround(20 * fs));
    const int fx      = pad + labelW + static_cast<int>(std::lround(6 * fs));
    const int fieldW  = (std::max)(140, dlgW - pad - resetW - 6 - browseW - 6 - fx);

    // instance folder
    {
        lynxui::Widget lbl{};
        lbl.type = lynxui::WidgetType::Label;
        lbl.rect = {pad, y, labelW, ctrlH};
        lbl.text = "Instance Folder:";
        dlg->AddWidget(lbl);

        lynxui::Widget inp{};
        inp.type = lynxui::WidgetType::TextInput;
        inp.rect = {fx, y, fieldW, ctrlH};
        inp.input.buffer = m_segmentDirPath;
        inp.input.caret = inp.input.buffer.size();
        inp.input.selAnchor = inp.input.caret;
        inp.input.on_change = [this](const std::string& s) { m_segmentDirPath = s; };
        rt->dirInputId = dlg->AddWidget(inp);

        int bx = fx + fieldW + 6;
        lynxui::Widget browseBtn{};
        browseBtn.type = lynxui::WidgetType::Button;
        browseBtn.rect = {bx, y, browseW, ctrlH};
        browseBtn.text = "Browse...";
        browseBtn.on_click = [this, dlgPtr, rt, SetInputSafe](int) {
            if (!dlgPtr) return;
            lynxui::FileDialogOptions opts{};
            opts.mode               = lynxui::FileDialogMode::SelectFolder;
            opts.title              = "Select DSDA Segment Folder";
            opts.initialDir         = m_segmentDirPath.empty() ? SegGetExeDir() : m_segmentDirPath;
            opts.favoriteDirs       = &m_favoriteDirs;
            opts.onFavoritesChanged = [this]() { WriteConfig(); };

            lynxui::FileDialogResult res = lynxui::ShowFileDialog(*dlgPtr, opts);
            if (res.accepted && !res.FirstPath().empty()) {
                m_segmentDirPath = res.FirstPath();
                SetInputSafe(rt->dirInputId, m_segmentDirPath);
            }
        };
        dlg->AddWidget(browseBtn);

        int rstX = bx + browseW + 6;
        lynxui::Widget rstBtn{};
        rstBtn.type = lynxui::WidgetType::Button;
        rstBtn.rect = {rstX, y, resetW, ctrlH};
        rstBtn.text = "Reset Default";
        rstBtn.on_click = [this, rt, SetInputSafe](int) {
            m_segmentDirPath = "dsda_segment";
            SetInputSafe(rt->dirInputId, m_segmentDirPath);
        };
        dlg->AddWidget(rstBtn);
        y += ctrlH + 6;
    }

    // custom cfg
    {
        lynxui::Widget chk{};
        chk.type = lynxui::WidgetType::CheckBox;
        chk.rect = {pad, y, labelW, ctrlH};
        chk.text = "Custom Config:";
        chk.checked = m_segmentUseCustomConfig;
        chk.on_toggle = [this, dlgPtr, rt](int, bool v) {
            m_segmentUseCustomConfig = v;
            if (dlgPtr) {
                dlgPtr->SetWidgetEnabled(rt->cfgInputId, v);
                dlgPtr->SetWidgetEnabled(rt->cfgBrowseBtnId, v);
            }
        };
        dlg->AddWidget(chk);

        lynxui::Widget inp{};
        inp.type = lynxui::WidgetType::TextInput;
        inp.rect = {fx, y, fieldW, ctrlH};
        inp.enabled = m_segmentUseCustomConfig;
        inp.input.buffer = m_segmentConfigPath;
        inp.input.caret = inp.input.buffer.size();
        inp.input.selAnchor = inp.input.caret;
        inp.input.on_change = [this](const std::string& s) { m_segmentConfigPath = s; };
        rt->cfgInputId = dlg->AddWidget(inp);

        int bx = fx + fieldW + 6;
        lynxui::Widget browseBtn{};
        browseBtn.type = lynxui::WidgetType::Button;
        browseBtn.rect = {bx, y, browseW, ctrlH};
        browseBtn.enabled = m_segmentUseCustomConfig;
        browseBtn.text = "Browse...";
        browseBtn.on_click = [this, dlgPtr, rt, SetInputSafe](int) {
            if (!dlgPtr) return;
            lynxui::FileDialogOptions opts{};
            opts.mode               = lynxui::FileDialogMode::OpenFile;
            opts.title              = "Select DSDA Config";
            opts.initialDir         = m_segmentDirPath.empty() ? SegGetExeDir() : m_segmentDirPath;
            opts.defaultExt         = "cfg";
            opts.filters            = {{"DSDA Config Files (*.cfg)", ".cfg"}, {"All Files (*.*)", ""}};
            opts.favoriteDirs       = &m_favoriteDirs;
            opts.onFavoritesChanged = [this]() { WriteConfig(); };

            lynxui::FileDialogResult res = lynxui::ShowFileDialog(*dlgPtr, opts);
            if (res.accepted && !res.FirstPath().empty()) {
                m_segmentConfigPath = res.FirstPath();
                SetInputSafe(rt->cfgInputId, m_segmentConfigPath);
            }
        };
        rt->cfgBrowseBtnId = dlg->AddWidget(browseBtn);
        y += ctrlH + 4;
    }
    AddSeparator();

    const int stepBoxW = static_cast<int>(std::lround(145 * fs));

    // skiptic
    {
        lynxui::Widget lbl{};
        lbl.type = lynxui::WidgetType::Label;
        lbl.rect = {pad, y, labelW, ctrlH};
        lbl.text = "Skip Tic:";
        dlg->AddWidget(lbl);

        lynxui::Widget inp{};
        inp.type                = lynxui::WidgetType::StepInput;
        inp.rect                = {fx, y, stepBoxW, ctrlH};
        inp.input.digitsOnly    = true;
        inp.input.buffer        = std::to_string(rt->lastSkipTic);
        inp.input.caret         = inp.input.buffer.size();
        inp.input.selAnchor     = inp.input.caret;
        inp.stepInput.dataType  = lynxui::StepDataType::Int;
        inp.stepInput.step      = 1.0;
        inp.stepInput.hasMin    = true;
        inp.stepInput.minVal    = 0.0;
        inp.input.on_char_filter = [](uint32_t cp, lynxui::TextInputState&) -> bool {
            return (cp == '-'); // [0, +inf)
        };
        inp.input.on_change = [rt](const std::string& s) {
            if (s.empty() || s == "-") {
                rt->lastSkipTic = 0;
                return;
            }
            try {
                long long v = std::stoll(s);
                if (v < 0) v = 0;
                if (v > 2147483647LL) v = 2147483647LL;
                rt->lastSkipTic = static_cast<int>(v);
            } catch (...) {}
        };
        dlg->AddWidget(inp);
        y += ctrlH + 6;
    }

    // game speed
    {
        lynxui::Widget lbl{};
        lbl.type = lynxui::WidgetType::Label;
        lbl.rect = {pad, y, labelW, ctrlH};
        lbl.text = "Game Speed (%):";
        dlg->AddWidget(lbl);

        lynxui::Widget inp{};
        inp.type                = lynxui::WidgetType::StepInput;
        inp.rect                = {fx, y, stepBoxW, ctrlH};
        inp.input.digitsOnly    = true;
        inp.input.buffer        = std::to_string(m_segmentGameSpeed);
        inp.input.caret         = inp.input.buffer.size();
        inp.input.selAnchor     = inp.input.caret;
        inp.stepInput.dataType  = lynxui::StepDataType::Int;
        inp.stepInput.step      = 1.0;
        inp.stepInput.hasMin    = true;
        inp.stepInput.minVal    = 5.0;
        inp.stepInput.hasMax    = true;
        inp.stepInput.maxVal    = 1000.0;
        inp.input.on_char_filter = [](uint32_t cp, lynxui::TextInputState&) -> bool {
            return (cp == '-'); // [5, 1000]
        };
        inp.input.on_change = [this](const std::string& s) {
            if (s.empty() || s == "-") {
                m_segmentGameSpeed = 5;
                return;
            }
            try {
                long long v = std::stoll(s);
                if (v < 5) v = 5;
                if (v > 1000) v = 1000;
                m_segmentGameSpeed = static_cast<int>(v);
            } catch (...) {
                m_segmentGameSpeed = 50;
            }
        };
        dlg->AddWidget(inp);
        y += ctrlH + 4;
    }
    AddSeparator();

    // extra params
    {
        lynxui::Widget lbl{};
        lbl.type = lynxui::WidgetType::Label;
        lbl.rect = {pad, y, labelW, ctrlH};
        lbl.text = "Extra Params:";
        dlg->AddWidget(lbl);

        lynxui::Widget inp{};
        inp.type = lynxui::WidgetType::TextInput;
        inp.rect = {fx, y, dlgW - fx - pad, ctrlH};
        inp.input.buffer = m_segmentExtraArgs;
        inp.input.caret = inp.input.buffer.size();
        inp.input.selAnchor = inp.input.caret;
        inp.input.on_change = [this](const std::string& s) { m_segmentExtraArgs = s; };
        dlg->AddWidget(inp);
        y += ctrlH + 8;
    }

    auto LaunchSegment = [this, rt, SetStatus](bool withDemo) {
        std::string segDir = m_segmentDirPath.empty() ? "dsda_segment" : m_segmentDirPath;
        if (SegIsRelativePath(segDir)) {
            segDir = SegGetExeDir() + segDir;
        }
        while (segDir.size() > 1 && (segDir.back() == '\\' || segDir.back() == '/')) {
            segDir.pop_back();
        }
        SegCreateDir(segDir);

#ifdef _WIN32
        std::string exePath = segDir + "\\dsda-doom.exe";
#else
        std::string exePath;
        DIR* d = opendir(segDir.c_str());
        if (d) {
            struct dirent* entry = nullptr;
            while ((entry = readdir(d)) != nullptr) {
                std::string name(entry->d_name);
                std::string lower = name;
                for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                std::string cand = segDir + "/" + name;
                if (!SegFileExists(cand)) continue;
                if (lower == "dsda-doom") { exePath = cand; break; }
                if (exePath.empty() && lower.rfind("dsda-doom", 0) == 0 &&
                    lower.size() > 9 && lower.substr(lower.size() - 9) == ".appimage") {
                    exePath = cand;
                }
            }
            closedir(d);
        }
        if (!exePath.empty()) {
            struct stat exeStat{};
            if (stat(exePath.c_str(), &exeStat) == 0 && !(exeStat.st_mode & S_IXUSR)) {
                chmod(exePath.c_str(), exeStat.st_mode | S_IXUSR | S_IXGRP | S_IXOTH);
            }
        }
#endif
        if (exePath.empty() || !SegFileExists(exePath)) {
            SetStatus("Error: dsda-doom executable not found in " + segDir);
            return;
        }

        std::string cmd = "\"" + exePath + "\" ";

        if (!m_iwadPath.empty()) {
            std::string iwad = SegIsRelativePath(m_iwadPath) ? (SegGetExeDir() + m_iwadPath) : m_iwadPath;
            cmd += "-iwad \"" + iwad + "\" ";
        }

        if (!m_pwadPath.empty()) {
            std::vector<std::string> tokens;
            std::string cur;
            bool inQuotes = false;
            for (char c : m_pwadPath) {
                if (c == '"') {
                    inQuotes = !inQuotes;
                } else if (!inQuotes && std::isspace(static_cast<unsigned char>(c))) {
                    if (!cur.empty()) { tokens.push_back(cur); cur.clear(); }
                } else {
                    cur.push_back(c);
                }
            }
            if (!cur.empty()) tokens.push_back(cur);

            if (!tokens.empty()) {
                cmd += "-file ";
                for (const auto& rawTok : tokens) {
                    std::string resolved = rawTok;
                    if (SegIsRelativePath(resolved)) {
                        std::string inExeDir = SegGetExeDir() + resolved;
                        std::string inLastDir = m_lastDirectory.empty() ? "" : (m_lastDirectory + "/" + resolved);
                        if (SegFileExists(inExeDir)) resolved = inExeDir;
                        else if (!inLastDir.empty() && SegFileExists(inLastDir)) resolved = inLastDir;
                        else resolved = inExeDir;
                    }
                    cmd += "\"" + resolved + "\" ";
                }
            }
        }

        if (m_segmentUseCustomConfig && !m_segmentConfigPath.empty()) {
            std::string cfgPath = SegIsRelativePath(m_segmentConfigPath) ? (SegGetExeDir() + m_segmentConfigPath) : m_segmentConfigPath;
            cmd += "-config \"" + cfgPath + "\" ";
        }

        if (withDemo) {
            int complevel = SegGetSelectedComplevel();
            int headerOpts[28] = {0};
            xdre::getOptions(headerOpts);
            int curEpisode = headerOpts[2];
            int curMap = (headerOpts[3] > 0) ? headerOpts[3] : 1;

            cmd += headerOpts[27] ? "-longtics " : "-shorttics ";

            if (m_segmentExtraArgs.find("-complevel") == std::string::npos &&
                m_segmentExtraArgs.find("-cl") == std::string::npos) {
                cmd += "-complevel " + std::to_string(complevel) + " ";
            }

            int levelStartTic = static_cast<int>(xdre::getLevelStartTic());
            if (levelStartTic > 0 && m_segmentExtraArgs.find("-warp") == std::string::npos) {
                if (complevel == 3) {
                    cmd += "-warp " + std::to_string(curEpisode > 0 ? curEpisode : 1) + " " + std::to_string(curMap) + " ";
                } else {
                    cmd += "-warp " + std::to_string(curMap) + " ";
                }
            }

            int skipTic = (levelStartTic > 0 && rt->lastSkipTic >= levelStartTic)
                ? (std::max)(0, rt->lastSkipTic - levelStartTic - 1)
                : (std::max)(0, rt->lastSkipTic - 1);
            cmd += "-skiptic " + std::to_string(skipTic) + " ";

            int gameSpeed = (std::max)(5, (std::min)(1000, m_segmentGameSpeed));
            if (m_segmentExtraArgs.find("-game_speed") == std::string::npos) {
                cmd += "-game_speed " + std::to_string(gameSpeed) + " ";
            }

            std::string outDemoDir = SegGetOutputDir();
            SegCreateDir(outDemoDir);
#ifdef _WIN32
            std::string outDemoPath = outDemoDir + "\\output.lmp";
#else
            std::string outDemoPath = outDemoDir + "/output.lmp";
#endif
            if (!rt->demoPath.empty()) {
                FILE* f = std::fopen(rt->demoPath.c_str(), "wb");
                if (f) {
                    xdre::save(f);
                    std::fclose(f);
                }
                cmd += "-recordfromto \"" + rt->demoPath + "\" \"" + outDemoPath + "\" ";
            }

            if (!m_segmentExtraArgs.empty()) {
                cmd += m_segmentExtraArgs + " ";
            }
            cmd += "-tas ";
        }

        WriteConfig();

#ifdef _WIN32
        STARTUPINFOA si{};
        PROCESS_INFORMATION pi{};
        si.cb = sizeof(si);

        std::vector<char> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back('\0');

        if (CreateProcessA(NULL, cmdBuf.data(), NULL, NULL, FALSE, 0, NULL, segDir.c_str(), &si, &pi)) {
            CloseHandle(pi.hThread);
            if (withDemo) {
                HANDLE hProc = pi.hProcess;
                uint64_t launchGen = rt->launchGen.fetch_add(1, std::memory_order_acq_rel) + 1;
                std::string watchDir = SegGetOutputDir();
                std::thread([rt, hProc, watchDir, launchGen]() {
                    WaitForSingleObject(hProc, INFINITE);
                    CloseHandle(hProc);
                    if (rt->autoLoadResult.load(std::memory_order_acquire) &&
                        rt->launchGen.load(std::memory_order_acquire) == launchGen) {
                        std::string latest = SegFindLatestOutputDemo(watchDir);
                        if (!latest.empty() && SegFileExists(latest)) {
                            std::lock_guard<std::mutex> lk(rt->stateMutex);
                            rt->pendingReloadPath = latest;
                            rt->pendingReload.store(true, std::memory_order_release);
                        }
                    }
                }).detach();
            } else {
                CloseHandle(pi.hProcess);
            }
            SetStatus(withDemo
                ? "Launched isolated dsda-doom instance."
                : "Launched isolated dsda-doom instance (no demo).");
        } else {
            SetStatus("Failed to launch dsda-doom process.");
        }
#else
        std::vector<std::string> argStrings = SegSplitCommandLinePosix(cmd);
        if (!argStrings.empty()) {
            pid_t pid = fork();
            if (pid == 0) {
                if (chdir(segDir.c_str()) != 0) _exit(127);
                std::vector<char*> argv;
                argv.reserve(argStrings.size() + 1);
                for (auto& s : argStrings) argv.push_back(&s[0]);
                argv.push_back(nullptr);
                execvp(argv[0], argv.data());
                _exit(127);
            } else if (pid > 0) {
                if (withDemo) {
                    uint64_t launchGen = rt->launchGen.fetch_add(1, std::memory_order_acq_rel) + 1;
                    std::string watchDir = SegGetOutputDir();
                    std::thread([rt, pid, watchDir, launchGen]() {
                        int status = 0;
                        waitpid(pid, &status, 0);
                        if (rt->autoLoadResult.load(std::memory_order_acquire) &&
                            rt->launchGen.load(std::memory_order_acquire) == launchGen) {
                            std::string latest = SegFindLatestOutputDemo(watchDir);
                            if (!latest.empty() && SegFileExists(latest)) {
                                std::lock_guard<std::mutex> lk(rt->stateMutex);
                                rt->pendingReloadPath = latest;
                                rt->pendingReload.store(true, std::memory_order_release);
                            }
                        }
                    }).detach();
                }
                SetStatus(withDemo
                    ? "Launched isolated dsda-doom instance."
                    : "Launched isolated dsda-doom instance (no demo).");
            } else {
                SetStatus("Failed to fork dsda-doom process.");
            }
        }
#endif
    };

    // bottom row
    {
        const int launchW = dlg->MeasureText("Launch Game") + static_cast<int>(std::lround(26 * fs));
        const int closeW  = dlg->MeasureText("Close") + static_cast<int>(std::lround(26 * fs));

        lynxui::Widget launchBtn{};
        launchBtn.type = lynxui::WidgetType::Button;
        launchBtn.rect = {pad, y, launchW, ctrlH + 2};
        launchBtn.text = "Launch Game";
        launchBtn.on_click = [LaunchSegment](int) { LaunchSegment(true); };
        dlg->AddWidget(launchBtn);

        int closeX = pad + launchW + 8;
        lynxui::Widget closeBtn{};
        closeBtn.type = lynxui::WidgetType::Button;
        closeBtn.rect = {closeX, y, closeW, ctrlH + 2};
        closeBtn.text = "Close";
        closeBtn.on_click = [this, dlgPtr](int) {
            WriteConfig();
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(closeBtn);

        int statusX = closeX + closeW + 12;
        lynxui::Widget statusLbl{};
        statusLbl.type = lynxui::WidgetType::Label;
        statusLbl.rect = {statusX, y, (std::max)(80, dlgW - statusX - pad), ctrlH + 2};
        statusLbl.text = "";
        statusLbl.hasCustomTextColor = true;
        statusLbl.textColor = {175, 210, 245, 255};
        rt->statusLabelId = dlg->AddWidget(statusLbl);
        y += ctrlH + 6;
    }
    AddSeparator();

    // bottom row 2
    {
        const char* noDemoText     = "Launch DSDA instance without demo";
        const char* loadLatestText = "Load Latest Segment Demo";
        const int noDemoW     = dlg->MeasureText(noDemoText) + static_cast<int>(std::lround(22 * fs));
        const int loadLatestW = dlg->MeasureText(loadLatestText) + static_cast<int>(std::lround(22 * fs));

        lynxui::Widget noDemoBtn{};
        noDemoBtn.type = lynxui::WidgetType::Button;
        noDemoBtn.rect = {pad, y, noDemoW, ctrlH + 2};
        noDemoBtn.text = noDemoText;
        noDemoBtn.on_click = [LaunchSegment](int) { LaunchSegment(false); };
        dlg->AddWidget(noDemoBtn);

        int loadX = dlgW - pad - loadLatestW;
        lynxui::Widget loadLatestBtn{};
        loadLatestBtn.type = lynxui::WidgetType::Button;
        loadLatestBtn.rect = {loadX, y, loadLatestW, ctrlH + 2};
        loadLatestBtn.text = loadLatestText;
        loadLatestBtn.on_click = [rt, SetStatus](int) {
            std::string watchDir = SegGetOutputDir();
            std::string latest = SegFindLatestOutputDemo(watchDir);
            if (!latest.empty() && SegFileExists(latest)) {
                {
                    std::lock_guard<std::mutex> lk(rt->stateMutex);
                    rt->pendingReloadPath = latest;
                    rt->pendingReload.store(true, std::memory_order_release);
                }
                SetStatus("Loaded latest segment demo.");
            } else {
                SetStatus("No segment output demo found.");
            }
        };
        dlg->AddWidget(loadLatestBtn);
        y += ctrlH + 8;

        // auto-load segment option
        const char* autoLoadText = "Auto-load latest segment demo into editor";
        const int autoLoadW = dlg->MeasureText(autoLoadText) + static_cast<int>(std::lround(28 * fs));
        lynxui::Widget autoLoadChk{};
        autoLoadChk.type = lynxui::WidgetType::CheckBox;
        autoLoadChk.rect = {dlgW - pad - autoLoadW, y, autoLoadW, rowH};
        autoLoadChk.text = autoLoadText;
        autoLoadChk.checked = m_segmentAutoLoadResult;
        autoLoadChk.on_toggle = [this, rt](int, bool v) {
            m_segmentAutoLoadResult = v;
            rt->autoLoadResult.store(v, std::memory_order_release);
            WriteConfig();
        };
        dlg->AddWidget(autoLoadChk);
    }

    dlg->Show(true);
    m_dialogs[DialogId::Segment] = std::move(dlg);
}
