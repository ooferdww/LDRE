/* LDRE: Fast brute-force dialog
 * Author(s): ooferdww */

#include "ldre_mainwindow.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

struct FmTicItem {
    int ticNumber = 0;
    std::string runStr = "50";
    std::string strafeStr = "50";
    std::string turnStr = "0";
};

struct FmCheckItem {
    bool active = false;
    int op = 0; // 0:=, 1:!=, 2:>=, 3:>, 4:<=, 5:<, 6:Min, 7:Max, 8:acap
    std::string val = "0";
};

struct FmSourceTicSnapshot {
    int run = 0;
    int strafe = 0;
    int turn = 0;
};

struct FastMoveBruteforceRuntime {
    std::vector<FmTicItem> tics;
    int selectedTic = -1;
    int initialTargetTic = 0;
    int targetTic = 0;
    int angleType = 3;
    int autoRangePreset = 0;
    int numThreads = 0;
    bool syncingFields = false;

    FmCheckItem chkSpeed;
    FmCheckItem chkX;
    FmCheckItem chkY;
    FmCheckItem chkZ;
    FmCheckItem chkMomX;
    FmCheckItem chkMomY;
    FmCheckItem chkAngle;

    std::string statusMessage;
    std::string resultDetails;

    // capture fresh snapshot of demo tics each time the dialog opens
    std::vector<FmSourceTicSnapshot> sourceTicSnapshot;

    // active widget IDs
    int ticListId = 0;
    int ticIdxInputId = 0;
    int runInputId = 0;
    int strafeInputId = 0;
    int turnInputId = 0;
    int targetTicInputId = 0;
    int speedChkId = 0, speedOpId = 0, speedValId = 0;
    int xChkId = 0, xOpId = 0, xValId = 0;
    int yChkId = 0, yOpId = 0, yValId = 0;
    int zChkId = 0, zOpId = 0, zValId = 0;
    int momXChkId = 0, momXOpId = 0, momXValId = 0;
    int momYChkId = 0, momYOpId = 0, momYValId = 0;
    int angleChkId = 0, angleOpId = 0, angleUnitId = 0, angleValId = 0;
    int statusLabelId = 0;
    int logViewId = 0;
};

static std::pair<int, int> ParseRangeSafe(const std::string& str, int minLimit, int maxLimit) {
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

static std::string CalcAutoRangeStr(int centerVal, int rangeRadius, int minBound, int maxBound) {
    int fromVal = centerVal + rangeRadius;
    int toVal = centerVal - rangeRadius;

    int high = (std::max)(fromVal, toVal);
    int low  = (std::min)(fromVal, toVal);

    int offset = 0;
    if (high > maxBound) {
        offset = high - maxBound;
    } else if (low < minBound) {
        offset = low - minBound;
    }

    fromVal -= offset;
    toVal   -= offset;

    fromVal = (std::max)(minBound, (std::min)(maxBound, fromVal));
    toVal   = (std::max)(minBound, (std::min)(maxBound, toVal));

    return std::to_string(fromVal) + ":" + std::to_string(toVal);
}

static double ParseConditionVal(const std::string& str) {
    if (str.empty()) return 0.0;
    auto slash = str.find('/');
    if (slash != std::string::npos) {
        try {
            long long intPart = std::stoll(str.substr(0, slash));
            unsigned long long fracPart = std::stoull(str.substr(slash + 1));
            double mag = static_cast<double>(std::llabs(intPart)) + (static_cast<double>(fracPart) / 65536.0);
            return (str[0] == '-') ? -mag : mag;
        } catch (...) {
            return 0.0;
        }
    }
    try {
        return std::stod(str);
    } catch (...) {
        return 0.0;
    }
}

void LdreMainWindow::OpenFastMovementBruteforceDialog() {
    int maxThreads = static_cast<int>(std::thread::hardware_concurrency());
    if (maxThreads < 1) maxThreads = 16;
    if (maxThreads > 32) maxThreads = 32;

    if (!m_fmRuntime) {
        m_fmRuntime = std::make_shared<FastMoveBruteforceRuntime>();
        m_fmRuntime->angleType = (std::max)(0, (std::min)(3, m_selectedAngleType));
        m_fmRuntime->numThreads = maxThreads;
    }

    auto st = m_fmRuntime;
    st->initialTargetTic = static_cast<int>(xdre::getCurrentTic());
    st->targetTic        = st->initialTargetTic;
    if (st->numThreads <= 0 || st->numThreads > maxThreads) {
        st->numThreads = maxThreads;
    }
	
    // reset tic snapshot
    st->sourceTicSnapshot.clear();
    int totalDemoTics = static_cast<int>(xdre::getTiclistSize());
    if (totalDemoTics > 0) {
        st->sourceTicSnapshot.reserve(static_cast<size_t>(totalDemoTics));
        for (int t = 0; t < totalDemoTics; ++t) {
            st->sourceTicSnapshot.push_back({
                xdre::getTicRun(t),
                xdre::getTicStrafe(t),
                xdre::getTicTurn(t)
            });
        }
    }

    auto dlg = std::make_unique<lynxui::NativeWindow>();
    const float fs = m_win.FontScale();
    const int dlgW = static_cast<int>(std::lround(680 * fs));
    const int dlgH = static_cast<int>(std::lround(655 * fs));

    if (!dlg->CreateRelativeTo(m_win, "Fast Movement Brute-force", dlgW, dlgH, 60, 60, false)) {
        return;
    }

    lynxui::NativeWindow* dlgPtr = dlg.get();
    const int pad   = static_cast<int>(std::lround(12 * fs));
    const int rowH  = static_cast<int>(std::lround(19 * fs));
    const int ctrlH = static_cast<int>(std::lround(23 * fs));
    int y = static_cast<int>(std::lround(10 * fs));

    auto AddSeparator = [&]() {
        y += static_cast<int>(std::lround(4 * fs));
        lynxui::Widget sep{};
        sep.type = lynxui::WidgetType::Separator;
        sep.rect = {pad, y, dlgW - pad * 2, 1};
        dlg->AddWidget(sep);
        y += static_cast<int>(std::lround(8 * fs));
    };

    const int rightEdge = dlgW - pad;

    auto SetInputTextSafe = [dlgPtr](int widgetId, const std::string& val, bool enabled) {
        if (!dlgPtr) return;
        if (auto* w = dlgPtr->FindWidget(widgetId)) {
            w->enabled = enabled;
            w->input.buffer = val;
            w->input.caret = val.size();
            w->input.selAnchor = val.size();
            dlgPtr->InvalidateRectRegion(w->rect);
        }
    };

    auto SyncSelectedTicFields = [st, dlgPtr, SetInputTextSafe]() {
        if (!dlgPtr) return;
        st->syncingFields = true;
        if (st->selectedTic >= 0 && st->selectedTic < static_cast<int>(st->tics.size())) {
            const auto& t = st->tics[st->selectedTic];
            SetInputTextSafe(st->ticIdxInputId, std::to_string(t.ticNumber), true);
            SetInputTextSafe(st->runInputId, t.runStr, true);
            SetInputTextSafe(st->strafeInputId, t.strafeStr, true);
            SetInputTextSafe(st->turnInputId, t.turnStr, true);
        } else {
            SetInputTextSafe(st->ticIdxInputId, "", false);
            SetInputTextSafe(st->runInputId, "", false);
            SetInputTextSafe(st->strafeInputId, "", false);
            SetInputTextSafe(st->turnInputId, "", false);
        }
        dlgPtr->SyncListBox(st->ticListId, static_cast<int>(st->tics.size()), st->selectedTic, true);
        st->syncingFields = false;
    };

    // experimental warning
    {
        const char* clearText = "Clear All";
        int clearW = dlg->MeasureText(clearText) + static_cast<int>(std::lround(22 * fs));
        int warnW  = (std::max)(120, rightEdge - clearW - 10 - pad);

        lynxui::Widget warn{};
        warn.type = lynxui::WidgetType::Label;
        warn.rect = {pad, y, warnW, ctrlH};
        warn.text = "Experimental: Does not support MBF21 right now, and there's a slim chance of desyncs.";
        warn.hasCustomTextColor = true;
        warn.textColor = {255, 80, 80, 255};
        dlg->AddWidget(warn);

        lynxui::Widget clearBtn{};
        clearBtn.type = lynxui::WidgetType::Button;
        clearBtn.rect = {rightEdge - clearW, y, clearW, ctrlH};
        clearBtn.text = clearText;
        clearBtn.on_click = [this, st, dlgPtr, SetInputTextSafe, SyncSelectedTicFields](int) {
            st->tics.clear();
            st->selectedTic = -1;
            st->targetTic   = st->initialTargetTic;
            st->angleType   = (std::max)(0, (std::min)(3, m_selectedAngleType));

            st->chkSpeed = FmCheckItem{};
            st->chkX     = FmCheckItem{};
            st->chkY     = FmCheckItem{};
            st->chkZ     = FmCheckItem{};
            st->chkMomX  = FmCheckItem{};
            st->chkMomY  = FmCheckItem{};
            st->chkAngle = FmCheckItem{};

            SyncSelectedTicFields();

            if (!dlgPtr) return;
            SetInputTextSafe(st->targetTicInputId, std::to_string(st->targetTic), true);

            auto ResetCheckWidgets = [dlgPtr, SetInputTextSafe](int chkId, int opId, int valId) {
                if (auto* cw = dlgPtr->FindWidget(chkId)) {
                    cw->checked = false;
                    dlgPtr->InvalidateRectRegion(cw->rect);
                }
                if (auto* ow = dlgPtr->FindWidget(opId)) {
                    ow->combo.selectedIndex = 0;
                    dlgPtr->InvalidateRectRegion(ow->rect);
                }
                SetInputTextSafe(valId, "0", true);
            };

            ResetCheckWidgets(st->speedChkId, st->speedOpId, st->speedValId);
            ResetCheckWidgets(st->xChkId, st->xOpId, st->xValId);
            ResetCheckWidgets(st->yChkId, st->yOpId, st->yValId);
            ResetCheckWidgets(st->zChkId, st->zOpId, st->zValId);
            ResetCheckWidgets(st->momXChkId, st->momXOpId, st->momXValId);
            ResetCheckWidgets(st->momYChkId, st->momYOpId, st->momYValId);
            ResetCheckWidgets(st->angleChkId, st->angleOpId, st->angleValId);

            if (auto* uw = dlgPtr->FindWidget(st->angleUnitId)) {
                uw->combo.selectedIndex = st->angleType;
                dlgPtr->InvalidateRectRegion(uw->rect);
            }
        };
        dlg->AddWidget(clearBtn);
        y += ctrlH + 6;
    }

    const int topSplitY = y;
    const int leftW     = static_cast<int>(std::lround(315 * fs));
    const int rightX    = pad + leftW + static_cast<int>(std::lround(14 * fs));

    // tic list
    int ly = topSplitY;
    {
        lynxui::Widget hdr{};
        hdr.type = lynxui::WidgetType::Label;
        hdr.rect = {pad, ly, leftW, rowH};
        hdr.text = "Tics to Brute-force";
        hdr.hasCustomTextColor = true;
        hdr.textColor = {120, 200, 255, 255};
        dlg->AddWidget(hdr);
        ly += rowH + 4;

        int btnW = static_cast<int>(std::lround(82 * fs));
        lynxui::Widget addBtn{};
        addBtn.type = lynxui::WidgetType::Button;
        addBtn.rect = {pad, ly, btnW, ctrlH};
        addBtn.text = "Add Tic";
        addBtn.on_click = [st, SyncSelectedTicFields](int) {
            FmTicItem item{};
            int startTic = static_cast<int>(xdre::getCurrentTic());
            int maxTic = static_cast<int>(xdre::getTiclistSize()) - 1;
            if (maxTic < 0) maxTic = 0;
            startTic = (std::max)(0, (std::min)(startTic, maxTic));

            if (st->tics.empty()) {
                item.ticNumber = startTic;
            } else {
                int candidate = startTic;
                for (; candidate >= 0; --candidate) {
                    bool exists = false;
                    for (const auto& t : st->tics) {
                        if (t.ticNumber == candidate) { exists = true; break; }
                    }
                    if (!exists) break;
                }
                if (candidate < 0) {
                    for (candidate = startTic + 1; candidate <= maxTic; ++candidate) {
                        bool exists = false;
                        for (const auto& t : st->tics) {
                            if (t.ticNumber == candidate) { exists = true; break; }
                        }
                        if (!exists) break;
                    }
                }
                item.ticNumber = (candidate >= 0 && candidate <= maxTic) ? candidate : 0;
            }

            st->tics.push_back(item);
            std::sort(st->tics.begin(), st->tics.end(), [](const FmTicItem& a, const FmTicItem& b) {
                return a.ticNumber < b.ticNumber;
            });
            for (int i = 0; i < static_cast<int>(st->tics.size()); ++i) {
                if (st->tics[i].ticNumber == item.ticNumber) {
                    st->selectedTic = i;
                    break;
                }
            }
            SyncSelectedTicFields();
        };
        dlg->AddWidget(addBtn);

        lynxui::Widget remBtn{};
        remBtn.type = lynxui::WidgetType::Button;
        remBtn.rect = {pad + btnW + 6, ly, btnW, ctrlH};
        remBtn.text = "Remove";
        remBtn.on_click = [st, SyncSelectedTicFields](int) {
            if (st->selectedTic >= 0 && st->selectedTic < static_cast<int>(st->tics.size())) {
                st->tics.erase(st->tics.begin() + st->selectedTic);
                if (st->selectedTic >= static_cast<int>(st->tics.size())) {
                    st->selectedTic = static_cast<int>(st->tics.size()) - 1;
                }
                SyncSelectedTicFields();
            }
        };
        dlg->AddWidget(remBtn);
        ly += ctrlH + 6;

        int listH = static_cast<int>(std::lround(115 * fs));
        lynxui::Widget tl{};
        tl.type = lynxui::WidgetType::ListBox;
        tl.rect = {pad, ly, leftW, listH};
        tl.listBox.showHeader = false;
        tl.listBox.showIndexColumn = false;
        tl.listBox.followCurrent = false;
        tl.listBox.invertWheelScrub = false;
        tl.listBox.scrollbarVisible = true;
        tl.listBox.scrollbarWidth = 10;
        tl.listBox.get_row_text = [st](int row) -> std::string {
            if (row < 0 || row >= static_cast<int>(st->tics.size())) return "";
            const auto& t = st->tics[row];
            return "Tic " + std::to_string(t.ticNumber) + "  (R:" + t.runStr + " S:" + t.strafeStr + " T:" + t.turnStr + ")";
        };
        tl.listBox.on_select_row = [st, SyncSelectedTicFields](int row) {
            if (row >= 0 && row < static_cast<int>(st->tics.size())) {
                st->selectedTic = row;
                SyncSelectedTicFields();
            }
        };
        st->ticListId = dlg->AddWidget(tl);
        ly += listH + 8;

        int lblW = static_cast<int>(std::lround(66 * fs));
        int inpW = static_cast<int>(std::lround(82 * fs));

        lynxui::Widget idxLbl{};
        idxLbl.type = lynxui::WidgetType::Label;
        idxLbl.rect = {pad, ly, lblW, ctrlH};
        idxLbl.text = "Tic Index:";
        dlg->AddWidget(idxLbl);

        lynxui::Widget idxInp{};
        idxInp.type = lynxui::WidgetType::TextInput;
        idxInp.rect = {pad + lblW + 4, ly, inpW, ctrlH};
        idxInp.enabled = false;
        idxInp.input.digitsOnly = true;
        idxInp.input.on_change = [st, dlgPtr](const std::string& cur) {
            if (st->syncingFields || st->selectedTic < 0 || st->selectedTic >= static_cast<int>(st->tics.size())) return;
            if (cur.empty() || cur == "-") return;
            try {
                st->tics[st->selectedTic].ticNumber = (std::max)(0, std::stoi(cur));
                if (dlgPtr) dlgPtr->InvalidateListBoxRow(st->ticListId, st->selectedTic);
            } catch (...) {}
        };
        st->ticIdxInputId = dlg->AddWidget(idxInp);
        ly += ctrlH + 5;

        int col2X = pad + lblW + inpW + 14;
        int lbl2W = static_cast<int>(std::lround(48 * fs));

        lynxui::Widget runLbl{};
        runLbl.type = lynxui::WidgetType::Label;
        runLbl.rect = {pad, ly, lblW, ctrlH};
        runLbl.text = "Run:";
        dlg->AddWidget(runLbl);

        lynxui::Widget runInp{};
        runInp.type = lynxui::WidgetType::TextInput;
        runInp.rect = {pad + lblW + 4, ly, inpW, ctrlH};
        runInp.enabled = false;
        runInp.input.on_change = [st, dlgPtr](const std::string& cur) {
            if (st->syncingFields || st->selectedTic < 0 || st->selectedTic >= static_cast<int>(st->tics.size())) return;
            st->tics[st->selectedTic].runStr = cur;
            if (dlgPtr) dlgPtr->InvalidateListBoxRow(st->ticListId, st->selectedTic);
        };
        st->runInputId = dlg->AddWidget(runInp);

        lynxui::Widget strLbl{};
        strLbl.type = lynxui::WidgetType::Label;
        strLbl.rect = {col2X, ly, lbl2W, ctrlH};
        strLbl.text = "Strafe:";
        dlg->AddWidget(strLbl);

        lynxui::Widget strInp{};
        strInp.type = lynxui::WidgetType::TextInput;
        strInp.rect = {col2X + lbl2W + 4, ly, inpW, ctrlH};
        strInp.enabled = false;
        strInp.input.on_change = [st, dlgPtr](const std::string& cur) {
            if (st->syncingFields || st->selectedTic < 0 || st->selectedTic >= static_cast<int>(st->tics.size())) return;
            st->tics[st->selectedTic].strafeStr = cur;
            if (dlgPtr) dlgPtr->InvalidateListBoxRow(st->ticListId, st->selectedTic);
        };
        st->strafeInputId = dlg->AddWidget(strInp);
        ly += ctrlH + 5;

        lynxui::Widget trnLbl{};
        trnLbl.type = lynxui::WidgetType::Label;
        trnLbl.rect = {pad, ly, lblW, ctrlH};
        trnLbl.text = "Turn:";
        dlg->AddWidget(trnLbl);

        lynxui::Widget trnInp{};
        trnInp.type = lynxui::WidgetType::TextInput;
        trnInp.rect = {pad + lblW + 4, ly, inpW, ctrlH};
        trnInp.enabled = false;
        trnInp.input.on_change = [st, dlgPtr](const std::string& cur) {
            if (st->syncingFields || st->selectedTic < 0 || st->selectedTic >= static_cast<int>(st->tics.size())) return;
            st->tics[st->selectedTic].turnStr = cur;
            if (dlgPtr) dlgPtr->InvalidateListBoxRow(st->ticListId, st->selectedTic);
        };
        st->turnInputId = dlg->AddWidget(trnInp);
        ly += ctrlH + 6;
    }

    // conditions
    int ry = topSplitY;
    {
        const char* tgtTitle = "Conditions to match on tic:";
        int tgtLblW = dlg->MeasureText(tgtTitle) + static_cast<int>(std::lround(10 * fs));
        int tgtInpX = rightX + tgtLblW + 4;
        int tgtInpW = (std::max)(56, rightEdge - tgtInpX);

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
        tgtInp.input.buffer = std::to_string(st->targetTic);
        tgtInp.input.caret = tgtInp.input.buffer.size();
        tgtInp.input.selAnchor = tgtInp.input.caret;
        tgtInp.input.on_change = [st](const std::string& cur) {
            if (cur.empty() || cur == "-") return;
            try { st->targetTic = (std::max)(0, std::stoi(cur)); } catch (...) {}
        };
        st->targetTicInputId = dlg->AddWidget(tgtInp);
        ry += ctrlH + 6;

        const std::vector<std::string> ops8 = {"=", "!=", ">=", ">", "<=", "<", "Min", "Max"};
        const std::vector<std::string> ops9 = {"=", "!=", ">=", ">", "<=", "<", "Min", "Max", "acap"};

        int chkW = static_cast<int>(std::lround(84 * fs));
        int opW  = static_cast<int>(std::lround(68 * fs));
        int valX = rightX + chkW + opW + 10;
        int valW = (std::max)(60, rightEdge - valX);

        auto AddCheckRow = [&](const char* label, FmCheckItem FastMoveBruteforceRuntime::*member, bool allowAcap,
                               int& outChkId, int& outOpId, int& outValId) {
            auto& item = (*st).*member;

            lynxui::Widget chk{};
            chk.type = lynxui::WidgetType::CheckBox;
            chk.rect = {rightX, ry, chkW, ctrlH};
            chk.text = label;
            chk.checked = item.active;
            chk.on_toggle = [st, member](int, bool v) { ((*st).*member).active = v; };
            outChkId = dlg->AddWidget(chk);

            lynxui::Widget opCb{};
            opCb.type = lynxui::WidgetType::ComboBox;
            opCb.rect = {rightX + chkW + 4, ry, opW, ctrlH};
            opCb.combo.items = allowAcap ? ops9 : ops8;
            opCb.combo.selectedIndex = item.op;
            opCb.combo.on_select = [st, member](int idx, const std::string&) { ((*st).*member).op = idx; };
            outOpId = dlg->AddWidget(opCb);

            lynxui::Widget valInp{};
            valInp.type = lynxui::WidgetType::TextInput;
            valInp.rect = {valX, ry, valW, ctrlH};
            valInp.input.buffer = item.val;
            valInp.input.caret = item.val.size();
            valInp.input.selAnchor = item.val.size();
            valInp.input.on_change = [st, member](const std::string& cur) { ((*st).*member).val = cur; };
            outValId = dlg->AddWidget(valInp);

            ry += ctrlH + 4;
        };

        AddCheckRow("Speed", &FastMoveBruteforceRuntime::chkSpeed, false, st->speedChkId, st->speedOpId, st->speedValId);
        AddCheckRow("X Pos", &FastMoveBruteforceRuntime::chkX, true, st->xChkId, st->xOpId, st->xValId);
        AddCheckRow("Y Pos", &FastMoveBruteforceRuntime::chkY, true, st->yChkId, st->yOpId, st->yValId);
        AddCheckRow("Z Pos", &FastMoveBruteforceRuntime::chkZ, false, st->zChkId, st->zOpId, st->zValId);
        AddCheckRow("X Mom", &FastMoveBruteforceRuntime::chkMomX, false, st->momXChkId, st->momXOpId, st->momXValId);
        AddCheckRow("Y Mom", &FastMoveBruteforceRuntime::chkMomY, false, st->momYChkId, st->momYOpId, st->momYValId);

        // angle cond.
        {
            lynxui::Widget chk{};
            chk.type = lynxui::WidgetType::CheckBox;
            chk.rect = {rightX, ry, chkW, ctrlH};
            chk.text = "Angle";
            chk.checked = st->chkAngle.active;
            chk.on_toggle = [st](int, bool v) { st->chkAngle.active = v; };
            st->angleChkId = dlg->AddWidget(chk);

            lynxui::Widget opCb{};
            opCb.type = lynxui::WidgetType::ComboBox;
            opCb.rect = {rightX + chkW + 4, ry, opW, ctrlH};
            opCb.combo.items = ops9;
            opCb.combo.selectedIndex = st->chkAngle.op;
            opCb.combo.on_select = [st](int idx, const std::string&) { st->chkAngle.op = idx; };
            st->angleOpId = dlg->AddWidget(opCb);

            int unitW = static_cast<int>(std::lround(52 * fs));
            lynxui::Widget unitCb{};
            unitCb.type = lynxui::WidgetType::ComboBox;
            unitCb.rect = {valX, ry, unitW, ctrlH};
            unitCb.combo.items = {"LT", "FA", "Deg", "BA"};
            unitCb.combo.selectedIndex = st->angleType;
            unitCb.combo.on_select = [st](int idx, const std::string&) { st->angleType = idx; };
            st->angleUnitId = dlg->AddWidget(unitCb);

            int angValX = valX + unitW + 4;
            lynxui::Widget valInp{};
            valInp.type = lynxui::WidgetType::TextInput;
            valInp.rect = {angValX, ry, (std::max)(44, rightEdge - angValX), ctrlH};
            valInp.input.buffer = st->chkAngle.val;
            valInp.input.caret = st->chkAngle.val.size();
            valInp.input.selAnchor = st->chkAngle.val.size();
            valInp.input.on_change = [st](const std::string& cur) { st->chkAngle.val = cur; };
            st->angleValId = dlg->AddWidget(valInp);

            ry += ctrlH + 6;
        }
    }

    y = (std::max)(ly, ry);
    AddSeparator();

    // auto range and cpu threads
    {
        lynxui::Widget hdr{};
        hdr.type = lynxui::WidgetType::Label;
        hdr.rect = {pad, y, dlgW - pad * 2, rowH};
        hdr.text = "Auto-Range Configuration";
        hdr.hasCustomTextColor = true;
        hdr.textColor = {120, 200, 255, 255};
        dlg->AddWidget(hdr);
        y += rowH + 4;

        const char* applyBtnText = "Apply Auto-Ranges to Tics";
        int preLblW = dlg->MeasureText("Preset:") + static_cast<int>(std::lround(8 * fs));
        int preCbW  = static_cast<int>(std::lround(158 * fs));
        int appBtnW = dlg->MeasureText(applyBtnText) + static_cast<int>(std::lround(22 * fs));

        lynxui::Widget preLbl{};
        preLbl.type = lynxui::WidgetType::Label;
        preLbl.rect = {pad, y, preLblW, ctrlH};
        preLbl.text = "Preset:";
        dlg->AddWidget(preLbl);

        lynxui::Widget preCb{};
        preCb.type = lynxui::WidgetType::ComboBox;
        preCb.rect = {pad + preLblW + 4, y, preCbW, ctrlH};
        preCb.combo.items = {
            "Same as source",
            "1", "2", "3", "4", "5",
            "Max Range (Pseudo)", "Max Range (True)",
            "lynx 1 (3 tics)", "lynx 2 (3 tics)", "lynx 3 (8-10 tics)"
        };
        preCb.combo.selectedIndex = st->autoRangePreset;
        preCb.combo.on_select = [st](int idx, const std::string&) { st->autoRangePreset = idx; };
        dlg->AddWidget(preCb);

        lynxui::Widget applyBtn{};
        applyBtn.type = lynxui::WidgetType::Button;
        applyBtn.rect = {pad + preLblW + preCbW + 12, y, appBtnW, ctrlH};
        applyBtn.text = applyBtnText;
        applyBtn.on_click = [this, st, SyncSelectedTicFields](int) {
            int runMax    = (m_movementLimit == 0) ? 127 : 50;
            int runMin    = (m_movementLimit == 0) ? -128 : -50;
            int strafeMax = (m_movementLimit == 0) ? 127 : (m_movementLimit == 1 ? 50 : 0);
            int strafeMin = (m_movementLimit == 0) ? -128 : (m_movementLimit == 1 ? -50 : 0);
            int turnMax   = 127;
            int turnMin   = -128;

            auto GetSnapshotTic = [st](int targetTic) -> FmSourceTicSnapshot {
                if (targetTic >= 0 && targetTic < static_cast<int>(st->sourceTicSnapshot.size())) {
                    return st->sourceTicSnapshot[static_cast<size_t>(targetTic)];
                }
                return {xdre::getTicRun(targetTic), xdre::getTicStrafe(targetTic), xdre::getTicTurn(targetTic)};
            };

            std::sort(st->tics.begin(), st->tics.end(), [](const FmTicItem& a, const FmTicItem& b) {
                return a.ticNumber < b.ticNumber;
            });

            for (auto& item : st->tics) {
                int targetTic = item.ticNumber;
                FmSourceTicSnapshot src = GetSnapshotTic(targetTic);

                if (st->autoRangePreset == 0) {
                    int r = (std::max)(runMin, (std::min)(runMax, src.run));
                    int s = (std::max)(strafeMin, (std::min)(strafeMax, src.strafe));
                    int t = (std::max)(turnMin, (std::min)(turnMax, src.turn));
                    item.runStr    = std::to_string(r);
                    item.strafeStr = std::to_string(s);
                    item.turnStr   = std::to_string(t);
                } else if (st->autoRangePreset >= 1 && st->autoRangePreset <= 5) {
                    int rad = st->autoRangePreset;
                    item.runStr    = CalcAutoRangeStr(src.run, rad, runMin, runMax);
                    item.strafeStr = CalcAutoRangeStr(src.strafe, rad, strafeMin, strafeMax);
                    item.turnStr   = CalcAutoRangeStr(src.turn, rad, turnMin, turnMax);
                } else if (st->autoRangePreset == 6) {
                    item.runStr    = std::to_string(runMax) + ":" + std::to_string(runMin);
                    item.strafeStr = std::to_string(strafeMax) + ":" + std::to_string(strafeMin);
                    item.turnStr   = "64:-63";
                } else if (st->autoRangePreset == 7) {
                    item.runStr    = std::to_string(runMax) + ":" + std::to_string(runMin);
                    item.strafeStr = std::to_string(strafeMax) + ":" + std::to_string(strafeMin);
                    item.turnStr   = "127:-128";
                } else if (st->autoRangePreset == 8) {
                    int rLow = (std::max)(runMin, src.run - 1), rHigh = (std::min)(runMax, src.run + 1);
                    int sLow = (std::max)(strafeMin, src.strafe - 1), sHigh = (std::min)(strafeMax, src.strafe + 1);
                    item.runStr    = std::to_string((src.run == runMax) ? rHigh : rLow) + ":" + std::to_string((src.run == runMax) ? rLow : rHigh);
                    item.strafeStr = std::to_string((src.strafe == strafeMax) ? sHigh : sLow) + ":" + std::to_string((src.strafe == strafeMax) ? sLow : sHigh);
                    item.turnStr   = CalcAutoRangeStr(src.turn, 8, turnMin, turnMax);
                } else if (st->autoRangePreset == 9) {
                    item.runStr    = CalcAutoRangeStr(src.run, 1, runMin, runMax);
                    item.strafeStr = CalcAutoRangeStr(src.strafe, 1, strafeMin, strafeMax);
                    item.turnStr   = CalcAutoRangeStr(src.turn, 6, turnMin, turnMax);
                } else if (st->autoRangePreset == 10) {
                    int r = (std::max)(runMin, (std::min)(runMax, src.run));
                    int s = (std::max)(strafeMin, (std::min)(strafeMax, src.strafe));
                    item.runStr    = std::to_string(r);
                    item.strafeStr = std::to_string(s);
                    item.turnStr   = CalcAutoRangeStr(src.turn, 1, turnMin, turnMax);
                }
            }
            SyncSelectedTicFields();
        };
        dlg->AddWidget(applyBtn);

        const char* limitLabels[] = {"(Limit: None (Turbo))", "(Limit: Non-Turbo)", "(Limit: Stroller)"};
        int limIdx = (m_movementLimit >= 0 && m_movementLimit <= 2) ? m_movementLimit : 1;
        int limX = pad + preLblW + preCbW + appBtnW + 20;
        lynxui::Widget limLbl{};
        limLbl.type = lynxui::WidgetType::Label;
        limLbl.rect = {limX, y, (std::max)(80, rightEdge - limX), ctrlH};
        limLbl.text = limitLabels[limIdx];
        limLbl.hasCustomTextColor = true;
        limLbl.textColor = {165, 172, 185, 255};
        dlg->AddWidget(limLbl);
        y += ctrlH + 4;

        AddSeparator();

        // thread slider
        int thrLblW = static_cast<int>(std::lround(90 * fs));
        lynxui::Widget thrLbl{};
        thrLbl.type = lynxui::WidgetType::Label;
        thrLbl.rect = {pad, y, thrLblW, ctrlH};
        thrLbl.text = "CPU Threads:";
        dlg->AddWidget(thrLbl);

        lynxui::Widget thrSl{};
        thrSl.type = lynxui::WidgetType::Slider;
        thrSl.rect = {pad + thrLblW + 4, y, rightEdge - (pad + thrLblW + 4), ctrlH};
        thrSl.slider.minVal = 1;
        thrSl.slider.maxVal = maxThreads;
        thrSl.slider.value = st->numThreads;
        thrSl.slider.on_change = [st](int val) {
            st->numThreads = val;
        };
        dlg->AddWidget(thrSl);
        y += ctrlH + 8;
    }

    // bottom row
    {
        int startW = static_cast<int>(std::lround(120 * fs));
        int closeW = static_cast<int>(std::lround(90 * fs));

        lynxui::Widget startBtn{};
        startBtn.type = lynxui::WidgetType::Button;
        startBtn.rect = {pad, y, startW, ctrlH + 2};
        startBtn.text = "Start Search";
        startBtn.on_click = [this, st, dlgPtr](int) {
            if (!dlgPtr) return;
            if (st->tics.empty()) {
                st->statusMessage = "Add at least one tic first.";
                dlgPtr->SetWidgetText(st->statusLabelId, st->statusMessage);
                return;
            }

            int runMinLim    = (m_movementLimit == 0) ? -128 : -50;
            int runMaxLim    = (m_movementLimit == 0) ?  127 :  50;
            int strafeMinLim = (m_movementLimit == 0) ? -128 : (m_movementLimit == 1 ? -50 : 0);
            int strafeMaxLim = (m_movementLimit == 0) ?  127 : (m_movementLimit == 1 ?  50 : 0);

            std::vector<xdre::FastMoveTicSpec> specs;
            specs.reserve(st->tics.size());
            for (const auto& t : st->tics) {
                auto r  = ParseRangeSafe(t.runStr, runMinLim, runMaxLim);
                auto s  = ParseRangeSafe(t.strafeStr, strafeMinLim, strafeMaxLim);
                auto tu = ParseRangeSafe(t.turnStr, -128, 127);

                xdre::FastMoveTicSpec spec{};
                spec.ticNumber   = t.ticNumber;
                spec.runStart    = r.first;
                spec.runEnd      = r.second;
                spec.strafeStart = s.first;
                spec.strafeEnd   = s.second;
                spec.turnStart   = tu.first;
                spec.turnEnd     = tu.second;
                spec.buttons     = 0;
                specs.push_back(spec);
            }

            auto ConvertCheck = [](const FmCheckItem& src) -> xdre::FastMoveCheck {
                xdre::FastMoveCheck dst{};
                dst.active = src.active;
                dst.op     = src.op;
                dst.val    = ParseConditionVal(src.val);
                return dst;
            };

            xdre::FastMoveParams params{};
            params.targetTic  = st->targetTic;
            params.angleType  = st->angleType;
            params.numThreads = st->numThreads;
            params.speed      = ConvertCheck(st->chkSpeed);
            params.xPos       = ConvertCheck(st->chkX);
            params.yPos       = ConvertCheck(st->chkY);
            params.zPos       = ConvertCheck(st->chkZ);
            params.xMom       = ConvertCheck(st->chkMomX);
            params.yMom       = ConvertCheck(st->chkMomY);
            params.angle      = ConvertCheck(st->chkAngle);

            if (!params.speed.active && !params.xPos.active && !params.yPos.active &&
                !params.zPos.active && !params.xMom.active && !params.yMom.active && !params.angle.active) {
                params.speed.active = true;
                params.speed.op = 7; // default to max speed
            }

            xdre::FastMoveResult res = xdre::runFastMovementBruteForce(specs, params);
            st->resultDetails = res.summary;

            if (res.found) {
                st->statusMessage = "Got a cigar :)";

                int opts[28] = {0};
                xdre::getOptions(opts);
                bool isLongtics = (opts[27] != 0);
                int maxListIndex = static_cast<int>(xdre::getTiclistSize()) - 1;

                for (const auto& wc : res.winCmds) {
                    if (wc.frame < 0) continue;
                    int ticIdx = res.baseTic + wc.frame;
                    if (ticIdx < 0 || ticIdx > maxListIndex) continue;

                    int cur = static_cast<int>(xdre::getCurrentTic());
                    if (ticIdx != cur) {
                        xdre::seekDemo(ticIdx - cur);
                    }

                    xdre::run(static_cast<signed char>(wc.forwardmove));
                    xdre::strafe(static_cast<signed char>(wc.sidemove));
                    if (isLongtics) {
                        xdre::turn(static_cast<signed short>(wc.angleturn));
                    } else {
                        signed char turnUnits = static_cast<signed char>((wc.angleturn + 128) >> 8);
                        xdre::turn(static_cast<signed short>(turnUnits));
                    }
                }

                if (res.baseTic >= 0 && res.baseTic < static_cast<int>(m_ticMomentumValid.size())) {
                    std::fill(m_ticMomentumValid.begin() + res.baseTic, m_ticMomentumValid.end(), 0);
                }

                int destTic = (std::max)(res.baseTic, st->targetTic);
                int targetIdx = (std::min)(destTic, maxListIndex);
                int curTic = static_cast<int>(xdre::getCurrentTic());
                if (targetIdx >= 0 && targetIdx != curTic) {
                    xdre::seekDemo(targetIdx - curTic);
                }
                RefreshFromSimulation();
            } else {
                st->statusMessage = "No cigar, better luck next time.";
            }

            dlgPtr->SetWidgetText(st->statusLabelId, st->statusMessage);
            dlgPtr->SetLogText(st->logViewId, st->resultDetails);
        };
        dlg->AddWidget(startBtn);

        lynxui::Widget closeBtn{};
        closeBtn.type = lynxui::WidgetType::Button;
        closeBtn.rect = {pad + startW + 8, y, closeW, ctrlH + 2};
        closeBtn.text = "Close";
        closeBtn.on_click = [dlgPtr](int) {
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(closeBtn);

        int statusX = pad + startW + closeW + 18;
        lynxui::Widget statusLbl{};
        statusLbl.type = lynxui::WidgetType::Label;
        statusLbl.rect = {statusX, y, (std::max)(80, rightEdge - statusX), ctrlH + 2};
        statusLbl.text = st->statusMessage;
        st->statusLabelId = dlg->AddWidget(statusLbl);
        y += ctrlH + 6;

        AddSeparator();

        // bottom row 2
        lynxui::Widget logLbl{};
        logLbl.type = lynxui::WidgetType::Label;
        logLbl.rect = {pad, y, static_cast<int>(std::lround(100 * fs)), ctrlH};
        logLbl.text = "Results/Log:";
        dlg->AddWidget(logLbl);

        const int copyX = pad + static_cast<int>(std::lround(104 * fs));
        const int copyW = static_cast<int>(std::lround(82 * fs));
        lynxui::Widget copyBtn{};
        copyBtn.type = lynxui::WidgetType::Button;
        copyBtn.rect = {copyX, y, copyW, ctrlH};
        copyBtn.text = "Copy Log";
        copyBtn.on_click = [st](int) {
            if (!st->resultDetails.empty()) {
                lynxui::NativeWindow::SetClipboardText(st->resultDetails);
            }
        };
        dlg->AddWidget(copyBtn);

        const char* parityText = "Verify Parity (cl11)";
        const int parityW = dlg->MeasureText(parityText) + static_cast<int>(std::lround(22 * fs));
        lynxui::Widget parityBtn{};
        parityBtn.type = lynxui::WidgetType::Button;
        parityBtn.rect = {copyX + copyW + 8, y, parityW, ctrlH};
        parityBtn.text = parityText;
        parityBtn.on_click = [st, dlgPtr](int) {
            if (!dlgPtr) return;
            st->resultDetails = xdre::verifySimParity();
            st->statusMessage = (st->resultDetails.find("0-LSB PARITY PASS") != std::string::npos)
                ? "Parity check passed!" : "Parity check finished (see log).";
            dlgPtr->SetWidgetText(st->statusLabelId, st->statusMessage);
            dlgPtr->SetLogText(st->logViewId, st->resultDetails);
        };
        dlg->AddWidget(parityBtn);
        y += ctrlH + 5;

        // log box
        int logH = (std::max)(60, dlgH - y - pad);
        lynxui::Widget logView{};
        logView.type = lynxui::WidgetType::LogView;
        logView.rect = {pad, y, dlgW - pad * 2, logH};
        logView.logView.selectable = true;
        logView.logView.emptyPlaceholder = "Idle - awaiting search output...";
        st->logViewId = dlg->AddWidget(logView);
        if (!st->resultDetails.empty()) {
            dlg->SetLogText(st->logViewId, st->resultDetails);
        }
    }

    SyncSelectedTicFields();
    dlg->Show(true);
    m_dialogs[DialogId::FastMovementBruteforce] = std::move(dlg);
}
