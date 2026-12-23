// SPDX-License-Identifier: MIT
// A 5x7 font: capital letters (small ones are drawn as capitals), digits and signs.
#pragma once

#include <array>
#include <cstdint>

namespace lr::runtime {

using PixelGlyph = std::array<uint8_t, 7>;  // one byte a row, bit 4 on the left
PixelGlyph pixel_glyph(char c);             // empty for what the font does not have

}  // namespace lr::runtime
