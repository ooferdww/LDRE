/* lynxui: Window functions [header]
 * Author(s): ooferdww */

#pragma once

#include "lynxui_types.hpp"
#include "lynxui_widget.hpp"
#include "lynxui_draw.hpp"
#include <functional>
#include <string>
#include <vector>

namespace lynxui {

class Window {
public:
    virtual ~Window();

    int AddWidget(Widget w);
    Widget* FindWidget(int id);
    const Widget* FindWidget(int id) const;

    void SetWidgetText(int id, const std::string& text, Color* overrideColor = nullptr);
    void SetWidgetVisible(int id, bool visible);
    void SetWidgetRect(int id, const Rect& r);
    void SetWidgetSize(int id, int w, int h);
    void SetListBoxColumnWidth(int id, int colWidth);
    void SetListBoxRowHeight(int id, int rowHeight);
    void SetListBoxScrollbar(int id, bool visible, int width = 12, int wheelScrollRows = 3);
    void SyncListBox(int id, int totalRows, int currentRow, bool forceRedraw = false);
    void InvalidateListBoxRow(int id, int row);
    void SetLogText(int id, const std::string& text);
    void SetSliderValue(int id, int value);
    void SetProgressBar(int id, float progress);
    void SetWidgetEnabled(int id, bool enabled);
    void BindTabChild(int tabBarId, int tabIndex, int childWidgetId);
    void SetSelectedTab(int tabBarId, int tabIndex);
    void SetTableCell(int id, int row, int col, const std::string& text, Color* overrideColor = nullptr);
    void SetFocus(int id);

    void SetFontScale(float scale);
    float FontScale() const { return m_fontScale; }
    void SetWidgetFontScale(int id, float scale);
    float EffectiveFontScale(const Widget& w) const;
    int MeasureText(const std::string& text, float fontScale = 0.0f);

    void RecomputeAllMetrics();
    void PollStepRepeat(double dtSec);
    bool HasActiveStepRepeat() const;
    void CancelStepRepeat();
    void Defer(std::function<void()> fn);

    void HandleMouseMove(int mx, int my);
    void HandleMouseLeave();
    void HandleMouseDown(int mx, int my, MouseButton btn, bool shiftHeld = false);
    void HandleMouseUp(int mx, int my, MouseButton btn);
    void HandleMouseWheel(int mx, int my, int wheelSteps, bool rmbDown);
    void HandleKeyDown(KeyCode key, bool shiftHeld, bool ctrlHeld);
    void HandleKeyUp(KeyCode key, bool shiftHeld, bool ctrlHeld);
    void HandleChar(uint32_t codepoint);

    void PaintLogicalRegion(SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& logicalPaintRect);

    void InvalidateRectRegion(const Rect& r);
    void InvalidateAll();

    // modal child blocking: while child window is open, this window ignores all mouse/keyboard
    // input and automatically re-enables itself when child window closes or is destroyed
    void SetModalChild(Window* child);
    Window* ModalChild() const { return m_modalChild; }
    bool IsBlockedByModalChild() const;

    std::function<bool()> on_close_request;
    std::function<void()> on_close;
    std::function<void(int newW, int newH)> on_resize;

protected:
    void ClearModalLinks();

    virtual void RequestOsInvalidate(const Rect* logicalRect) = 0;
    virtual void SetOsCursor(CursorKind cursor) = 0;
    virtual void OnStepRepeatActiveChanged(bool) {}
    virtual void OnModalBlockedChanged(bool) {}
    virtual TextPainter* GetTextPainter() = 0;
    virtual void SetClipboard(const std::string&) {}
    virtual std::string GetClipboard() const { return ""; }
    virtual int GetClientWidth() const { return 0; }
    virtual int GetClientHeight() const { return 0; }

private:
    bool IsWidgetEffectivelyVisible(const Widget& w) const;
    int HitTest(int mx, int my) const;
    void UpdateHoverCursor();
    void FlushDeferred();
    void ApplyWidgetMetrics(Widget& w);
    void ClampListBoxScroll(Widget& w);
    void EnsureListBoxRowVisible(Widget& w, int row);
    Rect GetListBoxTrackRect(const Widget& w) const;
    Rect GetListBoxThumbRect(const Widget& w) const;
    void SetListBoxScrollFromThumbY(Widget& w, int thumbTopY);
    void ClampLogViewScroll(Widget& w);
    Rect GetLogViewTrackRect(const Widget& w) const;
    Rect GetLogViewThumbRect(const Widget& w) const;
    void SetLogViewScrollFromThumbY(Widget& w, int thumbTopY);
    void LogViewPosFromMouse(const Widget& w, int mx, int my, int& outLine, size_t& outCol);
    std::string GetLogViewSelectedText(const Widget& w) const;
    void UpdateSliderFromMouseX(Widget& w, int mx);
    Rect GetStepMinusRect(const Widget& w) const;
    Rect GetStepPlusRect(const Widget& w) const;
    Rect GetStepTextRect(const Widget& w) const;
    void ApplyStepDelta(Widget& w, int direction);
    void NormalizeStepInput(Widget& w);
    size_t CaretFromMouseX(const Widget& w, int mx);
    void CloseAllPopups();

    int GetComboVisibleCount(const Widget& w) const;
    Rect GetComboPopupRect(const Widget& w) const;
    Rect GetMenuPopupRect(const Widget& w, int menuIndex) const;

    void DrawWidget(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip);
    void DrawListBox(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip);
    void DrawLogView(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip);
    void DrawSlider(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip);
    void DrawTable(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip);
    void DrawComboPopup(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip);
    void DrawMenuPopup(const Widget& w, SoftwareCanvas& canvas, TextPainter& textPainter, const Rect& clip);

    std::vector<Widget> m_widgets;
    std::vector<std::function<void()>> m_deferred;
    int m_nextId = 1;
    int m_hoveredId = 0;
    int m_pressedId = 0;
    int m_focusedId = 0;
    bool m_shiftDown = false;
    bool m_ctrlDown = false;
    float m_fontScale = 1.0f;
    CursorKind m_activeCursor = CursorKind::Arrow;

    Window* m_modalChild = nullptr;
    Window* m_modalParent = nullptr;
};

} // namespace lynxui