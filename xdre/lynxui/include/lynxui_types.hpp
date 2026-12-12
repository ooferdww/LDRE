/* lynxui: Type declarations
 * Author(s): ooferdww */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lynxui {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    bool Empty() const { return w <= 0 || h <= 0; }

    bool Contains(int px, int py) const {
        return px >= x && px < (x + w) && py >= y && py < (y + h);
    }

    bool Intersects(const Rect& o) const {
        if (Empty() || o.Empty()) return false;
        return !(o.x >= x + w || o.x + o.w <= x || o.y >= y + h || o.y + o.h <= y);
    }

    Rect Intersect(const Rect& o) const {
        int nx = (std::max)(x, o.x);
        int ny = (std::max)(y, o.y);
        int nr = (std::min)(x + w, o.x + o.w);
        int nb = (std::min)(y + h, o.y + o.h);
        if (nr <= nx || nb <= ny) return {0, 0, 0, 0};
        return {nx, ny, nr - nx, nb - ny};
    }

    Rect ScaleToPhysical(float scale) const {
        if (Empty()) return {0, 0, 0, 0};
        int px1 = static_cast<int>(std::lround(x * scale));
        int py1 = static_cast<int>(std::lround(y * scale));
        int px2 = static_cast<int>(std::lround((x + w) * scale));
        int py2 = static_cast<int>(std::lround((y + h) * scale));
        return {px1, py1, (std::max)(1, px2 - px1), (std::max)(1, py2 - py1)};
    }

    static Rect FromPhysical(const Rect& phys, float scale) {
        if (phys.Empty() || scale <= 0.0f) return {0, 0, 0, 0};
        int lx1 = static_cast<int>(std::floor(phys.x / scale));
        int ly1 = static_cast<int>(std::floor(phys.y / scale));
        int lx2 = static_cast<int>(std::ceil((phys.x + phys.w) / scale));
        int ly2 = static_cast<int>(std::ceil((phys.y + phys.h) / scale));
        return {lx1, ly1, (std::max)(1, lx2 - lx1), (std::max)(1, ly2 - ly1)};
    }
};

struct Color {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    uint32_t ToBGRA() const {
        return (uint32_t(a) << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
    }
};

enum class CursorKind {
    Arrow = 0,
    IBeam
};

enum class MouseButton {
    Left = 0,
    Right,
    Middle
};

enum class KeyCode : uint32_t {
    Unknown = 0,
    Backspace,
    Delete,
    Enter,
    Escape,
    Tab,
    Left,
    Right,
    Up,
    Down,
    Home,
    End,
    KeyA,
    KeyC,
    KeyV,
    KeyX
};

} // namespace lynxui