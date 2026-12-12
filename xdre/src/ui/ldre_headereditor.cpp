/* LDRE: Header editor dialog
 * Author(s): ooferdww */

#include "ldre_mainwindow.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

static const int kAllowedComplevels[6] = {2, 3, 4, 9, 11, 21};

void LdreMainWindow::OpenHeaderEditorDialog() {
    auto dlg = std::make_unique<lynxui::NativeWindow>();
    const float fs = m_win.FontScale();
    const int dlgW = static_cast<int>(std::lround(360 * fs));
    const int dlgH = static_cast<int>(std::lround(390 * fs));

    if (!dlg->CreateRelativeTo(m_win, "Header Editor", dlgW, dlgH, 80, 80, false)) {
        return;
    }

    lynxui::NativeWindow* dlgPtr = dlg.get();

    struct HeaderEditState {
        std::array<int, 28> options{};
        int complevelIndex = 0;
        int p1ChkId = 0;
        int p2ChkId = 0;
        int p3ChkId = 0;
        int p4ChkId = 0;
    };

    auto st = std::make_shared<HeaderEditState>();
    xdre::getOptions(st->options.data());

    for (int i = 0; i < 6; ++i) {
        if (kAllowedComplevels[i] == st->options[0]) {
            st->complevelIndex = i;
            break;
        }
    }

    // enforce continuous player enabling
    if (!(st->options[9] & 1)) st->options[9] = 1;
    if (!(st->options[9] & 2)) st->options[9] &= ~(4 | 8);
    if (!(st->options[9] & 4)) st->options[9] &= ~8;

    const int pad    = static_cast<int>(std::lround(14 * fs));
    const int labelW = static_cast<int>(std::lround(105 * fs));
    const int ctrlW  = dlgW - pad * 2 - labelW - 6;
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

    // complevel
    {
        lynxui::Widget lbl{};
        lbl.type = lynxui::WidgetType::Label;
        lbl.rect = {pad, y, labelW, ctrlH};
        lbl.text = "Complevel";
        dlg->AddWidget(lbl);

        lynxui::Widget cb{};
        cb.type = lynxui::WidgetType::ComboBox;
        cb.rect = {pad + labelW + 6, y, ctrlW, ctrlH};
        cb.combo.items = {
            "2 - Doom v1.9",
            "3 - Ultimate Doom",
            "4 - Final Doom",
            "9 - Boom v2.02",
            "11 - MBF",
            "21 - MBF21"
        };
        cb.combo.selectedIndex = st->complevelIndex;
        cb.combo.on_select = [this, st](int idx, const std::string&) {
            if (idx >= 0 && idx < 6) {
                st->complevelIndex = idx;
                st->options[0] = kAllowedComplevels[idx];
                xdre::changeOptions(st->options.data());
                RefreshFromSimulation();
            }
        };
        dlg->AddWidget(cb);
        y += ctrlH + 6;
    }

    auto AddStepIntRow = [&](const char* labelText, size_t optIdx) {
        lynxui::Widget lbl{};
        lbl.type = lynxui::WidgetType::Label;
        lbl.rect = {pad, y, labelW, ctrlH};
        lbl.text = labelText;
        dlg->AddWidget(lbl);

        lynxui::Widget inp{};
        inp.type                   = lynxui::WidgetType::StepInput;
        inp.rect                   = {pad + labelW + 6, y, ctrlW, ctrlH};
        inp.input.digitsOnly       = true;
        inp.input.buffer           = std::to_string(st->options[optIdx]);
        inp.input.caret            = inp.input.buffer.size();
        inp.input.selAnchor        = inp.input.caret;
        inp.stepInput.dataType     = lynxui::StepDataType::Int;
        inp.stepInput.step         = 1.0;
        inp.input.on_change        = [st, optIdx](const std::string& cur) {
            if (cur.empty() || cur == "-") return;
            try {
                st->options[optIdx] = std::stoi(cur);
            } catch (...) {}
        };
        dlg->AddWidget(inp);
        y += ctrlH + 6;
    };

    // skill/ep/map
    AddStepIntRow("Skill", 1);
    AddStepIntRow("Episode", 2);
    AddStepIntRow("Map", 3);

    // game type
    {
        lynxui::Widget lbl{};
        lbl.type = lynxui::WidgetType::Label;
        lbl.rect = {pad, y, labelW, ctrlH};
        lbl.text = "Game Type";
        dlg->AddWidget(lbl);

        lynxui::Widget cb{};
        cb.type = lynxui::WidgetType::ComboBox;
        cb.rect = {pad + labelW + 6, y, ctrlW, ctrlH};
        cb.combo.items = {"0 - SP / Co-op", "1 - Deathmatch", "2 - Altdeath"};
        cb.combo.selectedIndex = (std::max)(0, (std::min)(2, st->options[4]));
        cb.combo.on_select = [st](int idx, const std::string&) {
            st->options[4] = idx;
        };
        dlg->AddWidget(cb);
        y += ctrlH + 6;
    }

    AddSeparator();

    // players
    {
        lynxui::Widget lbl{};
        lbl.type = lynxui::WidgetType::Label;
        lbl.rect = {pad, y, dlgW - pad * 2, rowH};
        lbl.text = "Players In Game:";
        dlg->AddWidget(lbl);
        y += rowH + 4;

        auto SyncPlayerWidgets = [st, dlgPtr]() {
            if (!dlgPtr) return;
            bool p2 = (st->options[9] & 2) != 0;
            bool p3 = (st->options[9] & 4) != 0;
            bool p4 = (st->options[9] & 8) != 0;

            if (auto* w2 = dlgPtr->FindWidget(st->p2ChkId)) {
                w2->checked = p2;
                dlgPtr->InvalidateRectRegion(w2->rect);
            }
            if (auto* w3 = dlgPtr->FindWidget(st->p3ChkId)) {
                w3->checked = p3;
                dlgPtr->InvalidateRectRegion(w3->rect);
            }
            dlgPtr->SetWidgetEnabled(st->p3ChkId, p2);

            if (auto* w4 = dlgPtr->FindWidget(st->p4ChkId)) {
                w4->checked = p4;
                dlgPtr->InvalidateRectRegion(w4->rect);
            }
            dlgPtr->SetWidgetEnabled(st->p4ChkId, p3);
        };

        const int pColW = (dlgW - pad * 2) / 4;

        lynxui::Widget p1{};
        p1.type    = lynxui::WidgetType::CheckBox;
        p1.rect    = {pad, y, pColW, ctrlH};
        p1.text    = "P1";
        p1.checked = true;
        p1.enabled = false;
        st->p1ChkId = dlg->AddWidget(p1);

        lynxui::Widget p2{};
        p2.type    = lynxui::WidgetType::CheckBox;
        p2.rect    = {pad + pColW, y, pColW, ctrlH};
        p2.text    = "P2";
        p2.checked = (st->options[9] & 2) != 0;
        p2.on_toggle = [st, SyncPlayerWidgets](int, bool val) {
            if (val) st->options[9] |= 2;
            else     st->options[9] &= ~(2 | 4 | 8);
            SyncPlayerWidgets();
        };
        st->p2ChkId = dlg->AddWidget(p2);

        lynxui::Widget p3{};
        p3.type    = lynxui::WidgetType::CheckBox;
        p3.rect    = {pad + pColW * 2, y, pColW, ctrlH};
        p3.text    = "P3";
        p3.checked = (st->options[9] & 4) != 0;
        p3.enabled = (st->options[9] & 2) != 0;
        p3.on_toggle = [st, SyncPlayerWidgets](int, bool val) {
            if (val && (st->options[9] & 2)) st->options[9] |= 4;
            else                             st->options[9] &= ~(4 | 8);
            SyncPlayerWidgets();
        };
        st->p3ChkId = dlg->AddWidget(p3);

        lynxui::Widget p4{};
        p4.type    = lynxui::WidgetType::CheckBox;
        p4.rect    = {pad + pColW * 3, y, pColW, ctrlH};
        p4.text    = "P4";
        p4.checked = (st->options[9] & 8) != 0;
        p4.enabled = (st->options[9] & 4) != 0;
        p4.on_toggle = [st, SyncPlayerWidgets](int, bool val) {
            if (val && (st->options[9] & 4)) st->options[9] |= 8;
            else                             st->options[9] &= ~8;
            SyncPlayerWidgets();
        };
        st->p4ChkId = dlg->AddWidget(p4);

        y += ctrlH + 6;
    }

    AddSeparator();

    // bool game flags
    {
        const int rightColW = static_cast<int>(std::lround(122 * fs));
        const int rightColX = dlgW - pad - rightColW;
        const int leftColW  = (std::max)(120, rightColX - pad - 8);

        auto AddBoolFlag = [&](const char* labelText, size_t optIdx, bool rightSide, int rowY) {
            lynxui::Widget chk{};
            chk.type    = lynxui::WidgetType::CheckBox;
            chk.rect    = {rightSide ? rightColX : pad, rowY, rightSide ? rightColW : leftColW, ctrlH};
            chk.text    = labelText;
            chk.checked = (st->options[optIdx] != 0);
            chk.on_toggle = [st, optIdx](int, bool val) {
                st->options[optIdx] = val ? 1 : 0;
            };
            dlg->AddWidget(chk);
        };

        AddBoolFlag("Respawning Monsters", 5, false, y);
        AddBoolFlag("Fast Monsters", 6, true, y);
        y += ctrlH + 4;

        AddBoolFlag("No Monsters", 7, false, y);
        AddBoolFlag("Longtics", 27, true, y);
        y += ctrlH + 6;
    }

    AddSeparator();

    // rng seed
    AddStepIntRow("RNG Seed", 16);

    AddSeparator();

    // bottom row
    {
        lynxui::Widget applyBtn{};
        applyBtn.type = lynxui::WidgetType::Button;
        applyBtn.rect = {pad, y, static_cast<int>(std::lround(135 * fs)), ctrlH + 2};
        applyBtn.text = "Apply Options";
        applyBtn.on_click = [this, st, dlgPtr](int) {
            xdre::changeOptions(st->options.data());
            RefreshFromSimulation();
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(applyBtn);

        lynxui::Widget closeBtn{};
        closeBtn.type = lynxui::WidgetType::Button;
        closeBtn.rect = {pad + static_cast<int>(std::lround(147 * fs)), y, static_cast<int>(std::lround(115 * fs)), ctrlH + 2};
        closeBtn.text = "Close";
        closeBtn.on_click = [dlgPtr](int) {
            if (dlgPtr) dlgPtr->Close();
        };
        dlg->AddWidget(closeBtn);
    }

    dlg->Show(true);
    m_dialogs[DialogId::Header] = std::move(dlg);
}
