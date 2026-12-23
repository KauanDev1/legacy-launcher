// SPDX-License-Identifier: MIT
#include "runtime/key_glyphs.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

namespace lr::runtime {
namespace {

using kernel::PadElement;
using kernel::PadScreen;

// The button images of title update 1, by content. A face button is two images: the disc and, over it, the letter; the
// key takes the disc's place and the letter disappears.
enum class Part : uint8_t {
  Whole,
  Letter,
  Disabled,
  Wide,  // shown larger than the others: the key is drawn smaller
  Text,  // inside a text
};
struct ButtonImage {
  uint64_t content;
  PadElement button;  // LeftUp and RightUp stand for the sticks
  Part part = Part::Whole;
};
constexpr ButtonImage kImages[] = {
    {0x3A45368D3DF38AF6, PadElement::A},  // 45x45, letters 30x30
    {0x74A9015779012A4D, PadElement::A},  // pressed
    {0x81285E3467EA851D, PadElement::A, Part::Disabled},
    {0x407DD68FEBB44C44, PadElement::A, Part::Letter},
    {0x573A645ACDCD429D, PadElement::B},
    {0x2571D3C709C78853, PadElement::B},  // pressed
    {0x51F4ADA3B547389E, PadElement::B, Part::Letter},
    {0x734DE7C0FDC5B742, PadElement::X},
    {0xDCE00CB803720319, PadElement::X, Part::Letter},
    {0xA7DCD4B1B91DAC2A, PadElement::Y},
    {0x1D0B897E61BBE358, PadElement::Y, Part::Letter},
    {0xFF0CF3A6E57B91BC, PadElement::LeftTrigger},  // 37x45
    {0x74AE4C84462AD556, PadElement::RightTrigger},
    {0x4EB6BB3D8F8205F8, PadElement::LeftBumper, Part::Wide},  // 49x45
    {0x63475C9A6F4D9257, PadElement::RightBumper, Part::Wide},
    {0x313D6E9B2E148EF0, PadElement::A, Part::Text},  // 48x45
    {0x22BD38B4BC973B05, PadElement::B, Part::Text},
    {0x53E1A7C0B0CC5D06, PadElement::X, Part::Text},
    {0x675C6F370DAC6921, PadElement::Y, Part::Text},
    {0xAA961760E943D5CA, PadElement::LeftTrigger, Part::Text},  // 53x64
    {0x96E581E71EBD9DD2, PadElement::RightTrigger, Part::Text},
    {0x7F55A0CF64982985, PadElement::LeftBumper, Part::Text},  // 70x64
    {0x71AB3CF157099B83, PadElement::RightBumper, Part::Text},
    {0x72B475AC79641C43, PadElement::LeftUp, Part::Text},  // 67x64
    {0x31CBF7A5A3C46360, PadElement::RightUp, Part::Text},
};

// 5x7 letters, one byte a row, bit 4 on the left.
using Letter = std::array<uint8_t, 7>;
Letter letter(char c) {
  switch (c) {
    case 'A': return {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
    case 'D': return {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E};
    case 'S': return {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E};
    case 'W': return {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11};
    case 'C': return {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E};
    case 'E': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
    case 'O': return {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    case 'Q': return {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D};
    case 'R': return {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11};
    case 'U': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    case '1': return {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E};
    case '2': return {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F};
    case 's': return {0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E};
    case 'c': return {0x00, 0x00, 0x0E, 0x10, 0x10, 0x10, 0x0E};
    default: return {};
  }
}

std::string_view text_of(KeyGlyph g) {
  switch (g) {
    case KeyGlyph::C: return "C";
    case KeyGlyph::E: return "E";
    case KeyGlyph::O: return "O";
    case KeyGlyph::Q: return "Q";
    case KeyGlyph::R: return "R";
    case KeyGlyph::U: return "U";
    case KeyGlyph::One: return "1";
    case KeyGlyph::Two: return "2";
    case KeyGlyph::Esc: return "Esc";
    default: return {};
  }
}

// Greys only: the image's red and blue may be swapped for all the drawing knows.
constexpr uint8_t kBorder = 24, kSide = 140, kFace = 236, kInk = 32;

struct Canvas {
  int width, height;
  std::span<uint8_t> rgba;
  uint8_t alpha;

  void put(int x, int y, uint8_t grey) {
    if (x < 0 || y < 0 || x >= width || y >= height) return;
    uint8_t* p = rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
    p[0] = p[1] = p[2] = grey;
    p[3] = alpha;
  }
  void rect(int x0, int y0, int x1, int y1, uint8_t grey) {  // [x0, x1) x [y0, y1)
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x) put(x, y, grey);
  }
  // A rectangle with its corners cut diagonally, `r` pixels of each side.
  void rounded(int x0, int y0, int x1, int y1, int r, uint8_t grey) {
    for (int y = y0; y < y1; ++y) {
      const int inset = std::max(0, r - std::min(y - y0, y1 - 1 - y));
      rect(x0 + inset, y, x1 - inset, y + 1, grey);
    }
  }
};

void draw_text(Canvas& c, std::string_view text, int cx, int cy, int scale) {
  const int n = static_cast<int>(text.size()), left = cx - (n * 6 - 1) * scale / 2, top = cy - 7 * scale / 2;
  for (int i = 0; i < n; ++i) {
    const Letter l = letter(text[static_cast<size_t>(i)]);
    for (int y = 0; y < 7; ++y)
      for (int x = 0; x < 5; ++x)
        if ((l[static_cast<size_t>(y)] >> (4 - x)) & 1) {
          const int px = left + (i * 6 + x) * scale, py = top + y * scale;
          c.rect(px, py, px + scale, py + scale, kInk);
        }
  }
}

// An upright mouse; the button to press, if any, is dark.
void draw_mouse(Canvas& c, KeyGlyph glyph) {
  constexpr uint8_t kPressed = 72;
  const int h = c.height - 4, w = std::min(c.width - 4, h * 2 / 3);
  const int x0 = (c.width - w) / 2, y0 = 2, x1 = x0 + w, y1 = y0 + h, mid = (x0 + x1) / 2;
  const int r = w / 4, split = y0 + h * 2 / 5;
  c.rounded(x0, y0, x1, y1, r, kBorder);
  c.rounded(x0 + 2, y0 + 2, x1 - 2, y1 - 2, r - 1, kFace);
  for (int y = y0 + 2; y < split; ++y) {
    const int inset = std::max(0, r - 1 - (y - y0 - 2));
    if (glyph == KeyGlyph::MouseLeft) c.rect(x0 + 2 + inset, y, mid, y + 1, kPressed);
    if (glyph == KeyGlyph::MouseRight) c.rect(mid, y, x1 - 2 - inset, y + 1, kPressed);
  }
  c.rect(x0 + 2, split, x1 - 2, split + 2, kBorder);
  c.rect(mid - 1, y0 + 2, mid + 1, split, kBorder);
}

// W over A, S, D.
void draw_wasd(Canvas& c) {
  const int key = std::min(c.width / 3, c.height / 2), x0 = (c.width - key * 3) / 2, y0 = (c.height - key * 2) / 2;
  auto one = [&](char name, int column, int row) {
    const int x = x0 + column * key, y = y0 + row * key;
    c.rounded(x, y, x + key, y + key, 2, kBorder);
    c.rounded(x + 1, y + 1, x + key - 1, y + key - 1, 1, kFace);
    draw_text(c, {&name, 1}, x + key / 2, y + key / 2, std::max(1, (key - 4) / 7));
  };
  one('W', 1, 0);
  one('A', 0, 1);
  one('S', 1, 1);
  one('D', 2, 1);
}

}  // namespace

KeyGlyph key_glyph(PadElement button, PadScreen screen) {
  const bool world = screen == PadScreen::World, pointer = screen == PadScreen::Pointer;
  switch (button) {
    case PadElement::A: return world ? KeyGlyph::Space : pointer ? KeyGlyph::MouseLeft : KeyGlyph::Enter;
    case PadElement::B: return world ? KeyGlyph::Q : KeyGlyph::Esc;
    case PadElement::X: return pointer ? KeyGlyph::MouseRight : KeyGlyph::C;
    case PadElement::Y: return world ? KeyGlyph::E : KeyGlyph::R;
    case PadElement::LeftTrigger: return world ? KeyGlyph::MouseRight : KeyGlyph::U;
    case PadElement::RightTrigger: return world ? KeyGlyph::MouseLeft : KeyGlyph::O;
    case PadElement::LeftBumper: return KeyGlyph::One;
    case PadElement::RightBumper: return KeyGlyph::Two;
    case PadElement::LeftUp: return pointer ? KeyGlyph::Mouse : KeyGlyph::Wasd;
    case PadElement::RightUp: return KeyGlyph::Mouse;
    default: return KeyGlyph::None;
  }
}

KeyGlyph text_glyph(PadElement button, PadScreen screen) {
  switch (button) {
    case PadElement::A: return KeyGlyph::Space;  // the same everywhere
    case PadElement::LeftTrigger:
    case PadElement::RightTrigger: return key_glyph(button, PadScreen::World);
    default: return key_glyph(button, screen);
  }
}

void draw_key(KeyGlyph glyph, uint32_t width, uint32_t height, bool dim, std::span<uint8_t> rgba, bool small) {
  if (rgba.size() < size_t{width} * height * 4) return;
  std::ranges::fill(rgba, uint8_t{0});
  if (glyph == KeyGlyph::None) return;
  Canvas c{static_cast<int>(width), static_cast<int>(height), rgba, static_cast<uint8_t>(dim ? 110 : 255)};
  if (glyph == KeyGlyph::MouseLeft || glyph == KeyGlyph::MouseRight || glyph == KeyGlyph::Mouse) return draw_mouse(c, glyph);
  if (glyph == KeyGlyph::Wasd) return draw_wasd(c);
  // A key seen from above: border, side (the darker strip below) and face.
  const int side = std::min(c.width, c.height) * (small ? 3 : 4) / 4, x0 = (c.width - side) / 2, y0 = (c.height - side) / 2;
  const int x1 = x0 + side, y1 = y0 + side, lip = side / 9;
  c.rounded(x0, y0, x1, y1, 4, kBorder);
  c.rounded(x0 + 2, y0 + 2, x1 - 2, y1 - 2, 3, kSide);
  c.rounded(x0 + 2, y0 + 2, x1 - 2, y1 - 2 - lip, 3, kFace);
  const int cx = (x0 + x1) / 2, cy = (y0 + y1 - lip) / 2, half = side * 3 / 10, line = std::max(2, side / 12);
  if (glyph == KeyGlyph::Space) {
    const int h = side / 5;
    c.rect(cx - half, cy + h - line, cx + half, cy + h, kInk);
    c.rect(cx - half, cy, cx - half + line, cy + h, kInk);
    c.rect(cx + half - line, cy, cx + half, cy + h, kInk);
  } else if (glyph == KeyGlyph::Enter) {
    // Down, then left, ending in an arrow head.
    const int y = cy + side / 12;
    c.rect(cx + half - line, cy - half + line, cx + half, y + line, kInk);
    c.rect(cx - half + line, y, cx + half, y + line, kInk);
    for (int i = 0; i <= side / 6; ++i) c.rect(cx - half + i, y + line / 2 - i, cx - half + i + 1, y + line / 2 + i + 1, kInk);
  } else {
    const std::string_view text = text_of(glyph);
    const int columns = static_cast<int>(text.size()) * 6 - 1;
    draw_text(c, text, cx, cy, std::max(1, std::min((side - 8) / columns, (side - lip - 8) / 7)));
  }
}

bool is_button_image(uint64_t content) {
  return std::ranges::find(kImages, content, &ButtonImage::content) != std::end(kImages);
}

bool replace_button_image(uint64_t content, PadScreen screen, uint32_t width, uint32_t height, std::span<uint8_t> rgba) {
  const auto i = std::ranges::find(kImages, content, &ButtonImage::content);
  if (i == std::end(kImages)) return false;
  const KeyGlyph glyph = i->part == Part::Letter ? KeyGlyph::None
                         : i->part == Part::Text ? text_glyph(i->button, screen)
                                                 : key_glyph(i->button, screen);
  draw_key(glyph, width, height, i->part == Part::Disabled, rgba, i->part == Part::Wide);
  return true;
}

}  // namespace lr::runtime
