/* LDRE: Options dialog
 * Author(s): ooferdww */

#include "ldre_mainwindow.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

void LdreMainWindow::OpenOptionsDialog() {
    auto dlg = std::make_unique<lynxui::NativeWindow>();
    const float fs = m_win.FontScale();
    const int dlgW = static_cast<int>(std::lround(430 * fs));
    const int dlgH = static_cast<int>(std::lround(396 * fs));

    if (!dlg->CreateRelativeTo(m_win, "Options", dlgW, dlgH, 80, 80, false)) {
        return;
    }
    lynxui::NativeWindow* dlgPtr = dlg.get();

    // local edit state
    struct OptionsEditState {
        bool blood = false;
        bool invertTicScrub = true;
        bool dsdaMovementFormat = false;
        bool blockmapGrid = false;
        bool thingHealth = false;
        bool thingIndex = false;
        int automapPanSpeed = 2;
        int movementLimit = 1;
        bool momHighlight = true;
        float momLossThreshold = 5.0f;
        int threshInputId = 0;
        int localSlots = 10;
        int iterAnchorInterval = 200;
    };

    auto st = std::make_shared<OptionsEditState>();
    st->blood               = xdre::getBlood();
    st->invertTicScrub      = m_invertTicScrub;
    st->dsdaMovementFormat  = m_dsdaMovementFormat;
    st->localSlots          = (std::max)(1, (std::min)(100, m_localSavepointSlots));
    st->iterAnchorInterval  = (std::max)(40, (std::min)(5000, m_iterAnchorInterval));
    st->blockmapGrid        = xdre::getBlockmapGrid();
    st->thingHealth         = xdre::getThingHealth();
    st->thingIndex          = xdre::getThingIndex();
    st->automapPanSpeed     = (std::max)(1, (std::min)(10, m_automapPanSpeed));
    st->movementLimit       = (std::max)(0, (std::min)(2, m_movementLimit));
    st->momHighlight        = m_momHighlightEnabled;
    st->momLossThreshold    = (std::max)(0.0f, m_momLossThreshold);

    const int pad    = static_cast<int>(std::lround(14 * fs));
    const int rowH   = static_cast<int>(std::lround(23 * fs));
    const int ctrlH  = static_cast<int>(std::lround(25 * fs));
    const int labelW = static_cast<int>(std::lround(182 * fs));
    const int ctrlX  = pad + labelW + static_cast<int>(std::lround(8 * fs));
    const int ctrlW  = dlgW - ctrlX - pad;
    int y = static_cast<int>(std::lround(12 * fs));

    // tabBar
    int tabBarId = 0;
    {
        lynxui::Widget tb{};
        tb.type = lynxui::WidgetType::TabBar;
        tb.rect = {pad, y, dlgW - pad * 2, ctrlH + 2};
        tb.tabBar.tabs = {
            {"Editor", {}, {}},
            {"Automap", {}, {}},
            {"Savepoints", {}, {}}
        };
        tabBarId = dlg->AddWidget(tb);
        y += ctrlH + static_cast<int>(std::lround(14 * fs));
    }

    const int tabStartY = y;

    auto AddTabCheck = [&](int tabIndex, int& curY, const char* label, bool initial, std::function<void(bool)> onToggle) {
        lynxui::Widget chk{};
        chk.type = lynxui::WidgetType::CheckBox;
        chk.rect = {pad, curY, dlgW - pad * 2, rowH};
        chk.text = label;
        chk.checked = initial;
        chk.on_toggle = [onToggle](int, bool val) { onToggle(val); };
        dlg->BindTabChild(tabBarId, tabIndex, dlg->AddWidget(chk));
        curY += rowH + static_cast<int>(std::lround(4 * fs));
    };

    auto AddTabSeparator = [&](int tabIndex, int& curY) {
        curY += static_cast<int>(std::lround(4 * fs));
        lynxui::Widget sep{};
        sep.type = lynxui::WidgetType::Separator;
        sep.rect = {pad, curY, dlgW - pad * 2, 1};
        dlg->BindTabChild(tabBarId, tabIndex, dlg->AddWidget(sep));
        curY += static_cast<int>(std::lround(8 * fs));
    };

    // editor tab
    {
        int ey = tabStartY;

        AddTabCheck(0, ey, "Palette stuff (blood/pickups)", st->blood, [st](bool v) { st->blood = v; });
        AddTabCheck(0, ey, "Direct scrollwheel tic switching (hold RMB to scroll)", st->invertTicScrub, [st](bool v) { st->invertTicScrub = v; });
        AddTabCheck(0, ey, "Show movement values in DSDA format (int/65536)", st->dsdaMovementFormat, [st](bool v) { st->dsdaMovementFormat = v; });

        AddTabSeparator(0, ey);

        // movement limiter
        {
            lynxui::Widget lbl{};
            lbl.type = lynxui::WidgetType::Label;
            lbl.rect = {pad, ey, labelW, ctrlH};
            lbl.text = "Movement limiter:";
            dlg->BindTabChild(tabBarId, 0, dlg->AddWidget(lbl));

            lynxui::Widget cb{};
            cb.type = lynxui::WidgetType::ComboBox;
            cb.rect = {ctrlX, ey, ctrlW, ctrlH};
            cb.combo.items = {"No limit", "Cap to non-turbo", "Cap to stroller"};
            cb.combo.selectedIndex = st->movementLimit;
            cb.combo.on_select = [st](int idx, const std::string&) {
                st->movementLimit = idx;
            };
            dlg->BindTabChild(tabBarId, 0, dlg->AddWidget(cb));
            ey += ctrlH + static_cast<int>(std::lround(6 * fs));
        }

        AddTabSeparator(0, ey);

        // highlight sudden momentum loss
        AddTabCheck(0, ey, "Highlight sudden momentum loss", st->momHighlight, [st, dlgPtr](bool v) {
            st->momHighlight = v;
            if (dlgPtr) {
                dlgPtr->SetWidgetEnabled(st->threshInputId, v);
            }
        });

        {
            lynxui::Widget lbl{};
            lbl.type = lynxui::WidgetType::Label;
            lbl.rect = {pad, ey, labelW, ctrlH};
            lbl.text = "Momentum loss threshold:";
            dlg->BindTabChild(tabBarId, 0, dlg->AddWidget(lbl));

            char threshBuf[32];
            std::snprintf(threshBuf, sizeof(threshBuf), "%.2f", st->momLossThreshold);

            lynxui::Widget inp{};
            inp.type                 = lynxui::WidgetType::StepInput;
            inp.rect                 = {ctrlX, ey, static_cast<int>(std::lround(145 * fs)), ctrlH};
            inp.enabled              = st->momHighlight;
            inp.input.decimalOnly    = true;
            inp.input.buffer         = threshBuf;
            inp.input.caret          = inp.input.buffer.size();
            inp.input.selAnchor      = inp.input.caret;
            inp.stepInput.dataType   = lynxui::StepDataType::Float;
            inp.stepInput.step       = 0.5;
            inp.stepInput.precision  = 2;
            inp.stepInput.hasMin     = true;
            inp.stepInput.minVal     = 0.0;
            inp.input.on_change      = [st](const std::string& cur) {
                if (cur.empty() || cur == "-" || cur == ".") {
                    st->momLossThreshold = 0.0f;
                    return;
                }
                try {
                    st->momLossThreshold = (std::max)(0.0f, std::stof(cur));
                } catch (...) {}
            };
            st->threshInputId = dlg->AddWidget(inp);
            dlg->BindTabChild(tabBarId, 0, st->threshInputId);
        }
    }

    // automap tab
    {
        int ay = tabStartY;

        AddTabCheck(1, ay, "Show blockmap grid", st->blockmapGrid, [st](bool v) { st->blockmapGrid = v; });
        AddTabCheck(1, ay, "Show thing health", st->thingHealth, [st](bool v) { st->thingHealth = v; });
        AddTabCheck(1, ay, "Show thing indices", st->thingIndex, [st](bool v) { st->thingIndex = v; });

        AddTabSeparator(1, ay);

        // automap pan speed
        {
            lynxui::Widget lbl{};
            lbl.type = lynxui::WidgetType::Label;
            lbl.rect = {pad, ay, labelW, ctrlH};
            lbl.text = "Automap pan speed:";
            dlg->BindTabChild(tabBarId, 1, dlg->AddWidget(lbl));

            lynxui::Widget sl{};
            sl.type = lynxui::WidgetType::Slider;
            sl.rect = {ctrlX, ay, ctrlW, ctrlH};
            sl.slider.minVal = 1;
            sl.slider.maxVal = 10;
            sl.slider.value = st->automapPanSpeed;
            sl.slider.valueSuffix = "x";
            sl.slider.on_change = [st](int val) {
                st->automapPanSpeed = val;
            };
            dlg->BindTabChild(tabBarId, 1, dlg->AddWidget(sl));
        }
    }

    // bottom row
    {
        const int btnH = ctrlH + 2;
        const int btnY = dlgH - pad - btnH;
        const int sepY = btnY - static_cast<int>(std::lround(10 * fs));

        lynxui::Widget sep{};
        sep.type = lynxui::WidgetType::Separator;
        sep.rect = {pad, sepY, dlgW - pad * 2, 1};
        dlg->AddWidget(sep);

        const int saveW   = static_cast<int>(std::lround(125 * fs));
        const int closeW = static_cast<int>(std::lround(105 * fs));

        lynxui::Widget saveBtn{};
        saveBtn.type = lynxui::WidgetType::Button;
        saveBtn.rect = {pad, btnY, saveW, btnH};
        saveBtn.text = "Save & Apply";
        saveBtn.on_click = [this, st, dlgPtr](int) {
            m_bloodEnabled          = st->blood;
            m_invertTicScrub        = st->invertTicScrub;
            m_automapPanSpeed       = (std::max)(1, st->automapPanSpeed);
            m_blockmapGridEnabled   = st->blockmapGrid;
            m_thingHealthEnabled    = st->thingHealth;
            m_thingIndexEnabled     = st->thingIndex;
            m_dsdaMovementFormat    = st->dsdaMovementFormat;
            m_localSavepointSlots   = (std::max)(1, (std::min)(100, st->localSlots));
            m_iterAnchorInterval    = (std::max)(40, (std::min)(5000, st->iterAnchorInterval));
            m_momHighlightEnabled   = st->momHighlight;
            m_momLossThreshold      = (std::max)(0.0f, st->momLossThreshold);
            m_movementLimit         = st->movementLimit;

            xdre::setLocalSavepointSlots(m_localSavepointSlots);
            xdre::setIterAnchorInterval(m_iterAnchorInterval);
            xdre::setMovementLimit(m_movementLimit);
            if (xdre::getBlood() != m_bloodEnabled)               xdre::toggleBlood();
            if (xdre::getBlockmapGrid() != m_blockmapGridEnabled) xdre::toggleBlockmapGrid();
            if (xdre::getThingHealth() != m_thingHealthEnabled)   xdre::toggleThingHealth();
            if (xdre::getThingIndex() != m_thingIndexEnabled)     xdre::toggleThingIndex();

            if (auto* tl = m_win.FindWidget(m_ticListId)) {
                tl->listBox.invertWheelScrub = m_invertTicScrub;
            }

            WriteConfig();
            RefreshFromSimulation();
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(saveBtn);

        lynxui::Widget closeBtn{};
        closeBtn.type = lynxui::WidgetType::Button;
        closeBtn.rect = {pad + saveW + static_cast<int>(std::lround(10 * fs)), btnY, closeW, btnH};
        closeBtn.text = "Close";
        closeBtn.on_click = [dlgPtr](int) {
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(closeBtn);
    }
	
	// savepoints tab
    {
        int sy = tabStartY;

        auto AddSpIntStep = [&](const char* label, int initial, int step, int minV, int maxV,
                                std::function<void(int)> onVal) {
            lynxui::Widget lbl{};
            lbl.type = lynxui::WidgetType::Label;
            lbl.rect = {pad, sy, labelW, ctrlH};
            lbl.text = label;
            dlg->BindTabChild(tabBarId, 2, dlg->AddWidget(lbl));

            lynxui::Widget inp{};
            inp.type                = lynxui::WidgetType::StepInput;
            inp.rect                = {ctrlX, sy, static_cast<int>(std::lround(145 * fs)), ctrlH};
            inp.input.buffer        = std::to_string(initial);
            inp.input.caret         = inp.input.buffer.size();
            inp.input.selAnchor     = inp.input.caret;
            inp.stepInput.dataType  = lynxui::StepDataType::Int;
            inp.stepInput.step      = step;
            inp.stepInput.hasMin    = true;
            inp.stepInput.minVal    = minV;
            inp.stepInput.hasMax    = true;
            inp.stepInput.maxVal    = maxV;
            inp.input.on_change     = [minV, maxV, onVal](const std::string& cur) {
                if (cur.empty() || cur == "-") return;
                try {
                    int v = std::stoi(cur);
                    v = (std::max)(minV, (std::min)(maxV, v));
                    onVal(v);
                } catch (...) {}
            };
            dlg->BindTabChild(tabBarId, 2, dlg->AddWidget(inp));
            sy += ctrlH + static_cast<int>(std::lround(6 * fs));
        };

        AddSpIntStep("Local fine slots (20-tic):", st->localSlots, 1, 1, 100,
                     [st](int v) { st->localSlots = v; });
        AddSpIntStep("Anchor interval (tics):", st->iterAnchorInterval, 20, 40, 5000,
                     [st](int v) { st->iterAnchorInterval = v; });
    }

    dlg->Show(true);
    m_dialogs[DialogId::Options] = std::move(dlg);
}


