// SPDX-License-Identifier: MIT
// What the runtime's dialogs are drawn with (dialog.cpp, text_entry.cpp): text in lines, and a canvas in font pixels.
#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "runtime/overlay.h"
#include "runtime/text_font.h"

namespace lr::runtime::drawing {

inline constexpr uint32_t kBorder = 2, kPadding = 9, kLineStep = kTextHeight + 1, kLetterGap = 1;

struct Line {
  std::span<const TextGlyph> glyphs;
  uint32_t width = 0;
};

inline uint32_t width_of(std::span<const TextGlyph> glyphs) {
  uint32_t w = 0;
  for (const TextGlyph& g : glyphs) w += g.width + kLetterGap;
  return w == 0 ? 0 : w - kLetterGap;
}

// Broken between words; a word longer than a line is broken anywhere.
inline std::vector<Line> wrap(std::span<const TextGlyph> text, uint32_t width) {
  std::vector<Line> lines;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = start, last_space = text.size();
    uint32_t w = 0;
    while (end < text.size() && !text[end].line_break) {
      w += text[end].width + (end == start ? 0 : kLetterGap);
      if (text[end].space) last_space = end;
      else if (w > width && end > start) break;
      ++end;
    }
    size_t next = end;
    if (end < text.size() && text[end].line_break) next = end + 1;
    else if (end < text.size() && last_space < end) end = last_space, next = last_space + 1;
    while (end > start && text[end - 1].space) --end;
    const auto glyphs = text.subspan(start, end - start);
    lines.push_back({glyphs, width_of(glyphs)});
    start = next;
  }
  return lines;
}

inline std::vector<TextGlyph> glyphs(const std::string& text) { return text_glyphs(text).value_or(std::vector<TextGlyph>{}); }

class Canvas {
 public:
  Canvas(OverlayImage& image, uint32_t scale) : image_(image), scale_(scale) {}
  void fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb) {
    const uint32_t right = std::min((x + w) * scale_, image_.width), bottom = std::min((y + h) * scale_, image_.height);
    for (uint32_t row = y * scale_; row < bottom; ++row)
      for (uint32_t column = x * scale_; column < right; ++column) {
        uint8_t* p = image_.rgba.data() + (size_t{row} * image_.width + column) * 4;
        p[0] = static_cast<uint8_t>(rgb >> 16);
        p[1] = static_cast<uint8_t>(rgb >> 8);
        p[2] = static_cast<uint8_t>(rgb);
        p[3] = 255;
      }
  }
  void text(std::span<const TextGlyph> line, uint32_t x, uint32_t y, uint32_t rgb) {
    for (const TextGlyph& g : line) {
      for (uint32_t row = 0; row < g.rows.size(); ++row)
        for (uint32_t column = 0; column < g.width; ++column)
          if ((g.rows[row] << column & 0x80) != 0) fill(x + column, y + row, 1, 1, rgb);
      x += g.width + kLetterGap;
    }
  }

 private:
  OverlayImage& image_;
  uint32_t scale_;
};

// The window of a dialog and its buttons, as the console's game draws its own.
inline void draw_panel(Canvas& canvas, uint32_t width, uint32_t height) {
  canvas.fill(0, 0, width, height, 0x101010);
  canvas.fill(1, 1, width - 2, height - 2, 0xF4F4F4);
  canvas.fill(kBorder, kBorder, width - kBorder - 1, height - kBorder - 1, 0x6A6A6A);
  canvas.fill(kBorder, kBorder, width - 2 * kBorder, height - 2 * kBorder, 0xC4C4C4);
}
// The controller's button that does the same as a dialog's, drawn before its text; none without a name.
struct Badge {
  const char* name = "";
  uint32_t rgb = 0;
};
// `on`: it has the focus. `lit`: it is switched on.
inline void draw_button(Canvas& canvas, uint32_t left, uint32_t top, uint32_t width, uint32_t height, const std::string& text, bool on,
                        bool lit = false, const Badge& badge = {}) {
  canvas.fill(left, top, width, height, 0x101010);
  canvas.fill(left + 1, top + 1, width - 1, height - 2, on ? 0xB4BCE8 : 0x9A9A9A);
  canvas.fill(left + 2, top + 2, width > 3 ? width - 3 : 0, height - 3, on ? 0x5A639C : 0x5C5C5C);
  canvas.fill(left + 2, top + 2, width > 4 ? width - 4 : 0, height - 4, on ? 0x7680BE : lit ? 0x5E8C4A : 0x747474);
  const std::vector<TextGlyph> label = glyphs(text);
  const std::vector<TextGlyph> mark = glyphs(badge.name);
  constexpr uint32_t kAround = 3, kApart = 4;  // the badge's edge from its letters, and the text from it
  const uint32_t badge_width = mark.empty() ? 0 : width_of(mark) + 2 * kAround, before = mark.empty() ? 0 : badge_width + kApart;
  uint32_t x = left + (width - std::min(width, before + width_of(label))) / 2;
  const uint32_t y = top + (height - kTextHeight) / 2;
  if (!mark.empty()) {
    canvas.fill(x + 1, y + 1, badge_width - 2, 11, badge.rgb);  // its corners cut
    canvas.fill(x, y + 2, badge_width, 9, badge.rgb);
    canvas.text(mark, x + kAround, y, 0xFFFFFF);
    x += before;
  }
  canvas.text(label, x + 1, y + 1, 0x2A2A2A);
  canvas.text(label, x, y, on ? 0xFFFF80 : 0xFFFFFF);
}
inline void draw_heading(Canvas& canvas, const std::vector<Line>& lines, uint32_t width, uint32_t& y) {
  for (const Line& l : lines) {
    const uint32_t x = (width - std::min(width, l.width)) / 2;
    canvas.text(l.glyphs, x + 1, y + 1, 0xFFFFFF);
    canvas.text(l.glyphs, x, y, 0x202020);
    y += kLineStep;
  }
}

}  // namespace lr::runtime::drawing
