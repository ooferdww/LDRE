/* lynxui: Font handling
 * Author(s): ooferdww */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lynxui {

enum class FontId : int {
    Regular = 0,
    Light,
    SemiBold,
    Bold,
    ExtraBold,
    Italic,
    LightItalic,
    SemiBoldItalic,
    BoldItalic,
    ExtraBoldItalic,
    Condensed,
    CondensedLight,
    CondensedSemiBold,
    CondensedBold,
    CondensedExtraBold,
    CondensedItalic,
    CondensedLightItalic,
    CondensedSemiBoldItalic,
    CondensedBoldItalic,
    CondensedExtraBoldItalic,
    Count
};

struct EmbeddedFontDesc {
    FontId id;
    const char* displayName;
    const char* familyName;
    int weight;
    bool italic;
    const uint8_t* data;
    std::size_t size;
};

const std::vector<EmbeddedFontDesc>& GetEmbeddedFonts();
const EmbeddedFontDesc& GetEmbeddedFont(FontId id);

} // namespace lynxui