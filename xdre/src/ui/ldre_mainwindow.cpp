/* LDRE: Main window
 * Author(s): ooferdww */

#include "ldre_mainwindow.hpp"
#include "lynxui_filebrowser.hpp"

#ifndef _WIN32
#include <unistd.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

extern "C" void XDRE_GetLoadedWads(char *iwad_out, size_t iwad_len, char *pwad_out, size_t pwad_len);

static std::string GetExeDirectory() {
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

// ini persistence
static std::unordered_map<std::string, std::string> s_iniData;

static void LoadIni(const std::string& filename) {
    s_iniData.clear();
    std::ifstream file(filename);
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        auto sep = line.find('=');
        if (sep != std::string::npos) {
            std::string key = line.substr(0, sep);
            std::string val = line.substr(sep + 1);
            key.erase(key.find_last_not_of(" \t\r\n") + 1);
            size_t vf = val.find_first_not_of(" \t\r\n");
            if (vf != std::string::npos) {
                val.erase(0, vf);
                val.erase(val.find_last_not_of(" \t\r\n") + 1);
            } else {
                val.clear();
            }
            s_iniData[key] = val;
        }
    }
}

static void SaveIni(const std::string& filename) {
    std::ofstream file(filename);
    if (!file.is_open()) return;
    for (auto const& pair : s_iniData) {
        file << pair.first << "=" << pair.second << "\n";
    }
}

static std::string IniRead(const std::string& key, const std::string& def) {
    auto it = s_iniData.find(key);
    return (it != s_iniData.end()) ? it->second : def;
}

static int IniReadInt(const std::string& key, int def) {
    auto it = s_iniData.find(key);
    if (it == s_iniData.end() || it->second.empty()) return def;
    try { return std::stoi(it->second); } catch (...) { return def; }
}

static float IniReadFloat(const std::string& key, float def) {
    auto it = s_iniData.find(key);
    if (it == s_iniData.end() || it->second.empty()) return def;
    try { return std::stof(it->second); } catch (...) { return def; }
}

static double IniReadDouble(const std::string& key, double def) {
    auto it = s_iniData.find(key);
    if (it == s_iniData.end() || it->second.empty()) return def;
    try { return std::stod(it->second); } catch (...) { return def; }
}

static void IniWrite(const std::string& key, const std::string& val) {
    s_iniData[key] = val;
}

static void BuildCommandMap(const std::unordered_map<std::string, std::string>& cfgMap,
                            std::unordered_map<std::string, XCmd>& outCmdMap) {
    outCmdMap.clear();
    for (auto const& pair : cfgMap) {
        if (pair.second.empty()) continue;

        if (pair.first == "Fire")                     outCmdMap[pair.second] = XCmd::Fire;
        else if (pair.first == "Use")                 outCmdMap[pair.second] = XCmd::Use;
        else if (pair.first == "TurnStepLeft")        outCmdMap[pair.second] = XCmd::TurnStepLeft;
        else if (pair.first == "TurnStepRight")       outCmdMap[pair.second] = XCmd::TurnStepRight;
        else if (pair.first == "RunStepFwd")          outCmdMap[pair.second] = XCmd::RunStepFwd;
        else if (pair.first == "RunStepBwd")          outCmdMap[pair.second] = XCmd::RunStepBwd;
        else if (pair.first == "StrafeStepLeft")      outCmdMap[pair.second] = XCmd::StrafeStepLeft;
        else if (pair.first == "StrafeStepRight")     outCmdMap[pair.second] = XCmd::StrafeStepRight;
        else if (pair.first == "TurnStep")            outCmdMap[pair.second] = XCmd::TurnStep;
        else if (pair.first == "PrevTic")             outCmdMap[pair.second] = XCmd::PrevTic;
        else if (pair.first == "NextTic")             outCmdMap[pair.second] = XCmd::NextTic;
        else if (pair.first == "CopyTic")             outCmdMap[pair.second] = XCmd::CopyTic;
        else if (pair.first == "DeleteTic")           outCmdMap[pair.second] = XCmd::DeleteTic;
        else if (pair.first == "NewTic")              outCmdMap[pair.second] = XCmd::NewTic;
        else if (pair.first == "ClearMovement")       outCmdMap[pair.second] = XCmd::ClearMovement;
        else if (pair.first == "ToggleBlood")         outCmdMap[pair.second] = XCmd::ToggleBlood;
        else if (pair.first == "ToggleAutomap")       outCmdMap[pair.second] = XCmd::ToggleAutomap;
        else if (pair.first == "ToggleAutomapFollow") outCmdMap[pair.second] = XCmd::ToggleAutomapFollow;
        else if (pair.first == "ZoomAutomapIn")       outCmdMap[pair.second] = XCmd::ZoomAutomapIn;
        else if (pair.first == "ZoomAutomapOut")      outCmdMap[pair.second] = XCmd::ZoomAutomapOut;
        else if (pair.first == "PanAutomapLeft")      outCmdMap[pair.second] = XCmd::PanAutomapLeft;
        else if (pair.first == "PanAutomapRight")     outCmdMap[pair.second] = XCmd::PanAutomapRight;
        else if (pair.first == "PanAutomapUp")        outCmdMap[pair.second] = XCmd::PanAutomapUp;
        else if (pair.first == "PanAutomapDown")      outCmdMap[pair.second] = XCmd::PanAutomapDown;
        else if (pair.first == "ToggleBlockmap")      outCmdMap[pair.second] = XCmd::ToggleBlockmap;
        else if (pair.first == "ToggleThingHealth")   outCmdMap[pair.second] = XCmd::ToggleThingHealth;
        else if (pair.first == "ToggleThingIndex")    outCmdMap[pair.second] = XCmd::ToggleThingIndex;
        else if (pair.first == "SetSavepoint")        outCmdMap[pair.second] = XCmd::SetSavepoint;
        else if (pair.first == "UnsetSavepoint")      outCmdMap[pair.second] = XCmd::UnsetSavepoint;
        else if (pair.first == "RunBwd")              outCmdMap[pair.second] = XCmd::RunBwd;
        else if (pair.first == "RunFwd")              outCmdMap[pair.second] = XCmd::RunFwd;
        else if (pair.first == "StrafeLeft")          outCmdMap[pair.second] = XCmd::StrafeLeft;
        else if (pair.first == "StrafeRight")         outCmdMap[pair.second] = XCmd::StrafeRight;
        else if (pair.first == "TurnLeft")            outCmdMap[pair.second] = XCmd::TurnLeft;
        else if (pair.first == "TurnRight")           outCmdMap[pair.second] = XCmd::TurnRight;
        else if (pair.first == "Weapon")              outCmdMap[pair.second] = XCmd::Weapon;
        else if (pair.first == "TransposeLeft")       outCmdMap[pair.second] = XCmd::TransposeLeft;
        else if (pair.first == "TransposeRight")      outCmdMap[pair.second] = XCmd::TransposeRight;
        else if (pair.first == "CopyTicX")            outCmdMap[pair.second] = XCmd::CopyTicX;
        else if (pair.first == "DeleteTicX")          outCmdMap[pair.second] = XCmd::DeleteTicX;
        else if (pair.first == "BackwardDemo")        outCmdMap[pair.second] = XCmd::BackwardDemo;
        else if (pair.first == "ForwardDemo")         outCmdMap[pair.second] = XCmd::ForwardDemo;
        else if (pair.first == "ChangePlayer")        outCmdMap[pair.second] = XCmd::ChangePlayer;
    }
}

static std::string SerializeTics(const std::vector<xdre::TicData>& tics) {
    std::ostringstream oss;
    oss << "LDRE_TICS_V1\n";
    for (const auto& t : tics) {
        oss << static_cast<int>(t.forwardmove) << " "
            << static_cast<int>(t.sidemove) << " "
            << static_cast<int>(t.angleturn) << " "
            << static_cast<unsigned int>(t.buttons) << "\n";
    }
    return oss.str();
}

static bool DeserializeTics(const std::string& text, std::vector<xdre::TicData>& outTics) {
    outTics.clear();
    if (text.empty()) return false;
    std::istringstream iss(text);
    std::string header;
    if (!std::getline(iss, header)) return false;
    while (!header.empty() && (header.back() == '\r' || header.back() == '\n' || header.back() == ' ')) {
        header.pop_back();
    }
    if (header != "LDRE_TICS_V1") return false;

    std::string line;
    while (std::getline(iss, line)) {
        if (line.empty() || line == "\r") continue;
        std::istringstream ls(line);
        int fwd = 0, str = 0, turn = 0;
        unsigned int btns = 0;
        if (!(ls >> fwd >> str >> turn >> btns)) return false;
        xdre::TicData td{};
        td.forwardmove = static_cast<signed char>(fwd);
        td.sidemove    = static_cast<signed char>(str);
        td.angleturn   = static_cast<signed short>(turn);
        td.buttons     = static_cast<unsigned char>(btns);
        outTics.push_back(td);
    }
    return !outTics.empty();
}

static std::string FormatMoveVal(double val, bool dsdaFormat, const char* decFmt = "%.6f") {
    char buf[64];
    if (!dsdaFormat) {
        std::snprintf(buf, sizeof(buf), decFmt, val);
        return buf;
    }
    long long fixedVal = static_cast<long long>(std::llround(val * 65536.0));
    bool neg = (fixedVal < 0);
    unsigned long long absFixed = neg ? static_cast<unsigned long long>(-fixedVal)
                                      : static_cast<unsigned long long>(fixedVal);
    unsigned long long intPart  = absFixed >> 16;
    unsigned int fracPart       = static_cast<unsigned int>(absFixed & 0xFFFF);
    if (neg) std::snprintf(buf, sizeof(buf), "-%llu/%05u", intPart, fracPart);
    else     std::snprintf(buf, sizeof(buf), "%llu/%05u", intPart, fracPart);
    return buf;
}

LdreMainWindow::LdreMainWindow(int, char**) {
    Init();
}

LdreMainWindow::~LdreMainWindow() {
    CleanupFullBruteforce();
    CloseAllDialogs();
    WriteConfig();
}

void LdreMainWindow::Init() {
    LoadConfig();
    xdre::setAngleType(m_selectedAngleType);
    m_selectedSavepointStyle = 2; // auto
    xdre::setSavepointStyle(m_selectedSavepointStyle);
    xdre::setLocalSavepointSlots(m_localSavepointSlots);
    xdre::setIterAnchorInterval(m_iterAnchorInterval);
    xdre::setMovementLimit(m_movementLimit);

    if (xdre::getBlood() != m_bloodEnabled) xdre::toggleBlood();
    if (xdre::getBlockmapGrid() != m_blockmapGridEnabled) xdre::toggleBlockmapGrid();
    if (xdre::getThingHealth() != m_thingHealthEnabled) xdre::toggleThingHealth();
    if (xdre::getThingIndex() != m_thingIndexEnabled) xdre::toggleThingIndex();

    char iwadBuf[1024] = "";
    char pwadBuf[2048] = "";
    XDRE_GetLoadedWads(iwadBuf, sizeof(iwadBuf), pwadBuf, sizeof(pwadBuf));
#ifdef _WIN32
    for (size_t i = 0; iwadBuf[i] != '\0'; ++i) {
        if (iwadBuf[i] == '/') iwadBuf[i] = '\\';
    }
    for (size_t i = 0; pwadBuf[i] != '\0'; ++i) {
        if (pwadBuf[i] == '/') pwadBuf[i] = '\\';
    }
#endif
    m_iwadPath = iwadBuf;
    m_pwadPath = pwadBuf;
}

bool LdreMainWindow::CreateAndShow(const std::string& title) {
    int startX = (m_guiPosX >= 0 && m_guiPosX < 30000) ? m_guiPosX : -1;
    int startY = (m_guiPosY >= 0 && m_guiPosY < 30000) ? m_guiPosY : -1;

    if (!m_win.Create(title, startX, startY, 780, 700, true)) {
        return false;
    }

    m_win.on_close_request = [this]() -> bool {
        if (m_exitConfirmed) return true;
        RequestExit();
        return false;
    };

    m_win.on_close = [this]() {
        m_win.GetWindowPos(m_guiPosX, m_guiPosY);
        CloseAllDialogs();
        m_running = false;
    };

    m_win.on_resize = [this](int newW, int newH) {
        LayoutWidgets(newW, newH);
    };

    BuildWidgets();
    LayoutWidgets(m_win.LogicalWidth(), m_win.LogicalHeight());
    m_win.SetFocus(m_cmdInputId);
    RefreshFromSimulation();
    m_win.Show(true);
    return true;
}

void LdreMainWindow::RequestExit() {
    OpenDialog(DialogId::ExitPrompt);
}

void LdreMainWindow::ConfirmExit() {
    m_exitConfirmed = true;
    m_win.GetWindowPos(m_guiPosX, m_guiPosY);
    m_running = false;

    // close child window HWNDs without erasing m_dialogs mid-callback
    for (auto& kv : m_dialogs) {
        if (kv.second && kv.second->IsOpen()) {
            kv.second->Close();
        }
    }
    m_win.Close();
}

void LdreMainWindow::OpenExitPromptDialog() {
    auto dlg = std::make_unique<lynxui::NativeWindow>();
    const float fs = m_win.FontScale();
    const int dlgW = static_cast<int>(std::lround(380 * fs));
    const int dlgH = static_cast<int>(std::lround(96 * fs));

    if (!dlg->CreateRelativeTo(m_win, "Save Demo?", dlgW, dlgH, 180, 220, false)) {
        return;
    }

    lynxui::NativeWindow* dlgPtr = dlg.get();
    const int pad   = 14;
    const int rowH  = static_cast<int>(std::lround(22 * fs));
    const int ctrlH = static_cast<int>(std::lround(25 * fs));
    int y = 16;

    {
        lynxui::Widget msg{};
        msg.type = lynxui::WidgetType::Label;
        msg.rect = {pad, y, dlgW - pad * 2, rowH};
        msg.text = "Do you want to save the demo before quitting?";
        dlg->AddWidget(msg);
        y += rowH + 18;
    }

    const int gap  = 10;
    const int btnW = (dlgW - pad * 2 - gap * 2) / 3;

    {
        lynxui::Widget saveBtn{};
        saveBtn.type = lynxui::WidgetType::Button;
        saveBtn.rect = {pad, y, btnW, ctrlH};
        saveBtn.text = "Save & Exit";
        saveBtn.on_click = [this, dlgPtr](int) {
            if (SaveReplayFile()) {
                ConfirmExit();
            } else if (dlgPtr) {
                dlgPtr->Close();
            }
        };
        dlg->AddWidget(saveBtn);

        lynxui::Widget dontSaveBtn{};
        dontSaveBtn.type = lynxui::WidgetType::Button;
        dontSaveBtn.rect = {pad + btnW + gap, y, btnW, ctrlH};
        dontSaveBtn.text = "Don't Save";
        dontSaveBtn.on_click = [this](int) {
            ConfirmExit();
        };
        dlg->AddWidget(dontSaveBtn);

        lynxui::Widget cancelBtn{};
        cancelBtn.type = lynxui::WidgetType::Button;
        cancelBtn.rect = {pad + (btnW + gap) * 2, y, btnW, ctrlH};
        cancelBtn.text = "Cancel";
        cancelBtn.on_click = [dlgPtr](int) {
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(cancelBtn);
    }

    m_win.SetModalChild(dlg.get());
    dlg->Show(true);
    m_dialogs[DialogId::ExitPrompt] = std::move(dlg);
}

void LdreMainWindow::OpenDialog(DialogId id) {
    auto it = m_dialogs.find(id);
    if (it != m_dialogs.end() && it->second && it->second->IsOpen()) {
        it->second->BringToFront();
        return;
    }

    switch (id) {
        case DialogId::Options:
            OpenOptionsDialog();
            break;
        case DialogId::Keys:
            OpenControlDialog();
            break;
        case DialogId::Header:
            OpenHeaderEditorDialog();
            break;
        case DialogId::FastMovementBruteforce:
            OpenFastMovementBruteforceDialog();
            break;
        case DialogId::DiagonalSearch:
            OpenDiagonalSearchDialog();
            break;
        case DialogId::FullBruteforce:
            OpenFullBruteforceDialog();
            break;
        case DialogId::Segment:
            OpenSegmentDialog();
            break;
        case DialogId::ExitPrompt:
            OpenExitPromptDialog();
            break;
        default:
            break;
    }

    auto openedIt = m_dialogs.find(id);
    if (openedIt != m_dialogs.end() && openedIt->second && openedIt->second->IsOpen()) {
        m_win.SetModalChild(openedIt->second.get());
    }
}

void LdreMainWindow::CloseDialog(DialogId id) {
    auto it = m_dialogs.find(id);
    if (it != m_dialogs.end()) {
        if (it->second) it->second->Close();
        m_dialogs.erase(it);
    }
    if (!m_win.IsBlockedByModalChild()) {
        m_win.SetFocus(m_cmdInputId);
    }
}

void LdreMainWindow::CloseAllDialogs() {
    for (auto& kv : m_dialogs) {
        if (kv.second) kv.second->Close();
    }
    m_dialogs.clear();
}

void LdreMainWindow::SetKeys() {
    m_automapConfigToStringMap["ToggleAutomap"] = m_configToStringMap["ToggleAutomap"];
    BuildCommandMap(m_configToStringMap, m_stringToCommandMap);
    BuildCommandMap(m_automapConfigToStringMap, m_automapStringToCommandMap);
}

XCmd LdreMainWindow::GetCommandForString(const std::string& str) const {
    if (xdre::getAutomapActive()) {
        auto it = m_automapStringToCommandMap.find(str);
        return (it != m_automapStringToCommandMap.end()) ? it->second : XCmd::None;
    }
    auto it = m_stringToCommandMap.find(str);
    return (it != m_stringToCommandMap.end()) ? it->second : XCmd::None;
}

const std::string& LdreMainWindow::GetStringForConfig(const std::string& action) const {
    static const std::string emptyStr = "";
    const auto& activeCfg = xdre::getAutomapActive() ? m_automapConfigToStringMap : m_configToStringMap;
    auto it = activeCfg.find(action);
    return (it != activeCfg.end()) ? it->second : emptyStr;
}

void LdreMainWindow::LoadConfig() {
    std::string iniPath = GetExeDirectory() + "xdre.ini";
    LoadIni(iniPath);

    const char* keyNames[] = {
        "Fire", "Use", "TurnStepLeft", "TurnStepRight", "TurnStep",
        "RunStepFwd", "RunStepBwd", "StrafeStepLeft", "StrafeStepRight",
        "PrevTic", "NextTic", "CopyTic", "DeleteTic", "NewTic",
        "ToggleBlood", "ClearMovement", "ToggleAutomap",
        "SetSavepoint", "UnsetSavepoint",
        "RunBwd", "RunFwd", "StrafeLeft", "StrafeRight", "TurnLeft", "TurnRight",
        "Weapon", "TransposeLeft", "TransposeRight", "CopyTicX", "DeleteTicX",
        "BackwardDemo", "ForwardDemo", "ChangePlayer"
    };
    const char* defaults[] = {
        "f", "u", "-", "+", "ts",
        "o", "p", "k", "l",
        "j", "i", "c", "x", "n",
        "z", "h", "m",
        "ssp", "pss",
        "wq", "we", "sa", "sd", "re", "rt",
        "g", "tr", "ty", "tc", "tx",
        ",", ".", "v"
    };

    m_configToStringMap.clear();
    for (size_t i = 0; i < sizeof(keyNames) / sizeof(keyNames[0]); ++i) {
        m_configToStringMap[keyNames[i]] = IniRead(keyNames[i], defaults[i]);
    }

    const char* automapKeyNames[] = {
        "Fire", "Use", "TurnStepLeft", "TurnStepRight", "TurnStep",
        "RunStepFwd", "RunStepBwd", "StrafeStepLeft", "StrafeStepRight",
        "PrevTic", "NextTic", "CopyTic", "DeleteTic", "NewTic",
        "ToggleBlood", "ClearMovement",
        "ToggleAutomap", "ToggleAutomapFollow", "ZoomAutomapIn", "ZoomAutomapOut",
        "PanAutomapUp", "PanAutomapLeft", "PanAutomapDown", "PanAutomapRight",
        "ToggleBlockmap", "ToggleThingHealth", "ToggleThingIndex",
        "SetSavepoint", "UnsetSavepoint",
        "RunBwd", "RunFwd", "StrafeLeft", "StrafeRight", "TurnLeft", "TurnRight",
        "Weapon", "TransposeLeft", "TransposeRight", "CopyTicX", "DeleteTicX",
        "BackwardDemo", "ForwardDemo", "ChangePlayer"
    };
    const char* automapDefaults[] = {
        "k", "u", "-", "+", "ts",
        "", "", "", "",
        "j", "i", "c", "x", "n",
        "", "",
        "m", "f", "l", "o",
        "w", "a", "s", "d",
        "e", "z", "q",
        "ssp", "pss",
        "bq", "be", "pg", "ph", "re", "rt",
        "g", "tr", "ty", "tc", "tx",
        ",", ".", "v"
    };

    m_automapConfigToStringMap.clear();
    for (size_t i = 0; i < sizeof(automapKeyNames) / sizeof(automapKeyNames[0]); ++i) {
        std::string iniKey = std::string("Automap_") + automapKeyNames[i];
        m_automapConfigToStringMap[automapKeyNames[i]] = IniRead(iniKey, automapDefaults[i]);
    }

    m_selectedAngleType      = IniReadInt("AngleType", 3);
    m_selectedSavepointStyle = IniReadInt("SavepointMode", 1);
    m_lastDirectory          = IniRead("LastDirectory", ".");

    m_favoriteDirs.clear();
    std::string favRaw = IniRead("FavoriteDirs", "");
    if (!favRaw.empty()) {
        std::istringstream favStream(favRaw);
        std::string item;
        while (std::getline(favStream, item, '|')) {
            if (!item.empty()) m_favoriteDirs.push_back(item);
        }
    }
    m_bloodEnabled           = (IniReadInt("Blood", 0) != 0);
    m_momHighlightEnabled    = (IniReadInt("MomHighlightEnabled", 1) != 0);
    m_momLossThreshold       = (std::max)(0.0f, IniReadFloat("MomLossThreshold", 5.0f));
    m_movementLimit          = IniReadInt("MovementLimit", 1);
    if (m_movementLimit < 0 || m_movementLimit > 2) m_movementLimit = 1;
    m_automapPanSpeed        = (std::max)(1, IniReadInt("AutomapPanSpeed", 2));
    m_blockmapGridEnabled    = (IniReadInt("BlockmapGrid", 0) != 0);
    m_thingHealthEnabled     = (IniReadInt("ThingHealth", 0) != 0);
    m_thingIndexEnabled      = (IniReadInt("ThingIndex", 0) != 0);
    m_dsdaMovementFormat      = (IniReadInt("DsdaMovementFormat", 0) != 0);
    m_invertTicScrub          = (IniReadInt("InvertTicScrub", 1) != 0);
    m_ticListScrollbarVisible = (IniReadInt("TicListScrollbar", 1) != 0);
    m_ticListScrollbarWidth   = (std::max)(6, (std::min)(32, IniReadInt("TicListScrollbarWidth", 12)));
    m_ticListScrollRows       = (std::max)(1, IniReadInt("TicListScrollRows", 3));
    m_segmentAutoLoadResult   = (IniReadInt("SegmentAutoLoadResult", 1) != 0);
    m_localSavepointSlots     = (std::max)(1, (std::min)(100, IniReadInt("LocalSavepointSlots", 10)));
    m_iterAnchorInterval      = (std::max)(40, (std::min)(5000, IniReadInt("IterAnchorInterval", 200)));
    m_segmentDirPath          = IniRead("SegmentFolder", "dsda_segment");
    m_segmentExtraArgs        = IniRead("SegmentExtraArgs", "");
    m_segmentGameSpeed        = IniReadInt("SegmentGameSpeed", 50);
    if (m_segmentGameSpeed < 5 || m_segmentGameSpeed > 1000) {
        m_segmentGameSpeed = 50;
    }
    IniWrite("SegmentGameSpeed", std::to_string(m_segmentGameSpeed));
    m_segmentUseCustomConfig  = (IniReadInt("SegmentUseCustomConfig", 0) != 0);
    m_segmentConfigPath       = IniRead("SegmentConfigPath", "");
    m_fbThreadGoal            = IniReadInt("BRSThreadGoal", 0);

    xdre::WallrunSearchParams diagDef{};
    m_diagParams.horizonTics      = (std::max)(1, (std::min)(32, IniReadInt("DiagHorizonTics", diagDef.horizonTics)));
    m_diagParams.beamWidth        = (std::max)(256, (std::min)(16384, IniReadInt("DiagBeamWidth", diagDef.beamWidth)));
    m_diagParams.numThreads       = IniReadInt("DiagNumThreads", 0);
    m_diagParams.setupNoSlideTics = (std::max)(0, (std::min)(8, IniReadInt("DiagSetupNoSlideTics", diagDef.setupNoSlideTics)));
    m_diagParams.noBackpedal      = (IniReadInt("DiagNoBackpedal", diagDef.noBackpedal ? 1 : 0) != 0);
    m_diagParams.minTurn          = IniReadInt("DiagMinTurn", diagDef.minTurn);
    m_diagParams.maxTurn          = IniReadInt("DiagMaxTurn", diagDef.maxTurn);
    m_diagParams.weightPrior      = (std::max)(0, (std::min)(200, IniReadInt("DiagWeightPrior", diagDef.weightPrior)));
    m_diagParams.weightProgress   = (std::max)(0, (std::min)(64, IniReadInt("DiagWeightProgress", diagDef.weightProgress)));
    m_diagParams.weightSpeed      = (std::max)(0, (std::min)(64, IniReadInt("DiagWeightSpeed", diagDef.weightSpeed)));
    m_diagParams.weightWallBonus  = (std::max)(0, (std::min)(100, IniReadInt("DiagWeightWallBonus", diagDef.weightWallBonus)));
    m_diagParams.useTarget        = (IniReadInt("DiagUseTarget", diagDef.useTarget ? 1 : 0) != 0);
    m_diagParams.zeroFracAxis     = (std::max)(0, (std::min)(2, IniReadInt("DiagZeroFracAxis", diagDef.zeroFracAxis)));
    m_diagParams.subpixelPrecision = 0;
    m_diagShowAdvanced            = (IniReadInt("DiagShowAdvanced", 0) != 0);
    m_diagTargetX                 = IniReadDouble("DiagTargetX", 0.0);
    m_diagTargetY                 = IniReadDouble("DiagTargetY", 0.0);
    m_diagSortMode                = (std::max)(0, (std::min)(12, IniReadInt("DiagSortMode", 0)));

    m_guiPosX                 = IniReadInt("GuiWindowX", -1);
    m_guiPosY                = IniReadInt("GuiWindowY", -1);
    m_doomPosX               = IniReadInt("DoomWindowX", -1);
    m_doomPosY               = IniReadInt("DoomWindowY", -1);

    SetKeys();
}

void LdreMainWindow::WriteConfig() {
    for (auto const& pair : m_configToStringMap) {
        IniWrite(pair.first, pair.second);
    }
    for (auto const& pair : m_automapConfigToStringMap) {
        IniWrite(std::string("Automap_") + pair.first, pair.second);
    }

    IniWrite("AngleType", std::to_string(m_selectedAngleType));
    IniWrite("SavepointMode", std::to_string(m_selectedSavepointStyle));
    IniWrite("LastDirectory", m_lastDirectory);
    {
        std::string favJoined;
        for (size_t i = 0; i < m_favoriteDirs.size(); ++i) {
            if (i > 0) favJoined += '|';
            favJoined += m_favoriteDirs[i];
        }
        IniWrite("FavoriteDirs", favJoined);
    }
    IniWrite("Blood", m_bloodEnabled ? "1" : "0");
    IniWrite("MomHighlightEnabled", m_momHighlightEnabled ? "1" : "0");
    IniWrite("MomLossThreshold", std::to_string(m_momLossThreshold));
    IniWrite("AutomapPanSpeed", std::to_string(m_automapPanSpeed));
    IniWrite("BlockmapGrid", m_blockmapGridEnabled ? "1" : "0");
    IniWrite("ThingHealth", m_thingHealthEnabled ? "1" : "0");
    IniWrite("ThingIndex", m_thingIndexEnabled ? "1" : "0");
    IniWrite("DsdaMovementFormat", m_dsdaMovementFormat ? "1" : "0");
    IniWrite("MovementLimit", std::to_string(m_movementLimit));
    IniWrite("InvertTicScrub", m_invertTicScrub ? "1" : "0");
    IniWrite("TicListScrollbar", m_ticListScrollbarVisible ? "1" : "0");
    IniWrite("TicListScrollbarWidth", std::to_string(m_ticListScrollbarWidth));
    IniWrite("TicListScrollRows", std::to_string(m_ticListScrollRows));
    IniWrite("SegmentAutoLoadResult", m_segmentAutoLoadResult ? "1" : "0");
    IniWrite("LocalSavepointSlots", std::to_string(m_localSavepointSlots));
    IniWrite("IterAnchorInterval", std::to_string(m_iterAnchorInterval));
    IniWrite("SegmentFolder", m_segmentDirPath);
    IniWrite("SegmentExtraArgs", m_segmentExtraArgs);
    IniWrite("SegmentGameSpeed", std::to_string(m_segmentGameSpeed));
    IniWrite("SegmentUseCustomConfig", m_segmentUseCustomConfig ? "1" : "0");
    IniWrite("SegmentConfigPath", m_segmentConfigPath);
    IniWrite("BRSThreadGoal", std::to_string(m_fbThreadGoal));
    IniWrite("DiagHorizonTics", std::to_string(m_diagParams.horizonTics));
    IniWrite("DiagBeamWidth", std::to_string(m_diagParams.beamWidth));
    IniWrite("DiagNumThreads", std::to_string(m_diagParams.numThreads));
    IniWrite("DiagSetupNoSlideTics", std::to_string(m_diagParams.setupNoSlideTics));
    IniWrite("DiagNoBackpedal", m_diagParams.noBackpedal ? "1" : "0");
    IniWrite("DiagMinTurn", std::to_string(m_diagParams.minTurn));
    IniWrite("DiagMaxTurn", std::to_string(m_diagParams.maxTurn));
    IniWrite("DiagWeightPrior", std::to_string(m_diagParams.weightPrior));
    IniWrite("DiagWeightProgress", std::to_string(m_diagParams.weightProgress));
    IniWrite("DiagWeightSpeed", std::to_string(m_diagParams.weightSpeed));
    IniWrite("DiagWeightWallBonus", std::to_string(m_diagParams.weightWallBonus));
    IniWrite("DiagUseTarget", m_diagParams.useTarget ? "1" : "0");
    IniWrite("DiagZeroFracAxis", std::to_string(m_diagParams.zeroFracAxis));
    IniWrite("DiagShowAdvanced", m_diagShowAdvanced ? "1" : "0");
    IniWrite("DiagTargetX", std::to_string(m_diagTargetX));
    IniWrite("DiagTargetY", std::to_string(m_diagTargetY));
    IniWrite("DiagSortMode", std::to_string(m_diagSortMode));
    IniWrite("GuiWindowX", std::to_string(m_guiPosX));
    IniWrite("GuiWindowY", std::to_string(m_guiPosY));
    IniWrite("DoomWindowX", std::to_string(m_doomPosX));
    IniWrite("DoomWindowY", std::to_string(m_doomPosY));

    SaveIni(GetExeDirectory() + "xdre.ini");
}

void LdreMainWindow::DoInput(XCmd cmd, unsigned int val) {
    switch (cmd) {
        case XCmd::None:                                         break;
        case XCmd::Fire:          xdre::toggleFire();            break;
        case XCmd::Use:           xdre::toggleUse();             break;
        case XCmd::TurnStepLeft:  xdre::turnStepLeft();          break;
        case XCmd::TurnStepRight: xdre::turnStepRight();         break;
        case XCmd::TurnStep:      xdre::setTurnStep(val);        break;
        case XCmd::RunStepFwd:    xdre::runStepFwd();            break;
        case XCmd::RunStepBwd:    xdre::runStepBwd();            break;
        case XCmd::StrafeStepLeft:  xdre::strafeStepLeft();      break;
        case XCmd::StrafeStepRight: xdre::strafeStepRight();     break;
        case XCmd::PrevTic:       xdre::seekDemo(-1);            break;
        case XCmd::NextTic:       xdre::seekDemo(1);             break;
        case XCmd::CopyTic:       xdre::copyTic();               break;
        case XCmd::CopyTicX:      xdre::copyTicX(val);           break;
        case XCmd::DeleteTic:     xdre::deleteTic();             break;
        case XCmd::DeleteTicX:    xdre::deleteTicX(val);         break;
        case XCmd::NewTic:        xdre::newTic();                break;
        case XCmd::ClearMovement: xdre::run(0); xdre::strafe(0); break;
        case XCmd::ToggleBlood:   xdre::toggleBlood(); m_bloodEnabled = xdre::getBlood(); break;
        case XCmd::ToggleAutomap: xdre::toggleAutomap(); break;
        case XCmd::ToggleAutomapFollow: xdre::toggleAutomapFollow(); break;
        case XCmd::ZoomAutomapIn:       xdre::zoomAutomap(1);        break;
        case XCmd::ZoomAutomapOut:      xdre::zoomAutomap(-1);       break;
        case XCmd::PanAutomapLeft:      xdre::panAutomap(-m_automapPanSpeed, 0); break;
        case XCmd::PanAutomapRight:     xdre::panAutomap(m_automapPanSpeed, 0);  break;
        case XCmd::PanAutomapUp:        xdre::panAutomap(0, m_automapPanSpeed);  break;
        case XCmd::PanAutomapDown:      xdre::panAutomap(0, -m_automapPanSpeed); break;
        case XCmd::ToggleBlockmap:    xdre::toggleBlockmapGrid(); m_blockmapGridEnabled = xdre::getBlockmapGrid(); break;
        case XCmd::ToggleThingHealth: xdre::toggleThingHealth();  m_thingHealthEnabled  = xdre::getThingHealth();  break;
        case XCmd::ToggleThingIndex:  xdre::toggleThingIndex();   m_thingIndexEnabled   = xdre::getThingIndex();   break;
        case XCmd::SetSavepoint:  xdre::setSavepoint();          break;
        case XCmd::UnsetSavepoint:xdre::unsetSavepoint();        break;
        case XCmd::RunBwd:        xdre::run(static_cast<signed char>(-std::abs(static_cast<int>(val)))); break;
        case XCmd::RunFwd:        xdre::run(static_cast<signed char>(val)); break;
        case XCmd::StrafeLeft:    xdre::strafe(static_cast<signed char>(-std::abs(static_cast<int>(val)))); break;
        case XCmd::StrafeRight:   xdre::strafe(static_cast<signed char>(val)); break;
        case XCmd::TurnLeft:      xdre::turn(static_cast<signed short>((long)(int)val)); break;
        case XCmd::TurnRight:     xdre::turn(-static_cast<signed short>(std::abs((long)(int)val))); break;
        case XCmd::Weapon:        xdre::changeWeapon(static_cast<char>(val)); break;
        case XCmd::TransposeLeft: xdre::transpose(0, static_cast<char>(val)); break;
        case XCmd::TransposeRight:xdre::transpose(1, static_cast<char>(val)); break;
        case XCmd::BackwardDemo:  xdre::seekDemo(-static_cast<int>(val)); break;
        case XCmd::ForwardDemo:   xdre::seekDemo(static_cast<int>(val));  break;
        case XCmd::ChangePlayer:  xdre::changePlayerView(val); break;
    }

    if (cmd != XCmd::None && cmd != XCmd::PrevTic && cmd != XCmd::NextTic &&
        cmd != XCmd::BackwardDemo && cmd != XCmd::ForwardDemo &&
        cmd != XCmd::ToggleBlood && cmd != XCmd::ToggleAutomap &&
        cmd != XCmd::ToggleAutomapFollow && cmd != XCmd::ZoomAutomapIn &&
        cmd != XCmd::ZoomAutomapOut && cmd != XCmd::PanAutomapLeft &&
        cmd != XCmd::PanAutomapRight && cmd != XCmd::PanAutomapUp &&
        cmd != XCmd::PanAutomapDown && cmd != XCmd::SetSavepoint &&
        cmd != XCmd::UnsetSavepoint &&
        cmd != XCmd::ChangePlayer) {
        unsigned int editTic = xdre::getCurrentTic();
        if (editTic < m_ticMomentumValid.size()) {
            std::fill(m_ticMomentumValid.begin() + editTic, m_ticMomentumValid.end(), 0);
        }
    }
}

void LdreMainWindow::ProcessInputField(const char* inputStr) {
    if (!inputStr) return;
    std::string input(inputStr);
    size_t first = input.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return;
    input = input.substr(first);

    std::string strCmd = input;
    long val = 0;
    bool hasNum = false;

    for (std::size_t i = 1; i < input.length(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(input[i])) || input[i] == '-') {
            strCmd = input.substr(0, i);
            strCmd.erase(strCmd.find_last_not_of(" \t") + 1);
            try {
                val = std::stol(input.substr(i));
                hasNum = true;
            } catch (...) {
                return;
            }
            break;
        }
    }

    XCmd cmd = GetCommandForString(strCmd);
    if (cmd == XCmd::None) return;
    if (cmd >= XCmd::RunBwd && !hasNum) return;

    DoInput(cmd, static_cast<unsigned int>(val));
}

std::string LdreMainWindow::OpenNativeFileDialog(bool isSave) {
    lynxui::FileDialogOptions opts{};
    opts.mode               = isSave ? lynxui::FileDialogMode::SaveFile : lynxui::FileDialogMode::OpenFile;
    opts.title              = isSave ? "Save Demo" : "Load Demo";
    opts.initialDir         = m_lastDirectory;
    opts.defaultFilename    = isSave ? "demo.lmp" : "";
    opts.defaultExt         = "lmp";
    opts.filters            = {{"Doom Demo Files (*.lmp)", ".lmp"}, {"All Files (*.*)", ""}};
    opts.favoriteDirs       = &m_favoriteDirs;
    opts.onFavoritesChanged = [this]() { WriteConfig(); };

    lynxui::FileDialogResult res = lynxui::ShowFileDialog(m_win, opts);
    if (res.accepted) {
        if (!res.lastDir.empty()) {
            m_lastDirectory = res.lastDir;
            WriteConfig();
        }
        return res.FirstPath();
    }
    return "";
}

void LdreMainWindow::LoadReplayFile() {
    std::string filepath = OpenNativeFileDialog(false);
    if (!filepath.empty()) {
        FILE* f = std::fopen(filepath.c_str(), "rb");
        if (f) {
            CancelPendingSegmentReload();
            xdre::load(f);
            m_ticMomentumCache.clear();
            m_ticMomentumValid.clear();
            std::fclose(f);
            RefreshFromSimulation();
        }
    }
}

bool LdreMainWindow::SaveReplayFile() {
    std::string filepath = OpenNativeFileDialog(true);
    if (!filepath.empty()) {
        FILE* f = std::fopen(filepath.c_str(), "wb");
        if (f) {
            xdre::save(f);
            std::fclose(f);
            return true;
        }
    }
    return false;
}

void LdreMainWindow::ExportLearningFile() {
    lynxui::FileDialogOptions opts{};
    opts.mode               = lynxui::FileDialogMode::SaveFile;
    opts.title              = "Export Learning File";
    opts.initialDir         = m_lastDirectory;
    opts.defaultFilename    = "telemetry.csv";
    opts.defaultExt         = "csv";
    opts.filters            = {{"Telemetry CSV Files (*.csv)", ".csv"}, {"All Files (*.*)", ""}};
    opts.favoriteDirs       = &m_favoriteDirs;
    opts.onFavoritesChanged = [this]() { WriteConfig(); };

    lynxui::FileDialogResult res = lynxui::ShowFileDialog(m_win, opts);
    if (res.accepted) {
        if (!res.lastDir.empty()) {
            m_lastDirectory = res.lastDir;
            WriteConfig();
        }
        std::string csvPath = res.FirstPath();
        if (!csvPath.empty()) {
            xdre::exportTelemetryCSV(csvPath.c_str());
            RefreshFromSimulation();
        }
    }
}

void LdreMainWindow::ShowAlertPopup(const std::string& title, const std::string& message) {
    auto dlg = std::make_unique<lynxui::NativeWindow>();
    const float fs = m_win.FontScale();
    const int dlgW = static_cast<int>(std::lround(420 * fs));
    const int dlgH = static_cast<int>(std::lround(104 * fs));
    if (!dlg->CreateRelativeTo(m_win, title, dlgW, dlgH, 160, 220, false)) return;

    lynxui::NativeWindow* dlgPtr = dlg.get();
    const int pad   = 14;
    const int rowH  = static_cast<int>(std::lround(24 * fs));
    const int ctrlH = static_cast<int>(std::lround(25 * fs));

    lynxui::Widget msg{};
    msg.type = lynxui::WidgetType::Label;
    msg.rect = {pad, 16, dlgW - pad * 2, rowH};
    msg.text = message;
    dlg->AddWidget(msg);

    const int btnW = static_cast<int>(std::lround(84 * fs));
    lynxui::Widget okBtn{};
    okBtn.type = lynxui::WidgetType::Button;
    okBtn.rect = {(dlgW - btnW) / 2, 16 + rowH + 16, btnW, ctrlH};
    okBtn.text = "OK";
    okBtn.on_click = [dlgPtr](int) { if (dlgPtr) dlgPtr->Close(); };
    dlg->AddWidget(okBtn);

    m_win.SetModalChild(dlg.get());
    dlg->Show(true);
    m_dialogs[DialogId::ExitPrompt] = std::move(dlg);
}

void LdreMainWindow::ExportSavepointsFile() {
    lynxui::FileDialogOptions opts{};
    opts.mode               = lynxui::FileDialogMode::SaveFile;
    opts.title              = "Export Savepoints";
    opts.initialDir         = m_lastDirectory;
    opts.defaultFilename    = "savepoints.ldsp";
    opts.defaultExt         = "ldsp";
    opts.filters            = {{"LDRE Savepoints (*.ldsp)", ".ldsp"}, {"All Files (*.*)", ""}};
    opts.favoriteDirs       = &m_favoriteDirs;
    opts.onFavoritesChanged = [this]() { WriteConfig(); };

    lynxui::FileDialogResult res = lynxui::ShowFileDialog(m_win, opts);
    if (res.accepted) {
        if (!res.lastDir.empty()) { m_lastDirectory = res.lastDir; WriteConfig(); }
        std::string path = res.FirstPath();
        if (!path.empty()) {
            std::string err;
            if (!xdre::exportSavepoints(path.c_str(), err)) {
                ShowAlertPopup("Export Savepoints", err);
            }
        }
    }
}

void LdreMainWindow::ImportSavepointsFile() {
    lynxui::FileDialogOptions opts{};
    opts.mode               = lynxui::FileDialogMode::OpenFile;
    opts.title              = "Import Savepoints";
    opts.initialDir         = m_lastDirectory;
    opts.defaultExt         = "ldsp";
    opts.filters            = {{"LDRE Savepoints (*.ldsp)", ".ldsp"}, {"All Files (*.*)", ""}};
    opts.favoriteDirs       = &m_favoriteDirs;
    opts.onFavoritesChanged = [this]() { WriteConfig(); };

    lynxui::FileDialogResult res = lynxui::ShowFileDialog(m_win, opts);
    if (res.accepted) {
        if (!res.lastDir.empty()) { m_lastDirectory = res.lastDir; WriteConfig(); }
        std::string path = res.FirstPath();
        if (!path.empty()) {
            std::string err;
            if (!xdre::importSavepoints(path.c_str(), err)) {
                ShowAlertPopup("Import Savepoints", err);
            } else {
                RefreshTelemetry();
            }
        }
    }
}

void LdreMainWindow::BuildWidgets() {
    // menu bar
    lynxui::Widget mb{};
    mb.type = lynxui::WidgetType::MenuBar;
    mb.rect = {0, 0, 780, 24};
    mb.menuBar.menus = {
        {
            "File", {},
            {
                {"Load...", "", false, [this]() { LoadReplayFile(); }},
                {"Save...", "", false, [this]() { SaveReplayFile(); }},
                {"", "", true, nullptr},
                {"Import Savepoints...", "", false, [this]() { ImportSavepointsFile(); }},
                {"Export Savepoints...", "", false, [this]() { ExportSavepointsFile(); }},
                {"", "", true, nullptr},
                {"Exit", "", false, [this]() { RequestExit(); }}
            }
        },
        {
            "Tools", {},
            {
                {"Edit Header...", "", false, [this]() { OpenDialog(DialogId::Header); }},
                {"Slow-motion/Segment...", "", false, [this]() { OpenDialog(DialogId::Segment); }},
                {"Export Learning File...", "", false, [this]() { ExportLearningFile(); }},
                {"", "", true, nullptr},
                {"Diagonal Wallrun Search...", "", false, [this]() { OpenDialog(DialogId::DiagonalSearch); }},
                {"Fast Movement Brute-force...", "", false, [this]() { OpenDialog(DialogId::FastMovementBruteforce); }},
                {"Full Brute-force...", "", false, [this]() { OpenDialog(DialogId::FullBruteforce); }}
            }
        },
        {
            "Options", {},
            {
                {"Options...", "", false, [this]() { OpenDialog(DialogId::Options); }},
                {"Controls...", "", false, [this]() { OpenDialog(DialogId::Keys); }},
                {"Clear All Traces", "", false, [this]() {
                    m_linedefHistory = {"0"};
                    m_sectorHistory  = {"0"};
                    m_thingHistory   = {"0"};
                    if (auto* w = m_win.FindWidget(m_lineComboId)) { w->combo.items = m_linedefHistory; w->combo.selectedIndex = 0; }
                    if (auto* w = m_win.FindWidget(m_secComboId))  { w->combo.items = m_sectorHistory;  w->combo.selectedIndex = 0; }
                    if (auto* w = m_win.FindWidget(m_thgComboId))  { w->combo.items = m_thingHistory;   w->combo.selectedIndex = 0; }
                    m_win.InvalidateAll();
                }},
                {"", "", true, nullptr},
                {"Zoom 100%", "", false, [this]() { m_win.SetFontScale(1.0f); LayoutWidgets(m_win.LogicalWidth(), m_win.LogicalHeight()); }},
                {"Zoom 125%", "", false, [this]() { m_win.SetFontScale(1.25f); LayoutWidgets(m_win.LogicalWidth(), m_win.LogicalHeight()); }},
                {"Zoom 150%", "", false, [this]() { m_win.SetFontScale(1.5f); LayoutWidgets(m_win.LogicalWidth(), m_win.LogicalHeight()); }}
            }
        }
    };
    m_menuBarId = m_win.AddWidget(mb);

    // listbox tic list
    lynxui::Widget tl{};
    tl.type = lynxui::WidgetType::ListBox;
    tl.rect = {10, 32, 240, 620};
    tl.listBox.showHeader               = true;
    tl.listBox.showIndexColumn          = true;
    tl.listBox.indexHeader              = "Tic";
    tl.listBox.contentHeader            = "Command";
    tl.listBox.invertWheelScrub         = m_invertTicScrub;
    tl.listBox.scrollbarVisible         = m_ticListScrollbarVisible;
    tl.listBox.scrollbarWidth           = m_ticListScrollbarWidth;
    tl.listBox.scrollbarWheelScrollRows = m_ticListScrollRows;
    tl.listBox.scrollbarMinThumbHeight  = 36;
    tl.listBox.scrollbarPadding         = 2;
    tl.listBox.scrollbarTrackColor      = {28, 30, 38, 255};
    tl.listBox.scrollbarBorderColor     = {55, 60, 72, 255};
    tl.listBox.scrollbarThumbColor      = {78, 86, 104, 255};
    tl.listBox.scrollbarThumbDragColor  = {105, 165, 245, 255};
    tl.listBox.get_row_text = [](int row) -> std::string {
        return xdre::getTicString(static_cast<unsigned int>(row));
    };
    tl.listBox.on_select_row = [this](int row) {
        int cur = static_cast<int>(xdre::getCurrentTic());
        xdre::seekDemo(row - cur);
        RefreshFromSimulation();
    };
    tl.listBox.on_wheel_action = [this](int delta) {
        xdre::seekDemo(delta);
        RefreshFromSimulation();
    };
    tl.listBox.on_range_selected = [](int lo, int hi) {
        auto copied = xdre::getTicDataRange(lo, hi);
        if (!copied.empty()) {
            lynxui::NativeWindow::SetClipboardText(SerializeTics(copied));
        }
    };
    tl.listBox.on_paste_requested = [this]() {
        std::vector<xdre::TicData> pasted;
        if (DeserializeTics(lynxui::NativeWindow::GetClipboardText(), pasted)) {
            xdre::appendTicsToEnd(pasted);
            RefreshFromSimulation();
        }
    };
    m_ticListId = m_win.AddWidget(tl);

    lynxui::Widget followChk{};
    followChk.type = lynxui::WidgetType::CheckBox;
    followChk.rect = {10, 660, 160, 24};
    followChk.text = "Follow Tic";
    followChk.checked = m_autoScrollTicList;
    followChk.on_toggle = [this](int, bool val) {
        m_autoScrollTicList = val;
        if (auto* w = m_win.FindWidget(m_ticListId)) {
            w->listBox.followCurrent = val;
        }
    };
    m_followChkId = m_win.AddWidget(followChk);

    lynxui::Widget pauseSpChk{};
    pauseSpChk.type = lynxui::WidgetType::CheckBox;
    pauseSpChk.rect = {120, 660, 125, 24};
    pauseSpChk.text = "Pause Saves";
    pauseSpChk.checked = m_savepointsPaused;
    pauseSpChk.on_toggle = [this](int, bool val) {
        m_savepointsPaused = val;
        xdre::setSavepointsPaused(val);
        RefreshTelemetry();
    };
    m_pauseSpChkId = m_win.AddWidget(pauseSpChk);

    auto MakeTrackerRow = [&](const char* hdrText,
                              std::vector<std::string>& history,
                              int& selIdx,
                              char* rawBuf,
                              size_t rawBufSize,
                              std::function<void(int)> onApplyId,
                              int& outHdr, int& outCombo, int& outInput, int& outBtn) {
        lynxui::Widget hdr{};
        hdr.type = lynxui::WidgetType::CollapsingHeader;
        hdr.text = hdrText;
        outHdr = m_win.AddWidget(hdr);

        lynxui::Widget cb{};
        cb.type = lynxui::WidgetType::ComboBox;
        cb.combo.items = history;
        cb.combo.selectedIndex = selIdx;
        cb.combo.on_select = [this, &selIdx, rawBuf, rawBufSize, onApplyId](int idx, const std::string& val) {
            selIdx = idx;
            std::strncpy(rawBuf, val.c_str(), rawBufSize - 1);
            rawBuf[rawBufSize - 1] = '\0';
            try { onApplyId(std::stoi(val)); } catch (...) {}
            RefreshTelemetry();
        };
        outCombo = m_win.AddWidget(cb);

        lynxui::Widget inp{};
        inp.type = lynxui::WidgetType::TextInput;
        inp.input.digitsOnly = true;
        inp.input.buffer = rawBuf;
        inp.input.caret = inp.input.buffer.size();
        inp.input.on_change = [this, rawBuf, rawBufSize, onApplyId](const std::string& s) {
            std::strncpy(rawBuf, s.c_str(), rawBufSize - 1);
            rawBuf[rawBufSize - 1] = '\0';
            try { onApplyId(std::stoi(s)); } catch (...) {}
            RefreshTelemetry();
        };
        outInput = m_win.AddWidget(inp);

        lynxui::Widget btn{};
        btn.type = lynxui::WidgetType::Button;
        btn.text = "Add";
        btn.autoWidth = true;
        btn.on_click = [this, &history, &selIdx, rawBuf, outCombo](int) {
            std::string item(rawBuf);
            if (item.empty()) return;
            auto it = std::find(history.begin(), history.end(), item);
            if (it == history.end()) {
                history.push_back(item);
                selIdx = static_cast<int>(history.size()) - 1;
            } else {
                selIdx = static_cast<int>(std::distance(history.begin(), it));
            }
            if (auto* cw = m_win.FindWidget(outCombo)) {
                cw->combo.items = history;
                cw->combo.selectedIndex = selIdx;
                m_win.InvalidateRectRegion(cw->rect);
            }
        };
        outBtn = m_win.AddWidget(btn);
    };

    auto WireHeaderToggle = [this](int hdrId) {
        if (auto* h = m_win.FindWidget(hdrId)) {
            h->on_toggle = [this](int, bool) {
                LayoutWidgets(m_win.LogicalWidth(), m_win.LogicalHeight());
                m_win.InvalidateAll();
            };
        }
    };

    lynxui::Widget lbl{};
    lbl.type = lynxui::WidgetType::Label;

    // linedef tracking
    MakeTrackerRow("Linedef Tracking", m_linedefHistory, m_selectedLinedefIndex,
                   m_linedefInput, sizeof(m_linedefInput),
                   [](int v) { xdre::setLinedefCheck(v); },
                   m_lineHdrId, m_lineComboId, m_lineInputId, m_lineAddBtnId);
    WireHeaderToggle(m_lineHdrId);
    m_lineInfo1Id = m_win.AddWidget(lbl);
    m_lineDistId  = m_win.AddWidget(lbl);
    m_lineInfo2Id = m_win.AddWidget(lbl);
    m_lineV2Id    = m_win.AddWidget(lbl);

    // sector tracking
    MakeTrackerRow("Sector Tracking", m_sectorHistory, m_selectedSectorIndex,
                   m_sectorInput, sizeof(m_sectorInput),
                   [](int v) { xdre::setSectorCheck(v); },
                   m_secHdrId, m_secComboId, m_secInputId, m_secAddBtnId);
    WireHeaderToggle(m_secHdrId);
    m_secInfo1Id = m_win.AddWidget(lbl);

    // thing tracking
    MakeTrackerRow("Thing Tracking", m_thingHistory, m_selectedThingIndex,
                   m_thingInput, sizeof(m_thingInput),
                   [](int v) { xdre::setThingCheck(v); },
                   m_thgHdrId, m_thgComboId, m_thgInputId, m_thgAddBtnId);
    WireHeaderToggle(m_thgHdrId);
    m_thgInfo1Id = m_win.AddWidget(lbl);
    m_thgInfo2Id = m_win.AddWidget(lbl);
    m_thgStatsId = m_win.AddWidget(lbl);
    m_thgInfo3Id = m_win.AddWidget(lbl);

    // player movement
    lynxui::Widget movHdr{};
    movHdr.type = lynxui::WidgetType::CollapsingHeader;
    movHdr.text = "Player Movement";
    m_movHdrId = m_win.AddWidget(movHdr);
    WireHeaderToggle(m_movHdrId);

    lynxui::Widget movTbl{};
    movTbl.type = lynxui::WidgetType::Table;
    movTbl.autoHeight = true;
    movTbl.table.columns = {
        {"Metric", 136},
        {"X", 0},
        {"Y", 0},
        {"Z", 106}
    };
    movTbl.table.rows = {
        {{"Position"},          {"0.000000"}, {"0.000000"}, {"0.00"}},
        {{"Momentum"},          {"0.000000"}, {"0.000000"}, {"-"}},
        {{"Distance traveled"}, {"0.000000"}, {"0.000000"}, {"0.00"}}
    };
    m_movTableId = m_win.AddWidget(movTbl);
    m_movSummaryId = m_win.AddWidget(lbl);

    // general/command input
    lynxui::Widget genHdr{};
    genHdr.type = lynxui::WidgetType::CollapsingHeader;
    genHdr.text = "General & Console";
    m_genHdrId = m_win.AddWidget(genHdr);
    WireHeaderToggle(m_genHdrId);

    m_genInfo1Id = m_win.AddWidget(lbl);
    m_genInfo2Id = m_win.AddWidget(lbl);
    m_genRngId   = m_win.AddWidget(lbl);
    m_genAngleId = m_win.AddWidget(lbl);

    lynxui::Widget angCombo{};
    angCombo.type = lynxui::WidgetType::ComboBox;
    angCombo.combo.items = {"Longtics", "Fine Angles", "Degrees", "Byte Angles"};
    angCombo.combo.selectedIndex = m_selectedAngleType;
    angCombo.combo.on_select = [this](int idx, const std::string&) {
        m_selectedAngleType = idx;
        xdre::setAngleType(idx);
        WriteConfig();
        RefreshTelemetry();
    };
    m_angleComboId = m_win.AddWidget(angCombo);

    lynxui::Widget cmdLbl{};
    cmdLbl.type = lynxui::WidgetType::Label;
    cmdLbl.text = "Command Input:";
    m_cmdLabelId = m_win.AddWidget(cmdLbl);

    // cmd input box
    lynxui::Widget cmdBox{};
    cmdBox.type = lynxui::WidgetType::TextInput;
    cmdBox.input.on_char_filter = [this](uint32_t cp, lynxui::TextInputState& st) -> bool {
        if (cp == ' ') {
            if (!st.buffer.empty()) {
                std::string cmd = st.buffer;
                st.history.push_back(cmd);
                st.historyIndex = -1;
                st.buffer.clear();
                st.caret = 0;
                ProcessInputField(cmd.c_str());
                RefreshFromSimulation();
            }
            return true;
        }

        if (st.buffer.empty() && cp < 128) {
            char keyStr[2] = {static_cast<char>(std::tolower(static_cast<unsigned char>(cp))), '\0'};
            XCmd cmd = GetCommandForString(keyStr);
            if (cmd != XCmd::None && cmd <= XCmd::UnsetSavepoint) {
                DoInput(cmd, 0);
                RefreshFromSimulation();
                return true;
            }
        }
        return false;
    };

    cmdBox.input.on_change = [this](const std::string& cur) {
        if (cur.empty()) return;
        std::string lowerBuf = cur;
        for (char& ch : lowerBuf) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

        XCmd matchedCmd = XCmd::None;
        unsigned int matchedArg = 0;

        XCmd cmd = GetCommandForString(lowerBuf);
        if (cmd != XCmd::None && cmd <= XCmd::UnsetSavepoint) {
            matchedCmd = cmd;
        } else {
            const std::string& weaponKey = GetStringForConfig("Weapon");
            if (!weaponKey.empty() && lowerBuf.rfind(weaponKey, 0) == 0 && lowerBuf.length() == weaponKey.length() + 1) {
                char d = lowerBuf.back();
                if (d >= '0' && d <= '7') { matchedCmd = XCmd::Weapon; matchedArg = static_cast<unsigned int>(d - '0'); }
            }
            const std::string& playerKey = GetStringForConfig("ChangePlayer");
            if (matchedCmd == XCmd::None && !playerKey.empty() && lowerBuf.rfind(playerKey, 0) == 0 && lowerBuf.length() == playerKey.length() + 1) {
                char d = lowerBuf.back();
                if (d >= '1' && d <= '4') { matchedCmd = XCmd::ChangePlayer; matchedArg = static_cast<unsigned int>(d - '0'); }
            }
            const std::string& tlKey = GetStringForConfig("TransposeLeft");
            if (matchedCmd == XCmd::None && !tlKey.empty() && lowerBuf.rfind(tlKey, 0) == 0 && lowerBuf.length() == tlKey.length() + 1) {
                char d = lowerBuf.back();
                if (d >= '1' && d <= '9') { matchedCmd = XCmd::TransposeLeft; matchedArg = static_cast<unsigned int>(d - '0'); }
            }
            const std::string& trKey = GetStringForConfig("TransposeRight");
            if (matchedCmd == XCmd::None && !trKey.empty() && lowerBuf.rfind(trKey, 0) == 0 && lowerBuf.length() == trKey.length() + 1) {
                char d = lowerBuf.back();
                if (d >= '1' && d <= '9') { matchedCmd = XCmd::TransposeRight; matchedArg = static_cast<unsigned int>(d - '0'); }
            }
        }

        if (matchedCmd != XCmd::None) {
            if (auto* w = m_win.FindWidget(m_cmdInputId)) {
                w->input.buffer.clear();
                w->input.caret = 0;
                m_win.InvalidateRectRegion(w->rect);
            }
            DoInput(matchedCmd, matchedArg);
            RefreshFromSimulation();
        }
    };

    cmdBox.input.on_submit = [this](const std::string& submitted) {
        if (!submitted.empty()) {
            ProcessInputField(submitted.c_str());
            RefreshFromSimulation();
        }
    };
    m_cmdInputId = m_win.AddWidget(cmdBox);
}

void LdreMainWindow::LayoutWidgets(int winW, int winH) {
    float fs = m_win.FontScale();
    int menuH = static_cast<int>(std::lround(22 * fs));
    int pad   = 10;
    int leftW = static_cast<int>(std::lround(235 * fs));
    int chkH  = static_cast<int>(std::lround(22 * fs));

    m_win.SetWidgetRect(m_menuBarId, {0, 0, winW, menuH});
    m_win.SetWidgetRect(m_ticListId, {pad, menuH + 8, leftW, (std::max)(120, winH - menuH - chkH - 18)});
    int chkY    = winH - chkH - 6;
    int followW = static_cast<int>(std::lround(92 * fs));
    int pauseW  = leftW - followW - 6;
    m_win.SetWidgetRect(m_followChkId,  {pad, chkY, followW, chkH});
    m_win.SetWidgetRect(m_pauseSpChkId, {pad + followW + 6, chkY, pauseW, chkH});

    int rx          = pad + leftW + 12;
    int rw          = (std::max)(260, winW - rx - pad);
    int y           = menuH + 8;
    int hdrH        = static_cast<int>(std::lround(22 * fs));
    int trackerGap  = static_cast<int>(std::lround(8 * fs));
    int compactGap  = static_cast<int>(std::lround(5 * fs));
    int sectionGap  = static_cast<int>(std::lround(9 * fs));
    int rowH        = static_cast<int>(std::lround(19 * fs));
    int ctrlH       = static_cast<int>(std::lround(23 * fs));
    int ctrlW       = static_cast<int>(std::lround(74 * fs));

    auto IsCollapsed = [this](int hdrId) -> bool {
        const auto* h = m_win.FindWidget(hdrId);
        return h ? h->collapsed : false;
    };

    auto PlaceTrackerControls = [&](int comboId, int inputId, int btnId, int rowY) -> int {
        m_win.SetWidgetRect(comboId, {rx, rowY, ctrlW, ctrlH});
        m_win.SetWidgetRect(inputId, {rx + ctrlW + 5, rowY, ctrlW, ctrlH});
        m_win.SetWidgetRect(btnId,   {rx + (ctrlW + 5) * 2, rowY, 0, ctrlH});
        const auto* btnW = m_win.FindWidget(btnId);
        int rightEdge = btnW ? (btnW->rect.x + btnW->rect.w) : (rx + (ctrlW + 5) * 2 + 40);
        return rightEdge + 10;
    };

    // linedef tracking
    m_win.SetWidgetRect(m_lineHdrId, {rx, y, rw, hdrH}); y += hdrH + trackerGap;
    bool lineOpen = !IsCollapsed(m_lineHdrId);
    m_win.SetWidgetVisible(m_lineComboId, lineOpen);
    m_win.SetWidgetVisible(m_lineInputId, lineOpen);
    m_win.SetWidgetVisible(m_lineAddBtnId, lineOpen);
    m_win.SetWidgetVisible(m_lineInfo1Id, lineOpen);
    m_win.SetWidgetVisible(m_lineDistId, lineOpen);
    m_win.SetWidgetVisible(m_lineInfo2Id, lineOpen);
    m_win.SetWidgetVisible(m_lineV2Id, lineOpen);
    if (lineOpen) {
        int infoX     = PlaceTrackerControls(m_lineComboId, m_lineInputId, m_lineAddBtnId, y);
        int col1W     = static_cast<int>(std::lround(108 * fs));
        int col2X     = infoX + col1W;
        int col2W     = (std::max)(60, rx + rw - col2X);
        m_win.SetWidgetRect(m_lineInfo1Id, {infoX, y, col1W, ctrlH});
        m_win.SetWidgetRect(m_lineDistId,  {col2X, y, col2W, ctrlH});
        y += ctrlH + 4;
        int v1W       = static_cast<int>(std::lround(148 * fs));
        int v2X       = infoX + v1W;
        int v2W       = (std::max)(60, rx + rw - v2X);
        m_win.SetWidgetRect(m_lineInfo2Id, {infoX, y, v1W, rowH});
        m_win.SetWidgetRect(m_lineV2Id,    {v2X, y, v2W, rowH});
        y += rowH + sectionGap;
    }

    // sector tracking
    m_win.SetWidgetRect(m_secHdrId, {rx, y, rw, hdrH}); y += hdrH + trackerGap;
    bool secOpen = !IsCollapsed(m_secHdrId);
    m_win.SetWidgetVisible(m_secComboId, secOpen);
    m_win.SetWidgetVisible(m_secInputId, secOpen);
    m_win.SetWidgetVisible(m_secAddBtnId, secOpen);
    m_win.SetWidgetVisible(m_secInfo1Id, secOpen);
    if (secOpen) {
        int infoX = PlaceTrackerControls(m_secComboId, m_secInputId, m_secAddBtnId, y);
        m_win.SetWidgetRect(m_secInfo1Id, {infoX, y, (std::max)(60, rx + rw - infoX), ctrlH});
        y += ctrlH + sectionGap;
    }

    // thing tracking
    m_win.SetWidgetRect(m_thgHdrId, {rx, y, rw, hdrH}); y += hdrH + trackerGap;
    bool thgOpen = !IsCollapsed(m_thgHdrId);
    m_win.SetWidgetVisible(m_thgComboId, thgOpen);
    m_win.SetWidgetVisible(m_thgInputId, thgOpen);
    m_win.SetWidgetVisible(m_thgAddBtnId, thgOpen);
    m_win.SetWidgetVisible(m_thgInfo1Id, thgOpen);
    m_win.SetWidgetVisible(m_thgInfo2Id, thgOpen);
    m_win.SetWidgetVisible(m_thgStatsId, thgOpen);
    m_win.SetWidgetVisible(m_thgInfo3Id, false);
    if (thgOpen) {
        int infoX = PlaceTrackerControls(m_thgComboId, m_thgInputId, m_thgAddBtnId, y);
        int rightW = (std::max)(60, rx + rw - infoX);
        m_win.SetWidgetRect(m_thgInfo1Id, {infoX, y, rightW, ctrlH});
        y += ctrlH + 4;
        m_win.SetWidgetRect(m_thgInfo2Id, {rx, y, (std::max)(60, infoX - rx - 6), rowH});
        m_win.SetWidgetRect(m_thgStatsId, {infoX, y, rightW, rowH});
        y += rowH + sectionGap;
    }

    // player movement
    m_win.SetWidgetRect(m_movHdrId, {rx, y, rw, hdrH}); y += hdrH + compactGap;
    bool movOpen = !IsCollapsed(m_movHdrId);
    m_win.SetWidgetVisible(m_movTableId, movOpen);
    m_win.SetWidgetVisible(m_movSummaryId, movOpen);
    if (movOpen) {
        m_win.SetWidgetRect(m_movTableId, {rx, y, rw, 0});
        int tblH = m_win.FindWidget(m_movTableId) ? m_win.FindWidget(m_movTableId)->rect.h : 76;
        y += tblH + 5;
        m_win.SetWidgetRect(m_movSummaryId, {rx, y, rw, rowH}); y += rowH + sectionGap;
    }

    // general/command input
    m_win.SetWidgetRect(m_genHdrId, {rx, y, rw, hdrH}); y += hdrH + compactGap;
    bool genOpen = !IsCollapsed(m_genHdrId);
    m_win.SetWidgetVisible(m_genInfo1Id, genOpen);
    m_win.SetWidgetVisible(m_genInfo2Id, genOpen);
    m_win.SetWidgetVisible(m_genRngId, genOpen);
    m_win.SetWidgetVisible(m_genAngleId, genOpen);
    m_win.SetWidgetVisible(m_angleComboId, genOpen);
    m_win.SetWidgetVisible(m_cmdLabelId, genOpen);
    m_win.SetWidgetVisible(m_cmdInputId, genOpen);
    if (genOpen) {
        int leftColW  = static_cast<int>(std::lround(215 * fs));
        int saveColW  = static_cast<int>(std::lround(122 * fs));
        int angleColW = static_cast<int>(std::lround(126 * fs));
        int colGap    = 12;
        int midX      = rx + leftColW + colGap;
        int rightX    = midX + saveColW + colGap;

        // tic/time (left) | savepoint (middle) | angle (right)
        m_win.SetWidgetRect(m_genInfo1Id, {rx, y, leftColW, rowH});
        m_win.SetWidgetRect(m_genInfo2Id, {midX, y, saveColW, rowH});
        m_win.SetWidgetRect(m_genAngleId, {rightX, y, angleColW, rowH});
        y += rowH + 6;

        // damage/used (left) | rng (middle) | angle unit dropdown (right)
        m_win.SetWidgetRect(m_thgInfo3Id,   {rx, y, leftColW, ctrlH});
        m_win.SetWidgetVisible(m_thgInfo3Id, true);
        m_win.SetWidgetRect(m_genRngId,     {midX, y, saveColW, ctrlH});
        m_win.SetWidgetRect(m_angleComboId, {rightX, y, angleColW, ctrlH});
        y += ctrlH + 8;

        // cmd input
        m_win.SetWidgetRect(m_cmdLabelId, {rx, y, rw, rowH}); y += rowH + 6;
        m_win.SetWidgetRect(m_cmdInputId, {rx, y, rw, static_cast<int>(std::lround(25 * fs))});
    }
}

void LdreMainWindow::RefreshFromSimulation() {
    m_win.SyncListBox(m_ticListId,
                      static_cast<int>(xdre::getTiclistSize()),
                      static_cast<int>(xdre::getCurrentTic()),
                      true);
    RefreshTelemetry();
}

void LdreMainWindow::RefreshTelemetry() {
    char buf[256];

    std::snprintf(buf, sizeof(buf), "Crossed: %s", xdre::getLinedefCrossed() ? "True" : "False");
    m_win.SetWidgetText(m_lineInfo1Id, buf);

    std::snprintf(buf, sizeof(buf), "Dist: %.6f", xdre::getDistanceFromLine());
    m_win.SetWidgetText(m_lineDistId, buf);

    std::snprintf(buf, sizeof(buf), "V1: (%.0f, %.0f)",
                  xdre::getLinedefVertex(0, 0), xdre::getLinedefVertex(0, 1));
    m_win.SetWidgetText(m_lineInfo2Id, buf);

    std::snprintf(buf, sizeof(buf), "V2: (%.0f, %.0f)",
                  xdre::getLinedefVertex(1, 0), xdre::getLinedefVertex(1, 1));
    m_win.SetWidgetText(m_lineV2Id, buf);

    std::snprintf(buf, sizeof(buf), "Floor: %.2f    Ceiling: %.2f    Special: %.0f",
                  xdre::getSectorInfo(0), xdre::getSectorInfo(1), xdre::getSectorInfo(2));
    m_win.SetWidgetText(m_secInfo1Id, buf);

    std::snprintf(buf, sizeof(buf), "Pos: (%.4f, %.4f, %.2f)",
                  xdre::getThingInfo(0), xdre::getThingInfo(1), xdre::getThingInfo(2));
    m_win.SetWidgetText(m_thgInfo1Id, buf);

    std::snprintf(buf, sizeof(buf), "Health: %.0f    Tics: %.0f",
                  xdre::getThingInfo(5), xdre::getThingInfo(4));
    m_win.SetWidgetText(m_thgInfo2Id, buf);

    std::snprintf(buf, sizeof(buf), "Radius: %.0f    Reaction: %.0f    Thres.: %.0f",
                  xdre::getThingInfo(3), xdre::getThingInfo(6), xdre::getThingInfo(7));
    m_win.SetWidgetText(m_thgStatsId, buf);

    double curXMom = xdre::getXMom();
    double curYMom = xdre::getYMom();
    unsigned int curTic = xdre::getCurrentTic();
    size_t totalTics = xdre::getTiclistSize();

    if (m_ticMomentumCache.size() != totalTics) {
        m_ticMomentumCache.resize(totalTics, {0.0, 0.0});
        m_ticMomentumValid.resize(totalTics, 0);
    }
    if (curTic < totalTics) {
        m_ticMomentumCache[curTic] = {curXMom, curYMom};
        m_ticMomentumValid[curTic] = 1;
    }

    bool hiX = false, hiY = false;
    if (m_momHighlightEnabled && curTic > 0 && curTic < totalTics && m_ticMomentumValid[curTic - 1]) {
        double lostX = std::abs(m_ticMomentumCache[curTic - 1].first) - std::abs(curXMom);
        double lostY = std::abs(m_ticMomentumCache[curTic - 1].second) - std::abs(curYMom);
        hiX = (lostX >= static_cast<double>(m_momLossThreshold));
        hiY = (lostY >= static_cast<double>(m_momLossThreshold));
    }

    lynxui::Color redCol{255, 70, 70, 255};
    lynxui::Color grnCol{70, 255, 70, 255};
    lynxui::Color bluCol{80, 180, 255, 255};

    double curXDist = xdre::getXDist();
    double curYDist = xdre::getYDist();
    auto PickDistColor = [&](double dist, double mom) -> lynxui::Color* {
        double ad = std::abs(dist), am = std::abs(mom);
        if (am <= 1e-6 && ad <= 1e-6) return nullptr;
        if (ad < 0.9 * am) return &redCol;
        if (ad > 1.8 * am) return &bluCol;
        if (ad > 1.4 * am) return &grnCol;
        return nullptr;
    };

    // position row
    m_win.SetTableCell(m_movTableId, 0, 1, FormatMoveVal(xdre::getXPos(), m_dsdaMovementFormat));
    m_win.SetTableCell(m_movTableId, 0, 2, FormatMoveVal(xdre::getYPos(), m_dsdaMovementFormat));
    m_win.SetTableCell(m_movTableId, 0, 3, FormatMoveVal(xdre::getZPos(), m_dsdaMovementFormat, "%.2f"));

    // momentum row
    m_win.SetTableCell(m_movTableId, 1, 1, FormatMoveVal(curXMom, m_dsdaMovementFormat), hiX ? &redCol : nullptr);
    m_win.SetTableCell(m_movTableId, 1, 2, FormatMoveVal(curYMom, m_dsdaMovementFormat), hiY ? &redCol : nullptr);
    m_win.SetTableCell(m_movTableId, 1, 3, "-");

    // distance traveled row
    m_win.SetTableCell(m_movTableId, 2, 1, FormatMoveVal(curXDist, m_dsdaMovementFormat), PickDistColor(curXDist, curXMom));
    m_win.SetTableCell(m_movTableId, 2, 2, FormatMoveVal(curYDist, m_dsdaMovementFormat), PickDistColor(curYDist, curYMom));
    m_win.SetTableCell(m_movTableId, 2, 3, FormatMoveVal(xdre::getZDist(), m_dsdaMovementFormat, "%.2f"));

    std::snprintf(buf, sizeof(buf), "Total Moved: %.6f    Direction: %.6f deg",
                  xdre::getDistanceMoved(), xdre::getDirectionMoved());
    m_win.SetWidgetText(m_movSummaryId, buf);

    std::snprintf(buf, sizeof(buf), "Tic: %u   Time: %.2f",
                  xdre::getCurrentTic(), xdre::getTime());
    m_win.SetWidgetText(m_genInfo1Id, buf);

    std::snprintf(buf, sizeof(buf), "Save Tic: %u", xdre::getSavepointTic());
    m_win.SetWidgetText(m_genInfo2Id, buf);

    std::snprintf(buf, sizeof(buf), "RNG: %d", xdre::getRngIndex());
    m_win.SetWidgetText(m_genRngId, buf);

    std::snprintf(buf, sizeof(buf), "Damage: %d   Used: %s",
                  xdre::getDoneDamage(), xdre::getUseSuccess() ? "True" : "False");
    m_win.SetWidgetText(m_thgInfo3Id, buf);

    unsigned short angleVal = xdre::getAngle(static_cast<short>(m_selectedAngleType));
    const char* unitTag = (m_selectedAngleType == 0) ? "LT" :
                          (m_selectedAngleType == 1) ? "FA" :
                          (m_selectedAngleType == 2) ? "deg" : "BA";
    std::snprintf(buf, sizeof(buf), "Angle: %u (%s)", angleVal, unitTag);
    m_win.SetWidgetText(m_genAngleId, buf);
}
