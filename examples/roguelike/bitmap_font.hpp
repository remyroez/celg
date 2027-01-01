// Built-in 5x7 bitmap font stored as 8x8 glyphs, printable ASCII only.
#pragma once

#include <array>
#include <cstdint>

namespace rogue {

inline constexpr char kFirstGlyph = ' ';
inline constexpr char kLastGlyph = '~';
inline constexpr int kGlyphCount = kLastGlyph - kFirstGlyph + 1;
inline constexpr int kGlyphRows = 8;
// Columns actually drawn: five of ink plus one of spacing.
inline constexpr int kGlyphColumns = 6;

// One byte per row, top first; bit 4 is the leftmost ink column.
using Glyph = std::array<std::uint8_t, kGlyphRows>;

// Characters outside the printable range map to '?'.
const Glyph &glyph_for(char c);

} // namespace rogue
