/* lynxui: Drawing functions
 * Author(s): ooferdww */

#include "lynxui_draw.hpp"
#include <algorithm>
#include <cmath>

namespace lynxui {

void SoftwareCanvas::Bind(uint32_t* pixels, int physWidth, int physHeight, float dpiScale) {
    m_pixels = pixels;
    m_physW  = (pixels && physWidth > 0) ? physWidth : 0;
    m_physH  = (pixels && physHeight > 0) ? physHeight : 0;
    m_scale  = (dpiScale > 0.0f) ? dpiScale : 1.0f;
    m_physClip = {0, 0, m_physW, m_physH};
}

void SoftwareCanvas::SetLogicalClip(const Rect& logicalClip) {
    Rect full{0, 0, m_physW, m_physH};
    m_physClip = full.Intersect(logicalClip.ScaleToPhysical(m_scale));
}

void SoftwareCanvas::FillPhysicalRect(const Rect& physRect, Color c) {
    if (!m_pixels || m_physW <= 0 || m_physH <= 0) return;

    Rect dst = physRect.Intersect(m_physClip);
    if (dst.Empty()) return;

    const uint32_t bgra = c.ToBGRA();
    const int xEnd = dst.x + dst.w;
    const int yEnd = dst.y + dst.h;

    for (int y = dst.y; y < yEnd; ++y) {
        uint32_t* row = m_pixels + (static_cast<size_t>(y) * static_cast<size_t>(m_physW));
        std::fill(row + dst.x, row + xEnd, bgra);
    }
}

void SoftwareCanvas::FillLogicalRect(const Rect& logicalRect, Color c) {
    FillPhysicalRect(logicalRect.ScaleToPhysical(m_scale), c);
}

void SoftwareCanvas::DrawLogicalBorder(const Rect& logicalRect, Color c) {
    Rect p = logicalRect.ScaleToPhysical(m_scale);
    if (p.Empty()) return;
    int t = (std::max)(1, static_cast<int>(std::lround(1.0f * m_scale)));
    FillPhysicalRect({p.x, p.y, p.w, t}, c);
    FillPhysicalRect({p.x, p.y + p.h - t, p.w, t}, c);
    FillPhysicalRect({p.x, p.y, t, p.h}, c);
    FillPhysicalRect({p.x + p.w - t, p.y, t, p.h}, c);
}

void SoftwareCanvas::DrawChevronDown(int logicalCenterX, int logicalCenterY, int logicalSize, Color c) {
    int cx = static_cast<int>(std::lround(logicalCenterX * m_scale));
    int cy = static_cast<int>(std::lround(logicalCenterY * m_scale));
    int halfW = (std::max)(3, static_cast<int>(std::lround((logicalSize * 0.5f) * m_scale)));
    int topY = cy - (halfW / 2);

    for (int row = 0; row <= halfW; ++row) {
        int span = (halfW - row) * 2 + 1;
        FillPhysicalRect({cx - (halfW - row), topY + row, span, 1}, c);
    }
}

void SoftwareCanvas::DrawChevronRight(int logicalCenterX, int logicalCenterY, int logicalSize, Color c) {
    int cx = static_cast<int>(std::lround(logicalCenterX * m_scale));
    int cy = static_cast<int>(std::lround(logicalCenterY * m_scale));
    int halfH = (std::max)(3, static_cast<int>(std::lround((logicalSize * 0.5f) * m_scale)));
    int leftX = cx - (halfH / 2);

    for (int col = 0; col <= halfH; ++col) {
        int span = (halfH - col) * 2 + 1;
        FillPhysicalRect({leftX + col, cy - (halfH - col), 1, span}, c);
    }
}

} // namespace lynxui