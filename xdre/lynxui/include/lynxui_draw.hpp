/* lynxui: Drawing functions [header]
 * Author(s): ooferdww */

#pragma once

#include "lynxui_types.hpp"
#include <cstdint>
#include <string>

namespace lynxui {

class TextPainter {
public:
    virtual ~TextPainter() = default;
    virtual void DrawTextClipped(const std::string& text,
                                 const Rect& bounds,
                                 const Rect& clip,
                                 Color color,
                                 int paddingX = 6,
                                 float fontScale = 1.0f) = 0;

    virtual int MeasureTextWidth(const std::string& text, float fontScale = 1.0f) = 0;
    virtual int LineHeight(float fontScale = 1.0f) = 0;
};

class SoftwareCanvas {
public:
    void Bind(uint32_t* pixels, int physWidth, int physHeight, float dpiScale);
    void SetLogicalClip(const Rect& logicalClip);

    void FillLogicalRect(const Rect& logicalRect, Color c);
    void DrawLogicalBorder(const Rect& logicalRect, Color c);
    void DrawChevronDown(int logicalCenterX, int logicalCenterY, int logicalSize, Color c);
    void DrawChevronRight(int logicalCenterX, int logicalCenterY, int logicalSize, Color c);

    float DpiScale() const { return m_scale; }

private:
    void FillPhysicalRect(const Rect& physRect, Color c);

    uint32_t* m_pixels = nullptr;
    int m_physW = 0;
    int m_physH = 0;
    float m_scale = 1.0f;
    Rect m_physClip{};
};

} // namespace lynxui