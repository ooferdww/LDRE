/* lynxui: X11 functionality
 * Author(s): ooferdww */

#include "lynxui_x11.hpp"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <malloc.h>
#include <poll.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

// todo: port to native wayland once framework functionality is good enough

namespace lynxui {

namespace {

struct CachedGlyph {
    int width = 0;
    int height = 0;
    int bearingX = 0;
    int bearingY = 0;
    int advanceX = 0;
    std::vector<uint8_t> alpha;
};

struct FontSizeCache {
    int pixelHeight = 14;
    int ascender = 11;
    int descender = 3;
    int lineHeight = 16;
    std::unordered_map<uint32_t, CachedGlyph> glyphs;
};

struct SharedFontEntry {
    FT_Face ftFace = nullptr;
    int activeFtPixelSize = 0;
    std::unordered_map<int, FontSizeCache> sizeCaches;
};

struct X11GlobalState {
    Display* dpy = nullptr;
    int screen = 0;
    Atom wmDeleteWindow = 0;
    Atom netWmName = 0;
    Atom utf8String = 0;
    Atom motifWmHints = 0;
    Atom clipboardAtom = 0;
    Atom targetsAtom = 0;
    Atom incrAtom = 0;
    Atom clipPropAtom = 0;

    Cursor cursorArrow = 0;
    Cursor cursorIBeam = 0;

    FT_Library ftLib = nullptr;
    std::unordered_map<int, SharedFontEntry> sharedFonts;
    bool quitRequested = false;

    std::unordered_map<::Window, X11Window*> windows;
    std::string clipboardText;
    ::Window clipboardOwner = 0;
};

X11GlobalState& G() {
    static X11GlobalState s;
    return s;
}

bool EnsureX11Initialized() {
    auto& g = G();
    if (g.dpy) return true;

    g.dpy = XOpenDisplay(nullptr);
    if (!g.dpy) return false;

    g.screen         = DefaultScreen(g.dpy);
    g.wmDeleteWindow = XInternAtom(g.dpy, "WM_DELETE_WINDOW", False);
    g.netWmName      = XInternAtom(g.dpy, "_NET_WM_NAME", False);
    g.utf8String     = XInternAtom(g.dpy, "UTF8_STRING", False);
    g.motifWmHints   = XInternAtom(g.dpy, "_MOTIF_WM_HINTS", False);
    g.clipboardAtom  = XInternAtom(g.dpy, "CLIPBOARD", False);
    g.targetsAtom    = XInternAtom(g.dpy, "TARGETS", False);
    g.incrAtom       = XInternAtom(g.dpy, "INCR", False);
    g.clipPropAtom   = XInternAtom(g.dpy, "LYNXUI_CLIPBOARD_PROP", False);

    g.cursorArrow = XCreateFontCursor(g.dpy, XC_left_ptr);
    g.cursorIBeam = XCreateFontCursor(g.dpy, XC_xterm);

    if (!g.ftLib) {
        if (FT_Init_FreeType(&g.ftLib) != 0) {
            g.ftLib = nullptr;
        }
    }
    return true;
}

float QueryX11DpiScale(Display* dpy) {
    if (!dpy) return 1.0f;
    const char* xrm = XResourceManagerString(dpy);
    if (xrm) {
        const char* pos = std::strstr(xrm, "Xft.dpi:");
        if (pos) {
            pos += 8;
            while (*pos == ' ' || *pos == '\t') ++pos;
            double dpi = std::atof(pos);
            if (dpi >= 48.0 && dpi <= 384.0) {
                return static_cast<float>(dpi / 96.0);
            }
        }
    }
    return 1.0f;
}

Rect UnionPhysRect(const Rect& a, const Rect& b) {
    if (a.Empty()) return b;
    if (b.Empty()) return a;
    int nx = (std::min)(a.x, b.x);
    int ny = (std::min)(a.y, b.y);
    int nr = (std::max)(a.x + a.w, b.x + b.w);
    int nb = (std::max)(a.y + a.h, b.y + b.h);
    return {nx, ny, nr - nx, nb - ny};
}

KeyCode TranslateKeySym(KeySym ks) {
    switch (ks) {
        case XK_BackSpace: return KeyCode::Backspace;
        case XK_Delete:    return KeyCode::Delete;
        case XK_Return:
        case XK_KP_Enter:  return KeyCode::Enter;
        case XK_Escape:    return KeyCode::Escape;
        case XK_Tab:       return KeyCode::Tab;
        case XK_Left:      return KeyCode::Left;
        case XK_Right:     return KeyCode::Right;
        case XK_Up:        return KeyCode::Up;
        case XK_Down:      return KeyCode::Down;
        case XK_Home:      return KeyCode::Home;
        case XK_End:       return KeyCode::End;
        case XK_a:
        case XK_A:         return KeyCode::KeyA;
        case XK_c:
        case XK_C:         return KeyCode::KeyC;
        case XK_v:
        case XK_V:         return KeyCode::KeyV;
        case XK_x:
        case XK_X:         return KeyCode::KeyX;
        default:           return KeyCode::Unknown;
    }
}

uint32_t DecodeUtf8Next(const std::string& s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
        ++i;
        return c;
    }
    uint32_t cp = '?';
    size_t extra = 0;
    if ((c & 0xE0) == 0xC0)      { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else { ++i; return '?'; }

    if (i + extra >= s.size()) {
        i = s.size();
        return '?';
    }
    for (size_t k = 1; k <= extra; ++k) {
        unsigned char cc = static_cast<unsigned char>(s[i + k]);
        if ((cc & 0xC0) != 0x80) {
            ++i;
            return '?';
        }
        cp = (cp << 6) | (cc & 0x3F);
    }
    i += extra + 1;
    return cp;
}

SharedFontEntry* GetOrLoadSharedFont(FontId fontId) {
    if (!EnsureX11Initialized() || !G().ftLib) return nullptr;
    int key = static_cast<int>(fontId);
    auto& g = G();
    auto it = g.sharedFonts.find(key);
    if (it != g.sharedFonts.end()) {
        return it->second.ftFace ? &it->second : nullptr;
    }

    const auto& desc = GetEmbeddedFont(fontId);
    SharedFontEntry entry{};
    if (desc.data && desc.size > 0) {
        if (FT_New_Memory_Face(g.ftLib,
                               reinterpret_cast<const FT_Byte*>(desc.data),
                               static_cast<FT_Long>(desc.size),
                               0,
                               &entry.ftFace) != 0) {
            entry.ftFace = nullptr;
        }
    }
    auto res = g.sharedFonts.emplace(key, std::move(entry));
    return res.first->second.ftFace ? &res.first->second : nullptr;
}

} // namespace

struct X11Window::Impl {
    GC gc = nullptr;
    XImage* ximage = nullptr;
    SharedFontEntry* sharedFont = nullptr;
    Cursor activeCursor = 0;

    FontSizeCache* GetFontCache(int physPx) {
        if (!sharedFont || !sharedFont->ftFace) return nullptr;
        int clamped = (std::max)(8, (std::min)(128, physPx));
        auto it = sharedFont->sizeCaches.find(clamped);
        if (it != sharedFont->sizeCaches.end()) {
            return &it->second;
        }

        if (sharedFont->activeFtPixelSize != clamped) {
            FT_Set_Pixel_Sizes(sharedFont->ftFace, 0, static_cast<FT_UInt>(clamped));
            sharedFont->activeFtPixelSize = clamped;
        }

        FontSizeCache cache{};
        cache.pixelHeight = clamped;
        cache.ascender    = static_cast<int>(sharedFont->ftFace->size->metrics.ascender >> 6);
        cache.descender   = static_cast<int>(-(sharedFont->ftFace->size->metrics.descender >> 6));
        int h             = static_cast<int>(sharedFont->ftFace->size->metrics.height >> 6);
        cache.lineHeight  = (std::max)(clamped, h);
        auto res = sharedFont->sizeCaches.emplace(clamped, std::move(cache));
        return &res.first->second;
    }

    const CachedGlyph* GetGlyph(FontSizeCache& cache, uint32_t cp) {
        auto it = cache.glyphs.find(cp);
        if (it != cache.glyphs.end()) {
            return &it->second;
        }
        if (!sharedFont || !sharedFont->ftFace) return nullptr;

        if (sharedFont->activeFtPixelSize != cache.pixelHeight) {
            FT_Set_Pixel_Sizes(sharedFont->ftFace, 0, static_cast<FT_UInt>(cache.pixelHeight));
            sharedFont->activeFtPixelSize = cache.pixelHeight;
        }

        if (FT_Load_Char(sharedFont->ftFace, static_cast<FT_ULong>(cp), FT_LOAD_RENDER) != 0) {
            return nullptr;
        }

        FT_GlyphSlot slot = sharedFont->ftFace->glyph;
        CachedGlyph g{};
        g.width    = static_cast<int>(slot->bitmap.width);
        g.height   = static_cast<int>(slot->bitmap.rows);
        g.bearingX = slot->bitmap_left;
        g.bearingY = slot->bitmap_top;
        g.advanceX = static_cast<int>(slot->advance.x >> 6);

        if (g.width > 0 && g.height > 0 && slot->bitmap.buffer) {
            g.alpha.resize(static_cast<size_t>(g.width) * static_cast<size_t>(g.height));
            for (int row = 0; row < g.height; ++row) {
                const uint8_t* srcRow = slot->bitmap.buffer + static_cast<size_t>(row) * static_cast<size_t>(std::abs(slot->bitmap.pitch));
                std::memcpy(g.alpha.data() + static_cast<size_t>(row) * static_cast<size_t>(g.width), srcRow, static_cast<size_t>(g.width));
            }
        }

        auto res = cache.glyphs.emplace(cp, std::move(g));
        return &res.first->second;
    }
};

void X11Window::EnablePerMonitorDpiAwareness() {
    EnsureX11Initialized();
}

X11Window::X11Window() : m_impl(std::make_unique<Impl>()) {
    EnsureX11Initialized();
    SetEmbeddedFont(FontId::Regular);
}

X11Window::~X11Window() {
    Close();
    DestroyBackingBuffer();
}

int X11Window::ToLogicalCoord(int phys) const {
    return (m_dpiScale > 0.0f) ? static_cast<int>(std::lround(phys / m_dpiScale)) : phys;
}

bool X11Window::SetEmbeddedFont(FontId fontId) {
    if (!EnsureX11Initialized() || !m_impl) return false;
    SharedFontEntry* entry = GetOrLoadSharedFont(fontId);
    if (!entry) return false;

    m_embeddedFont = fontId;
    m_impl->sharedFont = entry;

    RecomputeAllMetrics();
    InvalidateAll();
    return true;
}

bool X11Window::Create(const std::string& title, int logicalX, int logicalY, int logicalW, int logicalH, bool isMainWindow, bool resizable) {
    if (!EnsureX11Initialized() || !m_impl) return false;
    auto& g = G();

    m_isMainWindow = isMainWindow;
    m_dpiScale = QueryX11DpiScale(g.dpy);

    int physW = (std::max)(1, static_cast<int>(std::lround(logicalW * m_dpiScale)));
    int physH = (std::max)(1, static_cast<int>(std::lround(logicalH * m_dpiScale)));
    int posX  = (logicalX >= 0) ? logicalX : 0;
    int posY  = (logicalY >= 0) ? logicalY : 0;

    ::Window root = RootWindow(g.dpy, g.screen);
    XSetWindowAttributes swa{};
    swa.event_mask = ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask |
                     ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                     LeaveWindowMask | FocusChangeMask;
    swa.background_pixmap = None; // prevent X11 white flicker on resize/expose

    ::Window win = XCreateWindow(
        g.dpy, root,
        posX, posY,
        static_cast<unsigned int>(physW), static_cast<unsigned int>(physH),
        0, CopyFromParent, InputOutput, CopyFromParent,
        CWEventMask | CWBackPixmap, &swa
    );
    if (!win) return false;

    m_window = win;
    g.windows[win] = this;

    // title (ASCII fallback + UTF-8 _NET_WM_NAME)
    XStoreName(g.dpy, win, title.c_str());
    XChangeProperty(g.dpy, win, g.netWmName, g.utf8String, 8, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(title.c_str()),
                    static_cast<int>(title.size()));

    // intercept window close button
    Atom protocols[] = { g.wmDeleteWindow };
    XSetWMProtocols(g.dpy, win, protocols, 1);

    // fixed-size hints when resizable == false
    if (!resizable) {
        XSizeHints* sh = XAllocSizeHints();
        if (sh) {
            sh->flags      = PMinSize | PMaxSize;
            sh->min_width  = physW;
            sh->max_width  = physW;
            sh->min_height = physH;
            sh->max_height = physH;
            if (logicalX >= 0 && logicalY >= 0) {
                sh->flags |= USPosition;
                sh->x = posX;
                sh->y = posY;
            }
            XSetWMNormalHints(g.dpy, win, sh);
            XFree(sh);
        }

        // disable resize/minimize/maximize buttons on motif aware window managers
        struct MotifHints {
            unsigned long flags;
            unsigned long functions;
            unsigned long decorations;
            long inputMode;
            unsigned long status;
        };
        MotifHints mh{};
        mh.flags       = (1UL << 0) | (1UL << 1); // MWM_HINTS_FUNCTIONS | MWM_HINTS_DECORATIONS
        mh.functions   = (1UL << 2) | (1UL << 5); // MWM_FUNC_MOVE | MWM_FUNC_CLOSE
        mh.decorations = (1UL << 1) | (1UL << 3); // MWM_DECOR_BORDER | MWM_DECOR_TITLE
        XChangeProperty(g.dpy, win, g.motifWmHints, g.motifWmHints, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(&mh), 5);
    } else if (logicalX >= 0 && logicalY >= 0) {
        XSizeHints* sh = XAllocSizeHints();
        if (sh) {
            sh->flags = USPosition;
            sh->x = posX;
            sh->y = posY;
            XSetWMNormalHints(g.dpy, win, sh);
            XFree(sh);
        }
    }

    m_impl->gc = XCreateGC(g.dpy, win, 0, nullptr);
    m_impl->activeCursor = g.cursorArrow;
    if (g.cursorArrow) {
        XDefineCursor(g.dpy, win, g.cursorArrow);
    }

    RecreateBackingBuffer(physW, physH);
    RecomputeAllMetrics();
    InvalidateAll();
    return true;
}

bool X11Window::CreateRelativeTo(const X11Window& parent, const std::string& title, int logicalW, int logicalH, int offsetX, int offsetY, bool resizable) {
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

void X11Window::Show(bool shown) {
    if (!m_window || !G().dpy) return;
    if (shown) {
        XMapWindow(G().dpy, m_window);
        m_mapped = true;
        InvalidateAll();
    } else {
        XUnmapWindow(G().dpy, m_window);
        m_mapped = false;
    }
    XFlush(G().dpy);
}

void X11Window::BringToFront() {
    if (!m_window || !G().dpy) return;
    XMapRaised(G().dpy, m_window);
    XSetInputFocus(G().dpy, m_window, RevertToPointerRoot, CurrentTime);
    XFlush(G().dpy);
}

bool X11Window::GetWindowPos(int& outX, int& outY) const {
    if (!m_window || !G().dpy) return false;
    ::Window child = 0;
    int rx = 0, ry = 0;
    if (XTranslateCoordinates(G().dpy, m_window, RootWindow(G().dpy, G().screen), 0, 0, &rx, &ry, &child)) {
        outX = rx;
        outY = ry;
        return true;
    }
    return false;
}

void X11Window::OnModalBlockedChanged(bool blocked) {
    if (!m_window || !G().dpy) return;
    if (blocked && ModalChild()) {
        if (auto* xChild = dynamic_cast<X11Window*>(ModalChild())) {
            if (xChild->m_window) {
                XSetTransientForHint(G().dpy, xChild->m_window, m_window);
                XFlush(G().dpy);
            }
        }
    } else if (!blocked) {
        BringToFront();
    }
}

void X11Window::Close() {
    ClearModalLinks();
    if (!m_window) return;
    auto& g = G();
    ::Window win = m_window;
    m_window = 0;
    m_mapped = false;
    m_stepTimerArmed = false;

    if (g.clipboardOwner == win) {
        g.clipboardOwner = 0;
    }
    g.windows.erase(win);

    DestroyBackingBuffer();
    if (g.dpy) {
        if (m_impl && m_impl->gc) {
            XFreeGC(g.dpy, m_impl->gc);
            m_impl->gc = nullptr;
        }
        XDestroyWindow(g.dpy, win);
        XFlush(g.dpy);
    }

    if (m_isMainWindow) {
        g.quitRequested = true;
    }
}

void X11Window::SetOsCursor(CursorKind cursor) {
    if (!m_window || !G().dpy || !m_impl) return;
    Cursor desired = (cursor == CursorKind::IBeam && G().cursorIBeam) ? G().cursorIBeam : G().cursorArrow;
    if (desired && desired != m_impl->activeCursor) {
        m_impl->activeCursor = desired;
        XDefineCursor(G().dpy, m_window, desired);
    }
}

void X11Window::OnStepRepeatActiveChanged(bool active) {
    m_stepTimerArmed = active;
    if (active) {
        m_lastStepTick = std::chrono::steady_clock::now();
    }
}

void X11Window::TickStepRepeat() {
    if (!m_stepTimerArmed || !m_window) return;
    auto now = std::chrono::steady_clock::now();
    double dtSec = std::chrono::duration<double>(now - m_lastStepTick).count();
    m_lastStepTick = now;
    if (dtSec > 1.0) dtSec = 1.0;
    PollStepRepeat(dtSec);
    if (!HasActiveStepRepeat()) {
        m_stepTimerArmed = false;
    }
}

void X11Window::RequestOsInvalidate(const Rect* logicalRect) {
    if (!m_window || m_bufW <= 0 || m_bufH <= 0) return;
    Rect full{0, 0, m_bufW, m_bufH};
    Rect addPhys = logicalRect ? full.Intersect(logicalRect->ScaleToPhysical(m_dpiScale)) : full;
    if (addPhys.Empty()) return;
    m_dirtyPhysRect = m_needsPaint ? UnionPhysRect(m_dirtyPhysRect, addPhys) : addPhys;
    m_needsPaint = true;
}

void X11Window::RecreateBackingBuffer(int physWidth, int physHeight) {
    if (physWidth <= 0 || physHeight <= 0 || !G().dpy || !m_impl) return;

    DestroyBackingBuffer();

    m_bufW = physWidth;
    m_bufH = physHeight;
    m_pixelBuf.assign(static_cast<size_t>(m_bufW) * static_cast<size_t>(m_bufH), 0xFF1F1A1Au);

    Visual* vis = DefaultVisual(G().dpy, G().screen);
    int depth   = DefaultDepth(G().dpy, G().screen);
    m_impl->ximage = XCreateImage(
        G().dpy, vis, static_cast<unsigned int>(depth), ZPixmap, 0,
        reinterpret_cast<char*>(m_pixelBuf.data()),
        static_cast<unsigned int>(m_bufW),
        static_cast<unsigned int>(m_bufH),
        32, 0
    );

    m_canvas.Bind(m_pixelBuf.data(), m_bufW, m_bufH, m_dpiScale);
}

void X11Window::DestroyBackingBuffer() {
    if (m_impl && m_impl->ximage) {
        // prevent XDestroyImage from calling free() on std::vector memory
        m_impl->ximage->data = nullptr;
        XDestroyImage(m_impl->ximage);
        m_impl->ximage = nullptr;
    }
    m_pixelBuf.clear();
    m_pixelBuf.shrink_to_fit();
    m_bufW = 0;
    m_bufH = 0;
    m_needsPaint = false;
    m_dirtyPhysRect = {};
    m_canvas.Bind(nullptr, 0, 0, 1.0f);
    malloc_trim(0);
}

void X11Window::FlushPaint() {
    if (!m_needsPaint || !m_mapped || !m_window || !G().dpy || !m_impl || !m_impl->ximage || !m_impl->gc) {
        return;
    }

    Rect full{0, 0, m_bufW, m_bufH};
    Rect physDirty = full.Intersect(m_dirtyPhysRect);
    m_needsPaint = false;
    m_dirtyPhysRect = {};
    if (physDirty.Empty()) return;

    Rect logicalDirty = Rect::FromPhysical(physDirty, m_dpiScale);
    PaintLogicalRegion(m_canvas, *this, logicalDirty);

    XPutImage(
        G().dpy, m_window, m_impl->gc, m_impl->ximage,
        physDirty.x, physDirty.y,
        physDirty.x, physDirty.y,
        static_cast<unsigned int>(physDirty.w),
        static_cast<unsigned int>(physDirty.h)
    );
}

int X11Window::MeasureTextWidth(const std::string& text, float fontScale) {
    if (text.empty()) return 0;
    int physFontPx = static_cast<int>(std::lround(13.5f * fontScale * m_dpiScale));
    FontSizeCache* cache = m_impl ? m_impl->GetFontCache(physFontPx) : nullptr;
    if (!cache) {
        return static_cast<int>(std::lround(text.size() * 6.8f * fontScale));
    }

    int totalPhysW = 0;
    for (size_t i = 0; i < text.size(); ) {
        uint32_t cp = DecodeUtf8Next(text, i);
        if (const CachedGlyph* g = m_impl->GetGlyph(*cache, cp)) {
            totalPhysW += g->advanceX;
        }
    }
    return ToLogicalCoord(totalPhysW);
}

int X11Window::LineHeight(float fontScale) {
    int physFontPx = static_cast<int>(std::lround(13.5f * fontScale * m_dpiScale));
    FontSizeCache* cache = m_impl ? m_impl->GetFontCache(physFontPx) : nullptr;
    if (!cache) {
        return static_cast<int>(std::lround(16.0f * fontScale));
    }
    return (std::max)(12, ToLogicalCoord(cache->lineHeight));
}

void X11Window::DrawTextClipped(const std::string& text,
                                const Rect& bounds,
                                const Rect& clip,
                                Color color,
                                int paddingX,
                                float fontScale) {
    if (text.empty() || clip.Empty() || m_pixelBuf.empty() || !m_impl) return;

    int physFontPx = static_cast<int>(std::lround(13.5f * fontScale * m_dpiScale));
    FontSizeCache* cache = m_impl->GetFontCache(physFontPx);
    if (!cache) return;

    Rect full{0, 0, m_bufW, m_bufH};
    Rect physBounds = bounds.ScaleToPhysical(m_dpiScale);
    Rect physClip   = full.Intersect(clip.ScaleToPhysical(m_dpiScale));
    if (physClip.Empty()) return;

    int physPad = static_cast<int>(std::lround(paddingX * m_dpiScale));
    Rect textClip = physClip.Intersect({physBounds.x + physPad, physBounds.y,
                                        (std::max)(0, physBounds.w - physPad * 2), physBounds.h});
    if (textClip.Empty()) return;

    int penX = physBounds.x + physPad;
    int baselineY = physBounds.y + (physBounds.h + cache->ascender - cache->descender) / 2;

    const int clipL = textClip.x;
    const int clipT = textClip.y;
    const int clipR = textClip.x + textClip.w;
    const int clipB = textClip.y + textClip.h;

    for (size_t i = 0; i < text.size(); ) {
        uint32_t cp = DecodeUtf8Next(text, i);
        const CachedGlyph* g = m_impl->GetGlyph(*cache, cp);
        if (!g) continue;

        if (penX > clipR) break;

        if (g->width > 0 && g->height > 0 && !g->alpha.empty()) {
            int gx = penX + g->bearingX;
            int gy = baselineY - g->bearingY;

            int x0 = (std::max)(clipL, gx);
            int y0 = (std::max)(clipT, gy);
            int x1 = (std::min)(clipR, gx + g->width);
            int y1 = (std::min)(clipB, gy + g->height);

            for (int py = y0; py < y1; ++py) {
                uint32_t* dstRow = m_pixelBuf.data() + static_cast<size_t>(py) * static_cast<size_t>(m_bufW);
                const uint8_t* srcRow = g->alpha.data() + static_cast<size_t>(py - gy) * static_cast<size_t>(g->width);
                for (int px = x0; px < x1; ++px) {
                    uint8_t a = srcRow[px - gx];
                    if (a == 0) continue;
                    if (a == 255) {
                        dstRow[px] = color.ToBGRA();
                    } else {
                        uint32_t bg = dstRow[px];
                        uint32_t bgB = bg & 0xFFu;
                        uint32_t bgG = (bg >> 8) & 0xFFu;
                        uint32_t bgR = (bg >> 16) & 0xFFu;
                        uint32_t inv = 255u - a;
                        uint32_t outR = (color.r * a + bgR * inv + 127u) / 255u;
                        uint32_t outG = (color.g * a + bgG * inv + 127u) / 255u;
                        uint32_t outB = (color.b * a + bgB * inv + 127u) / 255u;
                        dstRow[px] = 0xFF000000u | (outR << 16) | (outG << 8) | outB;
                    }
                }
            }
        }
        penX += g->advanceX;
    }
}

void X11Window::SetClipboardText(const std::string& utf8) {
    if (!EnsureX11Initialized()) return;
    auto& g = G();
    g.clipboardText = utf8;
    if (!g.windows.empty()) {
        ::Window owner = g.windows.begin()->first;
        XSetSelectionOwner(g.dpy, g.clipboardAtom, owner, CurrentTime);
        g.clipboardOwner = owner;
        XFlush(g.dpy);
    }
}

std::string X11Window::GetClipboardText() {
    if (!EnsureX11Initialized()) return "";
    auto& g = G();
    ::Window owner = XGetSelectionOwner(g.dpy, g.clipboardAtom);
    if (owner == None) return "";
    if (owner == g.clipboardOwner && g.windows.count(owner)) {
        return g.clipboardText;
    }
    if (g.windows.empty()) return "";

    ::Window reqWin = g.windows.begin()->first;
    XDeleteProperty(g.dpy, reqWin, g.clipPropAtom);
    XConvertSelection(g.dpy, g.clipboardAtom, g.utf8String, g.clipPropAtom, reqWin, CurrentTime);
    XFlush(g.dpy);

    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
    XEvent ev{};
    while (std::chrono::steady_clock::now() < deadline) {
        if (XCheckTypedWindowEvent(g.dpy, reqWin, SelectionNotify, &ev)) {
            if (ev.xselection.property == None) return "";
            Atom actualType = None;
            int actualFmt = 0;
            unsigned long nItems = 0, bytesAfter = 0;
            unsigned char* data = nullptr;
            std::string result;
            if (XGetWindowProperty(g.dpy, reqWin, g.clipPropAtom, 0, 1024 * 256, True,
                                   AnyPropertyType, &actualType, &actualFmt,
                                   &nItems, &bytesAfter, &data) == Success && data) {
                if (actualType != g.incrAtom && actualFmt == 8 && nItems > 0) {
                    result.assign(reinterpret_cast<const char*>(data), static_cast<size_t>(nItems));
                }
                XFree(data);
            }
            return result;
        }
        struct pollfd pfd{ConnectionNumber(g.dpy), POLLIN, 0};
        poll(&pfd, 1, 10);
    }
    return "";
}

int X11Window::RunMessageLoop(std::function<void()> onTick) {
    if (!EnsureX11Initialized()) return 1;
    auto& g = G();
    g.quitRequested = false;

    malloc_trim(0);
    auto lastTick = std::chrono::steady_clock::now();
    bool hadRecentActivity = true;

    struct PendingMotion {
        X11Window* win = nullptr;
        int physX = 0;
        int physY = 0;
    };
    std::vector<PendingMotion> coalescedMotion;
    coalescedMotion.reserve(8);
    std::vector<X11Window*> openList;
    openList.reserve(8);

    while (!g.quitRequested && !g.windows.empty()) {
        bool hadEventsThisPass = false;
        coalescedMotion.clear();

        // drain all pending X11 events
        while (XPending(g.dpy) > 0) {
            hadEventsThisPass = true;
            XEvent ev{};
            XNextEvent(g.dpy, &ev);

            // handle clipboard requests from external apps
            if (ev.type == SelectionRequest) {
                XSelectionRequestEvent& req = ev.xselectionrequest;
                XEvent resp{};
                resp.xselection.type      = SelectionNotify;
                resp.xselection.display   = req.display;
                resp.xselection.requestor = req.requestor;
                resp.xselection.selection = req.selection;
                resp.xselection.target    = req.target;
                resp.xselection.time      = req.time;
                resp.xselection.property  = None;

                if (req.selection == g.clipboardAtom) {
                    if (req.target == g.targetsAtom) {
                        Atom supported[] = { g.targetsAtom, g.utf8String, XA_STRING };
                        XChangeProperty(g.dpy, req.requestor, req.property, XA_ATOM, 32, PropModeReplace,
                                        reinterpret_cast<const unsigned char*>(supported), 3);
                        resp.xselection.property = req.property;
                    } else if (req.target == g.utf8String || req.target == XA_STRING) {
                        XChangeProperty(g.dpy, req.requestor, req.property, req.target, 8, PropModeReplace,
                                        reinterpret_cast<const unsigned char*>(g.clipboardText.data()),
                                        static_cast<int>(g.clipboardText.size()));
                        resp.xselection.property = req.property;
                    }
                }
                XSendEvent(g.dpy, req.requestor, False, 0, &resp);
                continue;
            }

            auto it = g.windows.find(ev.xany.window);
            if (it == g.windows.end() || !it->second) continue;
            X11Window* win = it->second;

            switch (ev.type) {
                case Expose: {
                    Rect physDirty{ev.xexpose.x, ev.xexpose.y, ev.xexpose.width, ev.xexpose.height};
                    win->m_dirtyPhysRect = win->m_needsPaint ? UnionPhysRect(win->m_dirtyPhysRect, physDirty) : physDirty;
                    win->m_needsPaint = true;
                    break;
                }

                case ConfigureNotify: {
                    int nw = ev.xconfigure.width;
                    int nh = ev.xconfigure.height;
                    if (nw > 0 && nh > 0 && (nw != win->m_bufW || nh != win->m_bufH)) {
                        win->RecreateBackingBuffer(nw, nh);
                        win->RecomputeAllMetrics();
                        if (win->on_resize) {
                            win->on_resize(win->ToLogicalCoord(nw), win->ToLogicalCoord(nh));
                        }
                        win->InvalidateAll();
                    }
                    break;
                }

                case MotionNotify: {
                    bool updated = false;
                    for (auto& pm : coalescedMotion) {
                        if (pm.win == win) {
                            pm.physX = ev.xmotion.x;
                            pm.physY = ev.xmotion.y;
                            updated = true;
                            break;
                        }
                    }
                    if (!updated) {
                        coalescedMotion.push_back(PendingMotion{win, ev.xmotion.x, ev.xmotion.y});
                    }
                    break;
                }

                case LeaveNotify:
                    win->HandleMouseLeave();
                    break;

                case FocusOut:
                    win->CancelStepRepeat();
                    win->HandleKeyUp(KeyCode::Unknown, false, false);
                    break;

                case ButtonPress: {
                    if (win->IsBlockedByModalChild()) {
                        if (auto* xChild = dynamic_cast<X11Window*>(win->ModalChild())) {
                            xChild->BringToFront();
                        }
                        break;
                    }
                    int lx = win->ToLogicalCoord(ev.xbutton.x);
                    int ly = win->ToLogicalCoord(ev.xbutton.y);
                    bool shiftHeld = (ev.xbutton.state & ShiftMask) != 0;
                    bool rmbHeld   = (ev.xbutton.state & Button3Mask) != 0;
                    if (ev.xbutton.button == Button1) {
                        win->HandleMouseDown(lx, ly, MouseButton::Left, shiftHeld);
                    } else if (ev.xbutton.button == Button4) {
                        win->HandleMouseWheel(lx, ly, +1, rmbHeld);
                    } else if (ev.xbutton.button == Button5) {
                        win->HandleMouseWheel(lx, ly, -1, rmbHeld);
                    }
                    break;
                }

                case ButtonRelease: {
                    if (ev.xbutton.button == Button1) {
                        win->HandleMouseUp(win->ToLogicalCoord(ev.xbutton.x),
                                           win->ToLogicalCoord(ev.xbutton.y),
                                           MouseButton::Left);
                    }
                    break;
                }

                case KeyPress: {
                    bool shiftHeld = (ev.xkey.state & ShiftMask) != 0;
                    bool ctrlHeld  = (ev.xkey.state & ControlMask) != 0;
                    char buf[32] = {};
                    KeySym ks = NoSymbol;
                    int len = XLookupString(&ev.xkey, buf, static_cast<int>(sizeof(buf) - 1), &ks, nullptr);

                    KeyCode kc = TranslateKeySym(ks);
                    if (kc != KeyCode::Unknown) {
                        win->HandleKeyDown(kc, shiftHeld, ctrlHeld);
                    }
                    if (!ctrlHeld && len > 0) {
                        for (int i = 0; i < len; ++i) {
                            unsigned char ch = static_cast<unsigned char>(buf[i]);
                            if (ch >= 32 && ch != 127) {
                                win->HandleChar(static_cast<uint32_t>(ch));
                            }
                        }
                    }
                    break;
                }

                case KeyRelease: {
                    bool shiftHeld = (ev.xkey.state & ShiftMask) != 0;
                    bool ctrlHeld  = (ev.xkey.state & ControlMask) != 0;
                    KeySym ks = XLookupKeysym(&ev.xkey, 0);
                    if (ks == XK_Shift_L || ks == XK_Shift_R) shiftHeld = false;
                    if (ks == XK_Control_L || ks == XK_Control_R) ctrlHeld = false;
                    win->HandleKeyUp(TranslateKeySym(ks), shiftHeld, ctrlHeld);
                    break;
                }

                case ClientMessage: {
                    if (static_cast<Atom>(ev.xclient.data.l[0]) == g.wmDeleteWindow) {
                        if (win->on_close_request && !win->on_close_request()) {
                            break;
                        }
                        win->CancelStepRepeat();
                        if (win->on_close) win->on_close();
                        win->Close();
                    }
                    break;
                }

                default:
                    break;
            }
        }

        // mouse is less optimal than windows still -facepalm-
        // dispatch at most one coalesced mouse move per window per drain pass
        for (const auto& m : coalescedMotion) {
            if (m.win && m.win->IsOpen()) {
                m.win->HandleMouseMove(m.win->ToLogicalCoord(m.physX),
                                       m.win->ToLogicalCoord(m.physY));
            }
        }

        // tick per-window StepInput hold-to-repeat timers (only on windows with an active hold)
        bool anyStepTimer = false;
        openList.clear();
        for (const auto& kv : g.windows) {
            if (kv.second && kv.second->m_stepTimerArmed) {
                openList.push_back(kv.second);
            }
        }
        for (X11Window* w : openList) {
            w->TickStepRepeat();
            if (w->m_stepTimerArmed) anyStepTimer = true;
        }

        // periodic app callback: 16ms when active, 250ms when idle
        if (hadEventsThisPass || anyStepTimer) {
            hadRecentActivity = true;
        }
        const long long tickCadenceMs = hadRecentActivity ? 16LL : 250LL;
        auto now = std::chrono::steady_clock::now();
        auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastTick).count();
        if (onTick && elapsedMs >= tickCadenceMs) {
            onTick();
            lastTick = now;
            elapsedMs = 0;
            if (!hadEventsThisPass && !anyStepTimer) {
                hadRecentActivity = false;
            }
        }

        // flush dirty rect software paints to X11 (paced to ~60 fps so high polling mouse shakes don't flood XPutImage)
        bool anyPainted = false;
        long long nextPaintWaitMs = -1;
        for (const auto& kv : g.windows) {
            X11Window* w = kv.second;
            if (!w || !w->m_needsPaint) continue;
            auto sincePaintMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - w->m_lastPaintTime).count();
            if (sincePaintMs >= 16) {
                w->FlushPaint();
                w->m_lastPaintTime = now;
                anyPainted = true;
            } else {
                long long rem = 16LL - sincePaintMs;
                nextPaintWaitMs = (nextPaintWaitMs < 0) ? rem : (std::min)(nextPaintWaitMs, rem);
            }
        }
        if (anyPainted) {
            XFlush(g.dpy);
        }

        if (g.quitRequested || g.windows.empty()) break;

        // sleep efficiently until next X11 event or timer/tick deadline
        int waitMs = -1;
        if (onTick) {
            const long long nextCadenceMs = hadRecentActivity ? 16LL : 250LL;
            waitMs = static_cast<int>((std::max)(1LL, nextCadenceMs - elapsedMs));
        }
        if (nextPaintWaitMs >= 0) {
            int pw = static_cast<int>((std::max)(1LL, nextPaintWaitMs));
            waitMs = (waitMs < 0) ? pw : (std::min)(waitMs, pw);
        }
        if (anyStepTimer) {
            waitMs = (waitMs < 0) ? 25 : (std::min)(waitMs, 25);
        }
        struct pollfd pfd{ConnectionNumber(g.dpy), POLLIN, 0};
        poll(&pfd, 1, waitMs);
    }

    return 0;
}

void X11Window::RunModalLoop(X11Window& modalWin) {
    if (!EnsureX11Initialized()) return;
    auto& g = G();
    ::Window modalHandle = modalWin.Handle();
    if (!modalHandle) return;

    struct PendingMotion {
        int physX = 0;
        int physY = 0;
        bool has = false;
    };

    while (!g.quitRequested && modalWin.IsOpen() && g.windows.count(modalHandle)) {
        PendingMotion motion{};

        while (XPending(g.dpy) > 0) {
            XEvent ev{};
            XNextEvent(g.dpy, &ev);

            if (ev.type == SelectionRequest) {
                XSelectionRequestEvent& req = ev.xselectionrequest;
                XEvent resp{};
                resp.xselection.type      = SelectionNotify;
                resp.xselection.display   = req.display;
                resp.xselection.requestor = req.requestor;
                resp.xselection.selection = req.selection;
                resp.xselection.target    = req.target;
                resp.xselection.time      = req.time;
                resp.xselection.property  = None;

                if (req.selection == g.clipboardAtom) {
                    if (req.target == g.targetsAtom) {
                        Atom supported[] = { g.targetsAtom, g.utf8String, XA_STRING };
                        XChangeProperty(g.dpy, req.requestor, req.property, XA_ATOM, 32, PropModeReplace,
                                        reinterpret_cast<const unsigned char*>(supported), 3);
                        resp.xselection.property = req.property;
                    } else if (req.target == g.utf8String || req.target == XA_STRING) {
                        XChangeProperty(g.dpy, req.requestor, req.property, req.target, 8, PropModeReplace,
                                        reinterpret_cast<const unsigned char*>(g.clipboardText.data()),
                                        static_cast<int>(g.clipboardText.size()));
                        resp.xselection.property = req.property;
                    }
                }
                XSendEvent(g.dpy, req.requestor, False, 0, &resp);
                continue;
            }

            // keep background windows repainted on Expose, but route input only to modalWin
            if (ev.xany.window != modalHandle) {
                if (ev.type == Expose) {
                    auto it = g.windows.find(ev.xany.window);
                    if (it != g.windows.end() && it->second) {
                        Rect physDirty{ev.xexpose.x, ev.xexpose.y, ev.xexpose.width, ev.xexpose.height};
                        it->second->m_dirtyPhysRect = it->second->m_needsPaint
                            ? UnionPhysRect(it->second->m_dirtyPhysRect, physDirty) : physDirty;
                        it->second->m_needsPaint = true;
                    }
                }
                continue;
            }

            switch (ev.type) {
                case Expose: {
                    Rect physDirty{ev.xexpose.x, ev.xexpose.y, ev.xexpose.width, ev.xexpose.height};
                    modalWin.m_dirtyPhysRect = modalWin.m_needsPaint
                        ? UnionPhysRect(modalWin.m_dirtyPhysRect, physDirty) : physDirty;
                    modalWin.m_needsPaint = true;
                    break;
                }
                case ConfigureNotify: {
                    int nw = ev.xconfigure.width;
                    int nh = ev.xconfigure.height;
                    if (nw > 0 && nh > 0 && (nw != modalWin.m_bufW || nh != modalWin.m_bufH)) {
                        modalWin.RecreateBackingBuffer(nw, nh);
                        modalWin.RecomputeAllMetrics();
                        if (modalWin.on_resize) {
                            modalWin.on_resize(modalWin.ToLogicalCoord(nw), modalWin.ToLogicalCoord(nh));
                        }
                        modalWin.InvalidateAll();
                    }
                    break;
                }
                case MotionNotify:
                    motion.physX = ev.xmotion.x;
                    motion.physY = ev.xmotion.y;
                    motion.has   = true;
                    break;
                case LeaveNotify:
                    modalWin.HandleMouseLeave();
                    break;
                case FocusOut:
                    modalWin.CancelStepRepeat();
                    modalWin.HandleKeyUp(KeyCode::Unknown, false, false);
                    break;
                case ButtonPress: {
                    int lx = modalWin.ToLogicalCoord(ev.xbutton.x);
                    int ly = modalWin.ToLogicalCoord(ev.xbutton.y);
                    bool shiftHeld = (ev.xbutton.state & ShiftMask) != 0;
                    bool rmbHeld   = (ev.xbutton.state & Button3Mask) != 0;
                    if (ev.xbutton.button == Button1) {
                        modalWin.HandleMouseDown(lx, ly, MouseButton::Left, shiftHeld);
                    } else if (ev.xbutton.button == Button4) {
                        modalWin.HandleMouseWheel(lx, ly, +1, rmbHeld);
                    } else if (ev.xbutton.button == Button5) {
                        modalWin.HandleMouseWheel(lx, ly, -1, rmbHeld);
                    }
                    break;
                }
                case ButtonRelease:
                    if (ev.xbutton.button == Button1) {
                        modalWin.HandleMouseUp(modalWin.ToLogicalCoord(ev.xbutton.x),
                                               modalWin.ToLogicalCoord(ev.xbutton.y),
                                               MouseButton::Left);
                    }
                    break;
                case KeyPress: {
                    bool shiftHeld = (ev.xkey.state & ShiftMask) != 0;
                    bool ctrlHeld  = (ev.xkey.state & ControlMask) != 0;
                    char buf[32] = {};
                    KeySym ks = NoSymbol;
                    int len = XLookupString(&ev.xkey, buf, static_cast<int>(sizeof(buf) - 1), &ks, nullptr);
                    KeyCode kc = TranslateKeySym(ks);
                    if (kc != KeyCode::Unknown) {
                        modalWin.HandleKeyDown(kc, shiftHeld, ctrlHeld);
                    }
                    if (!ctrlHeld && len > 0) {
                        for (int i = 0; i < len; ++i) {
                            unsigned char ch = static_cast<unsigned char>(buf[i]);
                            if (ch >= 32 && ch != 127) {
                                modalWin.HandleChar(static_cast<uint32_t>(ch));
                            }
                        }
                    }
                    break;
                }
                case KeyRelease: {
                    bool shiftHeld = (ev.xkey.state & ShiftMask) != 0;
                    bool ctrlHeld  = (ev.xkey.state & ControlMask) != 0;
                    KeySym ks = XLookupKeysym(&ev.xkey, 0);
                    if (ks == XK_Shift_L || ks == XK_Shift_R) shiftHeld = false;
                    if (ks == XK_Control_L || ks == XK_Control_R) ctrlHeld = false;
                    modalWin.HandleKeyUp(TranslateKeySym(ks), shiftHeld, ctrlHeld);
                    break;
                }
                case ClientMessage:
                    if (static_cast<Atom>(ev.xclient.data.l[0]) == g.wmDeleteWindow) {
                        if (modalWin.on_close_request && !modalWin.on_close_request()) {
                            break;
                        }
                        modalWin.CancelStepRepeat();
                        if (modalWin.on_close) modalWin.on_close();
                        modalWin.Close();
                    }
                    break;
                default:
                    break;
            }
        }

        if (!modalWin.IsOpen() || !g.windows.count(modalHandle)) break;

        if (motion.has) {
            modalWin.HandleMouseMove(modalWin.ToLogicalCoord(motion.physX),
                                     modalWin.ToLogicalCoord(motion.physY));
        }

        if (modalWin.m_stepTimerArmed) {
            modalWin.TickStepRepeat();
        }

        bool anyPainted = false;
        auto now = std::chrono::steady_clock::now();
        long long nextPaintWaitMs = -1;
        for (const auto& kv : g.windows) {
            X11Window* w = kv.second;
            if (!w || !w->m_needsPaint) continue;
            auto sincePaintMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - w->m_lastPaintTime).count();
            if (sincePaintMs >= 16) {
                w->FlushPaint();
                w->m_lastPaintTime = now;
                anyPainted = true;
            } else {
                long long rem = 16LL - sincePaintMs;
                nextPaintWaitMs = (nextPaintWaitMs < 0) ? rem : (std::min)(nextPaintWaitMs, rem);
            }
        }
        if (anyPainted) {
            XFlush(g.dpy);
        }

        if (!modalWin.IsOpen() || !g.windows.count(modalHandle)) break;

        int waitMs = -1;
        if (nextPaintWaitMs >= 0) {
            waitMs = static_cast<int>((std::max)(1LL, nextPaintWaitMs));
        }
        if (modalWin.m_stepTimerArmed) {
            waitMs = (waitMs < 0) ? 25 : (std::min)(waitMs, 25);
        }
        struct pollfd pfd{ConnectionNumber(g.dpy), POLLIN, 0};
        poll(&pfd, 1, waitMs);
    }
}

} // namespace lynxui
