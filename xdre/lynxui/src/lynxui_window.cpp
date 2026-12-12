/* lynxui: Window functions
 * Author(s): ooferdww */

#include "lynxui_window.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace lynxui {

static float ClampFontScale(float s) {
    return (std::max)(0.5f, (std::min)(3.0f, s));
}

static Rect UnionRect(const Rect& a, const Rect& b) {
    if (a.Empty()) return b;
    if (b.Empty()) return a;
    int nx = (std::min)(a.x, b.x);
    int ny = (std::min)(a.y, b.y);
    int nr = (std::max)(a.x + a.w, b.x + b.w);
    int nb = (std::max)(a.y + a.h, b.y + b.h);
    return {nx, ny, nr - nx, nb - ny};
}

void Window::ClearModalLinks() {
    if (m_modalChild) {
        m_modalChild->m_modalParent = nullptr;
        m_modalChild = nullptr;
    }
    if (m_modalParent) {
        Window* parent = m_modalParent;
        m_modalParent = nullptr;
        if (parent->m_modalChild == this) {
            parent->m_modalChild = nullptr;
            parent->OnModalBlockedChanged(false);
        }
    }
}

Window::~Window() {
    ClearModalLinks();
}

void Window::SetModalChild(Window* child) {
    if (m_modalChild == child) return;

    if (m_modalChild) {
        m_modalChild->m_modalParent = nullptr;
        m_modalChild = nullptr;
    }

    if (child && child != this) {
        if (child->m_modalParent && child->m_modalParent != this) {
            child->m_modalParent->SetModalChild(nullptr);
        }
        m_modalChild = child;
        child->m_modalParent = this;

        // clear any active hover/press/focus/repeat state on the blocked parent
        CloseAllPopups();
        CancelStepRepeat();
        HandleMouseLeave();
        SetFocus(0);
        m_pressedId = 0;
        OnModalBlockedChanged(true);
    } else {
        OnModalBlockedChanged(false);
    }
}

bool Window::IsBlockedByModalChild() const {
    return m_modalChild != nullptr;
}

float Window::EffectiveFontScale(const Widget& w) const {
    return (w.fontScale > 0.0f) ? ClampFontScale(w.fontScale) : m_fontScale;
}

int Window::MeasureText(const std::string& text, float fontScale) {
    float fs = (fontScale > 0.0f) ? ClampFontScale(fontScale) : m_fontScale;
    if (TextPainter* tp = GetTextPainter()) {
        return tp->MeasureTextWidth(text, fs);
    }
    return static_cast<int>(std::lround(text.size() * 7.0f * fs));
}

void Window::ApplyWidgetMetrics(Widget& w) {
    TextPainter* tp = GetTextPainter();
    float fs = EffectiveFontScale(w);
    int lineH = tp ? tp->LineHeight(fs) : static_cast<int>(std::lround(16.0f * fs));

    if (w.rect.w == 0) w.autoWidth = true;
    if (w.rect.h == 0) w.autoHeight = true;

    switch (w.type) {
        case WidgetType::Label:
        case WidgetType::Button: {
            if (w.autoWidth && tp) {
                w.rect.w = (std::max)(w.minWidth, tp->MeasureTextWidth(w.text, fs) + w.paddingX * 2);
            }
            if (w.autoHeight) {
                w.rect.h = (std::max)(w.minHeight, lineH + w.paddingY * 2);
            }
            break;
        }
        case WidgetType::CheckBox: {
            int boxSize = (std::max)(12, static_cast<int>(std::lround(lineH * 0.85f)));
            if (w.autoWidth && tp) {
                w.rect.w = (std::max)(w.minWidth, boxSize + 8 + tp->MeasureTextWidth(w.text, fs) + w.paddingX);
            }
            if (w.autoHeight) {
                w.rect.h = (std::max)(w.minHeight, (std::max)(boxSize, lineH) + w.paddingY * 2);
            }
            break;
        }
        case WidgetType::TextInput:
        case WidgetType::StepInput: {
            if (w.autoHeight) {
                w.rect.h = (std::max)(w.minHeight, lineH + w.paddingY * 2);
            }
            break;
        }
        case WidgetType::ComboBox: {
            w.combo.itemHeight = lineH + w.paddingY * 2;
            if (w.autoWidth && tp) {
                int maxW = 40;
                for (const auto& it : w.combo.items) {
                    maxW = (std::max)(maxW, tp->MeasureTextWidth(it, fs));
                }
                w.rect.w = (std::max)(w.minWidth, maxW + w.paddingX * 2 + 22);
            }
            if (w.autoHeight) {
                w.rect.h = (std::max)(w.minHeight, lineH + w.paddingY * 2);
            }
            break;
        }
        case WidgetType::CollapsingHeader: {
            if (w.autoHeight) {
                w.rect.h = (std::max)(w.minHeight, lineH + w.paddingY * 2);
            }
            break;
        }
        case WidgetType::MenuBar: {
            w.menuBar.itemHeight = lineH + w.paddingY * 2;
            if (w.autoHeight) {
                w.rect.h = (std::max)(w.minHeight, lineH + w.paddingY * 2);
            }
            int curX = w.rect.x + 4;
            for (auto& m : w.menuBar.menus) {
                int tw = tp ? tp->MeasureTextWidth(m.title, fs) : static_cast<int>(m.title.size() * 8 * fs);
                int mw = tw + 18;
                m.headerRect = {curX, w.rect.y, mw, w.rect.h};
                curX += mw + 2;

                int maxW = static_cast<int>(std::lround(140 * fs));
                for (const auto& e : m.entries) {
                    if (e.separator) continue;
                    int lw = tp ? tp->MeasureTextWidth(e.label, fs) : static_cast<int>(e.label.size() * 8 * fs);
                    int sw = 0;
                    if (!e.shortcut.empty()) {
                        sw = (tp ? tp->MeasureTextWidth(e.shortcut, fs) : static_cast<int>(e.shortcut.size() * 8 * fs)) + 24;
                    }
                    maxW = (std::max)(maxW, lw + sw + 24);
                }
                m.popupWidth = maxW;
            }
            break;
        }
        case WidgetType::TabBar: {
            if (w.autoHeight) {
                w.rect.h = (std::max)(w.minHeight, lineH + w.paddingY * 2 + 2);
            }
            int curX = w.rect.x;
            for (auto& tab : w.tabBar.tabs) {
                int tw = tp ? tp->MeasureTextWidth(tab.title, fs) : static_cast<int>(tab.title.size() * 7 * fs);
                int tabW = tw + w.tabBar.tabPaddingX * 2;
                tab.tabRect = {curX, w.rect.y, tabW, w.rect.h};
                curX += tabW + w.tabBar.tabGap;
            }
            break;
        }
        case WidgetType::ListBox: {
            auto& lb = w.listBox;
            lb.rowHeight    = (std::max)(12, lineH + lb.rowPaddingY * 2);
            lb.headerHeight = lb.showHeader ? (std::max)(14, lineH + lb.headerPaddingY * 2) : 0;
            if (!lb.showIndexColumn) {
                lb.indexColWidth = 0;
            } else if (lb.autoColumnWidth && tp) {
                int digits = 5;
                int maxIdx = (std::max)(0, lb.totalRows - 1);
                int actualDigits = 1;
                for (int v = maxIdx; v >= 10; v /= 10) {
                    ++actualDigits;
                }
                if (actualDigits > digits) {
                    digits = actualDigits;
                }
                std::string sampleDigits(static_cast<size_t>(digits), '9');
                int hdrW = tp->MeasureTextWidth(lb.indexHeader, fs);
                int numW = tp->MeasureTextWidth(sampleDigits, fs);
                lb.indexColWidth = (std::max)(lb.minIndexColWidth, (std::max)(hdrW, numW) + lb.colPaddingX * 2);
            }
            ClampListBoxScroll(w);
            break;
        }
        case WidgetType::LogView: {
            w.logView.lineHeight = (std::max)(12, lineH + 2);
            ClampLogViewScroll(w);
            break;
        }
        case WidgetType::Slider: {
            if (w.autoHeight) {
                w.rect.h = (std::max)(w.minHeight, lineH + w.paddingY * 2);
            }
            if (w.slider.maxVal < w.slider.minVal) w.slider.maxVal = w.slider.minVal;
            w.slider.value = (std::max)(w.slider.minVal, (std::min)(w.slider.maxVal, w.slider.value));
            break;
        }
        case WidgetType::Separator: {
            if (w.autoHeight) {
                w.rect.h = (std::max)(1, w.minHeight);
            }
            break;
        }
        case WidgetType::Table: {
            w.table.headerHeight = (std::max)(15, lineH + 4);
            w.table.rowHeight    = (std::max)(13, lineH + 3);
            if (w.autoHeight) {
                w.rect.h = w.table.headerHeight + static_cast<int>(w.table.rows.size()) * w.table.rowHeight;
            }
            break;
        }
        default:
            break;
    }
}

void Window::RecomputeAllMetrics() {
    for (auto& w : m_widgets) {
        ApplyWidgetMetrics(w);
        if (w.type == WidgetType::ListBox && w.listBox.followCurrent) {
            EnsureListBoxRowVisible(w, w.listBox.currentRow);
        }
    }
}

void Window::SetFontScale(float scale) {
    float clamped = ClampFontScale(scale);
    if (std::fabs(clamped - m_fontScale) < 0.001f) return;
    m_fontScale = clamped;
    RecomputeAllMetrics();
    InvalidateAll();
}

void Window::SetWidgetFontScale(int id, float scale) {
    Widget* w = FindWidget(id);
    if (!w) return;
    float next = (scale > 0.0f) ? ClampFontScale(scale) : 0.0f;
    if (std::fabs(next - w->fontScale) < 0.001f) return;
    Rect oldR = w->rect;
    w->fontScale = next;
    ApplyWidgetMetrics(*w);
    InvalidateRectRegion(UnionRect(oldR, w->rect));
}

int Window::AddWidget(Widget w) {
    w.id = m_nextId++;
    ApplyWidgetMetrics(w);
    Rect r = w.rect;
    m_widgets.push_back(std::move(w));
    InvalidateRectRegion(r);
    return m_nextId - 1;
}

Widget* Window::FindWidget(int id) {
    if (id <= 0) return nullptr;
    for (auto& w : m_widgets) {
        if (w.id == id) return &w;
    }
    return nullptr;
}

const Widget* Window::FindWidget(int id) const {
    if (id <= 0) return nullptr;
    for (const auto& w : m_widgets) {
        if (w.id == id) return &w;
    }
    return nullptr;
}

void Window::SetWidgetText(int id, const std::string& text, Color* overrideColor) {
    Widget* w = FindWidget(id);
    if (!w) return;
    bool colorChanged = false;
    if (overrideColor) {
        if (!w->hasCustomTextColor ||
            w->textColor.r != overrideColor->r ||
            w->textColor.g != overrideColor->g ||
            w->textColor.b != overrideColor->b) {
            w->textColor = *overrideColor;
            w->hasCustomTextColor = true;
            colorChanged = true;
        }
    } else if (w->hasCustomTextColor) {
        w->hasCustomTextColor = false;
        colorChanged = true;
    }

    if (w->text == text && !colorChanged) return;
    Rect oldR = w->rect;
    w->text = text;
    if (w->autoWidth) ApplyWidgetMetrics(*w);
    InvalidateRectRegion(UnionRect(oldR, w->rect));
}

void Window::SetTableCell(int id, int row, int col, const std::string& text, Color* overrideColor) {
    Widget* w = FindWidget(id);
    if (!w || w->type != WidgetType::Table) return;
    if (row < 0 || row >= static_cast<int>(w->table.rows.size())) return;
    if (col < 0 || col >= static_cast<int>(w->table.rows[row].size())) return;

    auto& cell = w->table.rows[row][col];
    bool colorChanged = false;
    if (overrideColor) {
        if (!cell.hasCustomColor ||
            cell.color.r != overrideColor->r ||
            cell.color.g != overrideColor->g ||
            cell.color.b != overrideColor->b) {
            cell.color = *overrideColor;
            cell.hasCustomColor = true;
            colorChanged = true;
        }
    } else if (cell.hasCustomColor) {
        cell.hasCustomColor = false;
        colorChanged = true;
    }

    if (cell.text == text && !colorChanged) return;
    cell.text = text;

    int rowY = w->rect.y + w->table.headerHeight + row * w->table.rowHeight;
    InvalidateRectRegion({w->rect.x, rowY, w->rect.w, w->table.rowHeight});
}

void Window::SetWidgetVisible(int id, bool visible) {
    Widget* w = FindWidget(id);
    if (!w || w->visible == visible) return;
    w->visible = visible;
    if (!visible) {
        w->hovered = false;
        w->pressed = false;
        w->focused = false;
        if (w->type == WidgetType::ComboBox && w->combo.open) {
            Rect pop = GetComboPopupRect(*w);
            w->combo.open = false;
            InvalidateRectRegion(pop);
        }
        if (m_hoveredId == id) { m_hoveredId = 0; UpdateHoverCursor(); }
        if (m_pressedId == id) { m_pressedId = 0; }
        if (m_focusedId == id) { m_focusedId = 0; }
    }
    InvalidateRectRegion(w->rect);
}

void Window::SetWidgetRect(int id, const Rect& r) {
    Widget* w = FindWidget(id);
    if (!w) return;
    Rect oldR = w->rect;
    w->rect = r;
    ApplyWidgetMetrics(*w);
    InvalidateRectRegion(UnionRect(oldR, w->rect));
}

void Window::SetWidgetSize(int id, int width, int height) {
    Widget* w = FindWidget(id);
    if (!w) return;
    Rect oldR = w->rect;
    w->autoWidth = (width == 0);
    w->autoHeight = (height == 0);
    w->rect.w = width;
    w->rect.h = height;
    ApplyWidgetMetrics(*w);
    InvalidateRectRegion(UnionRect(oldR, w->rect));
}

void Window::SetListBoxColumnWidth(int id, int colWidth) {
    Widget* w = FindWidget(id);
    if (!w || w->type != WidgetType::ListBox) return;
    w->listBox.autoColumnWidth = (colWidth <= 0);
    if (colWidth > 0) w->listBox.indexColWidth = colWidth;
    else ApplyWidgetMetrics(*w);
    InvalidateRectRegion(w->rect);
}

void Window::SetListBoxRowHeight(int id, int rowHeight) {
    Widget* w = FindWidget(id);
    if (!w || w->type != WidgetType::ListBox || rowHeight <= 0) return;
    w->listBox.rowHeight = rowHeight;
    ClampListBoxScroll(*w);
    InvalidateRectRegion(w->rect);
}

void Window::SetListBoxScrollbar(int id, bool visible, int width, int wheelScrollRows) {
    Widget* w = FindWidget(id);
    if (!w || w->type != WidgetType::ListBox) return;
    w->listBox.scrollbarVisible = visible;
    w->listBox.scrollbarWidth = (std::max)(6, (std::min)(40, width));
    w->listBox.scrollbarWheelScrollRows = (std::max)(1, wheelScrollRows);
    if (!visible) {
        w->listBox.draggingScrollbar = false;
    }
    InvalidateRectRegion(w->rect);
}

void Window::SetLogText(int id, const std::string& text) {
    Widget* w = FindWidget(id);
    if (!w || w->type != WidgetType::LogView) return;
    w->logView.lines.clear();
    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find('\n', start);
        std::string line = (nl == std::string::npos) ? text.substr(start) : text.substr(start, nl - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (nl != std::string::npos || !line.empty()) {
            w->logView.lines.push_back(std::move(line));
        }
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    w->logView.scrollLine = 0;
    w->logView.draggingSelection = false;
    w->logView.selAnchorLine = -1;
    w->logView.selAnchorCol = 0;
    w->logView.selCaretLine = -1;
    w->logView.selCaretCol = 0;
    ClampLogViewScroll(*w);
    InvalidateRectRegion(w->rect);
}

void Window::SetSliderValue(int id, int value) {
    Widget* w = FindWidget(id);
    if (!w || w->type != WidgetType::Slider) return;
    int clamped = (std::max)(w->slider.minVal, (std::min)(w->slider.maxVal, value));
    if (w->slider.value == clamped) return;
    w->slider.value = clamped;
    InvalidateRectRegion(w->rect);
}

void Window::SetProgressBar(int id, float progress) {
    Widget* w = FindWidget(id);
    if (!w || w->type != WidgetType::ProgressBar) return;
    float clamped = (std::max)(0.0f, (std::min)(1.0f, progress));
    if (std::fabs(w->progress - clamped) < 0.001f) return;
    w->progress = clamped;
    InvalidateRectRegion(w->rect);
}

void Window::SetWidgetEnabled(int id, bool enabled) {
    Widget* w = FindWidget(id);
    if (!w || w->enabled == enabled) return;
    w->enabled = enabled;
    if (!enabled) {
        bool wasRepeating = (w->type == WidgetType::StepInput && w->stepInput.pressedPart != 0);
        w->hovered = false;
        w->pressed = false;
        w->focused = false;
        w->input.draggingSelection = false;
        w->stepInput.hoveredPart = 0;
        w->stepInput.pressedPart = 0;
        w->stepInput.repeating = false;
        w->stepInput.repeatDir = 0;
        w->stepInput.holdElapsedSec = 0.0;
        w->stepInput.repeatAccumSec = 0.0;
        if (m_hoveredId == id) { m_hoveredId = 0; UpdateHoverCursor(); }
        if (m_pressedId == id) { m_pressedId = 0; }
        if (m_focusedId == id) { m_focusedId = 0; }
        if (wasRepeating && !HasActiveStepRepeat()) {
            OnStepRepeatActiveChanged(false);
        }
    }
    InvalidateRectRegion(w->rect);
}

bool Window::HasActiveStepRepeat() const {
    for (const auto& w : m_widgets) {
        if (w.type == WidgetType::StepInput &&
            w.enabled &&
            IsWidgetEffectivelyVisible(w) &&
            w.stepInput.pressedPart != 0 &&
            w.stepInput.repeatDir != 0) {
            return true;
        }
    }
    return false;
}

void Window::CancelStepRepeat() {
    bool anyCleared = false;
    for (auto& w : m_widgets) {
        if (w.type == WidgetType::StepInput &&
            (w.stepInput.pressedPart != 0 || w.stepInput.repeatDir != 0 || w.stepInput.repeating)) {
            w.pressed = false;
            w.stepInput.pressedPart = 0;
            w.stepInput.repeating = false;
            w.stepInput.repeatDir = 0;
            w.stepInput.holdElapsedSec = 0.0;
            w.stepInput.repeatAccumSec = 0.0;
            InvalidateRectRegion(w.rect);
            anyCleared = true;
        }
    }
    if (anyCleared) {
        OnStepRepeatActiveChanged(false);
    }
}

Rect Window::GetStepMinusRect(const Widget& w) const {
    int bw = (std::max)(16, static_cast<int>(std::lround(w.stepInput.buttonWidth * EffectiveFontScale(w))));
    if (w.rect.w < bw * 2 + 12) return {};
    return {w.rect.x + w.rect.w - bw * 2, w.rect.y, bw, w.rect.h};
}

Rect Window::GetStepPlusRect(const Widget& w) const {
    int bw = (std::max)(16, static_cast<int>(std::lround(w.stepInput.buttonWidth * EffectiveFontScale(w))));
    if (w.rect.w < bw * 2 + 12) return {};
    return {w.rect.x + w.rect.w - bw, w.rect.y, bw, w.rect.h};
}

Rect Window::GetStepTextRect(const Widget& w) const {
    int bw = (std::max)(16, static_cast<int>(std::lround(w.stepInput.buttonWidth * EffectiveFontScale(w))));
    int textW = (std::max)(12, w.rect.w - bw * 2);
    return {w.rect.x, w.rect.y, textW, w.rect.h};
}

void Window::ApplyStepDelta(Widget& w, int direction) {
    auto& st = w.stepInput;
    auto& in = w.input;

    if (st.dataType == StepDataType::Int) {
        long long cur = 0;
        if (!in.buffer.empty() && in.buffer != "-") {
            try { cur = std::stoll(in.buffer); } catch (...) { cur = 0; }
        }
        long long stepAmt = static_cast<long long>(std::llround(st.step));
        if (stepAmt == 0) stepAmt = (st.step >= 0.0) ? 1 : -1;
        long long next = cur + static_cast<long long>(direction) * stepAmt;
        if (st.hasMin) next = (std::max)(static_cast<long long>(std::llround(st.minVal)), next);
        if (st.hasMax) next = (std::min)(static_cast<long long>(std::llround(st.maxVal)), next);
        in.buffer = std::to_string(next);
    } else {
        int prec = (std::max)(0, (std::min)(8, st.precision));
        double scale = 1.0;
        for (int i = 0; i < prec; ++i) scale *= 10.0;

        double cur = 0.0;
        if (!in.buffer.empty() && in.buffer != "-" && in.buffer != "." && in.buffer != "-.") {
            try { cur = std::stod(in.buffer); } catch (...) { cur = 0.0; }
        }

        // quantize to integer ticks at 10^prec to prevent floating-point drift (e.g. 0.00000001)
        long long curTicks  = static_cast<long long>(std::llround(cur * scale));
        long long stepTicks = static_cast<long long>(std::llround(st.step * scale));
        if (stepTicks == 0 && st.step != 0.0) stepTicks = (st.step > 0.0) ? 1 : -1;

        long long nextTicks = curTicks + static_cast<long long>(direction) * stepTicks;
        if (st.hasMin) {
            long long minTicks = static_cast<long long>(std::llround(st.minVal * scale));
            nextTicks = (std::max)(minTicks, nextTicks);
        }
        if (st.hasMax) {
            long long maxTicks = static_cast<long long>(std::llround(st.maxVal * scale));
            nextTicks = (std::min)(maxTicks, nextTicks);
        }

        double cleanVal = static_cast<double>(nextTicks) / scale;
        if (nextTicks == 0) cleanVal = 0.0; // avoid "-0.00"
        char fmt[16], numBuf[64];
        std::snprintf(fmt, sizeof(fmt), "%%.%df", prec);
        std::snprintf(numBuf, sizeof(numBuf), fmt, cleanVal);
        in.buffer = numBuf;
    }

    in.caret = in.buffer.size();
    in.selAnchor = in.caret;
    InvalidateRectRegion(w.rect);

    if (in.on_change) {
        auto cb = in.on_change;
        std::string cur = in.buffer;
        Defer([cb, cur]() { cb(cur); });
    }
}

void Window::PollStepRepeat(double dtSec) {
    if (dtSec <= 0.0) return;
    static constexpr double kHoldDelaySec    = 0.5;  // 0.5s wait before entering repeat loop
    static constexpr double kRepeatInterval = 0.05; // 20 changes/sec (50ms/step)

    bool anyTriggered = false;
    for (auto& w : m_widgets) {
        if (w.type != WidgetType::StepInput) continue;
        auto& st = w.stepInput;
        if (!w.enabled || !IsWidgetEffectivelyVisible(w) || st.pressedPart == 0 || st.repeatDir == 0) {
            st.repeating = false;
            st.repeatDir = 0;
            st.holdElapsedSec = 0.0;
            st.repeatAccumSec = 0.0;
            continue;
        }

        // only continue repeating while pointer is still over the held button
        Rect btnRect = (st.pressedPart == 1) ? GetStepMinusRect(w) : GetStepPlusRect(w);
        if (st.hoveredPart != st.pressedPart || btnRect.Empty()) {
            st.repeatAccumSec = 0.0;
            continue;
        }

        st.holdElapsedSec += dtSec;
        if (st.holdElapsedSec < kHoldDelaySec) {
            continue;
        }

        st.repeating = true;
        st.repeatAccumSec += dtSec;
        while (st.repeatAccumSec >= kRepeatInterval) {
            st.repeatAccumSec -= kRepeatInterval;
            ApplyStepDelta(w, st.repeatDir);
            anyTriggered = true;
        }
    }

    if (anyTriggered) {
        FlushDeferred();
    }
}

void Window::NormalizeStepInput(Widget& w) {
    if (w.type != WidgetType::StepInput) return;
    auto& st = w.stepInput;
    auto& in = w.input;
    std::string before = in.buffer;

    if (st.dataType == StepDataType::Int) {
        long long val = st.hasMin ? static_cast<long long>(std::llround(st.minVal)) : 0;
        if (!in.buffer.empty() && in.buffer != "-") {
            try {
                val = std::stoll(in.buffer);
            } catch (...) {
                val = st.hasMin ? static_cast<long long>(std::llround(st.minVal)) : 0;
            }
        }
        if (st.hasMin) val = (std::max)(static_cast<long long>(std::llround(st.minVal)), val);
        if (st.hasMax) val = (std::min)(static_cast<long long>(std::llround(st.maxVal)), val);
        in.buffer = std::to_string(val);
    } else {
        int prec = (std::max)(0, (std::min)(8, st.precision));
        double scale = 1.0;
        for (int i = 0; i < prec; ++i) scale *= 10.0;

        double val = st.hasMin ? st.minVal : 0.0;
        if (!in.buffer.empty() && in.buffer != "-" && in.buffer != "." && in.buffer != "-.") {
            try {
                val = std::stod(in.buffer);
            } catch (...) {
                val = st.hasMin ? st.minVal : 0.0;
            }
        }
        long long ticks = static_cast<long long>(std::llround(val * scale));
        if (st.hasMin) {
            long long minTicks = static_cast<long long>(std::llround(st.minVal * scale));
            ticks = (std::max)(minTicks, ticks);
        }
        if (st.hasMax) {
            long long maxTicks = static_cast<long long>(std::llround(st.maxVal * scale));
            ticks = (std::min)(maxTicks, ticks);
        }
        double cleanVal = (ticks == 0) ? 0.0 : (static_cast<double>(ticks) / scale);
        char fmt[16], numBuf[64];
        std::snprintf(fmt, sizeof(fmt), "%%.%df", prec);
        std::snprintf(numBuf, sizeof(numBuf), fmt, cleanVal);
        in.buffer = numBuf;
    }

    in.caret = in.buffer.size();
    in.selAnchor = in.caret;
    InvalidateRectRegion(w.rect);

    if (in.buffer != before && in.on_change) {
        auto cb = in.on_change;
        std::string cur = in.buffer;
        Defer([cb, cur]() { cb(cur); });
    }
}

bool Window::IsWidgetEffectivelyVisible(const Widget& w) const {
    if (!w.visible) return false;
    if (w.parentTabBarId > 0) {
        const Widget* tb = FindWidget(w.parentTabBarId);
        if (!tb || tb->type != WidgetType::TabBar) return false;
        if (tb->tabBar.selectedIndex != w.parentTabIndex) return false;
        if (!IsWidgetEffectivelyVisible(*tb)) return false;
    }
    return true;
}

void Window::BindTabChild(int tabBarId, int tabIndex, int childWidgetId) {
    Widget* tb = FindWidget(tabBarId);
    Widget* child = FindWidget(childWidgetId);
    if (!tb || tb->type != WidgetType::TabBar || !child) return;
    if (tabIndex < 0 || tabIndex >= static_cast<int>(tb->tabBar.tabs.size())) return;

    child->parentTabBarId = tabBarId;
    child->parentTabIndex = tabIndex;
    tb->tabBar.tabs[tabIndex].childWidgetIds.push_back(childWidgetId);
    InvalidateRectRegion(child->rect);
}

void Window::SetSelectedTab(int tabBarId, int tabIndex) {
    Widget* w = FindWidget(tabBarId);
    if (!w || w->type != WidgetType::TabBar) return;
    if (tabIndex < 0 || tabIndex >= static_cast<int>(w->tabBar.tabs.size())) return;
    if (w->tabBar.selectedIndex == tabIndex) return;

    w->tabBar.selectedIndex = tabIndex;

    // clean up transient interaction/popup states for widgets now hidden by tab switch
    for (auto& cw : m_widgets) {
        if (cw.parentTabBarId != tabBarId) continue;
        bool nowActive = IsWidgetEffectivelyVisible(cw);
        if (!nowActive) {
            cw.hovered = false;
            cw.pressed = false;
            cw.focused = false;
            if (cw.type == WidgetType::ComboBox && cw.combo.open) {
                Rect pop = GetComboPopupRect(cw);
                cw.combo.open = false;
                InvalidateRectRegion(pop);
            }
            if (m_hoveredId == cw.id) { m_hoveredId = 0; UpdateHoverCursor(); }
            if (m_pressedId == cw.id) { m_pressedId = 0; }
            if (m_focusedId == cw.id) { m_focusedId = 0; }
        }
        if (cw.visible) {
            InvalidateRectRegion(cw.rect);
        }
    }

    if (!HasActiveStepRepeat()) {
        OnStepRepeatActiveChanged(false);
    }

    InvalidateRectRegion(w->rect);
}

void Window::SetFocus(int id) {
    if (m_focusedId == id) return;
    if (Widget* oldW = FindWidget(m_focusedId)) {
        oldW->focused = false;
        if (oldW->type == WidgetType::StepInput) {
            NormalizeStepInput(*oldW);
        }
        InvalidateRectRegion(oldW->rect);
    }
    m_focusedId = id;
    if (Widget* newW = FindWidget(m_focusedId)) {
        newW->focused = true;
        InvalidateRectRegion(newW->rect);
    }
}

void Window::CloseAllPopups() {
    for (auto& w : m_widgets) {
        if (w.type == WidgetType::ComboBox && w.combo.open) {
            Rect pop = GetComboPopupRect(w);
            w.combo.open = false;
            w.combo.hoveredItem = -1;
            InvalidateRectRegion(UnionRect(w.rect, pop));
        } else if (w.type == WidgetType::MenuBar && w.menuBar.openMenuIndex >= 0) {
            Rect pop = GetMenuPopupRect(w, w.menuBar.openMenuIndex);
            w.menuBar.openMenuIndex = -1;
            w.menuBar.hoveredItemIndex = -1;
            InvalidateRectRegion(UnionRect(w.rect, pop));
        }
    }
}

int Window::GetComboVisibleCount(const Widget& w) const {
    if (w.type != WidgetType::ComboBox || w.combo.items.empty()) return 0;
    int total = static_cast<int>(w.combo.items.size());
    int cap = (std::max)(1, w.combo.maxVisibleItems);
    int vis = (std::min)(total, cap);

    int clientH = GetClientHeight();
    if (clientH > 0 && w.combo.itemHeight > 0) {
        int spaceBelow = (std::max)(0, clientH - (w.rect.y + w.rect.h) - 2);
        int spaceAbove = (std::max)(0, w.rect.y - 2);
        int bestSpace = (std::max)(spaceBelow, spaceAbove);
        int maxFit = (std::max)(1, bestSpace / w.combo.itemHeight);
        vis = (std::min)(vis, maxFit);
    }
    return vis;
}

Rect Window::GetComboPopupRect(const Widget& w) const {
    if (w.type != WidgetType::ComboBox || w.combo.items.empty()) return {};
    int vis = GetComboVisibleCount(w);
    int h = vis * w.combo.itemHeight;
    int y = w.rect.y + w.rect.h;
    int clientH = GetClientHeight();
    if (clientH > 0 && (y + h) > clientH) {
        int spaceBelow = clientH - (w.rect.y + w.rect.h);
        int spaceAbove = w.rect.y;
        if (spaceAbove > spaceBelow) {
            y = (std::max)(0, w.rect.y - h);
        }
    }
    return {w.rect.x, y, w.rect.w, h};
}

Rect Window::GetMenuPopupRect(const Widget& w, int menuIndex) const {
    if (w.type != WidgetType::MenuBar || menuIndex < 0 || menuIndex >= static_cast<int>(w.menuBar.menus.size())) {
        return {};
    }
    const auto& menu = w.menuBar.menus[menuIndex];
    if (menu.entries.empty()) return {};
    int totalH = 0;
    for (const auto& e : menu.entries) {
        totalH += e.separator ? 7 : w.menuBar.itemHeight;
    }
    return {menu.headerRect.x, w.rect.y + w.rect.h, (std::max)(140, menu.popupWidth), totalH};
}

void Window::ClampListBoxScroll(Widget& w) {
    auto& lb = w.listBox;
    int bodyH = (std::max)(1, w.rect.h - lb.headerHeight);
    int visibleRows = (std::max)(1, bodyH / (std::max)(1, lb.rowHeight));
    int maxScroll = (std::max)(0, lb.totalRows - visibleRows);
    lb.scrollRow = (std::max)(0, (std::min)(lb.scrollRow, maxScroll));
}

void Window::EnsureListBoxRowVisible(Widget& w, int row) {
    auto& lb = w.listBox;
    if (lb.totalRows <= 0) {
        lb.scrollRow = 0;
        return;
    }
    row = (std::max)(0, (std::min)(row, lb.totalRows - 1));
    int bodyH = (std::max)(1, w.rect.h - lb.headerHeight);
    int visibleRows = (std::max)(1, bodyH / (std::max)(1, lb.rowHeight));
    lb.scrollRow = row - (visibleRows / 2);
    ClampListBoxScroll(w);
}

Rect Window::GetListBoxTrackRect(const Widget& w) const {
    const auto& lb = w.listBox;
    if (!lb.scrollbarVisible) return {};
    int sbW = (std::max)(6, static_cast<int>(std::lround(lb.scrollbarWidth * EffectiveFontScale(w))));
    int bodyH = w.rect.h - lb.headerHeight;
    if (bodyH <= 0 || w.rect.w <= sbW + 20) return {};
    return {w.rect.x + w.rect.w - sbW, w.rect.y + lb.headerHeight, sbW, bodyH};
}

Rect Window::GetListBoxThumbRect(const Widget& w) const {
    Rect track = GetListBoxTrackRect(w);
    if (track.Empty()) return {};

    const auto& lb = w.listBox;
    int pad = (std::max)(0, (std::min)(track.w / 3, lb.scrollbarPadding));
    int thumbW = (std::max)(2, track.w - pad * 2);
    int innerH = (std::max)(2, track.h - pad * 2);

    int visibleRows = (std::max)(1, track.h / (std::max)(1, lb.rowHeight));
    if (lb.totalRows <= visibleRows) {
        return {track.x + pad, track.y + pad, thumbW, innerH};
    }

    int maxScroll = lb.totalRows - visibleRows;
    int minThumbH = (std::max)(8, static_cast<int>(std::lround(lb.scrollbarMinThumbHeight * EffectiveFontScale(w))));
    int thumbH = static_cast<int>((static_cast<double>(visibleRows) / lb.totalRows) * innerH);
    thumbH = (std::max)(minThumbH, (std::min)(innerH, thumbH));

    int travel = (std::max)(1, innerH - thumbH);
    int clampedScroll = (std::max)(0, (std::min)(lb.scrollRow, maxScroll));
    int thumbY = track.y + pad + static_cast<int>(std::lround((static_cast<double>(clampedScroll) / maxScroll) * travel));

    return {track.x + pad, thumbY, thumbW, thumbH};
}

void Window::SetListBoxScrollFromThumbY(Widget& w, int thumbTopY) {
    Rect track = GetListBoxTrackRect(w);
    Rect thumb = GetListBoxThumbRect(w);
    if (track.Empty() || thumb.Empty()) return;

    auto& lb = w.listBox;
    int visibleRows = (std::max)(1, track.h / (std::max)(1, lb.rowHeight));
    int maxScroll = (std::max)(0, lb.totalRows - visibleRows);
    if (maxScroll <= 0) {
        lb.scrollRow = 0;
        return;
    }

    int travel = (std::max)(1, track.h - thumb.h);
    int relY = (std::max)(0, (std::min)(travel, thumbTopY - track.y));
    lb.scrollRow = static_cast<int>(std::lround((static_cast<double>(relY) / travel) * maxScroll));
    ClampListBoxScroll(w);
}

void Window::ClampLogViewScroll(Widget& w) {
    auto& lv = w.logView;
    int innerH = (std::max)(1, w.rect.h - lv.paddingY * 2);
    int visLines = (std::max)(1, innerH / (std::max)(1, lv.lineHeight));
    int maxScroll = (std::max)(0, static_cast<int>(lv.lines.size()) - visLines);
    lv.scrollLine = (std::max)(0, (std::min)(lv.scrollLine, maxScroll));
}

Rect Window::GetLogViewTrackRect(const Widget& w) const {
    const auto& lv = w.logView;
    if (!lv.scrollbarVisible) return {};
    int sbW = (std::max)(6, static_cast<int>(std::lround(lv.scrollbarWidth * EffectiveFontScale(w))));
    if (w.rect.h <= 4 || w.rect.w <= sbW + 20) return {};
    return {w.rect.x + w.rect.w - sbW, w.rect.y + 1, sbW - 1, w.rect.h - 2};
}

Rect Window::GetLogViewThumbRect(const Widget& w) const {
    Rect track = GetLogViewTrackRect(w);
    if (track.Empty()) return {};
    const auto& lv = w.logView;
    int pad = (std::max)(0, (std::min)(track.w / 3, lv.scrollbarPadding));
    int thumbW = (std::max)(2, track.w - pad * 2);
    int innerH = (std::max)(2, track.h - pad * 2);
    int totalLines = static_cast<int>(lv.lines.size());
    int visLines = (std::max)(1, (w.rect.h - lv.paddingY * 2) / (std::max)(1, lv.lineHeight));
    if (totalLines <= visLines) {
        return {track.x + pad, track.y + pad, thumbW, innerH};
    }
    int maxScroll = totalLines - visLines;
    int minThumbH = (std::max)(8, static_cast<int>(std::lround(lv.scrollbarMinThumbHeight * EffectiveFontScale(w))));
    int thumbH = static_cast<int>((static_cast<double>(visLines) / totalLines) * innerH);
    thumbH = (std::max)(minThumbH, (std::min)(innerH, thumbH));
    int travel = (std::max)(1, innerH - thumbH);
    int clamped = (std::max)(0, (std::min)(lv.scrollLine, maxScroll));
    int thumbY = track.y + pad + static_cast<int>(std::lround((static_cast<double>(clamped) / maxScroll) * travel));
    return {track.x + pad, thumbY, thumbW, thumbH};
}

void Window::SetLogViewScrollFromThumbY(Widget& w, int thumbTopY) {
    Rect track = GetLogViewTrackRect(w);
    Rect thumb = GetLogViewThumbRect(w);
    if (track.Empty() || thumb.Empty()) return;
    auto& lv = w.logView;
    int visLines = (std::max)(1, (w.rect.h - lv.paddingY * 2) / (std::max)(1, lv.lineHeight));
    int maxScroll = (std::max)(0, static_cast<int>(lv.lines.size()) - visLines);
    if (maxScroll <= 0) { lv.scrollLine = 0; return; }
    int travel = (std::max)(1, track.h - thumb.h);
    int relY = (std::max)(0, (std::min)(travel, thumbTopY - track.y));
    lv.scrollLine = static_cast<int>(std::lround((static_cast<double>(relY) / travel) * maxScroll));
    ClampLogViewScroll(w);
}

void Window::LogViewPosFromMouse(const Widget& w, int mx, int my, int& outLine, size_t& outCol) {
    const auto& lv = w.logView;
    if (lv.lines.empty() || lv.lineHeight <= 0) {
        outLine = -1;
        outCol = 0;
        return;
    }
    int bodyTop = w.rect.y + lv.paddingY;
    int relRow = (my - bodyTop) / lv.lineHeight;
    int lineIdx = lv.scrollLine + relRow;
    lineIdx = (std::max)(0, (std::min)(static_cast<int>(lv.lines.size()) - 1, lineIdx));
    outLine = lineIdx;

    const std::string& line = lv.lines[lineIdx];
    if (line.empty()) {
        outCol = 0;
        return;
    }

    int textLeft = w.rect.x + lv.paddingX;
    int relX = mx - textLeft;
    if (relX <= 0) {
        outCol = 0;
        return;
    }

    TextPainter* tp = GetTextPainter();
    float fs = EffectiveFontScale(w);
    if (!tp) {
        size_t est = static_cast<size_t>(std::lround(relX / (7.0f * fs)));
        outCol = (std::min)(line.size(), est);
        return;
    }

    int prevW = 0;
    for (size_t i = 1; i <= line.size(); ++i) {
        int curW = tp->MeasureTextWidth(line.substr(0, i), fs);
        int mid = (prevW + curW) / 2;
        if (relX < mid) {
            outCol = i - 1;
            return;
        }
        prevW = curW;
    }
    outCol = line.size();
}

std::string Window::GetLogViewSelectedText(const Widget& w) const {
    const auto& lv = w.logView;
    if (!lv.selectable || lv.lines.empty() || lv.selAnchorLine < 0 || lv.selCaretLine < 0) {
        return "";
    }
    int total = static_cast<int>(lv.lines.size());
    int aLine = (std::max)(0, (std::min)(total - 1, lv.selAnchorLine));
    int cLine = (std::max)(0, (std::min)(total - 1, lv.selCaretLine));
    size_t aCol = (std::min)(lv.lines[aLine].size(), lv.selAnchorCol);
    size_t cCol = (std::min)(lv.lines[cLine].size(), lv.selCaretCol);

    if (aLine == cLine && aCol == cCol) return "";

    int sLine = aLine, eLine = cLine;
    size_t sCol = aCol, eCol = cCol;
    if (eLine < sLine || (eLine == sLine && eCol < sCol)) {
        std::swap(sLine, eLine);
        std::swap(sCol, eCol);
    }

    if (sLine == eLine) {
        return lv.lines[sLine].substr(sCol, eCol - sCol);
    }

    std::string out = lv.lines[sLine].substr(sCol);
    for (int i = sLine + 1; i < eLine; ++i) {
        out += "\r\n";
        out += lv.lines[i];
    }
    out += "\r\n";
    out += lv.lines[eLine].substr(0, eCol);
    return out;
}

void Window::UpdateSliderFromMouseX(Widget& w, int mx) {
    auto& sl = w.slider;
    int valLabelW = static_cast<int>(std::lround(52 * EffectiveFontScale(w)));
    int trackX = w.rect.x + 6;
    int trackW = (std::max)(12, w.rect.w - valLabelW - 12);
    double t = static_cast<double>(mx - trackX) / static_cast<double>(trackW);
    t = (std::max)(0.0, (std::min)(1.0, t));
    int nextVal = sl.minVal + static_cast<int>(std::lround(t * (sl.maxVal - sl.minVal)));
    nextVal = (std::max)(sl.minVal, (std::min)(sl.maxVal, nextVal));
    if (nextVal != sl.value) {
        sl.value = nextVal;
        InvalidateRectRegion(w.rect);
        if (sl.on_change) {
            auto cb = sl.on_change;
            Defer([cb, nextVal]() { cb(nextVal); });
        }
    }
}

size_t Window::CaretFromMouseX(const Widget& w, int mx) {
    const std::string& buf = w.input.buffer;
    if (buf.empty()) return 0;

    TextPainter* tp = GetTextPainter();
    float fs = EffectiveFontScale(w);
    int textLeft = w.rect.x + w.paddingX;
    int relX = mx - textLeft;
    if (relX <= 0) return 0;

    if (!tp) {
        size_t est = static_cast<size_t>(std::lround(relX / (7.0f * fs)));
        return (std::min)(buf.size(), est);
    }

    int prevW = 0;
    for (size_t i = 1; i <= buf.size(); ++i) {
        int curW = tp->MeasureTextWidth(buf.substr(0, i), fs);
        int mid = (prevW + curW) / 2;
        if (relX < mid) {
            return i - 1;
        }
        prevW = curW;
    }
    return buf.size();
}

void Window::InvalidateListBoxRow(int id, int row) {
    Widget* w = FindWidget(id);
    if (!w || w->type != WidgetType::ListBox) return;
    const auto& lb = w->listBox;
    if (row < lb.scrollRow) return;
    int relY = (row - lb.scrollRow) * lb.rowHeight;
    int rowY = w->rect.y + lb.headerHeight + relY;
    if (rowY >= w->rect.y + w->rect.h) return;
    InvalidateRectRegion({w->rect.x, rowY, w->rect.w, lb.rowHeight});
}

void Window::SyncListBox(int id, int totalRows, int currentRow, bool forceRedraw) {
    Widget* w = FindWidget(id);
    if (!w || w->type != WidgetType::ListBox) return;

    auto& lb = w->listBox;
    int clampedTotal = (std::max)(0, totalRows);
    bool totalChanged = (lb.totalRows != clampedTotal);
    bool changed = forceRedraw || totalChanged || (lb.currentRow != currentRow);
    lb.totalRows = clampedTotal;
    lb.currentRow = currentRow;

    if (totalChanged && lb.autoColumnWidth && lb.showIndexColumn) {
        ApplyWidgetMetrics(*w);
    }

    if (lb.selStart >= lb.totalRows || lb.selEnd >= lb.totalRows) {
        lb.selStart = -1;
        lb.selEnd = -1;
        lb.shiftSelecting = false;
    }

    if (changed && lb.followCurrent) {
        EnsureListBoxRowVisible(*w, currentRow);
    } else {
        ClampListBoxScroll(*w);
    }

    if (changed) {
        InvalidateRectRegion(w->rect);
    } else {
        InvalidateListBoxRow(id, currentRow);
    }
}

void Window::Defer(std::function<void()> fn) {
    if (fn) m_deferred.push_back(std::move(fn));
}

void Window::FlushDeferred() {
    if (m_deferred.empty()) return;
    auto tasks = std::move(m_deferred);
    m_deferred.clear();
    for (auto& fn : tasks) {
        if (fn) fn();
    }
}

int Window::HitTest(int mx, int my) const {
    // first pass: active popups always sit above all base widgets
    for (int i = static_cast<int>(m_widgets.size()) - 1; i >= 0; --i) {
        const Widget& w = m_widgets[i];
        if (!IsWidgetEffectivelyVisible(w) || !w.enabled) continue;
        if (w.type == WidgetType::ComboBox && w.combo.open && GetComboPopupRect(w).Contains(mx, my)) {
            return w.id;
        }
        if (w.type == WidgetType::MenuBar && w.menuBar.openMenuIndex >= 0 &&
            GetMenuPopupRect(w, w.menuBar.openMenuIndex).Contains(mx, my)) {
            return w.id;
        }
    }

    // second pass: interactive base widgets in reverse draw order
    for (int i = static_cast<int>(m_widgets.size()) - 1; i >= 0; --i) {
        const Widget& w = m_widgets[i];
        if (!IsWidgetEffectivelyVisible(w) || !w.enabled) continue;
        if (w.type == WidgetType::Label || w.type == WidgetType::Table ||
            w.type == WidgetType::Separator || w.type == WidgetType::ProgressBar) continue;
        if (w.rect.Contains(mx, my)) {
            return w.id;
        }
    }
    return 0;
}

void Window::UpdateHoverCursor() {
    CursorKind desired = CursorKind::Arrow;
    if (const Widget* w = FindWidget(m_hoveredId)) {
        if (w->type == WidgetType::TextInput) {
            desired = CursorKind::IBeam;
        } else if (w->type == WidgetType::StepInput && w->stepInput.hoveredPart == 0) {
            desired = CursorKind::IBeam;
        } else if (w->type == WidgetType::LogView && w->logView.selectable && !w->logView.lines.empty()) {
            desired = CursorKind::IBeam;
        }
    }
    if (desired != m_activeCursor) {
        m_activeCursor = desired;
        SetOsCursor(desired);
    }
}

void Window::HandleMouseMove(int mx, int my) {
    if (IsBlockedByModalChild()) return;
    if (m_pressedId > 0) {
        if (Widget* pw = FindWidget(m_pressedId)) {
            if (pw->type == WidgetType::ListBox && pw->listBox.draggingScrollbar) {
                int oldScroll = pw->listBox.scrollRow;
                SetListBoxScrollFromThumbY(*pw, my - pw->listBox.dragGrabOffsetY);
                if (pw->listBox.scrollRow != oldScroll) {
                    InvalidateRectRegion(pw->rect);
                }
                return;
            }
            if (pw->type == WidgetType::LogView && pw->logView.draggingScrollbar) {
                int oldScroll = pw->logView.scrollLine;
                SetLogViewScrollFromThumbY(*pw, my - pw->logView.dragGrabOffsetY);
                if (pw->logView.scrollLine != oldScroll) {
                    InvalidateRectRegion(pw->rect);
                }
                return;
            }
            if (pw->type == WidgetType::LogView && pw->logView.selectable && pw->logView.draggingSelection) {
                if (my < pw->rect.y + pw->logView.paddingY) {
                    pw->logView.scrollLine -= 1;
                    ClampLogViewScroll(*pw);
                } else if (my > pw->rect.y + pw->rect.h - pw->logView.paddingY) {
                    pw->logView.scrollLine += 1;
                    ClampLogViewScroll(*pw);
                }
                int newLine = -1;
                size_t newCol = 0;
                LogViewPosFromMouse(*pw, mx, my, newLine, newCol);
                if (newLine != pw->logView.selCaretLine || newCol != pw->logView.selCaretCol) {
                    pw->logView.selCaretLine = newLine;
                    pw->logView.selCaretCol = newCol;
                }
                InvalidateRectRegion(pw->rect);
                return;
            }
            if (pw->type == WidgetType::Slider && pw->slider.dragging) {
                UpdateSliderFromMouseX(*pw, mx);
                FlushDeferred();
                return;
            }
            if ((pw->type == WidgetType::TextInput || pw->type == WidgetType::StepInput) && pw->input.draggingSelection) {
                size_t newCaret = CaretFromMouseX(*pw, mx);
                if (newCaret != pw->input.caret) {
                    pw->input.caret = newCaret;
                    InvalidateRectRegion(pw->rect);
                }
                return;
            }
        }
    }

    for (auto& w : m_widgets) {
        if (!IsWidgetEffectivelyVisible(w) || !w.enabled) continue;
        if (w.type == WidgetType::ComboBox && w.combo.open) {
            Rect pop = GetComboPopupRect(w);
            int idx = pop.Contains(mx, my) ? (w.combo.scrollOffset + ((my - pop.y) / w.combo.itemHeight)) : -1;
            if (idx >= static_cast<int>(w.combo.items.size())) idx = -1;
            if (idx != w.combo.hoveredItem) {
                w.combo.hoveredItem = idx;
                InvalidateRectRegion(pop);
            }
            return;
        }
        if (w.type == WidgetType::MenuBar && (w.rect.Contains(mx, my) || w.menuBar.openMenuIndex >= 0)) {
            int newTopHover = -1;
            for (int m = 0; m < static_cast<int>(w.menuBar.menus.size()); ++m) {
                if (w.menuBar.menus[m].headerRect.Contains(mx, my)) {
                    newTopHover = m;
                    break;
                }
            }
            if (newTopHover != w.menuBar.hoveredMenuIndex) {
                Rect oldPop = (w.menuBar.openMenuIndex >= 0) ? GetMenuPopupRect(w, w.menuBar.openMenuIndex) : Rect{};
                w.menuBar.hoveredMenuIndex = newTopHover;
                if (w.menuBar.openMenuIndex >= 0 && newTopHover >= 0 && newTopHover != w.menuBar.openMenuIndex) {
                    w.menuBar.openMenuIndex = newTopHover;
                    w.menuBar.hoveredItemIndex = -1;
                }
                Rect newPop = (w.menuBar.openMenuIndex >= 0) ? GetMenuPopupRect(w, w.menuBar.openMenuIndex) : Rect{};
                InvalidateRectRegion(UnionRect(w.rect, UnionRect(oldPop, newPop)));
            }
            if (w.menuBar.openMenuIndex >= 0) {
                Rect pop = GetMenuPopupRect(w, w.menuBar.openMenuIndex);
                int newItemHover = -1;
                if (pop.Contains(mx, my)) {
                    const auto& entries = w.menuBar.menus[w.menuBar.openMenuIndex].entries;
                    int curY = pop.y;
                    for (int e = 0; e < static_cast<int>(entries.size()); ++e) {
                        int eh = entries[e].separator ? 7 : w.menuBar.itemHeight;
                        if (!entries[e].separator && my >= curY && my < curY + eh) {
                            newItemHover = e;
                            break;
                        }
                        curY += eh;
                    }
                }
                if (newItemHover != w.menuBar.hoveredItemIndex) {
                    w.menuBar.hoveredItemIndex = newItemHover;
                    InvalidateRectRegion(pop);
                }
                return;
            }
        }
    }

    int newHover = HitTest(mx, my);
    if (Widget* hw = FindWidget(newHover)) {
        if (hw->type == WidgetType::StepInput) {
            int part = GetStepMinusRect(*hw).Contains(mx, my) ? 1
                     : (GetStepPlusRect(*hw).Contains(mx, my) ? 2 : 0);
            if (part != hw->stepInput.hoveredPart) {
                hw->stepInput.hoveredPart = part;
                InvalidateRectRegion(hw->rect);
                UpdateHoverCursor();
            }
        }
        if (hw->type == WidgetType::TabBar) {
            int newTabHover = -1;
            for (int t = 0; t < static_cast<int>(hw->tabBar.tabs.size()); ++t) {
                if (hw->tabBar.tabs[t].tabRect.Contains(mx, my)) {
                    newTabHover = t;
                    break;
                }
            }
            if (newTabHover != hw->tabBar.hoveredIndex) {
                hw->tabBar.hoveredIndex = newTabHover;
                InvalidateRectRegion(hw->rect);
            }
        }
    }
    if (newHover == m_hoveredId) return;

    if (Widget* oldW = FindWidget(m_hoveredId)) {
        oldW->hovered = false;
        if (oldW->type != WidgetType::ListBox && oldW->type != WidgetType::LogView &&
            oldW->type != WidgetType::Label && oldW->type != WidgetType::Table && oldW->type != WidgetType::Separator) {
            InvalidateRectRegion(oldW->rect);
        }
    }
    m_hoveredId = newHover;
    if (Widget* newW = FindWidget(m_hoveredId)) {
        newW->hovered = true;
        if (newW->type != WidgetType::ListBox && newW->type != WidgetType::LogView &&
            newW->type != WidgetType::Label && newW->type != WidgetType::Table && newW->type != WidgetType::Separator) {
            InvalidateRectRegion(newW->rect);
        }
    }

    UpdateHoverCursor();
}

void Window::HandleMouseLeave() {
    if (m_hoveredId == 0) return;
    if (Widget* oldW = FindWidget(m_hoveredId)) {
        oldW->hovered = false;
        if (oldW->type == WidgetType::StepInput) {
            oldW->stepInput.hoveredPart = 0;
        }
        if (oldW->type == WidgetType::TabBar) {
            oldW->tabBar.hoveredIndex = -1;
        }
        if (oldW->type != WidgetType::ListBox && oldW->type != WidgetType::LogView &&
            oldW->type != WidgetType::Label && oldW->type != WidgetType::Table && oldW->type != WidgetType::Separator) {
            InvalidateRectRegion(oldW->rect);
        }
    }
    m_hoveredId = 0;
    UpdateHoverCursor();
}

void Window::HandleMouseDown(int mx, int my, MouseButton btn, bool shiftHeld) {
    if (IsBlockedByModalChild()) return;
    m_shiftDown = shiftHeld;
    if (btn != MouseButton::Left) return;

    int hit = HitTest(mx, my);

    for (auto& w : m_widgets) {
        if (w.type == WidgetType::ComboBox && w.combo.open && w.id != hit) {
            Rect pop = GetComboPopupRect(w);
            w.combo.open = false;
            InvalidateRectRegion(UnionRect(w.rect, pop));
        }
        if (w.type == WidgetType::MenuBar && w.menuBar.openMenuIndex >= 0 && w.id != hit) {
            Rect pop = GetMenuPopupRect(w, w.menuBar.openMenuIndex);
            w.menuBar.openMenuIndex = -1;
            InvalidateRectRegion(UnionRect(w.rect, pop));
        }
    }

    SetFocus(hit);
    m_pressedId = hit;

    if (Widget* w = FindWidget(hit)) {
        w->pressed = true;
        if (w->type == WidgetType::TextInput) {
            w->input.ClampCaret();
            size_t pos = CaretFromMouseX(*w, mx);
            w->input.caret = pos;
            if (!shiftHeld) {
                w->input.selAnchor = pos;
            }
            w->input.draggingSelection = true;
            InvalidateRectRegion(w->rect);
        } else if (w->type == WidgetType::StepInput) {
            w->stepInput.repeating = false;
            w->stepInput.repeatDir = 0;
            w->stepInput.holdElapsedSec = 0.0;
            w->stepInput.repeatAccumSec = 0.0;
            if (GetStepMinusRect(*w).Contains(mx, my)) {
                w->stepInput.pressedPart = 1;
                w->stepInput.repeatDir = -1;
                ApplyStepDelta(*w, -1);
                OnStepRepeatActiveChanged(true);
            } else if (GetStepPlusRect(*w).Contains(mx, my)) {
                w->stepInput.pressedPart = 2;
                w->stepInput.repeatDir = +1;
                ApplyStepDelta(*w, +1);
                OnStepRepeatActiveChanged(true);
            } else {
                w->input.ClampCaret();
                size_t pos = CaretFromMouseX(*w, mx);
                w->input.caret = pos;
                if (!shiftHeld) {
                    w->input.selAnchor = pos;
                }
                w->input.draggingSelection = true;
            }
            InvalidateRectRegion(w->rect);
        } else if (w->type == WidgetType::ComboBox) {
            Rect pop = GetComboPopupRect(*w);
            if (w->combo.open && pop.Contains(mx, my)) {
                int idx = w->combo.scrollOffset + ((my - pop.y) / w->combo.itemHeight);
                if (idx >= 0 && idx < static_cast<int>(w->combo.items.size())) {
                    w->combo.selectedIndex = idx;
                    if (w->combo.on_select) {
                        auto cb = w->combo.on_select;
                        std::string val = w->combo.items[idx];
                        Defer([cb, idx, val]() { cb(idx, val); });
                    }
                }
                w->combo.open = false;
                InvalidateRectRegion(UnionRect(w->rect, pop));
            } else {
                w->combo.open = !w->combo.open;
                w->combo.hoveredItem = w->combo.selectedIndex;
                int vis = GetComboVisibleCount(*w);
                int maxScroll = (std::max)(0, static_cast<int>(w->combo.items.size()) - vis);
                w->combo.scrollOffset = (std::max)(0, (std::min)(w->combo.selectedIndex, maxScroll));
                InvalidateRectRegion(UnionRect(w->rect, GetComboPopupRect(*w)));
            }
        } else if (w->type == WidgetType::MenuBar) {
            int openIdx = w->menuBar.openMenuIndex;
            if (openIdx >= 0 && GetMenuPopupRect(*w, openIdx).Contains(mx, my)) {
                Rect pop = GetMenuPopupRect(*w, openIdx);
                const auto& entries = w->menuBar.menus[openIdx].entries;
                int curY = pop.y;
                for (const auto& entry : entries) {
                    int eh = entry.separator ? 7 : w->menuBar.itemHeight;
                    if (!entry.separator && my >= curY && my < curY + eh) {
                        if (entry.on_action) Defer(entry.on_action);
                        break;
                    }
                    curY += eh;
                }
                w->menuBar.openMenuIndex = -1;
                InvalidateRectRegion(UnionRect(w->rect, pop));
            } else {
                int clickedMenu = -1;
                for (int m = 0; m < static_cast<int>(w->menuBar.menus.size()); ++m) {
                    if (w->menuBar.menus[m].headerRect.Contains(mx, my)) {
                        clickedMenu = m;
                        break;
                    }
                }
                Rect oldPop = (openIdx >= 0) ? GetMenuPopupRect(*w, openIdx) : Rect{};
                w->menuBar.openMenuIndex = (clickedMenu == openIdx) ? -1 : clickedMenu;
                Rect newPop = (w->menuBar.openMenuIndex >= 0) ? GetMenuPopupRect(*w, w->menuBar.openMenuIndex) : Rect{};
                InvalidateRectRegion(UnionRect(w->rect, UnionRect(oldPop, newPop)));
            }
        } else if (w->type == WidgetType::TabBar) {
            int clickedTab = -1;
            for (int t = 0; t < static_cast<int>(w->tabBar.tabs.size()); ++t) {
                if (w->tabBar.tabs[t].tabRect.Contains(mx, my)) {
                    clickedTab = t;
                    break;
                }
            }
            if (clickedTab >= 0 && clickedTab != w->tabBar.selectedIndex) {
                int tabBarId = w->id;
                auto cb = w->tabBar.on_tab_change;
                SetSelectedTab(tabBarId, clickedTab);
                if (cb) {
                    Defer([cb, clickedTab]() { cb(clickedTab); });
                }
            }
        } else if (w->type == WidgetType::Slider) {
            w->slider.dragging = true;
            UpdateSliderFromMouseX(*w, mx);
        } else if (w->type == WidgetType::LogView) {
            Rect track = GetLogViewTrackRect(*w);
            if (!track.Empty() && track.Contains(mx, my)) {
                Rect thumb = GetLogViewThumbRect(*w);
                w->logView.draggingScrollbar = true;
                if (!thumb.Empty() && thumb.Contains(mx, my)) {
                    w->logView.dragGrabOffsetY = my - thumb.y;
                } else {
                    w->logView.dragGrabOffsetY = thumb.h / 2;
                    SetLogViewScrollFromThumbY(*w, my - w->logView.dragGrabOffsetY);
                }
                InvalidateRectRegion(w->rect);
            } else if (w->logView.selectable && !w->logView.lines.empty()) {
                int lineIdx = -1;
                size_t colIdx = 0;
                LogViewPosFromMouse(*w, mx, my, lineIdx, colIdx);
                if (lineIdx >= 0) {
                    if (!shiftHeld || w->logView.selAnchorLine < 0) {
                        w->logView.selAnchorLine = lineIdx;
                        w->logView.selAnchorCol = colIdx;
                    }
                    w->logView.selCaretLine = lineIdx;
                    w->logView.selCaretCol = colIdx;
                    w->logView.draggingSelection = true;
                    InvalidateRectRegion(w->rect);
                }
            }
        } else if (w->type == WidgetType::ListBox) {
            auto& lb = w->listBox;
            Rect track = GetListBoxTrackRect(*w);
            if (!track.Empty() && track.Contains(mx, my)) {
                Rect thumb = GetListBoxThumbRect(*w);
                lb.draggingScrollbar = true;
                if (!thumb.Empty() && thumb.Contains(mx, my)) {
                    lb.dragGrabOffsetY = my - thumb.y;
                } else {
                    lb.dragGrabOffsetY = thumb.h / 2;
                    SetListBoxScrollFromThumbY(*w, my - lb.dragGrabOffsetY);
                }
                InvalidateRectRegion(w->rect);
                FlushDeferred();
                return;
            }

            int relY = my - (w->rect.y + lb.headerHeight);
            if (relY >= 0 && lb.rowHeight > 0) {
                int clickedRow = lb.scrollRow + (relY / lb.rowHeight);
                if (clickedRow >= 0 && clickedRow < lb.totalRows) {
                    if (shiftHeld) {
                        if (!lb.shiftSelecting || lb.selStart < 0) {
                            lb.selStart = clickedRow;
                            lb.selEnd = clickedRow;
                            lb.shiftSelecting = true;
                        } else {
                            lb.selEnd = clickedRow;
                        }
                    } else {
                        lb.selStart = -1;
                        lb.selEnd = -1;
                        lb.shiftSelecting = false;
                        lb.currentRow = clickedRow;
                        if (lb.on_select_row) {
                            auto cb = lb.on_select_row;
                            Defer([cb, clickedRow]() { cb(clickedRow); });
                        }
                    }
                    InvalidateRectRegion(w->rect);
                }
            }
        } else {
            InvalidateRectRegion(w->rect);
        }
    }

    FlushDeferred();
}

void Window::HandleMouseUp(int mx, int my, MouseButton btn) {
    if (IsBlockedByModalChild()) return;
    if (btn != MouseButton::Left) return;

    int hit = HitTest(mx, my);
    int pressed = m_pressedId;
    m_pressedId = 0;

    if (Widget* w = FindWidget(pressed)) {
        w->pressed = false;
        if (w->type == WidgetType::ListBox) {
            if (w->listBox.draggingScrollbar) {
                w->listBox.draggingScrollbar = false;
                InvalidateRectRegion(GetListBoxTrackRect(*w));
            }
        } else if (w->type == WidgetType::LogView) {
            if (w->logView.draggingScrollbar) {
                w->logView.draggingScrollbar = false;
                InvalidateRectRegion(GetLogViewTrackRect(*w));
            }
            if (w->logView.draggingSelection) {
                w->logView.draggingSelection = false;
                InvalidateRectRegion(w->rect);
            }
        } else {
            if (w->type == WidgetType::TextInput) {
                w->input.draggingSelection = false;
            } else if (w->type == WidgetType::StepInput) {
                bool wasRepeating = (w->stepInput.pressedPart != 0 || w->stepInput.repeatDir != 0);
                w->input.draggingSelection = false;
                w->stepInput.pressedPart = 0;
                w->stepInput.repeating = false;
                w->stepInput.repeatDir = 0;
                w->stepInput.holdElapsedSec = 0.0;
                w->stepInput.repeatAccumSec = 0.0;
                if (wasRepeating && !HasActiveStepRepeat()) {
                    OnStepRepeatActiveChanged(false);
                }
            } else if (w->type == WidgetType::Slider) {
                w->slider.dragging = false;
            }
            InvalidateRectRegion(w->rect);
        }

        if (hit == pressed) {
            if (w->type == WidgetType::Button && w->on_click) {
                auto cb = w->on_click;
                Defer([cb, pressed]() { cb(pressed); });
            } else if (w->type == WidgetType::CheckBox) {
                w->checked = !w->checked;
                InvalidateRectRegion(w->rect);
                if (w->on_toggle) {
                    auto cb = w->on_toggle;
                    bool val = w->checked;
                    Defer([cb, pressed, val]() { cb(pressed, val); });
                }
            } else if (w->type == WidgetType::CollapsingHeader) {
                w->collapsed = !w->collapsed;
                InvalidateRectRegion(w->rect);
                if (w->on_toggle) {
                    auto cb = w->on_toggle;
                    bool expanded = !w->collapsed;
                    Defer([cb, pressed, expanded]() { cb(pressed, expanded); });
                }
            }
        }
    }

    FlushDeferred();
}

void Window::HandleMouseWheel(int mx, int my, int wheelSteps, bool rmbDown) {
    if (IsBlockedByModalChild()) return;
    if (wheelSteps == 0) return;

    int hit = HitTest(mx, my);
    Widget* w = FindWidget(hit);
    if (!w) return;

    if (w->type == WidgetType::ComboBox && w->combo.open) {
        int vis = GetComboVisibleCount(*w);
        int maxScroll = (std::max)(0, static_cast<int>(w->combo.items.size()) - vis);
        if (maxScroll > 0) {
            int oldScroll = w->combo.scrollOffset;
            w->combo.scrollOffset = (std::max)(0, (std::min)(maxScroll, w->combo.scrollOffset - wheelSteps));
            if (w->combo.scrollOffset != oldScroll) {
                InvalidateRectRegion(GetComboPopupRect(*w));
            }
        }
        return;
    }

    if (w->type == WidgetType::LogView) {
        int oldScroll = w->logView.scrollLine;
        w->logView.scrollLine -= wheelSteps * (std::max)(1, w->logView.wheelScrollLines);
        ClampLogViewScroll(*w);
        if (w->logView.scrollLine != oldScroll) {
            InvalidateRectRegion(w->rect);
        }
        return;
    }

    if (w->type != WidgetType::ListBox) return;

    auto& lb = w->listBox;
    bool useWheelAction = lb.on_wheel_action && (lb.invertWheelScrub ? !rmbDown : rmbDown);

    if (useWheelAction) {
        int delta = -wheelSteps;
        auto cb = lb.on_wheel_action;
        Defer([cb, delta]() { cb(delta); });
    } else {
        int oldScroll = lb.scrollRow;
        lb.scrollRow -= wheelSteps * (std::max)(1, lb.scrollbarWheelScrollRows);
        ClampListBoxScroll(*w);
        if (lb.scrollRow != oldScroll) {
            InvalidateRectRegion(w->rect);
        }
    }

    FlushDeferred();
}

void Window::HandleKeyUp(KeyCode, bool shiftHeld, bool ctrlHeld) {
    if (IsBlockedByModalChild()) return;
    bool wasShift = m_shiftDown;
    m_shiftDown = shiftHeld;
    m_ctrlDown = ctrlHeld;

    // finalize shift-selection copy when shift is released
	// todo: change this thing later to a proper ctrl+c ctrl+v layout
    if (wasShift && !shiftHeld) {
        for (auto& w : m_widgets) {
            if (w.type == WidgetType::ListBox && w.listBox.shiftSelecting) {
                auto& lb = w.listBox;
                lb.shiftSelecting = false;
                if (lb.selStart >= 0 && lb.selEnd >= 0 && lb.on_range_selected) {
                    int lo = (std::min)(lb.selStart, lb.selEnd);
                    int hi = (std::max)(lb.selStart, lb.selEnd);
                    auto cb = lb.on_range_selected;
                    Defer([cb, lo, hi]() { cb(lo, hi); });
                }
                lb.selStart = -1;
                lb.selEnd = -1;
                InvalidateRectRegion(w.rect);
            }
        }
        FlushDeferred();
    }
}

void Window::HandleKeyDown(KeyCode key, bool shiftHeld, bool ctrlHeld) {
    if (IsBlockedByModalChild()) return;
    m_shiftDown = shiftHeld;
    m_ctrlDown = ctrlHeld;

    if (key == KeyCode::Escape) {
        CloseAllPopups();
    }

    Widget* w = FindWidget(m_focusedId);
    if (!w || !IsWidgetEffectivelyVisible(*w) || !w->enabled) return;

    if (w->type == WidgetType::LogView && w->logView.selectable) {
        if (ctrlHeld && key == KeyCode::KeyA && !w->logView.lines.empty()) {
            w->logView.selAnchorLine = 0;
            w->logView.selAnchorCol = 0;
            w->logView.selCaretLine = static_cast<int>(w->logView.lines.size()) - 1;
            w->logView.selCaretCol = w->logView.lines.back().size();
            InvalidateRectRegion(w->rect);
        } else if (ctrlHeld && key == KeyCode::KeyC) {
            std::string sel = GetLogViewSelectedText(*w);
            if (!sel.empty()) {
                SetClipboard(sel);
            }
        }
        return;
    }

    if (w->type != WidgetType::TextInput && w->type != WidgetType::StepInput) return;

    auto& in = w->input;
    in.ClampCaret();
    bool textChanged = false;
    bool viewChanged = false;

    if (ctrlHeld) {
        switch (key) {
            case KeyCode::KeyA:
                in.SelectAll();
                viewChanged = true;
                break;
            case KeyCode::KeyC:
                if (in.HasSelection()) {
                    size_t s = in.SelStart();
                    SetClipboard(in.buffer.substr(s, in.SelEnd() - s));
                }
                break;
            case KeyCode::KeyX:
                if (in.HasSelection()) {
                    size_t s = in.SelStart();
                    SetClipboard(in.buffer.substr(s, in.SelEnd() - s));
                    in.DeleteSelection();
                    textChanged = true;
                }
                break;
            case KeyCode::KeyV: {
                std::string clip = GetClipboard();
                if (!clip.empty()) {
                    std::string filtered;
                    filtered.reserve(clip.size());
                    for (unsigned char uc : clip) {
                        if (uc < 32 || uc == 127) continue;
                        if (in.digitsOnly) {
                            bool ok = (uc >= '0' && uc <= '9') ||
                                      (uc == '-' && filtered.empty() && in.SelStart() == 0);
                            if (!ok) continue;
                        } else if (in.decimalOnly) {
                            bool hasDot = (in.buffer.find('.') != std::string::npos) ||
                                          (filtered.find('.') != std::string::npos);
                            bool ok = (uc >= '0' && uc <= '9') ||
                                      (uc == '.' && !hasDot) ||
                                      (uc == '-' && filtered.empty() && in.SelStart() == 0);
                            if (!ok) continue;
                        }
                        filtered.push_back(static_cast<char>(uc));
                    }
                    if (!filtered.empty()) {
                        in.DeleteSelection();
                        in.buffer.insert(in.caret, filtered);
                        in.caret += filtered.size();
                        in.ClearSelection();
                        textChanged = true;
                    }
                }
                break;
            }
            default:
                break;
        }
    } else {
        switch (key) {
            case KeyCode::Backspace:
                if (in.DeleteSelection()) {
                    textChanged = true;
                } else if (in.caret > 0) {
                    in.buffer.erase(in.caret - 1, 1);
                    in.caret--;
                    in.ClearSelection();
                    textChanged = true;
                }
                break;
            case KeyCode::Delete:
                if (in.DeleteSelection()) {
                    textChanged = true;
                } else if (in.caret < in.buffer.size()) {
                    in.buffer.erase(in.caret, 1);
                    in.ClearSelection();
                    textChanged = true;
                }
                break;
            case KeyCode::Left:
                if (shiftHeld) {
                    if (in.caret > 0) { in.caret--; viewChanged = true; }
                } else if (in.HasSelection()) {
                    in.caret = in.SelStart();
                    in.ClearSelection();
                    viewChanged = true;
                } else if (in.caret > 0) {
                    in.caret--;
                    in.ClearSelection();
                    viewChanged = true;
                }
                break;
            case KeyCode::Right:
                if (shiftHeld) {
                    if (in.caret < in.buffer.size()) { in.caret++; viewChanged = true; }
                } else if (in.HasSelection()) {
                    in.caret = in.SelEnd();
                    in.ClearSelection();
                    viewChanged = true;
                } else if (in.caret < in.buffer.size()) {
                    in.caret++;
                    in.ClearSelection();
                    viewChanged = true;
                }
                break;
            case KeyCode::Home:
                if (in.caret != 0 || (!shiftHeld && in.HasSelection())) {
                    in.caret = 0;
                    if (!shiftHeld) in.ClearSelection();
                    viewChanged = true;
                }
                break;
            case KeyCode::End:
                if (in.caret != in.buffer.size() || (!shiftHeld && in.HasSelection())) {
                    in.caret = in.buffer.size();
                    if (!shiftHeld) in.ClearSelection();
                    viewChanged = true;
                }
                break;
            case KeyCode::Up:
                if (w->type == WidgetType::StepInput) {
                    ApplyStepDelta(*w, +1);
                    FlushDeferred();
                    return;
                }
                if (!in.history.empty()) {
                    if (in.historyIndex < 0) in.historyIndex = static_cast<int>(in.history.size()) - 1;
                    else if (in.historyIndex > 0) in.historyIndex--;
                    in.buffer = in.history[in.historyIndex];
                    in.caret = in.buffer.size();
                    in.ClearSelection();
                    textChanged = true;
                }
                break;
            case KeyCode::Down:
                if (w->type == WidgetType::StepInput) {
                    ApplyStepDelta(*w, -1);
                    FlushDeferred();
                    return;
                }
                if (in.historyIndex >= 0) {
                    if (in.historyIndex + 1 < static_cast<int>(in.history.size())) {
                        in.historyIndex++;
                        in.buffer = in.history[in.historyIndex];
                    } else {
                        in.historyIndex = -1;
                        in.buffer.clear();
                    }
                    in.caret = in.buffer.size();
                    in.ClearSelection();
                    textChanged = true;
                }
                break;
            case KeyCode::Enter: {
                if (w->type == WidgetType::StepInput) {
                    NormalizeStepInput(*w);
                    if (in.on_submit) {
                        auto cb = in.on_submit;
                        std::string submitted = in.buffer;
                        Defer([cb, submitted]() { cb(submitted); });
                    }
                    FlushDeferred();
                    return;
                }
                std::string submitted = in.buffer;
                if (!submitted.empty()) {
                    if (in.history.size() >= 256) {
                        in.history.erase(in.history.begin());
                    }
                    in.history.push_back(submitted);
                    in.historyIndex = -1;
                }
                in.buffer.clear();
                in.caret = 0;
                in.ClearSelection();
                textChanged = true;
                if (in.on_submit) {
                    auto cb = in.on_submit;
                    Defer([cb, submitted]() { cb(submitted); });
                }
                break;
            }
            case KeyCode::Escape:
                in.buffer.clear();
                in.caret = 0;
                in.ClearSelection();
                in.historyIndex = -1;
                textChanged = true;
                break;
            default:
                break;
        }
    }

    if (textChanged || viewChanged) {
        InvalidateRectRegion(w->rect);
    }
    if (textChanged && in.on_change) {
        auto cb = in.on_change;
        std::string cur = in.buffer;
        Defer([cb, cur]() { cb(cur); });
    }

    FlushDeferred();
}

void Window::HandleChar(uint32_t codepoint) {
    if (IsBlockedByModalChild()) return;
    if (codepoint < 32 || codepoint == 127) return;

    if (m_shiftDown && (codepoint == 'V' || codepoint == 'v')) {
        if (Widget* hw = FindWidget(m_hoveredId)) {
            if (hw->type == WidgetType::ListBox) {
                if (hw->listBox.on_paste_requested) {
                    Defer(hw->listBox.on_paste_requested);
                    FlushDeferred();
                }
                return;
            }
        }
    }

    Widget* w = FindWidget(m_focusedId);
    if (!w || !IsWidgetEffectivelyVisible(*w) || !w->enabled ||
        (w->type != WidgetType::TextInput && w->type != WidgetType::StepInput)) return;

    auto& in = w->input;
    in.ClampCaret();

    if (m_ctrlDown) return;

    size_t insertPos = in.HasSelection() ? in.SelStart() : in.caret;
    if (in.digitsOnly) {
        bool ok = (codepoint >= '0' && codepoint <= '9') || (codepoint == '-' && insertPos == 0);
        if (!ok) return;
    } else if (in.decimalOnly) {
        bool dotInSelected = false;
        if (in.HasSelection()) {
            std::string sel = in.buffer.substr(in.SelStart(), in.SelEnd() - in.SelStart());
            dotInSelected = (sel.find('.') != std::string::npos);
        }
        bool ok = (codepoint >= '0' && codepoint <= '9') ||
                  (codepoint == '.' && (in.buffer.find('.') == std::string::npos || dotInSelected)) ||
                  (codepoint == '-' && insertPos == 0);
        if (!ok) return;
    }

    int focusedId = m_focusedId;
    if (in.on_char_filter && in.on_char_filter(codepoint, in)) {
        if (Widget* fw = FindWidget(focusedId)) {
            InvalidateRectRegion(fw->rect);
        }
        FlushDeferred();
        return;
    }

    if (codepoint < 128) {
        in.DeleteSelection();
        in.buffer.insert(in.caret, 1, static_cast<char>(codepoint));
        in.caret++;
        in.ClearSelection();
        InvalidateRectRegion(w->rect);
        if (in.on_change) {
            auto cb = in.on_change;
            std::string cur = in.buffer;
            Defer([cb, cur]() { cb(cur); });
        }
    }

    FlushDeferred();
}

void Window::InvalidateRectRegion(const Rect& r) {
    if (!r.Empty()) RequestOsInvalidate(&r);
}

void Window::InvalidateAll() {
    RequestOsInvalidate(nullptr);
}

void Window::PaintLogicalRegion(SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& logicalPaintRect) {
    canvas.SetLogicalClip(logicalPaintRect);
    canvas.FillLogicalRect(logicalPaintRect, {26, 26, 31, 255});

    for (const auto& w : m_widgets) {
        if (!IsWidgetEffectivelyVisible(w) || !w.rect.Intersects(logicalPaintRect)) continue;
        Rect widgetClip = w.rect.Intersect(logicalPaintRect);
        DrawWidget(w, canvas, textPainter, widgetClip);
    }

    for (const auto& w : m_widgets) {
        if (!IsWidgetEffectivelyVisible(w)) continue;
        if (w.type == WidgetType::ComboBox && w.combo.open) {
            Rect pop = GetComboPopupRect(w).Intersect(logicalPaintRect);
            if (!pop.Empty()) DrawComboPopup(w, canvas, textPainter, pop);
        } else if (w.type == WidgetType::MenuBar && w.menuBar.openMenuIndex >= 0) {
            Rect pop = GetMenuPopupRect(w, w.menuBar.openMenuIndex).Intersect(logicalPaintRect);
            if (!pop.Empty()) DrawMenuPopup(w, canvas, textPainter, pop);
        }
    }
}

void Window::DrawListBox(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip) {
    const auto& lb = w.listBox;
    const float fs = EffectiveFontScale(w);
    const bool multiCol = !lb.columns.empty();

    Rect track = GetListBoxTrackRect(w);
    int contentW = track.Empty() ? w.rect.w : (track.x - w.rect.x);

    std::vector<int> colWidths;
    if (multiCol) {
        const int numCols = static_cast<int>(lb.columns.size());
        colWidths.assign(numCols, 0);
        int fixedSum = 0;
        int stretchCount = 0;
        for (int c = 0; c < numCols; ++c) {
            if (lb.columns[c].fixedWidth > 0) {
                colWidths[c] = static_cast<int>(std::lround(lb.columns[c].fixedWidth * fs));
                fixedSum += colWidths[c];
            } else {
                stretchCount++;
            }
        }
        int remW = (std::max)(0, contentW - fixedSum);
        int stretchW = (stretchCount > 0) ? (remW / stretchCount) : 0;
        for (int c = 0; c < numCols; ++c) {
            if (colWidths[c] == 0) colWidths[c] = stretchW;
        }
    }

    canvas.FillLogicalRect(w.rect, {20, 21, 26, 255});

    if (lb.showHeader && lb.headerHeight > 0) {
        Rect headerRect{w.rect.x, w.rect.y, w.rect.w, lb.headerHeight};
        Rect headerClip = headerRect.Intersect(clip);
        if (!headerClip.Empty()) {
            canvas.SetLogicalClip(headerClip);
            canvas.FillLogicalRect(headerRect, {38, 42, 52, 255});
            if (multiCol) {
                int cx = w.rect.x;
                const int numCols = static_cast<int>(lb.columns.size());
                for (int c = 0; c < numCols; ++c) {
                    int cw = (c == numCols - 1) ? (w.rect.x + contentW - cx) : colWidths[c];
                    textPainter.DrawTextClipped(lb.columns[c].header, {cx, w.rect.y, cw, lb.headerHeight},
                                                headerClip, {210, 215, 225, 255}, lb.colPaddingX, fs);
                    if (c > 0) {
                        canvas.FillLogicalRect({cx, w.rect.y, 1, lb.headerHeight}, {60, 65, 76, 255});
                    }
                    cx += cw;
                }
            } else {
                if (lb.showIndexColumn && lb.indexColWidth > 0) {
                    Rect hIdx{w.rect.x, w.rect.y, lb.indexColWidth, lb.headerHeight};
                    textPainter.DrawTextClipped(lb.indexHeader, hIdx, headerClip, {210, 215, 225, 255}, lb.colPaddingX, fs);
                }
                Rect hContent{w.rect.x + lb.indexColWidth, w.rect.y, contentW - lb.indexColWidth, lb.headerHeight};
                textPainter.DrawTextClipped(lb.contentHeader, hContent, headerClip, {210, 215, 225, 255}, lb.colPaddingX, fs);
            }
            canvas.FillLogicalRect({w.rect.x, w.rect.y + lb.headerHeight - 1, w.rect.w, 1}, {75, 80, 92, 255});
        }
    }

    Rect bodyRect{w.rect.x, w.rect.y + lb.headerHeight, contentW, w.rect.h - lb.headerHeight};
    Rect bodyClip = bodyRect.Intersect(clip);
    if (!bodyClip.Empty() && lb.totalRows > 0 && lb.rowHeight > 0) {
        int firstRel = (std::max)(0, (bodyClip.y - bodyRect.y) / lb.rowHeight);
        int lastRel  = ((bodyClip.y + bodyClip.h - 1) - bodyRect.y) / lb.rowHeight;
        int startRow = (std::min)(lb.totalRows - 1, lb.scrollRow + firstRel);
        int endRow   = (std::min)(lb.totalRows - 1, lb.scrollRow + lastRel);

        int selMin = (lb.selStart >= 0 && lb.selEnd >= 0) ? (std::min)(lb.selStart, lb.selEnd) : -1;
        int selMax = (lb.selStart >= 0 && lb.selEnd >= 0) ? (std::max)(lb.selStart, lb.selEnd) : -1;

        for (int r = startRow; r <= endRow; ++r) {
            int rowY = bodyRect.y + (r - lb.scrollRow) * lb.rowHeight;
            Rect rowRect{w.rect.x, rowY, contentW, lb.rowHeight};
            Rect rowClip = rowRect.Intersect(bodyClip);
            if (rowClip.Empty()) continue;

            canvas.SetLogicalClip(rowClip);

            bool isCur = (r == lb.currentRow);
            bool isRng = (selMin >= 0 && r >= selMin && r <= selMax);

            Color rowBg = (r % 2 == 0) ? Color{24, 25, 31, 255} : Color{29, 31, 38, 255};
            if (isCur && isRng) rowBg = {65, 115, 155, 255};
            else if (isCur)     rowBg = {52, 95, 165, 255};
            else if (isRng)     rowBg = {48, 115, 90, 255};

            canvas.FillLogicalRect(rowRect, rowBg);

            if (multiCol && lb.get_cell) {
                int cx = w.rect.x;
                const int numCols = static_cast<int>(lb.columns.size());
                for (int c = 0; c < numCols; ++c) {
                    int cw = (c == numCols - 1) ? (w.rect.x + contentW - cx) : colWidths[c];
                    TableCell cell = lb.get_cell(r, c);
                    Color col = cell.hasCustomColor ? cell.color : Color{235, 238, 242, 255};
                    textPainter.DrawTextClipped(cell.text, {cx, rowY, cw, lb.rowHeight}, rowClip, col, lb.colPaddingX, fs);
                    if (c > 0) {
                        canvas.FillLogicalRect({cx, rowY, 1, lb.rowHeight}, {52, 57, 68, 255});
                    }
                    cx += cw;
                }
            } else {
                if (lb.showIndexColumn && lb.indexColWidth > 0) {
                    char idxBuf[16];
                    std::snprintf(idxBuf, sizeof(idxBuf), "%d", r);
                    Rect col0{w.rect.x, rowY, lb.indexColWidth, lb.rowHeight};
                    textPainter.DrawTextClipped(idxBuf, col0, rowClip, {195, 200, 210, 255}, lb.colPaddingX, fs);
                }
                Rect col1{w.rect.x + lb.indexColWidth, rowY, contentW - lb.indexColWidth, lb.rowHeight};
                if (lb.get_row_text) {
                    textPainter.DrawTextClipped(lb.get_row_text(r), col1, rowClip, {235, 238, 242, 255}, lb.colPaddingX, fs);
                }
            }
        }
    }

    if (!track.Empty()) {
        Rect trackClip = track.Intersect(clip);
        if (!trackClip.Empty()) {
            canvas.SetLogicalClip(trackClip);
            canvas.FillLogicalRect(track, lb.scrollbarTrackColor);
            canvas.FillLogicalRect({track.x, track.y, 1, track.h}, lb.scrollbarBorderColor);
            Rect thumb = GetListBoxThumbRect(w);
            if (!thumb.Empty()) {
                Color thumbCol = lb.draggingScrollbar ? lb.scrollbarThumbDragColor : lb.scrollbarThumbColor;
                canvas.FillLogicalRect(thumb, thumbCol);
            }
        }
    }

    canvas.SetLogicalClip(clip);
    if (!multiCol && lb.showIndexColumn && lb.indexColWidth > 0) {
        canvas.FillLogicalRect({w.rect.x + lb.indexColWidth, w.rect.y, 1, w.rect.h}, {60, 65, 76, 255});
    }
    canvas.DrawLogicalBorder(w.rect, {85, 90, 102, 255});
}

void Window::DrawLogView(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip) {
    const auto& lv = w.logView;
    const float fs = EffectiveFontScale(w);

    canvas.SetLogicalClip(clip);
    canvas.FillLogicalRect(w.rect, {18, 19, 24, 255});

    Rect track = GetLogViewTrackRect(w);
    int contentW = track.Empty() ? w.rect.w : (track.x - w.rect.x);
    Rect bodyRect{w.rect.x, w.rect.y + lv.paddingY, contentW, (std::max)(1, w.rect.h - lv.paddingY * 2)};
    Rect bodyClip = bodyRect.Intersect(clip);

    if (!bodyClip.Empty()) {
        if (lv.lines.empty()) {
            textPainter.DrawTextClipped(lv.emptyPlaceholder, {bodyRect.x, bodyRect.y, bodyRect.w, lv.lineHeight},
                                        bodyClip, {130, 136, 150, 255}, lv.paddingX, fs);
        } else if (lv.lineHeight > 0) {
            int firstRel = (std::max)(0, (bodyClip.y - bodyRect.y) / lv.lineHeight);
            int lastRel  = ((bodyClip.y + bodyClip.h - 1) - bodyRect.y) / lv.lineHeight;
            int total    = static_cast<int>(lv.lines.size());
            int startLn  = (std::min)(total - 1, lv.scrollLine + firstRel);
            int endLn    = (std::min)(total - 1, lv.scrollLine + lastRel);

            int selSLine = -1, selELine = -1;
            size_t selSCol = 0, selECol = 0;
            if (lv.selectable && lv.selAnchorLine >= 0 && lv.selCaretLine >= 0) {
                selSLine = (std::max)(0, (std::min)(total - 1, lv.selAnchorLine));
                selELine = (std::max)(0, (std::min)(total - 1, lv.selCaretLine));
                selSCol = (std::min)(lv.lines[selSLine].size(), lv.selAnchorCol);
                selECol = (std::min)(lv.lines[selELine].size(), lv.selCaretCol);
                if (selELine < selSLine || (selELine == selSLine && selECol < selSCol)) {
                    std::swap(selSLine, selELine);
                    std::swap(selSCol, selECol);
                }
            }

            for (int i = startLn; i <= endLn; ++i) {
                int ly = bodyRect.y + (i - lv.scrollLine) * lv.lineHeight;
                Rect lineR{bodyRect.x, ly, bodyRect.w, lv.lineHeight};
                Rect lineClip = lineR.Intersect(bodyClip);
                if (lineClip.Empty()) continue;

                canvas.SetLogicalClip(lineClip);
                if (selSLine >= 0 && (selSLine != selELine || selSCol != selECol) &&
                    i >= selSLine && i <= selELine) {
                    const std::string& line = lv.lines[i];
                    size_t c0 = (i == selSLine) ? selSCol : 0;
                    size_t c1 = (i == selELine) ? selECol : line.size();
                    int textLeft = lineR.x + lv.paddingX;
                    int x0 = textLeft + textPainter.MeasureTextWidth(line.substr(0, c0), fs);
                    int x1 = (i < selELine)
                        ? (lineR.x + lineR.w - 2)
                        : (textLeft + textPainter.MeasureTextWidth(line.substr(0, c1), fs));
                    if (x1 > x0) {
                        canvas.FillLogicalRect({x0, ly, x1 - x0, lv.lineHeight}, {56, 112, 188, 255});
                    }
                }

                textPainter.DrawTextClipped(lv.lines[i], lineR, lineClip, {220, 224, 232, 255}, lv.paddingX, fs);
            }
        }
    }

    if (!track.Empty()) {
        Rect trackClip = track.Intersect(clip);
        if (!trackClip.Empty()) {
            canvas.SetLogicalClip(trackClip);
            canvas.FillLogicalRect(track, {26, 28, 36, 255});
            canvas.FillLogicalRect({track.x, track.y, 1, track.h}, {52, 56, 68, 255});
            Rect thumb = GetLogViewThumbRect(w);
            if (!thumb.Empty()) {
                Color tc = lv.draggingScrollbar ? Color{105, 165, 245, 255} : Color{74, 82, 98, 255};
                canvas.FillLogicalRect(thumb, tc);
            }
        }
    }

    canvas.SetLogicalClip(clip);
    canvas.DrawLogicalBorder(w.rect, {75, 80, 92, 255});
}

void Window::DrawSlider(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip) {
    const auto& sl = w.slider;
    const float fs = EffectiveFontScale(w);
    canvas.SetLogicalClip(clip);

    int valLabelW = static_cast<int>(std::lround(52 * fs));
    int trackX = w.rect.x + 6;
    int trackW = (std::max)(12, w.rect.w - valLabelW - 12);
    int trackH = (std::max)(4, static_cast<int>(std::lround(5 * fs)));
    int trackY = w.rect.y + (w.rect.h - trackH) / 2;

    double norm = (sl.maxVal > sl.minVal)
        ? static_cast<double>(sl.value - sl.minVal) / static_cast<double>(sl.maxVal - sl.minVal)
        : 0.0;
    norm = (std::max)(0.0, (std::min)(1.0, norm));
    int fillW = static_cast<int>(std::lround(norm * trackW));

    canvas.FillLogicalRect({trackX, trackY, trackW, trackH}, {42, 46, 56, 255});
    if (fillW > 0) {
        canvas.FillLogicalRect({trackX, trackY, fillW, trackH}, {72, 138, 224, 255});
    }
    canvas.DrawLogicalBorder({trackX, trackY, trackW, trackH}, {78, 84, 98, 255});

    int thumbW = (std::max)(8, static_cast<int>(std::lround(10 * fs)));
    int thumbH = (std::max)(14, w.rect.h - 4);
    int thumbX = trackX + fillW - (thumbW / 2);
    int thumbY = w.rect.y + (w.rect.h - thumbH) / 2;
    Color thumbBg = sl.dragging ? Color{110, 175, 255, 255}
                  : (w.hovered ? Color{95, 145, 215, 255} : Color{82, 92, 110, 255});
    canvas.FillLogicalRect({thumbX, thumbY, thumbW, thumbH}, thumbBg);
    canvas.DrawLogicalBorder({thumbX, thumbY, thumbW, thumbH}, {150, 175, 210, 255});

    std::string valStr = std::to_string(sl.value) + sl.valueSuffix;
    Rect valR{w.rect.x + w.rect.w - valLabelW, w.rect.y, valLabelW, w.rect.h};
    textPainter.DrawTextClipped(valStr, valR, clip, {230, 234, 242, 255}, 4, fs);
}

void Window::DrawTable(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip) {
    const auto& tbl = w.table;
    const float fs = EffectiveFontScale(w);
    const int numCols = static_cast<int>(tbl.columns.size());
    if (numCols <= 0) return;

    std::vector<int> colWidths(numCols, 0);
    int fixedSum = 0;
    int stretchCount = 0;
    for (int c = 0; c < numCols; ++c) {
        if (tbl.columns[c].fixedWidth > 0) {
            colWidths[c] = static_cast<int>(std::lround(tbl.columns[c].fixedWidth * fs));
            fixedSum += colWidths[c];
        } else {
            stretchCount++;
        }
    }
    int remW = (std::max)(0, w.rect.w - fixedSum);
    int stretchW = (stretchCount > 0) ? (remW / stretchCount) : 0;
    for (int c = 0; c < numCols; ++c) {
        if (colWidths[c] == 0) colWidths[c] = stretchW;
    }

    canvas.SetLogicalClip(clip);
    canvas.FillLogicalRect(w.rect, {22, 24, 30, 255});

    Rect hdrRect{w.rect.x, w.rect.y, w.rect.w, tbl.headerHeight};
    Rect hdrClip = hdrRect.Intersect(clip);
    if (!hdrClip.Empty()) {
        canvas.SetLogicalClip(hdrClip);
        canvas.FillLogicalRect(hdrRect, {38, 42, 52, 255});
        int cx = w.rect.x;
        for (int c = 0; c < numCols; ++c) {
            int cw = (c == numCols - 1) ? (w.rect.x + w.rect.w - cx) : colWidths[c];
            textPainter.DrawTextClipped(tbl.columns[c].header, {cx, w.rect.y, cw, tbl.headerHeight}, hdrClip, {210, 215, 225, 255}, 6, fs);
            if (c > 0) {
                canvas.FillLogicalRect({cx, w.rect.y, 1, w.rect.h}, {55, 60, 72, 255});
            }
            cx += cw;
        }
        canvas.FillLogicalRect({w.rect.x, w.rect.y + tbl.headerHeight - 1, w.rect.w, 1}, {75, 80, 92, 255});
    }

    for (int r = 0; r < static_cast<int>(tbl.rows.size()); ++r) {
        int ry = w.rect.y + tbl.headerHeight + r * tbl.rowHeight;
        Rect rowRect{w.rect.x, ry, w.rect.w, tbl.rowHeight};
        Rect rowClip = rowRect.Intersect(clip);
        if (rowClip.Empty()) continue;

        canvas.SetLogicalClip(rowClip);
        Color rowBg = (r % 2 == 0) ? Color{25, 27, 33, 255} : Color{30, 32, 40, 255};
        canvas.FillLogicalRect(rowRect, rowBg);

        int cx = w.rect.x;
        for (int c = 0; c < numCols; ++c) {
            int cw = (c == numCols - 1) ? (w.rect.x + w.rect.w - cx) : colWidths[c];
            if (c < static_cast<int>(tbl.rows[r].size())) {
                const auto& cell = tbl.rows[r][c];
                Color col = cell.hasCustomColor ? cell.color : Color{230, 232, 238, 255};
                textPainter.DrawTextClipped(cell.text, {cx, ry, cw, tbl.rowHeight}, rowClip, col, 6, fs);
            }
            if (c > 0) {
                canvas.FillLogicalRect({cx, ry, 1, tbl.rowHeight}, {52, 57, 68, 255});
            }
            cx += cw;
        }
    }

    canvas.SetLogicalClip(clip);
    canvas.DrawLogicalBorder(w.rect, {75, 80, 92, 255});
}

void Window::DrawComboPopup(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip) {
    Rect pop = GetComboPopupRect(w);
    const float fs = EffectiveFontScale(w);
    const int total = static_cast<int>(w.combo.items.size());
    const int vis   = GetComboVisibleCount(w);
    const bool hasScroll = (total > vis);
    const int sbW = hasScroll ? 6 : 0;

    canvas.SetLogicalClip(clip);
    canvas.FillLogicalRect(pop, {34, 37, 46, 255});

    int start = (std::max)(0, (std::min)(w.combo.scrollOffset, (std::max)(0, total - vis)));
    for (int row = 0; row < vis; ++row) {
        int i = start + row;
        if (i >= total) break;
        Rect itemR{pop.x, pop.y + row * w.combo.itemHeight, pop.w - sbW, w.combo.itemHeight};
        Rect itemClip = itemR.Intersect(clip);
        if (itemClip.Empty()) continue;
        if (i == w.combo.hoveredItem) {
            canvas.FillLogicalRect(itemClip, {58, 102, 175, 255});
        } else if (i == w.combo.selectedIndex) {
            canvas.FillLogicalRect(itemClip, {45, 52, 68, 255});
        }
        textPainter.DrawTextClipped(w.combo.items[i], itemR, itemClip, {235, 238, 245, 255}, w.paddingX, fs);
    }

    if (hasScroll && pop.h > 4) {
        Rect track{pop.x + pop.w - sbW, pop.y + 1, sbW - 1, pop.h - 2};
        canvas.FillLogicalRect(track, {26, 28, 36, 255});
        int thumbH = (std::max)(12, static_cast<int>((static_cast<double>(vis) / total) * track.h));
        int travel = (std::max)(1, track.h - thumbH);
        int maxScr = (std::max)(1, total - vis);
        int thumbY = track.y + static_cast<int>(std::lround((static_cast<double>(start) / maxScr) * travel));
        canvas.FillLogicalRect({track.x + 1, thumbY, (std::max)(2, track.w - 2), thumbH}, {95, 110, 138, 255});
    }

    canvas.DrawLogicalBorder(pop, {100, 150, 220, 255});
}

void Window::DrawMenuPopup(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip) {
    int idx = w.menuBar.openMenuIndex;
    if (idx < 0 || idx >= static_cast<int>(w.menuBar.menus.size())) return;

    Rect pop = GetMenuPopupRect(w, idx);
    const float fs = EffectiveFontScale(w);
    canvas.SetLogicalClip(clip);
    canvas.FillLogicalRect(pop, {34, 37, 46, 255});

    const auto& entries = w.menuBar.menus[idx].entries;
    int curY = pop.y;
    for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
        const auto& e = entries[i];
        if (e.separator) {
            canvas.FillLogicalRect({pop.x + 6, curY + 3, pop.w - 12, 1}, {75, 80, 92, 255});
            curY += 7;
            continue;
        }
        Rect itemR{pop.x, curY, pop.w, w.menuBar.itemHeight};
        Rect itemClip = itemR.Intersect(clip);
        if (!itemClip.Empty()) {
            if (i == w.menuBar.hoveredItemIndex) {
                canvas.FillLogicalRect(itemClip, {58, 102, 175, 255});
            }
            textPainter.DrawTextClipped(e.label, itemR, itemClip, {235, 238, 245, 255}, 10, fs);
            if (!e.shortcut.empty()) {
                int sw = textPainter.MeasureTextWidth(e.shortcut, fs);
                Rect scR{itemR.x + itemR.w - sw - 16, itemR.y, sw + 12, itemR.h};
                textPainter.DrawTextClipped(e.shortcut, scR, itemClip, {165, 172, 185, 255}, 2, fs);
            }
        }
        curY += w.menuBar.itemHeight;
    }
    canvas.DrawLogicalBorder(pop, {100, 150, 220, 255});
}

void Window::DrawWidget(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip) {
    canvas.SetLogicalClip(clip);
    const float fs = EffectiveFontScale(w);

    if (w.type == WidgetType::Custom && w.on_custom_draw) {
        w.on_custom_draw(w, canvas, textPainter, clip);
        return;
    }

    switch (w.type) {
        case WidgetType::Label: {
            Color c = !w.enabled ? Color{110, 115, 126, 255}
                    : (w.hasCustomTextColor ? w.textColor : Color{220, 220, 225, 255});
            textPainter.DrawTextClipped(w.text, w.rect, clip, c, 2, fs);
            break;
        }

        case WidgetType::Button: {
            Color bg = !w.enabled ? Color{34, 36, 44, 255}
                     : (w.pressed ? Color{36, 90, 150, 255}
                     : (w.hovered ? Color{64, 70, 84, 255} : Color{48, 52, 62, 255}));
            Color bd = !w.enabled ? Color{58, 62, 72, 255}
                     : (w.focused ? Color{90, 160, 240, 255} : Color{85, 90, 102, 255});
            Color fg = !w.enabled ? Color{110, 115, 126, 255} : Color{235, 235, 240, 255};

            canvas.FillLogicalRect(w.rect, bg);
            canvas.DrawLogicalBorder(w.rect, bd);
            textPainter.DrawTextClipped(w.text, w.rect, clip, fg, w.paddingX, fs);
            break;
        }

        case WidgetType::CheckBox: {
            int boxSize = (std::max)(12, static_cast<int>(std::lround(16.0f * fs)));
            Rect box{w.rect.x + 2, w.rect.y + (w.rect.h - boxSize) / 2, boxSize, boxSize};
            Color boxBg = !w.enabled ? Color{27, 29, 35, 255}
                        : (w.hovered ? Color{60, 66, 78, 255} : Color{40, 44, 52, 255});
            Color boxBd = !w.enabled ? Color{66, 70, 80, 255} : Color{110, 118, 132, 255};
            Color chkFg = !w.enabled ? Color{76, 108, 142, 255} : Color{80, 175, 255, 255};
            Color txtFg = !w.enabled ? Color{110, 115, 126, 255} : Color{225, 225, 230, 255};

            canvas.FillLogicalRect(box, boxBg);
            canvas.DrawLogicalBorder(box, boxBd);
            if (w.checked) {
                canvas.FillLogicalRect({box.x + 3, box.y + 3, box.w - 6, box.h - 6}, chkFg);
            }
            Rect labelRect{box.x + box.w + 6, w.rect.y, w.rect.w - (box.w + 8), w.rect.h};
            textPainter.DrawTextClipped(w.text, labelRect, clip, txtFg, 0, fs);
            break;
        }

        case WidgetType::TextInput:
        case WidgetType::StepInput: {
            const bool isStep = (w.type == WidgetType::StepInput);
            Rect textBoxR = isStep ? GetStepTextRect(w) : w.rect;

            Color bg = !w.enabled ? Color{25, 27, 33, 255}
                     : (w.focused ? Color{20, 22, 28, 255} : Color{32, 34, 42, 255});
            Color bd = !w.enabled ? Color{56, 60, 70, 255}
                     : (w.focused ? Color{90, 170, 255, 255} : Color{75, 80, 92, 255});
            Color fg = !w.enabled ? Color{110, 115, 126, 255} : Color{240, 240, 245, 255};

            canvas.FillLogicalRect(textBoxR, bg);
            canvas.DrawLogicalBorder(textBoxR, bd);

            const std::string& buf = w.input.buffer;
            int textLeft = textBoxR.x + w.paddingX;
            int innerPadY = (std::max)(3, static_cast<int>(std::lround(4.0f * fs)));
            int innerH = (std::max)(4, textBoxR.h - innerPadY * 2);

            if (w.enabled && w.focused && w.input.HasSelection() && !buf.empty()) {
                size_t s = (std::min)(w.input.SelStart(), buf.size());
                size_t e = (std::min)(w.input.SelEnd(), buf.size());
                int x1 = textLeft + textPainter.MeasureTextWidth(buf.substr(0, s), fs);
                int x2 = textLeft + textPainter.MeasureTextWidth(buf.substr(0, e), fs);
                if (x2 > x1) {
                    canvas.FillLogicalRect({x1, textBoxR.y + innerPadY, x2 - x1, innerH}, {56, 112, 188, 255});
                }
            }

            if (!buf.empty()) {
                textPainter.DrawTextClipped(buf, textBoxR, clip, fg, w.paddingX, fs);
            }

            if (w.enabled && w.focused) {
                size_t c = (std::min)(w.input.caret, buf.size());
                int caretX = textLeft + textPainter.MeasureTextWidth(buf.substr(0, c), fs);
                canvas.FillLogicalRect({caretX, textBoxR.y + innerPadY, 1, innerH}, {235, 242, 255, 255});
            }

            if (isStep) {
                auto DrawStepBtn = [&](const Rect& r, const char* sym, int partId) {
                    if (r.Empty()) return;
                    Color bBg = !w.enabled ? Color{30, 32, 39, 255}
                              : (w.stepInput.pressedPart == partId ? Color{36, 90, 150, 255}
                              : (w.stepInput.hoveredPart == partId ? Color{64, 70, 84, 255} : Color{46, 50, 60, 255}));
                    Color bBd = !w.enabled ? Color{56, 60, 70, 255} : Color{80, 86, 98, 255};
                    Color bFg = !w.enabled ? Color{105, 110, 120, 255} : Color{232, 236, 242, 255};
                    canvas.FillLogicalRect(r, bBg);
                    canvas.DrawLogicalBorder(r, bBd);
                    int symW = textPainter.MeasureTextWidth(sym, fs);
                    int padX = (std::max)(1, (r.w - symW) / 2);
                    textPainter.DrawTextClipped(sym, r, clip, bFg, padX, fs);
                };
                DrawStepBtn(GetStepMinusRect(w), "-", 1);
                DrawStepBtn(GetStepPlusRect(w), "+", 2);
            }
            break;
        }

        case WidgetType::ComboBox: {
            Color bg = w.hovered ? Color{56, 62, 74, 255} : Color{42, 46, 56, 255};
            canvas.FillLogicalRect(w.rect, bg);
            canvas.DrawLogicalBorder(w.rect, w.combo.open ? Color{90, 170, 255, 255} : Color{85, 90, 102, 255});
            std::string cur = (w.combo.selectedIndex >= 0 && w.combo.selectedIndex < static_cast<int>(w.combo.items.size()))
                              ? w.combo.items[w.combo.selectedIndex] : "";
            Rect textR{w.rect.x, w.rect.y, w.rect.w - 18, w.rect.h};
            textPainter.DrawTextClipped(cur, textR, clip, {235, 238, 245, 255}, w.paddingX, fs);
            canvas.DrawChevronDown(w.rect.x + w.rect.w - 10, w.rect.y + w.rect.h / 2, 6, {195, 200, 212, 255});
            break;
        }

        case WidgetType::CollapsingHeader: {
            Color bg = w.hovered ? Color{54, 64, 84, 255} : Color{42, 50, 66, 255};
            canvas.FillLogicalRect(w.rect, bg);
            canvas.DrawLogicalBorder(w.rect, {72, 84, 106, 255});
            int cx = w.rect.x + 11;
            int cy = w.rect.y + w.rect.h / 2;
            if (w.collapsed) {
                canvas.DrawChevronRight(cx, cy, 6, {215, 222, 235, 255});
            } else {
                canvas.DrawChevronDown(cx, cy, 6, {215, 222, 235, 255});
            }
            Rect textR{w.rect.x + 20, w.rect.y, w.rect.w - 22, w.rect.h};
            textPainter.DrawTextClipped(w.text, textR, clip, {235, 240, 250, 255}, 2, fs);
            break;
        }

        case WidgetType::MenuBar: {
            canvas.FillLogicalRect(w.rect, {34, 36, 44, 255});
            canvas.FillLogicalRect({w.rect.x, w.rect.y + w.rect.h - 1, w.rect.w, 1}, {65, 70, 82, 255});
            for (int m = 0; m < static_cast<int>(w.menuBar.menus.size()); ++m) {
                const auto& menu = w.menuBar.menus[m];
                if (m == w.menuBar.openMenuIndex || m == w.menuBar.hoveredMenuIndex) {
                    canvas.FillLogicalRect(menu.headerRect, {55, 85, 135, 255});
                }
                textPainter.DrawTextClipped(menu.title, menu.headerRect, clip, {230, 235, 242, 255}, 9, fs);
            }
            break;
        }

        case WidgetType::TabBar: {
            Color borderCol{78, 84, 98, 255};
            // bottom baseline spanning full width of the tab bar
            canvas.FillLogicalRect({w.rect.x, w.rect.y + w.rect.h - 1, w.rect.w, 1}, borderCol);

            for (int t = 0; t < static_cast<int>(w.tabBar.tabs.size()); ++t) {
                const auto& tab = w.tabBar.tabs[t];
                if (tab.tabRect.Empty()) continue;

                bool isSelected = (t == w.tabBar.selectedIndex);
                bool isHovered  = (!isSelected && t == w.tabBar.hoveredIndex && w.hovered);

                if (isSelected) {
                    // active tab merges down into the background and gets a top accent bar
                    canvas.FillLogicalRect(tab.tabRect, {26, 26, 31, 255});
                    canvas.FillLogicalRect({tab.tabRect.x, tab.tabRect.y, tab.tabRect.w, 1}, borderCol);
                    canvas.FillLogicalRect({tab.tabRect.x, tab.tabRect.y, 1, tab.tabRect.h}, borderCol);
                    canvas.FillLogicalRect({tab.tabRect.x + tab.tabRect.w - 1, tab.tabRect.y, 1, tab.tabRect.h}, borderCol);
                    canvas.FillLogicalRect({tab.tabRect.x + 1, tab.tabRect.y + 1, (std::max)(1, tab.tabRect.w - 2), 2}, {90, 170, 255, 255});
                    textPainter.DrawTextClipped(tab.title, tab.tabRect, clip, {242, 245, 252, 255}, w.tabBar.tabPaddingX, fs);
                } else {
                    Color bg = isHovered ? Color{48, 52, 64, 255} : Color{36, 38, 47, 255};
                    Rect inactiveR{tab.tabRect.x, tab.tabRect.y + 2, tab.tabRect.w, (std::max)(4, tab.tabRect.h - 3)};
                    canvas.FillLogicalRect(inactiveR, bg);
                    canvas.FillLogicalRect({inactiveR.x, inactiveR.y, inactiveR.w, 1}, {62, 67, 79, 255});
                    canvas.FillLogicalRect({inactiveR.x, inactiveR.y, 1, inactiveR.h}, {62, 67, 79, 255});
                    canvas.FillLogicalRect({inactiveR.x + inactiveR.w - 1, inactiveR.y, 1, inactiveR.h}, {62, 67, 79, 255});
                    textPainter.DrawTextClipped(tab.title, inactiveR, clip, {180, 186, 198, 255}, w.tabBar.tabPaddingX, fs);
                }
            }
            break;
        }

        case WidgetType::ListBox:
            DrawListBox(w, canvas, textPainter, clip);
            break;

        case WidgetType::LogView:
            DrawLogView(w, canvas, textPainter, clip);
            break;

        case WidgetType::Slider:
            DrawSlider(w, canvas, textPainter, clip);
            break;

        case WidgetType::ProgressBar: {
            canvas.FillLogicalRect(w.rect, {32, 35, 44, 255});
            float p = (std::max)(0.0f, (std::min)(1.0f, w.progress));
            int innerW = (std::max)(0, w.rect.w - 2);
            int fillW = static_cast<int>(std::lround(innerW * p));
            if (fillW > 0 && w.rect.h > 2) {
                canvas.FillLogicalRect({w.rect.x + 1, w.rect.y + 1, fillW, w.rect.h - 2}, {68, 138, 224, 255});
            }
            canvas.DrawLogicalBorder(w.rect, {78, 84, 98, 255});
            break;
        }

        case WidgetType::Separator: {
            Color c = w.hasCustomTextColor ? w.textColor : Color{65, 70, 82, 255};
            if (w.rect.w >= w.rect.h) {
                canvas.FillLogicalRect({w.rect.x, w.rect.y + w.rect.h / 2, w.rect.w, 1}, c);
            } else {
                canvas.FillLogicalRect({w.rect.x + w.rect.w / 2, w.rect.y, 1, w.rect.h}, c);
            }
            break;
        }

        case WidgetType::Table:
            DrawTable(w, canvas, textPainter, clip);
            break;

        default:
            break;
    }
}

} // namespace lynxui