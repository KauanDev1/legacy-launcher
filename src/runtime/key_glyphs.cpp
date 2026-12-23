// SPDX-License-Identifier: MIT
#include "runtime/key_glyphs.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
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
    case 'B': return {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E};
    case 'C': return {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E};
    case 'D': return {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E};
    case 'E': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
    case 'F': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10};
    case 'G': return {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F};
    case 'H': return {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
    case 'I': return {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E};
    case 'J': return {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C};
    case 'K': return {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11};
    case 'L': return {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F};
    case 'M': return {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11};
    case 'N': return {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11};
    case 'O': return {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    case 'P': return {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10};
    case 'Q': return {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D};
    case 'R': return {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11};
    case 'S': return {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E};
    case 'T': return {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
    case 'U': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    case 'V': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04};
    case 'W': return {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11};
    case 'X': return {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11};
    case 'Y': return {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04};
    case 'Z': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F};
    case '0': return {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E};
    case '1': return {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E};
    case '2': return {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F};
    case '3': return {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E};
    case '4': return {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02};
    case '5': return {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E};
    case '6': return {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E};
    case '7': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08};
    case '8': return {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E};
    case '9': return {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C};
    case '-': return {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
    case '=': return {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00};
    case '[': return {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E};
    case ']': return {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E};
    case '\\': return {0x00, 0x10, 0x08, 0x04, 0x02, 0x01, 0x00};
    case ';': return {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x04, 0x08};
    case '\'': return {0x0C, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00};
    case '`': return {0x08, 0x04, 0x02, 0x00, 0x00, 0x00, 0x00};
    case ',': return {0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08};
    case '.': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C};
    case '/': return {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00};
    case '*': return {0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00};
    case '+': return {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00};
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
  void disc(int cx, int cy, int r, uint8_t grey) {
    for (int y = -r; y <= r; ++y)
      for (int x = -r; x <= r; ++x)
        if (x * x + y * y <= r * r + r / 2) put(cx + x, cy + y, grey);
  }
  // A rectangle with its corners cut diagonally, `r` pixels of each side.
  void rounded(int x0, int y0, int x1, int y1, int r, uint8_t grey) {
    for (int y = y0; y < y1; ++y) {
      const int inset = std::max(0, r - std::min(y - y0, y1 - 1 - y));
      rect(x0 + inset, y, x1 - inset, y + 1, grey);
    }
  }
};

void draw_text(Canvas& c, std::string_view text, int cx, int cy, int scale, uint8_t grey = kInk) {
  const int n = static_cast<int>(text.size()), left = cx - (n * 6 - 1) * scale / 2, top = cy - 7 * scale / 2;
  for (int i = 0; i < n; ++i) {
    const Letter l = letter(text[static_cast<size_t>(i)]);
    for (int y = 0; y < 7; ++y)
      for (int x = 0; x < 5; ++x)
        if ((l[static_cast<size_t>(y)] >> (4 - x)) & 1) {
          const int px = left + (i * 6 + x) * scale, py = top + y * scale;
          c.rect(px, py, px + scale, py + scale, grey);
        }
  }
}

// A triangle of `half` its height, towards the right (0), left, down or up (3).
void draw_arrow(Canvas& c, int cx, int cy, int half, int direction, uint8_t grey) {
  for (int i = 0; i <= half; ++i) {
    const int along = half / 2 - i, w = i;
    switch (direction) {
      case 0: c.rect(cx + along, cy - w, cx + along + 1, cy + w + 1, grey); break;
      case 1: c.rect(cx - along, cy - w, cx - along + 1, cy + w + 1, grey); break;
      case 2: c.rect(cx - w, cy + along, cx + w + 1, cy + along + 1, grey); break;
      default: c.rect(cx - w, cy - along, cx + w + 1, cy - along + 1, grey); break;
    }
  }
}

// An upright mouse; what to press, if anything, is dark.
void draw_mouse(Canvas& c, uint32_t hint) {
  constexpr uint8_t kPressed = 72;
  const int h = c.height - 4, w = std::min(c.width - 4, h * 2 / 3);
  const int x0 = (c.width - w) / 2, y0 = 2, x1 = x0 + w, y1 = y0 + h, mid = (x0 + x1) / 2;
  const int r = w / 4, split = y0 + h * 2 / 5;
  c.rounded(x0, y0, x1, y1, r, kBorder);
  c.rounded(x0 + 2, y0 + 2, x1 - 2, y1 - 2, r - 1, kFace);
  for (int y = y0 + 2; y < split; ++y) {
    const int inset = std::max(0, r - 1 - (y - y0 - 2));
    if (hint == controls::kMouseLeft) c.rect(x0 + 2 + inset, y, mid, y + 1, kPressed);
    if (hint == controls::kMouseRight) c.rect(mid, y, x1 - 2 - inset, y + 1, kPressed);
  }
  c.rect(x0 + 2, split, x1 - 2, split + 2, kBorder);
  c.rect(mid - 1, y0 + 2, mid + 1, split, kBorder);
  if (hint == controls::kMouseMiddle || controls::is_wheel(hint)) {
    const int half = std::max(2, w / 8), top = y0 + h / 8, bottom = split - h / 16;
    c.rect(mid - half - 1, top - 1, mid + half + 1, bottom + 1, kBorder);
    if (hint == controls::kMouseMiddle) c.rect(mid - half, top, mid + half, bottom, kPressed);
    else c.rect(mid - half, top, mid + half, bottom, kFace);
    // The way to turn it, on the body.
    if (controls::is_wheel(hint)) {
      const int up = hint == controls::kWheelUp ? 1 : -1, cy = (split + y1) / 2;
      for (int i = 0; i <= w / 4; ++i) c.rect(mid - i, cy + up * (i - w / 8), mid + i + 1, cy + up * (i - w / 8) + 1, kInk);
    }
  } else if (hint == controls::kMouseBack || hint == controls::kMouseForward) {
    const int y = split + h / 10 + (hint == controls::kMouseBack ? h / 6 : 0);
    c.rect(x0, y, x0 + w / 4, y + h / 8, kPressed);
  }
}

std::string label_of(uint32_t key, const Hints& hints) {
  if (hints.layout)
    if (std::string own = hints.layout(key); !own.empty()) return own;
  return key_label(key);
}

// The four keys that walk, forward above the others; only the first character fits.
void draw_move(Canvas& c, const Hints& hints) {
  using controls::Action;
  const int key = std::min(c.width / 3, c.height / 2), x0 = (c.width - key * 3) / 2, y0 = (c.height - key * 2) / 2;
  auto one = [&](Action action, int column, int row) {
    const int x = x0 + column * key, y = y0 + row * key;
    c.rounded(x, y, x + key, y + key, 2, kBorder);
    c.rounded(x + 1, y + 1, x + key - 1, y + key - 1, 1, kFace);
    const std::string name = label_of(hints.controls.keys[static_cast<size_t>(action)][0], hints);
    draw_text(c, std::string_view(name).substr(0, 1), x + key / 2, y + key / 2, std::max(1, (key - 4) / 7));
  };
  one(Action::Forward, 1, 0);
  one(Action::Left, 0, 1);
  one(Action::Back, 1, 1);
  one(Action::Right, 2, 1);
}

// The action a gamepad button of the console stands for in the hints.
std::optional<controls::Action> action_for(PadElement button) {
  for (int i = 0; i < controls::kActions; ++i) {
    const auto action = static_cast<controls::Action>(i);
    if (controls::info(action).gamepad && controls::info(action).element == button) return action;
  }
  return std::nullopt;
}

uint32_t first_key(controls::Action action, const controls::Controls& c) {
  const auto& keys = c.keys[static_cast<size_t>(action)];
  return keys[0] != 0 ? keys[0] : keys[1];
}

constexpr uint32_t kEnter = 40, kEsc = 41;

}  // namespace

uint32_t key_hint(PadElement button, const Hints& h) {
  using controls::Action;
  if (button == PadElement::RightUp) return kHintMouse;
  if (button == PadElement::LeftUp) return h.screen == PadScreen::Pointer ? kHintMouse : kHintMove;
  const bool world = h.screen == PadScreen::World, pointer = h.screen == PadScreen::Pointer;
  if (!world) {
    if (button == PadElement::A) return pointer ? controls::kMouseLeft : kEnter;
    if (button == PadElement::B) return kEsc;
    if (button == PadElement::X && pointer) return controls::kMouseRight;
    if (button == PadElement::Y) return first_key(Action::QuickMove, h.controls);
  }
  const auto action = action_for(button);
  if (!action) return kHintNone;
  // The first of its keys that still does it on this screen: the mouse means something else in a menu.
  for (const uint32_t key : h.controls.keys[static_cast<size_t>(*action)])
    if (key != 0 && kernel::pad_element_for_key(key, h.screen, false, h.controls) == button) return key;
  return kHintNone;
}

uint32_t text_hint(PadElement button, const Hints& hints) {
  Hints world = hints;
  world.screen = PadScreen::World;
  switch (button) {
    case PadElement::A: {
      // The key that jumps, which also selects in the menus, unless it means something else there.
      const uint32_t key = key_hint(button, world);
      return key != kHintNone && kernel::pad_element_for_key(key, hints.screen, false, hints.controls) == button ? key
                                                                                                               : key_hint(button, hints);
    }
    case PadElement::LeftTrigger:
    case PadElement::RightTrigger: return key_hint(button, world);
    default: return key_hint(button, hints);
  }
}

controls::PadInput pad_hint(PadElement button, const controls::Controls& c) {
  const auto action = action_for(button);
  return action ? c.pad[static_cast<size_t>(*action)] : controls::PadInput::None;
}

std::string key_label(uint32_t key) {
  switch (key) {
    case kEsc: return "ESC";
    case 42: return "BSP";
    case 43: return "TAB";
    case 57: return "CAP";
    case 73: return "INS";
    case 74: return "HOM";
    case 75: return "PGU";
    case 76: return "DEL";
    case 77: return "END";
    case 78: return "PGD";
    case 224:
    case 228: return "CTL";
    case 225:
    case 229: return "SHF";
    case 226:
    case 230: return "ALT";
    default: break;
  }
  if (key == kEnter || key == 88 || key == 44 || (key >= 79 && key <= 82) || key == 0 || key > 0xFFFF) return {};
  const std::string name = controls::key_name(key);
  return name.size() <= 3 ? name : "K" + std::to_string(key % 100);
}

void draw_key(uint32_t hint, const Hints& hints, uint32_t width, uint32_t height, bool dim, std::span<uint8_t> rgba, bool small) {
  if (rgba.size() < size_t{width} * height * 4) return;
  std::ranges::fill(rgba, uint8_t{0});
  if (hint == kHintNone) return;
  Canvas c{static_cast<int>(width), static_cast<int>(height), rgba, static_cast<uint8_t>(dim ? 110 : 255)};
  if (controls::is_mouse(hint) || hint == kHintMouse) return draw_mouse(c, hint);
  if (hint == kHintMove) return draw_move(c, hints);
  // A key seen from above: border, side (the darker strip below) and face.
  const int side = std::min(c.width, c.height) * (small ? 3 : 4) / 4, x0 = (c.width - side) / 2, y0 = (c.height - side) / 2;
  const int x1 = x0 + side, y1 = y0 + side, lip = side / 9;
  c.rounded(x0, y0, x1, y1, 4, kBorder);
  c.rounded(x0 + 2, y0 + 2, x1 - 2, y1 - 2, 3, kSide);
  c.rounded(x0 + 2, y0 + 2, x1 - 2, y1 - 2 - lip, 3, kFace);
  const int cx = (x0 + x1) / 2, cy = (y0 + y1 - lip) / 2, half = side * 3 / 10, line = std::max(2, side / 12);
  if (hint == 44) {  // space
    const int h = side / 5;
    c.rect(cx - half, cy + h - line, cx + half, cy + h, kInk);
    c.rect(cx - half, cy, cx - half + line, cy + h, kInk);
    c.rect(cx + half - line, cy, cx + half, cy + h, kInk);
  } else if (hint == kEnter || hint == 88) {
    // Down, then left, ending in an arrow head.
    const int y = cy + side / 12;
    c.rect(cx + half - line, cy - half + line, cx + half, y + line, kInk);
    c.rect(cx - half + line, y, cx + half, y + line, kInk);
    for (int i = 0; i <= side / 6; ++i) c.rect(cx - half + i, y + line / 2 - i, cx - half + i + 1, y + line / 2 + i + 1, kInk);
  } else if (hint >= 79 && hint <= 82) {  // right, left, down, up
    draw_arrow(c, cx, cy, half, static_cast<int>(hint) - 79, kInk);
  } else {
    const std::string text = label_of(hint, hints);
    const int columns = std::max(1, static_cast<int>(text.size()) * 6 - 1);
    draw_text(c, text, cx, cy, std::max(1, std::min((side - 8) / columns, (side - lip - 8) / 7)));
  }
}

void draw_pad_input(controls::PadInput input, controls::PadStyle style, uint32_t width, uint32_t height, bool dim,
                    std::span<uint8_t> rgba) {
  using controls::PadInput;
  if (rgba.size() < size_t{width} * height * 4) return;
  std::ranges::fill(rgba, uint8_t{0});
  if (input == PadInput::None) return;
  Canvas c{static_cast<int>(width), static_cast<int>(height), rgba, static_cast<uint8_t>(dim ? 110 : 255)};
  // A dark disc with a light sign.
  constexpr uint8_t kSign = 240, kDisc = 44;
  const int side = std::min(c.width, c.height), cx = c.width / 2, cy = c.height / 2, r = side / 2 - 1;
  const std::string label = controls::pad_label(input, style);
  if (label.size() < 2) {
    c.disc(cx, cy, r, kBorder);
    c.disc(cx, cy, r - 2, kDisc);
  } else {
    c.rounded(cx - r, cy - r * 3 / 4, cx + r, cy + r * 3 / 4, 5, kBorder);
    c.rounded(cx - r + 2, cy - r * 3 / 4 + 2, cx + r - 2, cy + r * 3 / 4 - 2, 4, kDisc);
  }
  if (!label.empty()) {
    draw_text(c, label, cx, cy, std::max(1, (side - 10) / (static_cast<int>(label.size()) * 6 - 1)), kSign);
    return;
  }
  const int h = r / 2, line = std::max(2, side / 14);
  if (input >= PadInput::Up && input <= PadInput::Right) {
    constexpr int kTurn[] = {3, 2, 1, 0};  // draw_arrow's order
    draw_arrow(c, cx, cy, h, kTurn[static_cast<int>(input) - static_cast<int>(PadInput::Up)], kSign);
  } else if (style == controls::PadStyle::PlayStation) {
    if (input == PadInput::A)
      for (int i = -h; i <= h; ++i) {
        c.rect(cx + i, cy + i - line / 2, cx + i + line, cy + i + line / 2 + 1, kSign);
        c.rect(cx + i, cy - i - line / 2, cx + i + line, cy - i + line / 2 + 1, kSign);
      }
    if (input == PadInput::B) {
      c.disc(cx, cy, h + 1, kSign);
      c.disc(cx, cy, h + 1 - line, kDisc);
    }
    if (input == PadInput::X) {
      c.rect(cx - h, cy - h, cx + h, cy + h, kSign);
      c.rect(cx - h + line, cy - h + line, cx + h - line, cy + h - line, kDisc);
    }
    if (input == PadInput::Y)
      for (int i = 0; i <= 2 * h; ++i) {
        const int y = cy - h - 1 + i, w = i * 6 / 10;
        if (i > 2 * h - line) c.rect(cx - w, y, cx + w + 1, y + 1, kSign);
        c.rect(cx - w, y, cx - w + line, y + 1, kSign);
        c.rect(cx + w - line + 1, y, cx + w + 1, y + 1, kSign);
      }
  } else {
    // Any other gamepad: the four buttons by position, this one lit.
    constexpr PadInput kAround[] = {PadInput::A, PadInput::B, PadInput::X, PadInput::Y};
    constexpr int kAt[][2] = {{0, 1}, {1, 0}, {-1, 0}, {0, -1}};
    for (int i = 0; i < 4; ++i)
      c.disc(cx + kAt[i][0] * h, cy + kAt[i][1] * h, std::max(2, r / 4), kAround[i] == input ? kSign : uint8_t{110});
  }
}

bool is_button_image(uint64_t content) {
  return std::ranges::find(kImages, content, &ButtonImage::content) != std::end(kImages);
}

bool replace_button_image(uint64_t content, const Hints& hints, uint32_t width, uint32_t height, std::span<uint8_t> rgba) {
  const auto i = std::ranges::find(kImages, content, &ButtonImage::content);
  if (i == std::end(kImages)) return false;
  const bool dim = i->part == Part::Disabled;
  if (hints.keyboard) {
    const uint32_t hint = i->part == Part::Letter ? kHintNone
                          : i->part == Part::Text ? text_hint(i->button, hints)
                                                  : key_hint(i->button, hints);
    draw_key(hint, hints, width, height, dim, rgba, i->part == Part::Wide);
    return true;
  }
  // A gamepad. The game's own image is right for an Xbox controller that was not rebound, and for the sticks.
  if (i->button == PadElement::LeftUp || i->button == PadElement::RightUp) return true;
  const controls::PadInput input = pad_hint(i->button, hints.controls);
  if (hints.style == controls::PadStyle::Xbox && input == pad_hint(i->button, controls::defaults())) return true;
  draw_pad_input(i->part == Part::Letter ? controls::PadInput::None : input, hints.style, width, height, dim, rgba);
  return true;
}

}  // namespace lr::runtime
