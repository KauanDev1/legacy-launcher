// SPDX-License-Identifier: MIT
// The font of the runtime's own dialogs: pixel_font.h's capitals plus small letters, accents and more signs, each as wide as
// it needs. Latin only.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace lr::runtime {

inline constexpr uint32_t kTextAscent = 3, kTextHeight = 12;  // rows for accents over a capital; all of them
struct TextGlyph {
  std::array<uint8_t, kTextHeight> rows{};  // bit 7 on the left
  uint8_t width = 0;                        // without the space that follows
  bool space = false, line_break = false;
};
// Nullopt when the font lacks one of the characters, or the text is not UTF-8.
std::optional<std::vector<TextGlyph>> text_glyphs(std::string_view utf8);

}  // namespace lr::runtime
