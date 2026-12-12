/* lynxui: X11 functionality [header]
 * Author(s): ooferdww */

#pragma once

#include "lynxui_window.hpp"
#include "lynxui_fonts.hpp"
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lynxui {

class X11Window : public Window, private TextPainter {
public:
    using NativeHandle = unsigned long;

    X11Window();
    ~X11Window() override;

    X11Window(const X11Window&) = delete;
    X11Window& operator=(const X11Window&) = delete;

    static void EnablePerMonitorDpiAwareness();

    bool Create(const std::string& title, int logicalX, int logicalY, int logicalW, int logicalH, bool isMainWindow = false, bool resizable = true);
    bool CreateRelativeTo(const X11Window& parent, const std::string& title, int logicalW, int logicalH, int offsetX = 80, int offsetY = 80, bool resizable = true);
    void Show(bool shown = true);
    void BringToFront();
    void Close();
    bool IsOpen() const { return m_window != 0; }
    bool GetWindowPos(int& outX, int& outY) const;
    NativeHandle Handle() const { return m_window; }

    int LogicalWidth() const { return ToLogicalCoord(m_bufW); }
    int LogicalHeight() const { return ToLogicalCoord(m_bufH); }

    bool SetEmbeddedFont(FontId fontId);
    FontId EmbeddedFont() const { return m_embeddedFont; }

    static void SetClipboardText(const std::string& utf8);
    static std::string GetClipboardText();

    static int RunMessageLoop(std::function<void()> onTick = nullptr);
    static void RunModalLoop(X11Window& modalWin);

protected:
    void RequestOsInvalidate(const Rect* logicalRect) override;
    void SetOsCursor(CursorKind cursor) override;
    void OnStepRepeatActiveChanged(bool active) override;
    void OnModalBlockedChanged(bool blocked) override;
    TextPainter* GetTextPainter() override { return this; }
    void SetClipboard(const std::string& utf8) override { SetClipboardText(utf8); }
    std::string GetClipboard() const override { return GetClipboardText(); }
    int GetClientWidth() const override { return LogicalWidth(); }
    int GetClientHeight() const override { return LogicalHeight(); }

private:
    struct Impl;

    void DrawTextClipped(const std::string& text,
                         const Rect& bounds,
                         const Rect& clip,
                         Color color,
                         int paddingX,
                         float fontScale) override;
    int MeasureTextWidth(const std::string& text, float fontScale) override;
    int LineHeight(float fontScale) override;

    int ToLogicalCoord(int phys) const;
    void RecreateBackingBuffer(int physWidth, int physHeight);
    void DestroyBackingBuffer();
    void FlushPaint();
    void TickStepRepeat();

    std::unique_ptr<Impl> m_impl;
    NativeHandle m_window = 0;
    FontId m_embeddedFont = FontId::Regular;

    std::vector<uint32_t> m_pixelBuf;
    int m_bufW = 0;
    int m_bufH = 0;
    float m_dpiScale = 1.0f;
    bool m_isMainWindow = false;
    bool m_mapped = false;
    bool m_needsPaint = false;
    Rect m_dirtyPhysRect{};
    std::chrono::steady_clock::time_point m_lastPaintTime{};

    bool m_stepTimerArmed = false;
    std::chrono::steady_clock::time_point m_lastStepTick{};
    SoftwareCanvas m_canvas;
};

} // namespace lynxui
