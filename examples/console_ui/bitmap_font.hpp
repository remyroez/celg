// Built-in variable-width bitmap font for printable ASCII.
#pragma once

#include <array>
#include <cstdint>

namespace cui {

inline constexpr int kBitmapRows = 8;

struct Glyph {
    int width = 0; // Ink columns; the pen advances by width + 1.
    // One byte per row, top first; bit (width - 1) is the leftmost column.
    std::array<std::uint8_t, kBitmapRows> rows{};
};

// Characters outside the printable range map to '?'.
const Glyph &glyph_for(char c);

} // namespace cui
