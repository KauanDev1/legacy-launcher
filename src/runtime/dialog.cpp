// SPDX-License-Identifier: MIT
#include "runtime/dialog.h"

#include <algorithm>
#include <span>
#include <utility>

#include "runtime/text_font.h"

namespace lr::runtime {

namespace {

// In font pixels.
constexpr uint32_t kBorder = 2, kPadding = 9, kLineStep = kTextHeight + 1, kButtonHeight = 17, kButtonGap = 4,
                   kLetterGap = 1, kWidest = 300;

struct Line {
  std::span<const TextGlyph> glyphs;
  uint32_t width = 0;
};

uint32_t width_of(std::span<const TextGlyph> glyphs) {
  uint32_t w = 0;
  for (const TextGlyph& g : glyphs) w += g.width + kLetterGap;
  return w == 0 ? 0 : w - kLetterGap;
}

// Broken between words; a word longer than a line is broken anywhere.
std::vector<Line> wrap(std::span<const TextGlyph> text, uint32_t width) {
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

std::vector<TextGlyph> glyphs(const std::string& text) { return text_glyphs(text).value_or(std::vector<TextGlyph>{}); }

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

}  // namespace

std::optional<Dialog> Dialog::open(const lr::kernel::MessageBox& box) {
  Dialog d;
  d.box_ = box;
  if (d.box_.buttons.empty()) d.box_.buttons.emplace_back("OK");
  d.focus_ = box.focus < d.box_.buttons.size() ? box.focus : 0;
  if (!text_glyphs(box.title) || !text_glyphs(box.text)) return std::nullopt;
  for (const std::string& b : d.box_.buttons)
    if (!text_glyphs(b)) return std::nullopt;
  return d;
}

Dialog::View Dialog::render(uint32_t window_width, uint32_t window_height) const {
  View view;
  if (window_width == 0 || window_height == 0) return view;
  const std::vector<TextGlyph> title = glyphs(box_.title), text = glyphs(box_.text);
  const auto count = static_cast<uint32_t>(box_.buttons.size());
  // As large as the performance display's letters, smaller when a long text would not fit.
  for (uint32_t scale = overlay_scale(window_height); scale > 0; --scale) {
    const uint32_t frame = 2 * (kBorder + kPadding);
    const uint32_t width = std::min(kWidest + frame, window_width / scale);
    if (width <= frame && scale > 1) continue;
    const uint32_t inner = width > frame ? width - frame : 1;
    const std::vector<Line> heading = wrap(title, inner), body = wrap(text, inner);
    const uint32_t lines = static_cast<uint32_t>(heading.size() + body.size());
    const uint32_t buttons_top = kBorder + kPadding + lines * kLineStep + (heading.empty() ? 0 : 4) + 6;
    const uint32_t height = buttons_top + count * (kButtonHeight + kButtonGap) - kButtonGap + kPadding + kBorder;
    if (height * scale > window_height && scale > 1) continue;

    view.image.width = std::min(width * scale, window_width);
    view.image.height = std::min(height * scale, window_height);
    view.image.rgba.assign(size_t{view.image.width} * view.image.height * 4, 0);
    Canvas canvas(view.image, scale);
    canvas.fill(0, 0, width, height, 0x101010);
    canvas.fill(1, 1, width - 2, height - 2, 0xF4F4F4);
    canvas.fill(kBorder, kBorder, width - kBorder - 1, height - kBorder - 1, 0x6A6A6A);
    canvas.fill(kBorder, kBorder, width - 2 * kBorder, height - 2 * kBorder, 0xC4C4C4);
    uint32_t y = kBorder + kPadding;
    for (const Line& l : heading) {
      const uint32_t x = (width - std::min(width, l.width)) / 2;
      canvas.text(l.glyphs, x + 1, y + 1, 0xFFFFFF);
      canvas.text(l.glyphs, x, y, 0x202020);
      y += kLineStep;
    }
    if (!heading.empty()) y += 4;
    for (const Line& l : body) {
      canvas.text(l.glyphs, kBorder + kPadding, y, 0x383838);
      y += kLineStep;
    }
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t top = buttons_top + i * (kButtonHeight + kButtonGap), left = kBorder + kPadding;
      const bool on = i == focus_;
      canvas.fill(left, top, inner, kButtonHeight, 0x101010);
      canvas.fill(left + 1, top + 1, inner - 1, kButtonHeight - 2, on ? 0xB4BCE8 : 0x9A9A9A);
      canvas.fill(left + 2, top + 2, inner > 3 ? inner - 3 : 0, kButtonHeight - 3, on ? 0x5A639C : 0x5C5C5C);
      canvas.fill(left + 2, top + 2, inner > 4 ? inner - 4 : 0, kButtonHeight - 4, on ? 0x7680BE : 0x747474);
      const std::vector<TextGlyph> label = glyphs(box_.buttons[i]);
      const uint32_t x = left + (inner - std::min(inner, width_of(label))) / 2;
      canvas.text(label, x + 1, top + 3, 0x2A2A2A);
      canvas.text(label, x, top + 2, on ? 0xFFFF80 : 0xFFFFFF);
      view.buttons.push_back({left * scale, top * scale, inner * scale, kButtonHeight * scale});
    }
    return view;
  }
  return view;
}

bool Dialog::press(controls::PadElement element) {
  using controls::PadElement;
  switch (element) {
    case PadElement::DpadUp: case PadElement::DpadLeft: case PadElement::LeftUp: case PadElement::LeftLeft:
      if (focus_ > 0) --focus_;
      return false;
    case PadElement::DpadDown: case PadElement::DpadRight: case PadElement::LeftDown: case PadElement::LeftRight:
      if (focus_ + 1 < box_.buttons.size()) ++focus_;
      return false;
    case PadElement::A:
      answer_ = focus_;
      return true;
    case PadElement::B:
      answer_.reset();
      return true;
    default: return false;
  }
}

bool Dialog::mouse(const View& view, uint32_t window_width, uint32_t window_height, int x, int y, bool click) {
  const int left = x - static_cast<int>((window_width - std::min(window_width, view.image.width)) / 2);
  const int top = y - static_cast<int>((window_height - std::min(window_height, view.image.height)) / 2);
  if (left < 0 || top < 0) return false;
  for (uint32_t i = 0; i < view.buttons.size(); ++i) {
    const Button& b = view.buttons[i];
    if (std::cmp_less(left, b.x) || std::cmp_less(top, b.y) || std::cmp_greater_equal(left, b.x + b.width) ||
        std::cmp_greater_equal(top, b.y + b.height))
      continue;
    focus_ = i;
    if (click) answer_ = i;
    return click;
  }
  return false;
}

}  // namespace lr::runtime
