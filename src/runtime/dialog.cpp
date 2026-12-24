// SPDX-License-Identifier: MIT
#include "runtime/dialog.h"

#include <algorithm>
#include <utility>

#include "runtime/dialog_drawing.h"
#include "runtime/text_font.h"

namespace lr::runtime {

namespace {

using namespace drawing;

// In font pixels.
constexpr uint32_t kButtonHeight = 17, kButtonGap = 4, kWidest = 300;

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
    draw_panel(canvas, width, height);
    uint32_t y = kBorder + kPadding;
    draw_heading(canvas, heading, width, y);
    if (!heading.empty()) y += 4;
    for (const Line& l : body) {
      canvas.text(l.glyphs, kBorder + kPadding, y, 0x383838);
      y += kLineStep;
    }
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t top = buttons_top + i * (kButtonHeight + kButtonGap), left = kBorder + kPadding;
      draw_button(canvas, left, top, inner, kButtonHeight, box_.buttons[i], i == focus_);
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

std::optional<uint32_t> button_at(const Dialog::View& view, uint32_t window_width, uint32_t window_height, int x, int y) {
  const int left = x - static_cast<int>((window_width - std::min(window_width, view.image.width)) / 2);
  const int top = y - static_cast<int>((window_height - std::min(window_height, view.image.height)) / 2);
  if (left < 0 || top < 0) return std::nullopt;
  for (uint32_t i = 0; i < view.buttons.size(); ++i) {
    const Dialog::Button& b = view.buttons[i];
    if (std::cmp_greater_equal(left, b.x) && std::cmp_greater_equal(top, b.y) && std::cmp_less(left, b.x + b.width) &&
        std::cmp_less(top, b.y + b.height))
      return i;
  }
  return std::nullopt;
}

bool Dialog::mouse(const View& view, uint32_t window_width, uint32_t window_height, int x, int y, bool click) {
  const auto button = button_at(view, window_width, window_height, x, y);
  if (!button) return false;
  focus_ = *button;
  if (click) answer_ = button;
  return click;
}

}  // namespace lr::runtime
