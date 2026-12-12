/* LDRE: Diagonal wallrun search dialog
 * Author(s): ooferdww */

#include "ldre_mainwindow.hpp"
#include "lynxui_filebrowser.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

struct DiagonalSearchRuntime {
    xdre::WallrunSearchParams params{};
    std::vector<xdre::WallrunChainCandidate> chains;
    int selectedChainIdx = 0;
    int sortMode = 0;
    bool showAdvanced = false;
    double targetX = 0.0;
    double targetY = 0.0;
    std::string logText;

    // active dialog widget IDs
    int tabBarId = 0;
    int horizonSliderId = 0;
    int sortComboId = 0;
    int axisComboId = 0;
    int chainCountLblId = 0;
    int chainInfoLblId = 0;
    int chainListId = 0;
    int logViewId = 0;

    int priorSummaryId = 0;
    int beamSliderId = 0;
    int threadsSliderId = 0;
    int noWallSliderId = 0;
    int noBackpedalChkId = 0;
    int minTurnInputId = 0;
    int maxTurnInputId = 0;
    int weightPriorSliderId = 0;
    int showAdvChkId = 0;
    int advArcSliderId = 0;
    int advSpeedSliderId = 0;
    int advWallSliderId = 0;
    int advTargetChkId = 0;
    int advTargetXId = 0;
    int advTargetYId = 0;
    int advUseCurBtnId = 0;
    std::vector<int> advWidgetIds;
};

// route file picking through lynxui::ShowFileDialog

void LdreMainWindow::OpenDiagonalSearchDialog() {
    int maxWrThreads = static_cast<int>(std::thread::hardware_concurrency());
    if (maxWrThreads < 1) maxWrThreads = 16;
    if (maxWrThreads > 32) maxWrThreads = 32;

    if (!m_diagRuntime) {
        m_diagRuntime = std::make_shared<DiagonalSearchRuntime>();
        m_diagRuntime->params       = m_diagParams;
        m_diagRuntime->showAdvanced = m_diagShowAdvanced;
        m_diagRuntime->targetX      = m_diagTargetX;
        m_diagRuntime->targetY      = m_diagTargetY;
        m_diagRuntime->sortMode     = m_diagSortMode;
    }

    auto st = m_diagRuntime;
    if (st->params.numThreads <= 0 || st->params.numThreads > maxWrThreads) {
        st->params.numThreads = maxWrThreads;
    }
    st->params.subpixelPrecision = 0; // enforce 4x4 precision for now cuz 1x1 bad
    st->advWidgetIds.clear();

    auto dlg = std::make_unique<lynxui::NativeWindow>();
    const float fs = m_win.FontScale();
    const int dlgW = static_cast<int>(std::lround(785 * fs));
    const int dlgH = static_cast<int>(std::lround(575 * fs));

    if (!dlg->CreateRelativeTo(m_win, "Diagonal Wallrun Search", dlgW, dlgH, 50, 50, false)) {
        return;
    }

    lynxui::NativeWindow* dlgPtr = dlg.get();

    auto PersistSettings = [this, st]() {
        m_diagParams       = st->params;
        m_diagShowAdvanced = st->showAdvanced;
        m_diagTargetX      = st->targetX;
        m_diagTargetY      = st->targetY;
        m_diagSortMode     = st->sortMode;
        WriteConfig();
    };

    dlg->on_close = [PersistSettings]() {
        PersistSettings();
    };

    const int pad    = static_cast<int>(std::lround(12 * fs));
    const int rowH   = static_cast<int>(std::lround(19 * fs));
    const int ctrlH  = static_cast<int>(std::lround(23 * fs));
    const int innerW = dlgW - pad * 2;
    int y = static_cast<int>(std::lround(10 * fs));

    // experimental warning
    {
        lynxui::Widget warn{};
        warn.type = lynxui::WidgetType::Label;
        warn.rect = {pad, y, innerW, rowH};
        warn.text = "Experimental: Does not support MBF21 right now, and there's a slim chance of desyncs.";
        warn.hasCustomTextColor = true;
        warn.textColor = {255, 80, 80, 255};
        dlg->AddWidget(warn);
        y += rowH + 8;
    }

    // tabBars
    {
        lynxui::Widget tb{};
        tb.type = lynxui::WidgetType::TabBar;
        tb.rect = {pad, y, innerW, ctrlH + 2};
        tb.tabBar.tabs = {
            {"Chains", {}, {}},
            {"Settings", {}, {}}
        };
        st->tabBarId = dlg->AddWidget(tb);
        y += ctrlH + 10;
    }

    const int tabBodyY = y;

    auto SetInputTextSafe = [dlgPtr](int id, const std::string& val) {
        if (!dlgPtr) return;
        if (auto* w = dlgPtr->FindWidget(id)) {
            w->input.buffer = val;
            w->input.caret = val.size();
            w->input.selAnchor = val.size();
            dlgPtr->InvalidateRectRegion(w->rect);
        }
    };

    auto SortChains = [st]() {
        int mode = st->sortMode;
        std::sort(st->chains.begin(), st->chains.end(),
            [mode](const xdre::WallrunChainCandidate& a, const xdre::WallrunChainCandidate& b) {
                switch (mode) {
                    case 1:  return (a.totalSlides != b.totalSlides) ? (a.totalSlides > b.totalSlides) : (a.score > b.score);
                    case 2:  return a.endSpeed > b.endSpeed;
                    case 3:  return a.netDist > b.netDist;
                    case 4:  return a.endX < b.endX;
                    case 5:  return a.endX > b.endX;
                    case 6:  return a.endY < b.endY;
                    case 7:  return a.endY > b.endY;
                    case 8:  return a.endMomX < b.endMomX;
                    case 9:  return a.endMomX > b.endMomX;
                    case 10: return a.endMomY < b.endMomY;
                    case 11: return a.endMomY > b.endMomY;
                    case 12: return (a.hasZeroFrac != b.hasZeroFrac) ? (a.hasZeroFrac > b.hasZeroFrac) : (a.netDist > b.netDist);
                    case 0:
                    default: return a.score > b.score;
                }
            });
    };

    auto SyncChainView = [st, dlgPtr]() {
        if (!dlgPtr) return;
        int count = static_cast<int>(st->chains.size());
        if (count == 0) {
            st->selectedChainIdx = 0;
            dlgPtr->SetWidgetText(st->chainCountLblId, "Surviving Chains (0 unique)");
            dlgPtr->SetWidgetText(st->chainInfoLblId, "Chain 0 / 0");
            dlgPtr->SyncListBox(st->chainListId, 0, -1, true);
        } else {
            if (st->selectedChainIdx < 0) st->selectedChainIdx = 0;
            if (st->selectedChainIdx >= count) st->selectedChainIdx = count - 1;
            char buf[96];
            std::snprintf(buf, sizeof(buf), "Surviving Chains (%d unique)", count);
            dlgPtr->SetWidgetText(st->chainCountLblId, buf);
            std::snprintf(buf, sizeof(buf), "Chain %d / %d (Beam #%d)",
                          st->selectedChainIdx + 1, count, st->chains[st->selectedChainIdx].beamRank);
            dlgPtr->SetWidgetText(st->chainInfoLblId, buf);
            dlgPtr->SyncListBox(st->chainListId, count, st->selectedChainIdx, true);
        }
        dlgPtr->SetLogText(st->logViewId, st->logText);
    };

    // chains tab
    {
        int cy = tabBodyY;

        auto BindTab0 = [&](lynxui::Widget w) -> int {
            int id = dlg->AddWidget(std::move(w));
            dlg->BindTabChild(st->tabBarId, 0, id);
            return id;
        };

        auto AddTab0Separator = [&]() {
            cy += static_cast<int>(std::lround(4 * fs));
            lynxui::Widget sep{};
            sep.type = lynxui::WidgetType::Separator;
            sep.rect = {pad, cy, innerW, 1};
            BindTab0(sep);
            cy += static_cast<int>(std::lround(7 * fs));
        };

        // horizon
        {
            const int lblW = static_cast<int>(std::lround(135 * fs));
            const int slW  = innerW - lblW - 6;

            lynxui::Widget lbl{};
            lbl.type = lynxui::WidgetType::Label;
            lbl.rect = {pad, cy, lblW, ctrlH};
            lbl.text = "Horizon (tics):";
            BindTab0(lbl);

            lynxui::Widget sl{};
            sl.type = lynxui::WidgetType::Slider;
            sl.rect = {pad + lblW + 6, cy, slW, ctrlH};
            sl.slider.minVal = 1;
            sl.slider.maxVal = 32;
            sl.slider.value = st->params.horizonTics;
            sl.slider.on_change = [this, st](int v) {
                st->params.horizonTics = v;
                m_diagParams.horizonTics = v;
            };
            st->horizonSliderId = BindTab0(sl);
            cy += ctrlH + 2;
        }

        AddTab0Separator();

        // chain list
        lynxui::Widget cntLbl{};
        cntLbl.type = lynxui::WidgetType::Label;
        cntLbl.rect = {pad, cy, static_cast<int>(std::lround(230 * fs)), rowH};
        cntLbl.text = "Surviving Chains (0 unique)";
        cntLbl.hasCustomTextColor = true;
        cntLbl.textColor = {145, 225, 255, 255};
        st->chainCountLblId = BindTab0(cntLbl);
        cy += rowH + 4;

        {
            int nx = pad;
            int prevW = dlg->MeasureText("< Prev") + static_cast<int>(std::lround(20 * fs));
            lynxui::Widget prevBtn{};
            prevBtn.type = lynxui::WidgetType::Button;
            prevBtn.rect = {nx, cy, prevW, ctrlH};
            prevBtn.text = "< Prev";
            prevBtn.on_click = [st, SyncChainView](int) {
                if (st->chains.empty()) return;
                int n = static_cast<int>(st->chains.size());
                st->selectedChainIdx = (st->selectedChainIdx + n - 1) % n;
                st->logText = xdre::getWallrunChainTrace(st->chains[st->selectedChainIdx]);
                SyncChainView();
            };
            BindTab0(prevBtn);
            nx += prevW + 8;

            lynxui::Widget infoLbl{};
            infoLbl.type = lynxui::WidgetType::Label;
            infoLbl.rect = {nx, cy, static_cast<int>(std::lround(185 * fs)), ctrlH};
            infoLbl.text = "Chain 0 / 0";
            st->chainInfoLblId = BindTab0(infoLbl);
            nx += static_cast<int>(std::lround(190 * fs));

            int nextW = dlg->MeasureText("Next >") + static_cast<int>(std::lround(20 * fs));
            lynxui::Widget nextBtn{};
            nextBtn.type = lynxui::WidgetType::Button;
            nextBtn.rect = {nx, cy, nextW, ctrlH};
            nextBtn.text = "Next >";
            nextBtn.on_click = [st, SyncChainView](int) {
                if (st->chains.empty()) return;
                int n = static_cast<int>(st->chains.size());
                st->selectedChainIdx = (st->selectedChainIdx + 1) % n;
                st->logText = xdre::getWallrunChainTrace(st->chains[st->selectedChainIdx]);
                SyncChainView();
            };
            BindTab0(nextBtn);
            nx += nextW + 14;

            int sortLblW = dlg->MeasureText("Sort:") + static_cast<int>(std::lround(8 * fs));
            lynxui::Widget sortLbl{};
            sortLbl.type = lynxui::WidgetType::Label;
            sortLbl.rect = {nx, cy, sortLblW, ctrlH};
            sortLbl.text = "Sort:";
            BindTab0(sortLbl);
            nx += sortLblW + 4;

            lynxui::Widget sortCb{};
            sortCb.type = lynxui::WidgetType::ComboBox;
            sortCb.rect = {nx, cy, static_cast<int>(std::lround(145 * fs)), ctrlH};
            sortCb.combo.items = {
                "Score", "Total Slides", "End Speed", "Net Dist",
                "Min X", "Max X", "Min Y", "Max Y",
                "Min X Mom", "Max X Mom", "Min Y Mom", "Max Y Mom",
                ".000000"
            };
            sortCb.combo.selectedIndex = st->sortMode;
            sortCb.combo.on_select = [this, st, SortChains, SyncChainView](int idx, const std::string&) {
                st->sortMode = idx;
                m_diagSortMode = idx;
                if (!st->chains.empty()) {
                    SortChains();
                    st->selectedChainIdx = 0;
                    st->logText = xdre::getWallrunChainTrace(st->chains[0]);
                    SyncChainView();
                }
            };
            st->sortComboId = BindTab0(sortCb);
            cy += ctrlH + 6;
        }

        // listbox of surviving chains, others are in the sea of lost souls :)
        {
            int tblH = static_cast<int>(std::lround(142 * fs));
            lynxui::Widget cl{};
            cl.type = lynxui::WidgetType::ListBox;
            cl.rect = {pad, cy, innerW, tblH};
            cl.listBox.showHeader = true;
            cl.listBox.followCurrent = false;
            cl.listBox.invertWheelScrub = false;
            cl.listBox.scrollbarVisible = true;
            cl.listBox.scrollbarWidth = 10;
            cl.listBox.columns = {
                {"#", 40},
                {"End Speed", 92},
                {"End Mom (X, Y)", 142},
                {"Net Dist", 76},
                {"End (X, Y)", 0},
                {"Slides", 56}
            };
            cl.listBox.get_cell = [st](int row, int col) -> lynxui::TableCell {
                lynxui::TableCell cell{};
                if (row < 0 || row >= static_cast<int>(st->chains.size())) return cell;
                const auto& ch = st->chains[row];
                char buf[96];
                switch (col) {
                    case 0:
                        std::snprintf(buf, sizeof(buf), "%d", row + 1);
                        cell.text = buf;
                        break;
                    case 1:
                        std::snprintf(buf, sizeof(buf), "%.3f", ch.endSpeed);
                        cell.text = buf;
                        break;
                    case 2:
                        std::snprintf(buf, sizeof(buf), "(%.3f, %.3f)", ch.endMomX, ch.endMomY);
                        cell.text = buf;
                        break;
                    case 3:
                        std::snprintf(buf, sizeof(buf), "%.2f", ch.netDist);
                        cell.text = buf;
                        break;
                    case 4:
                        if (ch.hasZeroFrac) {
                            std::snprintf(buf, sizeof(buf), "(%.4f, %.4f) [.000000]", ch.endX, ch.endY);
                            cell.color = {90, 255, 115, 255};
                            cell.hasCustomColor = true;
                        } else {
                            std::snprintf(buf, sizeof(buf), "(%.4f, %.4f)", ch.endX, ch.endY);
                        }
                        cell.text = buf;
                        break;
                    case 5:
                        std::snprintf(buf, sizeof(buf), "%d", ch.totalSlides);
                        cell.text = buf;
                        break;
                    default:
                        break;
                }
                return cell;
            };
            cl.listBox.on_select_row = [st, SyncChainView](int row) {
                if (row >= 0 && row < static_cast<int>(st->chains.size())) {
                    st->selectedChainIdx = row;
                    st->logText = xdre::getWallrunChainTrace(st->chains[row]);
                    SyncChainView();
                }
            };
            st->chainListId = BindTab0(cl);
            cy += tblH + 6;
        }

        // row 3
        {
            const char* snapText  = "Snap Selected to .000000";
            const char* applyText = "Apply Selected Chain to Demo";
            const int axisW  = static_cast<int>(std::lround(135 * fs));
            const int snapW  = dlg->MeasureText(snapText) + static_cast<int>(std::lround(24 * fs));
            const int applyW = dlg->MeasureText(applyText) + static_cast<int>(std::lround(24 * fs));

            int ax = pad;
            lynxui::Widget axisCb{};
            axisCb.type = lynxui::WidgetType::ComboBox;
            axisCb.rect = {ax, cy, axisW, ctrlH};
            axisCb.combo.items = {"Auto (X or Y)", "X Axis Only", "Y Axis Only"};
            axisCb.combo.selectedIndex = st->params.zeroFracAxis;
            axisCb.combo.on_select = [this, st](int idx, const std::string&) {
                st->params.zeroFracAxis = idx;
                m_diagParams.zeroFracAxis = idx;
            };
            st->axisComboId = BindTab0(axisCb);
            ax += axisW + 8;

            lynxui::Widget snapBtn{};
            snapBtn.type = lynxui::WidgetType::Button;
            snapBtn.rect = {ax, cy, snapW, ctrlH};
            snapBtn.text = snapText;
            snapBtn.on_click = [st, SyncChainView](int) {
                if (st->chains.empty()) return;
                if (st->selectedChainIdx < 0 || st->selectedChainIdx >= static_cast<int>(st->chains.size())) return;
                st->params.targetX = st->targetX;
                st->params.targetY = st->targetY;
                st->logText = xdre::polishWallrunChainZeroFrac(st->params, st->chains[st->selectedChainIdx]);
                SyncChainView();
            };
            BindTab0(snapBtn);
            ax += snapW + 8;

            lynxui::Widget applyBtn{};
            applyBtn.type = lynxui::WidgetType::Button;
            applyBtn.rect = {ax, cy, applyW, ctrlH};
            applyBtn.text = applyText;
            applyBtn.on_click = [this, st, SyncChainView](int) {
                if (st->chains.empty()) return;
                if (st->selectedChainIdx < 0 || st->selectedChainIdx >= static_cast<int>(st->chains.size())) return;
                const auto& selChain = st->chains[st->selectedChainIdx];
                if (xdre::applyWallrunChainToDemo(selChain)) {
                    if (selChain.baseTic < m_ticMomentumValid.size()) {
                        std::fill(m_ticMomentumValid.begin() + selChain.baseTic, m_ticMomentumValid.end(), 0);
                    }
                    st->logText = "Applied Chain #" + std::to_string(st->selectedChainIdx + 1) + " to demo!\n\n" +
                                  xdre::getWallrunChainTrace(selChain);
                    RefreshFromSimulation();
                    SyncChainView();
                }
            };
            BindTab0(applyBtn);
            cy += ctrlH + 2;
        }
        AddTab0Separator();
		
        // log box
        const int bottomSepY = dlgH - ctrlH - 22;
        int logH = (std::max)(64, bottomSepY - 6 - cy);
        lynxui::Widget lv{};
        lv.type = lynxui::WidgetType::LogView;
        lv.rect = {pad, cy, innerW, logH};
        lv.logView.selectable = true;
        lv.logView.emptyPlaceholder = "Run Search Chains to inspect surviving wallrun traces...";
        st->logViewId = BindTab0(lv);
    }

    // settings tab
    {
        int ty = tabBodyY;
        const int lblW = static_cast<int>(std::lround(175 * fs));
        const int slW  = innerW - lblW - 6;

        auto BindTab1 = [&](lynxui::Widget w) -> int {
            int id = dlg->AddWidget(std::move(w));
            dlg->BindTabChild(st->tabBarId, 1, id);
            return id;
        };

        auto AddTab1Separator = [&]() {
            ty += static_cast<int>(std::lround(4 * fs));
            lynxui::Widget sep{};
            sep.type = lynxui::WidgetType::Separator;
            sep.rect = {pad, ty, innerW, 1};
            BindTab1(sep);
            ty += static_cast<int>(std::lround(8 * fs));
        };

        auto AddSliderRow = [&](const char* label, int minV, int maxV, int initV, const char* suffix,
                                std::function<void(int)> onChange, bool isAdv = false) -> int {
            lynxui::Widget lbl{};
            lbl.type = lynxui::WidgetType::Label;
            lbl.rect = {pad, ty, lblW, ctrlH};
            lbl.text = label;
            int lid = BindTab1(lbl);

            lynxui::Widget sl{};
            sl.type = lynxui::WidgetType::Slider;
            sl.rect = {pad + lblW + 6, ty, slW, ctrlH};
            sl.slider.minVal = minV;
            sl.slider.maxVal = maxV;
            sl.slider.value = initV;
            sl.slider.valueSuffix = suffix ? suffix : "";
            sl.slider.on_change = std::move(onChange);
            int sid = BindTab1(sl);

            if (isAdv) {
                st->advWidgetIds.push_back(lid);
                st->advWidgetIds.push_back(sid);
            }
            ty += ctrlH + 5;
            return sid;
        };

        // learning file stuff
        {
            lynxui::Widget hdr{};
            hdr.type = lynxui::WidgetType::Label;
            hdr.rect = {pad, ty, innerW, rowH};
            hdr.text = "Learning File Pool (CSV)";
            hdr.hasCustomTextColor = true;
            hdr.textColor = {105, 215, 255, 255};
            BindTab1(hdr);
            ty += rowH + 3;

            lynxui::Widget sumLbl{};
            sumLbl.type = lynxui::WidgetType::Label;
            sumLbl.rect = {pad, ty, innerW, rowH};
            sumLbl.text = xdre::getTelemetryPriorSummary();
            st->priorSummaryId = BindTab1(sumLbl);
            ty += rowH + 5;

            const char* addCsvText = "Add Learning File(s)...";
            const char* rstCsvText = "Reset Data to Default";
            const char* rstSetText = "Reset Settings";
            int addCsvW = dlg->MeasureText(addCsvText) + static_cast<int>(std::lround(22 * fs));
            int rstCsvW = dlg->MeasureText(rstCsvText) + static_cast<int>(std::lround(22 * fs));
            int rstSetW = dlg->MeasureText(rstSetText) + static_cast<int>(std::lround(22 * fs));

            lynxui::Widget addCsvBtn{};
            addCsvBtn.type = lynxui::WidgetType::Button;
            addCsvBtn.rect = {pad, ty, addCsvW, ctrlH};
            addCsvBtn.text = addCsvText;
            addCsvBtn.on_click = [this, st, dlgPtr, SyncChainView](int) {
                if (!dlgPtr) return;
                lynxui::FileDialogOptions opts{};
                opts.mode               = lynxui::FileDialogMode::OpenFiles;
                opts.title              = "Select Learning CSV File(s)";
                opts.initialDir         = m_lastDirectory;
                opts.filters            = {{"Learning Files (*.csv)", ".csv"}, {"All Files (*.*)", ""}};
                opts.favoriteDirs       = &m_favoriteDirs;
                opts.onFavoritesChanged = [this]() { WriteConfig(); };

                lynxui::FileDialogResult res = lynxui::ShowFileDialog(*dlgPtr, opts);
                if (res.accepted && !res.paths.empty()) {
                    if (!res.lastDir.empty()) m_lastDirectory = res.lastDir;
                    WriteConfig();
                    std::ostringstream log;
                    for (const auto& path : res.paths) {
                        log << xdre::loadTelemetryPriorCSV(path.c_str(), false);
                    }
                    st->logText = log.str();
                    dlgPtr->SetWidgetText(st->priorSummaryId, xdre::getTelemetryPriorSummary());
                    SyncChainView();
                }
            };
            BindTab1(addCsvBtn);

            lynxui::Widget rstBtn{};
            rstBtn.type = lynxui::WidgetType::Button;
            rstBtn.rect = {pad + addCsvW + 8, ty, rstCsvW, ctrlH};
            rstBtn.text = rstCsvText;
            rstBtn.on_click = [st, dlgPtr, SyncChainView](int) {
                if (!dlgPtr) return;
                xdre::resetTelemetryPrior();
                st->logText = "Learning data reset to defaults.";
                dlgPtr->SetWidgetText(st->priorSummaryId, xdre::getTelemetryPriorSummary());
                SyncChainView();
            };
            BindTab1(rstBtn);

            lynxui::Widget rstSetBtn{};
            rstSetBtn.type = lynxui::WidgetType::Button;
            rstSetBtn.rect = {pad + innerW - rstSetW, ty, rstSetW, ctrlH};
            rstSetBtn.text = rstSetText;
            rstSetBtn.on_click = [st, dlgPtr, maxWrThreads, SetInputTextSafe, PersistSettings](int) {
                xdre::WallrunSearchParams defaults{};
                int keepHorizon = st->params.horizonTics;
                int keepAxis    = st->params.zeroFracAxis;
                st->params = defaults;
                st->params.horizonTics       = keepHorizon;
                st->params.zeroFracAxis      = keepAxis;
                st->params.numThreads        = maxWrThreads;
                st->params.subpixelPrecision = 0;
                st->showAdvanced = false;
                st->targetX      = 0.0;
                st->targetY      = 0.0;

                if (dlgPtr) {
                    dlgPtr->SetSliderValue(st->beamSliderId, st->params.beamWidth);
                    dlgPtr->SetSliderValue(st->threadsSliderId, st->params.numThreads);
                    dlgPtr->SetSliderValue(st->noWallSliderId, st->params.setupNoSlideTics);
                    dlgPtr->SetSliderValue(st->weightPriorSliderId, st->params.weightPrior);
                    dlgPtr->SetSliderValue(st->advArcSliderId, st->params.weightProgress);
                    dlgPtr->SetSliderValue(st->advSpeedSliderId, st->params.weightSpeed);
                    dlgPtr->SetSliderValue(st->advWallSliderId, st->params.weightWallBonus);

                    if (auto* w = dlgPtr->FindWidget(st->noBackpedalChkId)) {
                        w->checked = st->params.noBackpedal;
                        dlgPtr->InvalidateRectRegion(w->rect);
                    }
                    SetInputTextSafe(st->minTurnInputId, std::to_string(st->params.minTurn));
                    SetInputTextSafe(st->maxTurnInputId, std::to_string(st->params.maxTurn));

                    if (auto* w = dlgPtr->FindWidget(st->showAdvChkId)) {
                        w->checked = false;
                        dlgPtr->InvalidateRectRegion(w->rect);
                    }
                    if (auto* w = dlgPtr->FindWidget(st->advTargetChkId)) {
                        w->checked = false;
                        dlgPtr->InvalidateRectRegion(w->rect);
                    }
                    SetInputTextSafe(st->advTargetXId, "0.00");
                    SetInputTextSafe(st->advTargetYId, "0.00");
                    dlgPtr->SetWidgetEnabled(st->advTargetXId, false);
                    dlgPtr->SetWidgetEnabled(st->advTargetYId, false);
                    dlgPtr->SetWidgetEnabled(st->advUseCurBtnId, false);
                    for (int id : st->advWidgetIds) {
                        dlgPtr->SetWidgetVisible(id, false);
                    }
                    dlgPtr->InvalidateAll();
                }
                PersistSettings();
            };
            BindTab1(rstSetBtn);
            ty += ctrlH + 3;
        }
        AddTab1Separator();

        // fun sliders
        st->beamSliderId    = AddSliderRow("Beam Width:", 256, 16384, st->params.beamWidth, "", [this, st](int v) { st->params.beamWidth = v; m_diagParams.beamWidth = v; });
        st->threadsSliderId = AddSliderRow("CPU Threads:", 1, maxWrThreads, st->params.numThreads, "", [this, st](int v) { st->params.numThreads = v; m_diagParams.numThreads = v; });
        st->noWallSliderId  = AddSliderRow("No Wallrun Tics (setup):", 0, 8, st->params.setupNoSlideTics, "", [this, st](int v) { st->params.setupNoSlideTics = v; m_diagParams.setupNoSlideTics = v; });

        // no backpedal
        {
            int chkW = static_cast<int>(std::lround(135 * fs));
            lynxui::Widget nbChk{};
            nbChk.type = lynxui::WidgetType::CheckBox;
            nbChk.rect = {pad, ty, chkW, ctrlH};
            nbChk.text = "No Backpedal";
            nbChk.checked = st->params.noBackpedal;
            nbChk.on_toggle = [this, st](int, bool v) {
                st->params.noBackpedal = v;
                m_diagParams.noBackpedal = v;
            };
            st->noBackpedalChkId = BindTab1(nbChk);

            int xCur = pad + chkW + 18;
            int minLblW = dlg->MeasureText("Min Turn:") + static_cast<int>(std::lround(8 * fs));
            lynxui::Widget minLbl{};
            minLbl.type = lynxui::WidgetType::Label;
            minLbl.rect = {xCur, ty, minLblW, ctrlH};
            minLbl.text = "Min Turn:";
            BindTab1(minLbl);
            xCur += minLblW + 4;

            int turnInpW = static_cast<int>(std::lround(75 * fs));
            lynxui::Widget minInp{};
            minInp.type = lynxui::WidgetType::TextInput;
            minInp.rect = {xCur, ty, turnInpW, ctrlH};
            minInp.input.digitsOnly = true;
            minInp.input.buffer = std::to_string(st->params.minTurn);
            minInp.input.caret = minInp.input.buffer.size();
            minInp.input.selAnchor = minInp.input.caret;
            minInp.input.on_change = [this, st](const std::string& s) {
                if (s.empty() || s == "-") return;
                try {
                    st->params.minTurn = std::stoi(s);
                    m_diagParams.minTurn = st->params.minTurn;
                } catch (...) {}
            };
            st->minTurnInputId = BindTab1(minInp);
            xCur += turnInpW + 18;

            int maxLblW = dlg->MeasureText("Max Turn:") + static_cast<int>(std::lround(8 * fs));
            lynxui::Widget maxLbl{};
            maxLbl.type = lynxui::WidgetType::Label;
            maxLbl.rect = {xCur, ty, maxLblW, ctrlH};
            maxLbl.text = "Max Turn:";
            BindTab1(maxLbl);
            xCur += maxLblW + 4;

            lynxui::Widget maxInp{};
            maxInp.type = lynxui::WidgetType::TextInput;
            maxInp.rect = {xCur, ty, turnInpW, ctrlH};
            maxInp.input.digitsOnly = true;
            maxInp.input.buffer = std::to_string(st->params.maxTurn);
            maxInp.input.caret = maxInp.input.buffer.size();
            maxInp.input.selAnchor = maxInp.input.caret;
            maxInp.input.on_change = [this, st](const std::string& s) {
                if (s.empty() || s == "-") return;
                try {
                    st->params.maxTurn = std::stoi(s);
                    m_diagParams.maxTurn = st->params.maxTurn;
                } catch (...) {}
            };
            st->maxTurnInputId = BindTab1(maxInp);
            ty += ctrlH + 6;
        }

        // scoring weights
        st->weightPriorSliderId = AddSliderRow("Learning Data Weight:", 0, 200, st->params.weightPrior, "%", [this, st](int v) { st->params.weightPrior = v; m_diagParams.weightPrior = v; });
        AddTab1Separator();

        // advanced options toggle
        {
            lynxui::Widget advChk{};
            advChk.type = lynxui::WidgetType::CheckBox;
            advChk.rect = {pad, ty, static_cast<int>(std::lround(195 * fs)), ctrlH};
            advChk.text = "Show advanced options";
            advChk.checked = st->showAdvanced;
            advChk.on_toggle = [this, st, dlgPtr](int, bool v) {
                st->showAdvanced = v;
                m_diagShowAdvanced = v;
                if (!v) {
                    xdre::WallrunSearchParams defaults{};
                    st->params.weightProgress  = defaults.weightProgress;
                    st->params.weightSpeed     = defaults.weightSpeed;
                    st->params.weightWallBonus = defaults.weightWallBonus;
                    st->params.useTarget       = defaults.useTarget;
                    m_diagParams.weightProgress  = defaults.weightProgress;
                    m_diagParams.weightSpeed     = defaults.weightSpeed;
                    m_diagParams.weightWallBonus = defaults.weightWallBonus;
                    m_diagParams.useTarget       = defaults.useTarget;
                    if (dlgPtr) {
                        dlgPtr->SetSliderValue(st->advArcSliderId, defaults.weightProgress);
                        dlgPtr->SetSliderValue(st->advSpeedSliderId, defaults.weightSpeed);
                        dlgPtr->SetSliderValue(st->advWallSliderId, defaults.weightWallBonus);
                        if (auto* cw = dlgPtr->FindWidget(st->advTargetChkId)) {
                            cw->checked = false;
                            dlgPtr->InvalidateRectRegion(cw->rect);
                        }
                        dlgPtr->SetWidgetEnabled(st->advTargetXId, false);
                        dlgPtr->SetWidgetEnabled(st->advTargetYId, false);
                        dlgPtr->SetWidgetEnabled(st->advUseCurBtnId, false);
                    }
                }
                if (dlgPtr) {
                    for (int id : st->advWidgetIds) {
                        dlgPtr->SetWidgetVisible(id, v);
                    }
                    dlgPtr->InvalidateAll();
                }
            };
            st->showAdvChkId = BindTab1(advChk);
            ty += ctrlH + 5;
        }

        st->advArcSliderId   = AddSliderRow("Arc Weight:", 0, 64, st->params.weightProgress, "", [this, st](int v) { st->params.weightProgress = v; m_diagParams.weightProgress = v; }, true);
        st->advSpeedSliderId = AddSliderRow("Speed Weight:", 0, 64, st->params.weightSpeed, "", [this, st](int v) { st->params.weightSpeed = v; m_diagParams.weightSpeed = v; }, true);
        st->advWallSliderId  = AddSliderRow("Wall/.000000 Bonus:", 0, 100, st->params.weightWallBonus, "", [this, st](int v) { st->params.weightWallBonus = v; m_diagParams.weightWallBonus = v; }, true);

        // guide toward target
        {
            char bxInit[32], byInit[32];
            std::snprintf(bxInit, sizeof(bxInit), "%.2f", st->targetX);
            std::snprintf(byInit, sizeof(byInit), "%.2f", st->targetY);

            int gx = pad;
            lynxui::Widget tChk{};
            tChk.type = lynxui::WidgetType::CheckBox;
            tChk.rect = {gx, ty, static_cast<int>(std::lround(175 * fs)), ctrlH};
            tChk.text = "Guide Toward Target";
            tChk.checked = st->params.useTarget;
            tChk.on_toggle = [this, st, dlgPtr](int, bool v) {
                st->params.useTarget = v;
                m_diagParams.useTarget = v;
                if (dlgPtr) {
                    dlgPtr->SetWidgetEnabled(st->advTargetXId, v);
                    dlgPtr->SetWidgetEnabled(st->advTargetYId, v);
                    dlgPtr->SetWidgetEnabled(st->advUseCurBtnId, v);
                }
            };
            st->advTargetChkId = BindTab1(tChk);
            st->advWidgetIds.push_back(st->advTargetChkId);
            gx += static_cast<int>(std::lround(182 * fs));

            lynxui::Widget xLbl{};
            xLbl.type = lynxui::WidgetType::Label;
            xLbl.rect = {gx, ty, static_cast<int>(std::lround(20 * fs)), ctrlH};
            xLbl.text = "X:";
            st->advWidgetIds.push_back(BindTab1(xLbl));
            gx += static_cast<int>(std::lround(22 * fs));

            lynxui::Widget xInp{};
            xInp.type = lynxui::WidgetType::TextInput;
            xInp.rect = {gx, ty, static_cast<int>(std::lround(95 * fs)), ctrlH};
            xInp.enabled = st->params.useTarget;
            xInp.input.decimalOnly = true;
            xInp.input.buffer = bxInit;
            xInp.input.caret = xInp.input.buffer.size();
            xInp.input.selAnchor = xInp.input.caret;
            xInp.input.on_change = [this, st](const std::string& s) {
                if (s.empty() || s == "-") return;
                try {
                    st->targetX = std::stod(s);
                    m_diagTargetX = st->targetX;
                } catch (...) {}
            };
            st->advTargetXId = BindTab1(xInp);
            st->advWidgetIds.push_back(st->advTargetXId);
            gx += static_cast<int>(std::lround(103 * fs));

            lynxui::Widget yLbl{};
            yLbl.type = lynxui::WidgetType::Label;
            yLbl.rect = {gx, ty, static_cast<int>(std::lround(20 * fs)), ctrlH};
            yLbl.text = "Y:";
            st->advWidgetIds.push_back(BindTab1(yLbl));
            gx += static_cast<int>(std::lround(22 * fs));

            lynxui::Widget yInp{};
            yInp.type = lynxui::WidgetType::TextInput;
            yInp.rect = {gx, ty, static_cast<int>(std::lround(95 * fs)), ctrlH};
            yInp.enabled = st->params.useTarget;
            yInp.input.decimalOnly = true;
            yInp.input.buffer = byInit;
            yInp.input.caret = yInp.input.buffer.size();
            yInp.input.selAnchor = yInp.input.caret;
            yInp.input.on_change = [this, st](const std::string& s) {
                if (s.empty() || s == "-") return;
                try {
                    st->targetY = std::stod(s);
                    m_diagTargetY = st->targetY;
                } catch (...) {}
            };
            st->advTargetYId = BindTab1(yInp);
            st->advWidgetIds.push_back(st->advTargetYId);
            gx += static_cast<int>(std::lround(103 * fs));

            const char* curPosText = "Use Current Pos";
            int curPosW = dlg->MeasureText(curPosText) + static_cast<int>(std::lround(20 * fs));
            lynxui::Widget curBtn{};
            curBtn.type = lynxui::WidgetType::Button;
            curBtn.rect = {gx, ty, curPosW, ctrlH};
            curBtn.enabled = st->params.useTarget;
            curBtn.text = curPosText;
            curBtn.on_click = [this, st, SetInputTextSafe](int) {
                st->targetX = xdre::getXPos();
                st->targetY = xdre::getYPos();
                m_diagTargetX = st->targetX;
                m_diagTargetY = st->targetY;
                char bx[32], by[32];
                std::snprintf(bx, sizeof(bx), "%.2f", st->targetX);
                std::snprintf(by, sizeof(by), "%.2f", st->targetY);
                SetInputTextSafe(st->advTargetXId, bx);
                SetInputTextSafe(st->advTargetYId, by);
            };
            st->advUseCurBtnId = BindTab1(curBtn);
            st->advWidgetIds.push_back(st->advUseCurBtnId);
        }

        // persistent visibility state
        for (int id : st->advWidgetIds) {
            dlg->SetWidgetVisible(id, st->showAdvanced);
        }
    }

    // shared bottom bar
    {
        const int btnY = dlgH - ctrlH - 12;
        const int sepY = btnY - static_cast<int>(std::lround(10 * fs));

        lynxui::Widget bottomSep{};
        bottomSep.type = lynxui::WidgetType::Separator;
        bottomSep.rect = {pad, sepY, innerW, 1};
        dlg->AddWidget(bottomSep);

        int bx = pad;
        const int searchW = dlg->MeasureText("Search Chains") + static_cast<int>(std::lround(26 * fs));
        const int clearW  = dlg->MeasureText("Clear Chains") + static_cast<int>(std::lround(26 * fs));
        const int closeW  = dlg->MeasureText("Close") + static_cast<int>(std::lround(26 * fs));

        lynxui::Widget searchBtn{};
        searchBtn.type = lynxui::WidgetType::Button;
        searchBtn.rect = {bx, btnY, searchW, ctrlH + 2};
        searchBtn.text = "Search Chains";
        searchBtn.on_click = [st, dlgPtr, SortChains, SyncChainView, PersistSettings](int) {
            if (!dlgPtr) return;
            PersistSettings();
            st->params.targetX = st->targetX;
            st->params.targetY = st->targetY;
            st->params.attemptCount = 1;
            st->params.applyToDemo = false;

            std::string searchDiag = xdre::runWallrunSearchMulti(st->params, st->chains);
            if (!st->chains.empty()) {
                SortChains();
                st->selectedChainIdx = 0;
                auto splitPos = searchDiag.find("\n\n");
                std::string headerOnly = (splitPos != std::string::npos) ? searchDiag.substr(0, splitPos + 2) : "";
                st->logText = headerOnly + xdre::getWallrunChainTrace(st->chains[0]);
            } else {
                st->logText = searchDiag;
            }
            dlgPtr->SetSelectedTab(st->tabBarId, 0);
            SyncChainView();
        };
        dlg->AddWidget(searchBtn);
        bx += searchW + 8;

        lynxui::Widget clearBtn{};
        clearBtn.type = lynxui::WidgetType::Button;
        clearBtn.rect = {bx, btnY, clearW, ctrlH + 2};
        clearBtn.text = "Clear Chains";
        clearBtn.on_click = [st, SyncChainView](int) {
            st->chains.clear();
            st->selectedChainIdx = 0;
            st->logText = "Cleared stored chains.";
            SyncChainView();
        };
        dlg->AddWidget(clearBtn);
        bx += clearW + 8;

        lynxui::Widget closeBtn{};
        closeBtn.type = lynxui::WidgetType::Button;
        closeBtn.rect = {bx, btnY, closeW, ctrlH + 2};
        closeBtn.text = "Close";
        closeBtn.on_click = [dlgPtr, PersistSettings](int) {
            PersistSettings();
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(closeBtn);
    }

    // default to chains tab
    dlg->SetSelectedTab(st->tabBarId, 0);
    SyncChainView();

    dlg->Show(true);
    m_dialogs[DialogId::DiagonalSearch] = std::move(dlg);
}
