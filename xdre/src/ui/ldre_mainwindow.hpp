/* LDRE: Main window [header]
 * Author(s): ooferdww */

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ldre.hpp"
#include "lynxui_native.hpp"

enum class XCmd {
    None,
    Fire,
    Use,
    TurnStepLeft,
    TurnStepRight,
    RunStepFwd,
    RunStepBwd,
    StrafeStepLeft,
    StrafeStepRight,
    PrevTic,
    NextTic,
    CopyTic,
    DeleteTic,
    NewTic,
    ClearMovement,
    ToggleBlood,
    ToggleAutomap,
    ToggleAutomapFollow,
    ZoomAutomapIn,
    ZoomAutomapOut,
    PanAutomapLeft,
    PanAutomapRight,
    PanAutomapUp,
    PanAutomapDown,
    ToggleBlockmap,
    ToggleThingHealth,
    ToggleThingIndex,
    SetSavepoint,
    UnsetSavepoint,
    ChangePlayer,
    TransposeLeft,
    TransposeRight,
    Weapon,
    RunBwd,
    RunFwd,
    StrafeLeft,
    StrafeRight,
    TurnStep,
    CopyTicX,
    DeleteTicX,
    TurnLeft,
    TurnRight,
    BackwardDemo,
    ForwardDemo
};

enum class DialogId {
    Header,
    Keys,
    Options,
    FullBruteforce,
    FastMovementBruteforce,
    Segment,
    DiagonalSearch,
    ExitPrompt
};

struct FullBruteforceRuntime;
struct FastMoveBruteforceRuntime;
struct DiagonalSearchRuntime;
struct SegmentRuntime;

struct DialogIdHash {
    size_t operator()(DialogId id) const noexcept {
        return static_cast<size_t>(id);
    }
};

class LdreMainWindow {
public:
    LdreMainWindow(int argc = 0, char** argv = nullptr);
    ~LdreMainWindow();

    bool CreateAndShow(const std::string& title);
    void RefreshFromSimulation();
    void PollBackgroundTasks();

    void SetKeys();
    void LoadConfig();
    void WriteConfig();
    void DoInput(XCmd cmd, unsigned int val = 0);
    void ProcessInputField(const char* inputStr);

    void OpenDialog(DialogId id);
    void CloseDialog(DialogId id);
    void CloseAllDialogs();

    bool IsRunning() const { return m_running && m_win.IsOpen(); }
    void RequestExit();

    XCmd GetCommandForString(const std::string& str) const;
    const std::string& GetStringForConfig(const std::string& action) const;

    int GetGuiPosX() const { return m_guiPosX; }
    int GetGuiPosY() const { return m_guiPosY; }
    int GetDoomPosX() const { return m_doomPosX; }
    int GetDoomPosY() const { return m_doomPosY; }

    void SetGuiPos(int x, int y) { m_guiPosX = x; m_guiPosY = y; }
    void SetDoomPos(int x, int y) { m_doomPosX = x; m_doomPosY = y; }

    lynxui::NativeWindow& NativeWindow() { return m_win; }

private:
    void Init();
    void BuildWidgets();
    void LayoutWidgets(int winW, int winH);
    void RefreshTelemetry();
    void OpenOptionsDialog();
    void OpenControlDialog();
    void OpenHeaderEditorDialog();
    void OpenFastMovementBruteforceDialog();
    void OpenDiagonalSearchDialog();
    void OpenFullBruteforceDialog();
    void CleanupFullBruteforce();
    void OpenSegmentDialog();
    void PollSegmentReload();
    void CancelPendingSegmentReload();
    void OpenExitPromptDialog();
    void ConfirmExit();

    std::string OpenNativeFileDialog(bool isSave);
    void LoadReplayFile();
    bool SaveReplayFile();
    void ExportLearningFile();
	void ExportSavepointsFile();
    void ImportSavepointsFile();
    void ShowAlertPopup(const std::string& title, const std::string& message);

    lynxui::NativeWindow m_win;
    std::unordered_map<DialogId, std::unique_ptr<lynxui::NativeWindow>, DialogIdHash> m_dialogs;

    // active widget IDs
    int m_menuBarId = 0;
    int m_ticListId = 0;
    int m_followChkId = 0;
    int m_pauseSpChkId = 0;

    // linedef tracking
    int m_lineHdrId = 0, m_lineComboId = 0, m_lineInputId = 0, m_lineAddBtnId = 0;
    int m_lineInfo1Id = 0, m_lineDistId = 0, m_lineInfo2Id = 0, m_lineV2Id = 0;

    // sector tracking
    int m_secHdrId = 0, m_secComboId = 0, m_secInputId = 0, m_secAddBtnId = 0;
    int m_secInfo1Id = 0;

    // thing tracking
    int m_thgHdrId = 0, m_thgComboId = 0, m_thgInputId = 0, m_thgAddBtnId = 0;
    int m_thgInfo1Id = 0, m_thgInfo2Id = 0, m_thgStatsId = 0, m_thgInfo3Id = 0;

    // movement
    int m_movHdrId = 0;
    int m_movTableId = 0;
    int m_movSummaryId = 0;

    // general, command input
    int m_genHdrId = 0;
    int m_genInfo1Id = 0, m_genInfo2Id = 0, m_genRngId = 0, m_genAngleId = 0;
    int m_angleComboId = 0;
    int m_cmdLabelId = 0, m_cmdInputId = 0;

    // core LDRE state
    bool m_running = true;
    bool m_exitConfirmed = false;
    bool m_autoScrollTicList = true;
    bool m_bloodEnabled = false;
    bool m_blockmapGridEnabled = false;
    bool m_thingHealthEnabled = false;
    bool m_thingIndexEnabled = false;
    int m_automapPanSpeed = 2;
    bool m_dsdaMovementFormat = false;
    int m_movementLimit = 1;
    bool m_momHighlightEnabled = true;
    float m_momLossThreshold = 5.0f;
    bool m_invertTicScrub = true;
    bool m_ticListScrollbarVisible = true;
    int m_ticListScrollbarWidth = 12;
    int m_ticListScrollRows = 3;
    bool m_segmentAutoLoadResult = true;
    bool m_savepointsPaused = false;
    int m_localSavepointSlots = 10;
    int m_iterAnchorInterval = 200;

    std::vector<std::pair<double, double>> m_ticMomentumCache;
    std::vector<uint8_t> m_ticMomentumValid;

    std::unordered_map<std::string, std::string> m_configToStringMap;
    std::unordered_map<std::string, XCmd> m_stringToCommandMap;
    std::unordered_map<std::string, std::string> m_automapConfigToStringMap;
    std::unordered_map<std::string, XCmd> m_automapStringToCommandMap;

    std::vector<std::string> m_linedefHistory = {"0"};
    char m_linedefInput[32] = "0";
    int m_selectedLinedefIndex = 0;

    std::vector<std::string> m_sectorHistory = {"0"};
    char m_sectorInput[32] = "0";
    int m_selectedSectorIndex = 0;

    std::vector<std::string> m_thingHistory = {"0"};
    char m_thingInput[32] = "0";
    int m_selectedThingIndex = 0;

    int m_selectedAngleType = 3;
    int m_selectedSavepointStyle = 1;
    std::string m_lastDirectory = ".";
    std::vector<std::string> m_favoriteDirs;

    int m_guiPosX = -1;
    int m_guiPosY = -1;
    int m_doomPosX = -1;
    int m_doomPosY = -1;

    std::string m_iwadPath;
    std::string m_pwadPath;
    int m_fbThreadGoal = 0;
    std::shared_ptr<FullBruteforceRuntime> m_fbRuntime;

    std::string m_segmentDirPath = "dsda_segment";
    bool m_segmentUseCustomConfig = false;
    std::string m_segmentConfigPath;
    std::string m_segmentExtraArgs;
    int m_segmentGameSpeed = 50;
    std::shared_ptr<SegmentRuntime> m_segmentRuntime;

    std::shared_ptr<FastMoveBruteforceRuntime> m_fmRuntime;

    xdre::WallrunSearchParams m_diagParams{};
    bool m_diagShowAdvanced = false;
    double m_diagTargetX = 0.0;
    double m_diagTargetY = 0.0;
    int m_diagSortMode = 0;
    std::shared_ptr<DiagonalSearchRuntime> m_diagRuntime;
};
