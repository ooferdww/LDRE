/* lynxui: Windows functionality
 * Author(s): ooferdww */

#include "lynxui_win32.hpp"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace lynxui {

static const wchar_t* kWindowClassName = L"LynxUiWindowClass";
static bool s_classRegistered = false;

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &out[0], len);
    return out;
}

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &out[0], len, nullptr, nullptr);
    return out;
}

static KeyCode TranslateVKey(WPARAM vk) {
    switch (vk) {
        case VK_BACK:   return KeyCode::Backspace;
        case VK_DELETE: return KeyCode::Delete;
        case VK_RETURN: return KeyCode::Enter;
        case VK_ESCAPE: return KeyCode::Escape;
        case VK_TAB:    return KeyCode::Tab;
        case VK_LEFT:   return KeyCode::Left;
        case VK_RIGHT:  return KeyCode::Right;
        case VK_UP:     return KeyCode::Up;
        case VK_DOWN:   return KeyCode::Down;
        case VK_HOME:   return KeyCode::Home;
        case VK_END:    return KeyCode::End;
        case 'A':       return KeyCode::KeyA;
        case 'C':       return KeyCode::KeyC;
        case 'V':       return KeyCode::KeyV;
        case 'X':       return KeyCode::KeyX;
        default:        return KeyCode::Unknown;
    }
}

void Win32Window::EnablePerMonitorDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetDpiCtxFn>(reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (fn && fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            return;
        }
    }
    SetProcessDPIAware();
}

static float QueryWindowDpiScale(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<GetDpiForWindowFn>(reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        if (fn) {
            UINT dpi = fn(hwnd);
            if (dpi > 0) return static_cast<float>(dpi) / 96.0f;
        }
    }
    HDC hdc = GetDC(hwnd);
    int dpiX = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return (dpiX > 0) ? (static_cast<float>(dpiX) / 96.0f) : 1.0f;
}

Win32Window::Win32Window() {
    m_cursorArrow = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    m_cursorIBeam = LoadCursorW(nullptr, MAKEINTRESOURCEW(32513));
    m_activeCursorHandle = m_cursorArrow;
    SetEmbeddedFont(FontId::Regular);
}

Win32Window::~Win32Window() {
    Close();
    DestroyBackingBuffer();
    if (m_fontMemHandle) {
        RemoveFontMemResourceEx(m_fontMemHandle);
        m_fontMemHandle = nullptr;
    }
}

int Win32Window::ToLogicalCoord(int phys) const {
    return (m_dpiScale > 0.0f) ? static_cast<int>(std::lround(phys / m_dpiScale)) : phys;
}

void Win32Window::SetClipboardText(const std::string& utf8) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    std::wstring w = Utf8ToWide(utf8);
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hMem) {
        void* dst = GlobalLock(hMem);
        if (dst) {
            std::memcpy(dst, w.c_str(), bytes);
            GlobalUnlock(hMem);
            if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
                GlobalFree(hMem);
            }
        } else {
            GlobalFree(hMem);
        }
    }
    CloseClipboard();
}

std::string Win32Window::GetClipboardText() {
    if (!OpenClipboard(nullptr)) return "";
    std::string result;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* wStr = static_cast<const wchar_t*>(GlobalLock(hData));
        if (wStr) {
            result = WideToUtf8(wStr);
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return result;
}

bool Win32Window::Create(const std::string& title, int logicalX, int logicalY, int logicalW, int logicalH, bool isMainWindow, bool resizable) {
    EnablePerMonitorDpiAwareness();

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    if (!s_classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc   = &Win32Window::WndProc;
        wc.hInstance     = hInst;
        wc.hCursor       = nullptr;
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kWindowClassName;
        if (!RegisterClassExW(&wc)) return false;
        s_classRegistered = true;
    }

    m_isMainWindow = isMainWindow;
    std::wstring wTitle = Utf8ToWide(title);

    float initialScale = QueryWindowDpiScale(nullptr);
    int physW = static_cast<int>(std::lround(logicalW * initialScale));
    int physH = static_cast<int>(std::lround(logicalH * initialScale));

    RECT adj{0, 0, physW, physH};
    DWORD style = resizable ? WS_OVERLAPPEDWINDOW : (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU);
    AdjustWindowRect(&adj, style, FALSE);

    m_hwnd = CreateWindowExW(
        0,
        kWindowClassName,
        wTitle.c_str(),
        style,
        (logicalX >= 0) ? logicalX : CW_USEDEFAULT,
        (logicalY >= 0) ? logicalY : CW_USEDEFAULT,
        adj.right - adj.left,
        adj.bottom - adj.top,
        nullptr, nullptr, hInst, this
    );

    if (!m_hwnd) return false;

    float actualScale = QueryWindowDpiScale(m_hwnd);
    if (std::fabs(actualScale - initialScale) > 0.01f) {
        m_dpiScale = actualScale;
        RECT r2{0, 0, static_cast<int>(std::lround(logicalW * actualScale)), static_cast<int>(std::lround(logicalH * actualScale))};
        AdjustWindowRect(&r2, style, FALSE);
        SetWindowPos(m_hwnd, nullptr, 0, 0, r2.right - r2.left, r2.bottom - r2.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        m_dpiScale = actualScale;
    }

    RECT clientRc{};
    GetClientRect(m_hwnd, &clientRc);
    RecreateBackingBuffer(clientRc.right - clientRc.left, clientRc.bottom - clientRc.top);
    RecomputeAllMetrics();
    return true;
}

bool Win32Window::CreateRelativeTo(const Win32Window& parent, const std::string& title, int logicalW, int logicalH, int offsetX, int offsetY, bool resizable) {
    if (GetCapture() != nullptr) {
        ReleaseCapture();
    }

    int startX = -1;
    int startY = -1;
    int px = 0, py = 0;
    if (parent.GetWindowPos(px, py)) {
        startX = (std::max)(0, px + offsetX);
        startY = (std::max)(0, py + offsetY);
    }

    if (!Create(title, startX, startY, logicalW, logicalH, false, resizable)) {
        return false;
    }

    SetEmbeddedFont(parent.EmbeddedFont());
    SetFontScale(parent.FontScale());
    return true;
}

bool Win32Window::SetEmbeddedFont(FontId fontId) {
    if (m_fontMemHandle) {
        RemoveFontMemResourceEx(m_fontMemHandle);
        m_fontMemHandle = nullptr;
    }

    const auto& desc = GetEmbeddedFont(fontId);
    DWORD numInstalled = 0;
    m_fontMemHandle = AddFontMemResourceEx(
        const_cast<uint8_t*>(desc.data),
        static_cast<DWORD>(desc.size),
        nullptr,
        &numInstalled
    );

    m_embeddedFont = desc.id;
    m_fontFamily = Utf8ToWide(desc.familyName);
    m_fontWeight = desc.weight;
    m_fontItalic = desc.italic;

    ClearFontCache();
    RecomputeAllMetrics();
    InvalidateAll();
    return (m_fontMemHandle != nullptr);
}

void Win32Window::Show(bool shown) {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, shown ? SW_SHOW : SW_HIDE);
    if (shown) UpdateWindow(m_hwnd);
}

void Win32Window::BringToFront() {
    if (!m_hwnd) return;
    if (IsIconic(m_hwnd)) {
        ShowWindow(m_hwnd, SW_RESTORE);
    }
    SetForegroundWindow(m_hwnd);
}

bool Win32Window::GetWindowPos(int& outX, int& outY) const {
    if (!m_hwnd || IsIconic(m_hwnd)) return false;
    RECT rc{};
    if (GetWindowRect(m_hwnd, &rc) && rc.left >= 0 && rc.top >= 0) {
        outX = rc.left;
        outY = rc.top;
        return true;
    }
    return false;
}

void Win32Window::OnModalBlockedChanged(bool blocked) {
    if (!m_hwnd) return;
    EnableWindow(m_hwnd, blocked ? FALSE : TRUE);
    if (!blocked) {
        SetForegroundWindow(m_hwnd);
    }
}

void Win32Window::Close() {
    ClearModalLinks();
    if (m_hwnd) {
        bool postQuit = m_isMainWindow;
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
        if (postQuit) {
            PostQuitMessage(0);
        }
    }
}

void Win32Window::SetOsCursor(CursorKind cursor) {
    m_activeCursorHandle = (cursor == CursorKind::IBeam && m_cursorIBeam) ? m_cursorIBeam : m_cursorArrow;
    if (m_activeCursorHandle) {
        SetCursor(m_activeCursorHandle);
    }
}

void Win32Window::OnStepRepeatActiveChanged(bool active) {
    static constexpr UINT_PTR kStepRepeatTimerId = 0x4C59;
    static constexpr UINT kStepRepeatTickMs = 25;

    if (active) {
        m_lastStepTick = std::chrono::steady_clock::now();
        if (m_hwnd && !m_stepTimerArmed) {
            if (SetTimer(m_hwnd, kStepRepeatTimerId, kStepRepeatTickMs, nullptr) != 0) {
                m_stepTimerArmed = true;
            }
        }
    } else {
        if (m_hwnd && m_stepTimerArmed) {
            KillTimer(m_hwnd, kStepRepeatTimerId);
        }
        m_stepTimerArmed = false;
    }
}

void Win32Window::RequestOsInvalidate(const Rect* logicalRect) {
    if (!m_hwnd) return;
    if (!logicalRect) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return;
    }
    Rect phys = logicalRect->ScaleToPhysical(m_dpiScale);
    RECT rc{phys.x, phys.y, phys.x + phys.w, phys.y + phys.h};
    InvalidateRect(m_hwnd, &rc, FALSE);
}

HFONT Win32Window::GetOrCreateFont(int physPixelHeight) {
    int clamped = (std::max)(8, (std::min)(128, physPixelHeight));
    auto it = m_fontCache.find(clamped);
    if (it != m_fontCache.end()) {
        return it->second;
    }

    HFONT hf = CreateFontW(
        -clamped, 0, 0, 0, m_fontWeight, m_fontItalic ? TRUE : FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, m_fontFamily.c_str()
    );
    if (hf) {
        m_fontCache[clamped] = hf;
    }
    return hf;
}

void Win32Window::ClearFontCache() {
    if (m_memDC && m_oldFont) {
        SelectObject(m_memDC, m_oldFont);
        m_oldFont = nullptr;
    }
    for (auto& kv : m_fontCache) {
        if (kv.second) DeleteObject(kv.second);
    }
    m_fontCache.clear();
}

int Win32Window::MeasureTextWidth(const std::string& text, float fontScale) {
    if (text.empty()) return 0;
    int physFontPx = static_cast<int>(std::lround(13.5f * fontScale * m_dpiScale));
    if (!m_memDC) {
        return static_cast<int>(std::lround(text.size() * 6.8f * fontScale));
    }
    HFONT hf = GetOrCreateFont(physFontPx);
    if (hf) SelectObject(m_memDC, hf);

    std::wstring wText = Utf8ToWide(text);
    SIZE sz{};
    if (GetTextExtentPoint32W(m_memDC, wText.c_str(), static_cast<int>(wText.size()), &sz)) {
        return ToLogicalCoord(sz.cx);
    }
    return static_cast<int>(std::lround(text.size() * 6.8f * fontScale));
}

int Win32Window::LineHeight(float fontScale) {
    int physFontPx = static_cast<int>(std::lround(13.5f * fontScale * m_dpiScale));
    if (!m_memDC) {
        return static_cast<int>(std::lround(15.0f * fontScale));
    }
    HFONT hf = GetOrCreateFont(physFontPx);
    if (hf) SelectObject(m_memDC, hf);

    TEXTMETRICW tm{};
    if (GetTextMetricsW(m_memDC, &tm)) {
        return (std::max)(12, ToLogicalCoord(tm.tmHeight));
    }
    return static_cast<int>(std::lround(16.0f * fontScale));
}

void Win32Window::RecreateBackingBuffer(int physWidth, int physHeight) {
    if (physWidth <= 0 || physHeight <= 0) return;

    m_dpiScale = QueryWindowDpiScale(m_hwnd);
    DestroyBackingBuffer();

    HDC screenDC = GetDC(m_hwnd);
    if (!screenDC) return;

    m_memDC = CreateCompatibleDC(screenDC);
    ReleaseDC(m_hwnd, screenDC);
    if (!m_memDC) return;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = physWidth;
    bmi.bmiHeader.biHeight      = -physHeight; // top-down DIB
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    m_dibBitmap = CreateDIBSection(m_memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!m_dibBitmap || !bits) {
        DestroyBackingBuffer();
        return;
    }

    m_oldBitmap = static_cast<HBITMAP>(SelectObject(m_memDC, m_dibBitmap));

    HFONT defaultFont = GetOrCreateFont(static_cast<int>(std::lround(13.5f * m_dpiScale)));
    if (defaultFont) {
        m_oldFont = static_cast<HFONT>(SelectObject(m_memDC, defaultFont));
    }

    SetBkMode(m_memDC, TRANSPARENT);

    m_pixels = static_cast<uint32_t*>(bits);
    m_bufW   = physWidth;
    m_bufH   = physHeight;
    m_canvas.Bind(m_pixels, m_bufW, m_bufH, m_dpiScale);
}

void Win32Window::DestroyBackingBuffer() {
    ClearFontCache();
    if (m_memDC) {
        if (m_oldBitmap) {
            SelectObject(m_memDC, m_oldBitmap);
            m_oldBitmap = nullptr;
        }
        if (m_dibBitmap) {
            DeleteObject(m_dibBitmap);
            m_dibBitmap = nullptr;
        }
        DeleteDC(m_memDC);
        m_memDC = nullptr;
    }
    m_pixels = nullptr;
    m_bufW = 0;
    m_bufH = 0;
    m_canvas.Bind(nullptr, 0, 0, 1.0f);
}

void Win32Window::DrawTextClipped(const std::string& text,
                                  const Rect& bounds,
                                  const Rect& clip,
                                  Color color,
                                  int paddingX,
                                  float fontScale) {
    if (!m_memDC || text.empty() || clip.Empty()) return;

    int physFontPx = static_cast<int>(std::lround(13.5f * fontScale * m_dpiScale));
    HFONT hf = GetOrCreateFont(physFontPx);
    if (hf) {
        SelectObject(m_memDC, hf);
    }

    std::wstring wText = Utf8ToWide(text);
    SetTextColor(m_memDC, RGB(color.r, color.g, color.b));

    Rect physBounds = bounds.ScaleToPhysical(m_dpiScale);
    Rect physClip   = clip.ScaleToPhysical(m_dpiScale);
    int physPad     = static_cast<int>(std::lround(paddingX * m_dpiScale));

    int saved = SaveDC(m_memDC);
    IntersectClipRect(m_memDC, physClip.x, physClip.y, physClip.x + physClip.w, physClip.y + physClip.h);

    RECT rc{physBounds.x + physPad, physBounds.y, physBounds.x + physBounds.w - physPad, physBounds.y + physBounds.h};
    DrawTextW(m_memDC, wText.c_str(), static_cast<int>(wText.size()), &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    RestoreDC(m_memDC, saved);
}

LRESULT CALLBACK Win32Window::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    Win32Window* self = nullptr;

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Win32Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        LRESULT res = self->HandleMessage(msg, wParam, lParam);
        if (msg == WM_NCDESTROY) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            self->m_hwnd = nullptr;
            self->DestroyBackingBuffer();
        }
        return res;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT Win32Window::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && m_activeCursorHandle) {
                if (GetCursor() != m_activeCursorHandle) {
                    SetCursor(m_activeCursorHandle);
                }
                return TRUE;
            }
            break;

        case WM_DPICHANGED: {
            UINT newDpi = HIWORD(wParam);
            if (newDpi > 0) m_dpiScale = static_cast<float>(newDpi) / 96.0f;
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                SetWindowPos(
                    m_hwnd, nullptr,
                    suggested->left, suggested->top,
                    suggested->right - suggested->left,
                    suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE
                );
            }
            return 0;
        }

        case WM_SIZE: {
            int w = LOWORD(lParam);
            int h = HIWORD(lParam);
            if (w > 0 && h > 0) {
                RecreateBackingBuffer(w, h);
                RecomputeAllMetrics();
                if (on_resize) {
                    on_resize(ToLogicalCoord(w), ToLogicalCoord(h));
                }
                InvalidateAll();
            }
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(m_hwnd, &ps);
            if (hdc && m_memDC && m_pixels) {
                Rect physDirty{
                    ps.rcPaint.left,
                    ps.rcPaint.top,
                    ps.rcPaint.right - ps.rcPaint.left,
                    ps.rcPaint.bottom - ps.rcPaint.top
                };
                if (!physDirty.Empty()) {
                    Rect logicalDirty = Rect::FromPhysical(physDirty, m_dpiScale);
                    PaintLogicalRegion(m_canvas, *this, logicalDirty);
                    BitBlt(hdc, physDirty.x, physDirty.y, physDirty.w, physDirty.h, m_memDC, physDirty.x, physDirty.y, SRCCOPY);
                }
            }
            EndPaint(m_hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!m_trackingMouse) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, m_hwnd, 0};
                TrackMouseEvent(&tme);
                m_trackingMouse = true;
            }
            int mx = GET_X_LPARAM(lParam);
            int my = GET_Y_LPARAM(lParam);
            MSG nextMove{};
            while (PeekMessageW(&nextMove, m_hwnd, WM_MOUSEMOVE, WM_MOUSEMOVE, PM_REMOVE)) {
                mx = GET_X_LPARAM(nextMove.lParam);
                my = GET_Y_LPARAM(nextMove.lParam);
            }
            HandleMouseMove(ToLogicalCoord(mx), ToLogicalCoord(my));
            return 0;
        }

        case WM_TIMER: {
            static constexpr UINT_PTR kStepRepeatTimerId = 0x4C59;
            if (wParam == kStepRepeatTimerId) {
                auto now = std::chrono::steady_clock::now();
                double dtSec = std::chrono::duration<double>(now - m_lastStepTick).count();
                m_lastStepTick = now;
                if (dtSec > 1.0) dtSec = 1.0;
                PollStepRepeat(dtSec);
                if (!HasActiveStepRepeat()) {
                    OnStepRepeatActiveChanged(false);
                }
                return 0;
            }
            break;
        }

        case WM_CAPTURECHANGED:
            if (reinterpret_cast<HWND>(lParam) != m_hwnd) {
                CancelStepRepeat();
            }
            break;

        case WM_KILLFOCUS:
            if (GetCapture() == m_hwnd) ReleaseCapture();
            CancelStepRepeat();
            HandleKeyUp(KeyCode::Unknown, false, false);
            return 0;

        case WM_MOUSELEAVE:
            m_trackingMouse = false;
            HandleMouseLeave();
            return 0;

        case WM_LBUTTONDOWN: {
            SetCapture(m_hwnd);
            bool shiftHeld = (wParam & MK_SHIFT) != 0;
            HandleMouseDown(ToLogicalCoord(GET_X_LPARAM(lParam)), ToLogicalCoord(GET_Y_LPARAM(lParam)), MouseButton::Left, shiftHeld);
            return 0;
        }

        case WM_LBUTTONUP:
            if (GetCapture() == m_hwnd) ReleaseCapture();
            HandleMouseUp(ToLogicalCoord(GET_X_LPARAM(lParam)), ToLogicalCoord(GET_Y_LPARAM(lParam)), MouseButton::Left);
            return 0;

        case WM_MOUSEWHEEL: {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(m_hwnd, &pt);
            int delta = GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
            bool rmb = (GET_KEYSTATE_WPARAM(wParam) & MK_RBUTTON) != 0;
            HandleMouseWheel(ToLogicalCoord(pt.x), ToLogicalCoord(pt.y), delta, rmb);
            return 0;
        }

        case WM_KEYDOWN:
        case WM_KEYUP: {
            bool shiftHeld = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            bool ctrlHeld  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (msg == WM_KEYDOWN) {
                HandleKeyDown(TranslateVKey(wParam), shiftHeld, ctrlHeld);
            } else {
                HandleKeyUp(TranslateVKey(wParam), shiftHeld, ctrlHeld);
            }
            return 0;
        }

        case WM_CHAR:
            HandleChar(static_cast<uint32_t>(wParam));
            return 0;

        case WM_CLOSE:
            if (on_close_request && !on_close_request()) {
                return 0;
            }
            CancelStepRepeat();
            ClearModalLinks();
            if (on_close) on_close();
            if (m_isMainWindow) {
                PostQuitMessage(0);
            }
            DestroyWindow(m_hwnd);
            return 0;

        case WM_DESTROY:
            ClearModalLinks();
            OnStepRepeatActiveChanged(false);
            break;
    }

    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

int Win32Window::RunMessageLoop(std::function<void()> onTick) {
    MSG msg{};
    if (!onTick) {
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return static_cast<int>(msg.wParam);
    }

    ULONGLONG lastTickMs = 0;
    while (true) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                return static_cast<int>(msg.wParam);
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        ULONGLONG nowMs = GetTickCount64();
        ULONGLONG elapsed = nowMs - lastTickMs;
        if (elapsed >= 16) {
            onTick();
            lastTickMs = nowMs;
            elapsed = 0;
        }

        DWORD waitMs = static_cast<DWORD>(16 - elapsed);
        MsgWaitForMultipleObjects(0, nullptr, FALSE, waitMs, QS_ALLINPUT);
    }
}

} // namespace lynxui