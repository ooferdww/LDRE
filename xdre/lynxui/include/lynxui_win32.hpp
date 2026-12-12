/* lynxui: Windows functionality [header]
 * Author(s): ooferdww */

#pragma once

#include "lynxui_window.hpp"
#include "lynxui_fonts.hpp"
#include <chrono>
#include <string>
#include <unordered_map>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace lynxui {

class Win32Window : public Window, private TextPainter {
public:
    Win32Window();
    ~Win32Window() override;

    Win32Window(const Win32Window&) = delete;
    Win32Window& operator=(const Win32Window&) = delete;

    static void EnablePerMonitorDpiAwareness();

    bool Create(const std::string& title, int logicalX, int logicalY, int logicalW, int logicalH, bool isMainWindow = false, bool resizable = true);
    bool CreateRelativeTo(const Win32Window& parent, const std::string& title, int logicalW, int logicalH, int offsetX = 80, int offsetY = 80, bool resizable = true);
    void Show(bool shown = true);
    void BringToFront();
    void Close();
    bool IsOpen() const { return m_hwnd != nullptr; }
    bool GetWindowPos(int& outX, int& outY) const;
    HWND Handle() const { return m_hwnd; }

    int LogicalWidth() const { return ToLogicalCoord(m_bufW); }
    int LogicalHeight() const { return ToLogicalCoord(m_bufH); }

    bool SetEmbeddedFont(FontId fontId);
    FontId EmbeddedFont() const { return m_embeddedFont; }

    static void SetClipboardText(const std::string& utf8);
    static std::string GetClipboardText();

    // event loop with optional idle/periodic callback (primarily for async operations)
    static int RunMessageLoop(std::function<void()> onTick = nullptr);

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
    void DrawTextClipped(const std::string& text,
                         const Rect& bounds,
                         const Rect& clip,
                         Color color,
                         int paddingX,
                         float fontScale) override;
    int MeasureTextWidth(const std::string& text, float fontScale) override;
    int LineHeight(float fontScale) override;

    HFONT GetOrCreateFont(int physPixelHeight);
    void ClearFontCache();

    int ToLogicalCoord(int phys) const;
    void RecreateBackingBuffer(int physWidth, int physHeight);
    void DestroyBackingBuffer();

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    HWND m_hwnd = nullptr;
    HDC m_memDC = nullptr;
    HBITMAP m_dibBitmap = nullptr;
    HBITMAP m_oldBitmap = nullptr;
    HFONT m_oldFont = nullptr;
    HANDLE m_fontMemHandle = nullptr;
    FontId m_embeddedFont = FontId::Regular;
    std::wstring m_fontFamily = L"Open Sans";
    int m_fontWeight = FW_NORMAL;
    bool m_fontItalic = false;
    std::unordered_map<int, HFONT> m_fontCache;

    HCURSOR m_cursorArrow = nullptr;
    HCURSOR m_cursorIBeam = nullptr;
    HCURSOR m_activeCursorHandle = nullptr;

    uint32_t* m_pixels = nullptr;
    int m_bufW = 0;
    int m_bufH = 0;
    float m_dpiScale = 1.0f;
    bool m_isMainWindow = false;
    bool m_trackingMouse = false;
    bool m_stepTimerArmed = false;
    std::chrono::steady_clock::time_point m_lastStepTick{};
    SoftwareCanvas m_canvas;
};

} // namespace lynxui