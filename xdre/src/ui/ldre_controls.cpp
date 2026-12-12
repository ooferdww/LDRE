/* LDRE: Controls dialog
 * Author(s): ooferdww */

#include "ldre_mainwindow.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

static std::string TrimLowerKey(const std::string& raw) {
    size_t first = raw.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = raw.find_last_not_of(" \t\r\n");
    std::string out = raw.substr(first, last - first + 1);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

namespace {

enum class RowKind {
    Bind,
    Separator,
    SmallGap
};

struct ControlRowSpec {
    RowKind kind = RowKind::Bind;
    const char* actionKey = nullptr;
    const char* displayName = nullptr;
};

const std::vector<ControlRowSpec> kMovementRows = {
    {RowKind::Bind,      "RunFwd",          "Run Forward"},
    {RowKind::Bind,      "RunBwd",          "Run Backward"},
    {RowKind::Bind,      "StrafeLeft",      "Strafe Left"},
    {RowKind::Bind,      "StrafeRight",     "Strafe Right"},
    {RowKind::Separator, nullptr,           nullptr},
    {RowKind::Bind,      "RunStepFwd",      "Run Forward by One Step"},
    {RowKind::Bind,      "RunStepBwd",      "Run Backward by One Step"},
    {RowKind::Bind,      "StrafeStepLeft",  "Strafe Left by One Step"},
    {RowKind::Bind,      "StrafeStepRight", "Strafe Right by One Step"},
    {RowKind::SmallGap,  nullptr,           nullptr},
    {RowKind::Bind,      "ClearMovement",   "Clear Movement"},
    {RowKind::Separator, nullptr,           nullptr},
    {RowKind::Bind,      "TurnLeft",        "Turn Left"},
    {RowKind::Bind,      "TurnRight",       "Turn Right"},
    {RowKind::Separator, nullptr,           nullptr},
    {RowKind::Bind,      "TurnStepLeft",    "Turn Left by One Step"},
    {RowKind::Bind,      "TurnStepRight",   "Turn Right by One Step"},
    {RowKind::Bind,      "TurnStep",        "Turn by One Step"},
    {RowKind::Separator, nullptr,           nullptr},
    {RowKind::Bind,      "TransposeLeft",   "Transpose Left"},
    {RowKind::Bind,      "TransposeRight",  "Transpose Right"},
};

const std::vector<ControlRowSpec> kActionRows = {
    {RowKind::Bind,      "Fire",           "Fire"},
    {RowKind::Bind,      "Use",            "Use"},
    {RowKind::Bind,      "Weapon",         "Change Weapon"},
    {RowKind::Bind,      "ChangePlayer",   "Change Player"},
    {RowKind::Separator, nullptr,          nullptr},
    {RowKind::Bind,      "NewTic",         "New Tic"},
    {RowKind::Bind,      "PrevTic",        "Previous Tic"},
    {RowKind::Bind,      "NextTic",        "Next Tic"},
    {RowKind::Bind,      "CopyTic",        "Copy Tic"},
    {RowKind::Bind,      "DeleteTic",      "Delete Tic"},
    {RowKind::Separator, nullptr,          nullptr},
    {RowKind::Bind,      "ForwardDemo",    "Next Tics (multiple)"},
    {RowKind::Bind,      "BackwardDemo",   "Previous Tics (multiple)"},
    {RowKind::Bind,      "CopyTicX",       "Copy Tics (multiple)"},
    {RowKind::Bind,      "DeleteTicX",     "Delete Tics (multiple)"},
    {RowKind::Separator, nullptr,          nullptr},
    {RowKind::Bind,      "SetSavepoint",   "Set Savepoint"},
    {RowKind::Bind,      "UnsetSavepoint", "Unset Savepoint"},
};

const std::vector<ControlRowSpec> kAutomapMovementRows = {
    {RowKind::Bind,      "RunFwd",          "Run Forward"},
    {RowKind::Bind,      "RunBwd",          "Run Backward"},
    {RowKind::Bind,      "StrafeLeft",      "Strafe Left"},
    {RowKind::Bind,      "StrafeRight",     "Strafe Right"},
    {RowKind::Separator, nullptr,           nullptr},
    {RowKind::Bind,      "TurnLeft",        "Turn Left"},
    {RowKind::Bind,      "TurnRight",       "Turn Right"},
    {RowKind::Separator, nullptr,           nullptr},
    {RowKind::Bind,      "TurnStepLeft",    "Turn Left by One Step"},
    {RowKind::Bind,      "TurnStepRight",   "Turn Right by One Step"},
    {RowKind::Bind,      "TurnStep",        "Turn by One Step"},
    {RowKind::Separator, nullptr,           nullptr},
    {RowKind::Bind,      "TransposeLeft",   "Transpose Left"},
    {RowKind::Bind,      "TransposeRight",  "Transpose Right"},
};

const std::vector<ControlRowSpec> kToggleRows = {
    {RowKind::Bind,      "ToggleAutomap",  "Toggle Automap"},
    {RowKind::Bind,      "ToggleBlood",    "Toggle Palette Stuff"},
};

const std::vector<ControlRowSpec> kAutomapToggleRows = {
    {RowKind::Bind,      "ToggleAutomap",  "Toggle Automap"},
};

const std::vector<ControlRowSpec> kAutomapRows = {
    {RowKind::Bind,      "PanAutomapUp",        "Pan Up"},
    {RowKind::Bind,      "PanAutomapDown",      "Pan Down"},
    {RowKind::Bind,      "PanAutomapLeft",      "Pan Left"},
    {RowKind::Bind,      "PanAutomapRight",     "Pan Right"},
    {RowKind::Separator, nullptr,               nullptr},
    {RowKind::Bind,      "ZoomAutomapIn",       "Zoom In"},
    {RowKind::Bind,      "ZoomAutomapOut",      "Zoom Out"},
    {RowKind::Separator, nullptr,               nullptr},
    {RowKind::Bind,      "ToggleAutomapFollow", "Toggle Follow Mode"},
    {RowKind::Bind,      "ToggleBlockmap",      "Toggle Blockmap Lines"},
    {RowKind::Bind,      "ToggleThingHealth",   "Toggle Thing Health"},
    {RowKind::Bind,      "ToggleThingIndex",    "Toggle Thing Indices"},
};

} // namespace

void LdreMainWindow::OpenControlDialog() {
    auto dlg = std::make_unique<lynxui::NativeWindow>();
    const float fs = m_win.FontScale();
    const int dlgW = static_cast<int>(std::lround(430 * fs));
    const int dlgH = static_cast<int>(std::lround(600 * fs));

    if (!dlg->CreateRelativeTo(m_win, "Controls", dlgW, dlgH, 60, 60, false)) {
        return;
    }

    lynxui::NativeWindow* dlgPtr = dlg.get();

    struct ControlEditState {
        std::unordered_map<std::string, std::string> mainBinds;
        std::unordered_map<std::string, std::string> automapBinds;
        bool automapMode = false;
        int mainTabBarId = 0;
        int automapTabBarId = 0;
        int mainToggleAmInputId = 0;
        int amToggleAmInputId = 0;
    };

    auto st = std::make_shared<ControlEditState>();
    st->mainBinds    = m_configToStringMap;
    st->automapBinds = m_automapConfigToStringMap;
    st->automapBinds["ToggleAutomap"] = st->mainBinds["ToggleAutomap"];

    const int pad       = static_cast<int>(std::lround(14 * fs));
    const int innerW    = dlgW - pad * 2;
    const int ctrlH     = static_cast<int>(std::lround(22 * fs));
    const int rowGap    = static_cast<int>(std::lround(4 * fs));
    const int sepTopGap = static_cast<int>(std::lround(4 * fs));
    const int sepBotGap = static_cast<int>(std::lround(7 * fs));
    const int smallGap  = static_cast<int>(std::lround(5 * fs));
    const int inputW    = static_cast<int>(std::lround(90 * fs));
    const int labelW    = (std::max)(120, innerW - inputW - static_cast<int>(std::lround(10 * fs)));
    int y = static_cast<int>(std::lround(10 * fs));

    // top row
    {
        const char* amChkText = "Automap Controls";
        int chkW = dlg->MeasureText(amChkText) + static_cast<int>(std::lround(28 * fs));
        int lblW = (std::max)(80, innerW - chkW - static_cast<int>(std::lround(8 * fs)));

        lynxui::Widget lbl{};
        lbl.type = lynxui::WidgetType::Label;
        lbl.rect = {pad, y, lblW, ctrlH};
        lbl.text = "Leave blank to unbind:";
        dlg->AddWidget(lbl);

        lynxui::Widget amChk{};
        amChk.type    = lynxui::WidgetType::CheckBox;
        amChk.rect    = {pad + innerW - chkW, y, chkW, ctrlH};
        amChk.text    = amChkText;
        amChk.checked = false;
        amChk.on_toggle = [st, dlgPtr](int, bool checked) {
            if (!dlgPtr) return;
            st->automapMode = checked;

            // preserve tab index when toggling mode
            int prevTab = 0;
            if (const auto* fromTb = dlgPtr->FindWidget(checked ? st->mainTabBarId : st->automapTabBarId)) {
                prevTab = fromTb->tabBar.selectedIndex;
            }
            if (!checked && prevTab > 2) prevTab = 0;

            dlgPtr->SetWidgetVisible(st->mainTabBarId, !checked);
            dlgPtr->SetWidgetVisible(st->automapTabBarId, checked);
            dlgPtr->SetSelectedTab(checked ? st->automapTabBarId : st->mainTabBarId, prevTab);
            dlgPtr->InvalidateAll();
        };
        dlg->AddWidget(amChk);
        y += ctrlH + static_cast<int>(std::lround(8 * fs));
    }

    // two tabBars occupying the same rect
    const int tabBarY = y;
    const int tabBarH = ctrlH + 2;
    {
        lynxui::Widget mainTb{};
        mainTb.type = lynxui::WidgetType::TabBar;
        mainTb.rect = {pad, tabBarY, innerW, tabBarH};
        mainTb.tabBar.tabs = {
            {"Movement", {}, {}},
            {"Actions",  {}, {}},
            {"Toggles",  {}, {}}
        };
        st->mainTabBarId = dlg->AddWidget(mainTb);

        lynxui::Widget amTb{};
        amTb.type    = lynxui::WidgetType::TabBar;
        amTb.rect    = {pad, tabBarY, innerW, tabBarH};
        amTb.visible = false;
        amTb.tabBar.tabs = {
            {"Movement", {}, {}},
            {"Actions",  {}, {}},
            {"Toggles",  {}, {}},
            {"Automap",  {}, {}}
        };
        st->automapTabBarId = dlg->AddWidget(amTb);
    }

    const int bodyStartY = tabBarY + tabBarH + static_cast<int>(std::lround(10 * fs));

    auto BuildTabRows = [&](int tabBarId, int tabIndex, const std::vector<ControlRowSpec>& rows, bool isMain) {
        int curY = bodyStartY;
        auto& bindMap = isMain ? st->mainBinds : st->automapBinds;

        for (const auto& row : rows) {
            if (row.kind == RowKind::Separator) {
                curY += sepTopGap;
                lynxui::Widget sep{};
                sep.type = lynxui::WidgetType::Separator;
                sep.rect = {pad, curY, innerW, 1};
                dlg->BindTabChild(tabBarId, tabIndex, dlg->AddWidget(sep));
                curY += 1 + sepBotGap;
                continue;
            }
            if (row.kind == RowKind::SmallGap) {
                curY += smallGap;
                continue;
            }
            if (!row.actionKey || !row.displayName) continue;

            std::string actionKey(row.actionKey);
            std::string initVal;
            auto it = bindMap.find(actionKey);
            if (it != bindMap.end()) initVal = it->second;

            lynxui::Widget lbl{};
            lbl.type = lynxui::WidgetType::Label;
            lbl.rect = {pad, curY, labelW, ctrlH};
            lbl.text = row.displayName;
            dlg->BindTabChild(tabBarId, tabIndex, dlg->AddWidget(lbl));

            lynxui::Widget inp{};
            inp.type            = lynxui::WidgetType::TextInput;
            inp.rect            = {pad + innerW - inputW, curY, inputW, ctrlH};
            inp.input.buffer    = initVal;
            inp.input.caret     = initVal.size();
            inp.input.selAnchor = initVal.size();
            inp.input.on_char_filter = [](uint32_t cp, lynxui::TextInputState& inState) -> bool {
                if (cp == ' ' || inState.buffer.size() >= 16) return true;
                return false;
            };
            inp.input.on_change = [st, dlgPtr, actionKey, isMain](const std::string& cur) {
                if (actionKey == "ToggleAutomap") {
                    // toggleautomap is shared between main and automap
                    st->mainBinds[actionKey]    = cur;
                    st->automapBinds[actionKey] = cur;
                    if (dlgPtr) {
                        int mirrorId = isMain ? st->amToggleAmInputId : st->mainToggleAmInputId;
                        if (auto* mw = dlgPtr->FindWidget(mirrorId)) {
                            mw->input.buffer    = cur;
                            mw->input.caret     = cur.size();
                            mw->input.selAnchor = cur.size();
                            dlgPtr->InvalidateRectRegion(mw->rect);
                        }
                    }
                } else if (isMain) {
                    st->mainBinds[actionKey] = cur;
                } else {
                    st->automapBinds[actionKey] = cur;
                }
            };
            int inpId = dlg->AddWidget(inp);
            dlg->BindTabChild(tabBarId, tabIndex, inpId);

            if (actionKey == "ToggleAutomap") {
                if (isMain) st->mainToggleAmInputId = inpId;
                else        st->amToggleAmInputId   = inpId;
            }

            curY += ctrlH + rowGap;
        }
    };

    // main controls tabs
    BuildTabRows(st->mainTabBarId, 0, kMovementRows, true);
    BuildTabRows(st->mainTabBarId, 1, kActionRows,   true);
    BuildTabRows(st->mainTabBarId, 2, kToggleRows,   true);

    // automap controls tabs
    BuildTabRows(st->automapTabBarId, 0, kAutomapMovementRows, false);
    BuildTabRows(st->automapTabBarId, 1, kActionRows,          false);
    BuildTabRows(st->automapTabBarId, 2, kAutomapToggleRows,   false);
    BuildTabRows(st->automapTabBarId, 3, kAutomapRows,         false);

    // bottom row
    const int btnH = ctrlH + 2;
    const int btnY = dlgH - pad - btnH;
    const int sepY = btnY - static_cast<int>(std::lround(10 * fs));
    {
        lynxui::Widget sep{};
        sep.type = lynxui::WidgetType::Separator;
        sep.rect = {pad, sepY, innerW, 1};
        dlg->AddWidget(sep);

        const int saveW   = static_cast<int>(std::lround(125 * fs));
        const int cancelW = static_cast<int>(std::lround(105 * fs));

        lynxui::Widget saveBtn{};
        saveBtn.type = lynxui::WidgetType::Button;
        saveBtn.rect = {pad, btnY, saveW, btnH};
        saveBtn.text = "Save & Apply";
        saveBtn.on_click = [this, st, dlgPtr](int) {
            for (const auto& kv : st->mainBinds) {
                m_configToStringMap[kv.first] = TrimLowerKey(kv.second);
            }
            for (const auto& kv : st->automapBinds) {
                m_automapConfigToStringMap[kv.first] = TrimLowerKey(kv.second);
            }
            m_automapConfigToStringMap["ToggleAutomap"] = m_configToStringMap["ToggleAutomap"];

            WriteConfig();
            SetKeys();
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(saveBtn);

        lynxui::Widget cancelBtn{};
        cancelBtn.type = lynxui::WidgetType::Button;
        cancelBtn.rect = {pad + saveW + static_cast<int>(std::lround(10 * fs)), btnY, cancelW, btnH};
        cancelBtn.text = "Cancel";
        cancelBtn.on_click = [dlgPtr](int) {
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(cancelBtn);
    }

    dlg->Show(true);
    m_dialogs[DialogId::Keys] = std::move(dlg);
}