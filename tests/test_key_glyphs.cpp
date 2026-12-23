// SPDX-License-Identifier: MIT
// The keys drawn over the controller's buttons in the game's hints (runtime/key_glyphs.h).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

#include "runtime/key_glyphs.h"

using namespace lr::runtime;
using lr::controls::Action;
using lr::controls::PadInput;
using lr::controls::PadStyle;
using lr::kernel::PadElement;
using lr::kernel::PadScreen;

namespace {

constexpr PadElement kHinted[] = {PadElement::A,           PadElement::B,           PadElement::X,          PadElement::Y,
                                  PadElement::LeftTrigger, PadElement::RightTrigger, PadElement::LeftBumper, PadElement::RightBumper};

Hints hints(PadScreen screen, const lr::controls::Controls& controls = lr::controls::defaults()) {
  Hints h;
  h.screen = screen;
  h.controls = controls;
  return h;
}

// Every hint presses what it stands for, where it is shown.
void check_hints(const lr::controls::Controls& c) {
  for (const PadScreen screen : {PadScreen::World, PadScreen::List, PadScreen::Pointer})
    for (const PadElement e : kHinted) {
      INFO("screen " << int(screen) << " element " << int(e));
      const uint32_t key = key_hint(e, hints(screen, c));
      REQUIRE(key != kHintNone);
      CHECK(lr::kernel::pad_element_for_key(key, screen, false, c) == e);
      // In a text the triggers are always about the world, and the rest works on this screen too.
      const bool trigger = e == PadElement::LeftTrigger || e == PadElement::RightTrigger;
      const uint32_t text = text_hint(e, hints(screen, c));
      REQUIRE(text != kHintNone);
      CHECK(lr::kernel::pad_element_for_key(text, trigger ? PadScreen::World : screen, false, c) == e);
    }
}

bool blank(const std::vector<uint8_t>& px) {
  return std::ranges::all_of(px, [](uint8_t b) { return b == 0; });
}

}  // namespace

TEST_CASE("every hint names a key that works where it is shown", "[unit][input]") {
  check_hints(lr::controls::defaults());
  lr::controls::Controls c = lr::controls::defaults();
  c.bind(Action::Inventory, 0, 9);  // F
  c.bind(Action::Jump, 0, 225);     // Left Shift, from sneaking
  c.bind(Action::Drop, 0, lr::controls::kMouseBack);
  c.bind(Action::QuickMove, 0, 8);
  check_hints(c);
  CHECK(key_hint(PadElement::Y, hints(PadScreen::World, c)) == 9);
  c.bind(Action::Craft, 0, 0);
  CHECK(key_hint(PadElement::X, hints(PadScreen::World, c)) == kHintNone);
}

TEST_CASE("hints are drawn inside the image, each one different", "[unit][input]") {
  constexpr uint32_t w = 45, h = 45;
  std::vector<std::vector<uint8_t>> seen;
  const auto check = [&](auto draw) {
    std::vector<uint8_t> px(w * h * 4, 0x55), dim(w * h * 4);
    draw(false, px);
    CHECK(px[3] == 0);  // the corner is transparent
    CHECK_FALSE(blank(px));
    CHECK(std::ranges::find(seen, px) == seen.end());
    seen.push_back(px);
    draw(true, dim);
    CHECK(std::ranges::none_of(dim, [&, i = size_t{0}](uint8_t b) mutable { return i++ % 4 == 3 && b == 255; }));
  };
  std::vector<uint32_t> keys{kHintMove, kHintMouse};
  for (uint32_t k = 4; k <= 57; ++k)
    if (k != 50) keys.push_back(k);  // no such key on a US keyboard
  for (const uint32_t k : {73u, 74u, 75u, 76u, 77u, 78u, 79u, 80u, 81u, 82u, 224u, 225u, 226u}) keys.push_back(k);
  for (uint32_t k = lr::controls::kMouseLeft; k <= lr::controls::kWheelDown; ++k) keys.push_back(k);
  for (const uint32_t k : keys) {
    INFO("key " << k << " " << key_label(k));
    CHECK(key_label(k).size() <= 3);
    check([&](bool dim, std::vector<uint8_t>& px) { draw_key(k, hints(PadScreen::World), w, h, dim, px); });
  }
  seen.clear();
  for (const PadStyle style : {PadStyle::Xbox, PadStyle::PlayStation, PadStyle::Generic})
    for (const PadInput i : {PadInput::A, PadInput::B, PadInput::X, PadInput::Y}) {
      INFO("style " << int(style) << " input " << int(i));
      check([&](bool dim, std::vector<uint8_t>& px) { draw_pad_input(i, style, w, h, dim, px); });
    }
  for (int i = static_cast<int>(PadInput::Back); i < lr::controls::kPadInputs; ++i) {
    INFO("input " << i);
    check([&](bool dim, std::vector<uint8_t>& px) { draw_pad_input(PadInput(i), PadStyle::Xbox, w, h, dim, px); });
  }

  std::vector<uint8_t> none(w * h * 4, 0x55);
  draw_key(kHintNone, hints(PadScreen::World), w, h, false, none);
  CHECK(blank(none));
  std::vector<uint8_t> tiny(4, 0x55);
  draw_key(41, hints(PadScreen::World), 1, 1, false, tiny);  // no size is out of bounds
  draw_key(6, hints(PadScreen::World), w, h, false, tiny);
  draw_pad_input(PadInput::Y, PadStyle::PlayStation, 1, 1, false, tiny);
}

TEST_CASE("a key shows what the keyboard's layout has on it", "[unit][input]") {
  std::vector<uint8_t> us(45 * 45 * 4), fr(45 * 45 * 4), q(45 * 45 * 4);
  Hints h = hints(PadScreen::World);
  draw_key(4, h, 45, 45, false, us);
  draw_key(20, h, 45, 45, false, q);
  h.layout = [](uint32_t key) { return key == 4 ? std::string("Q") : std::string(); };
  draw_key(4, h, 45, 45, false, fr);
  CHECK(fr != us);
  CHECK(fr == q);
}

TEST_CASE("only the game's button images are drawn over", "[unit][input]") {
  const std::vector<uint8_t> original(45 * 45 * 4, 0x55);
  constexpr uint64_t kX = 0x734DE7C0FDC5B742, kLetterX = 0xDCE00CB803720319;
  Hints h = hints(PadScreen::World);
  auto px = original;
  CHECK_FALSE(replace_button_image(0x1234, h, 45, 45, px));
  CHECK(px == original);
  CHECK(is_button_image(kX));
  CHECK(replace_button_image(kX, h, 45, 45, px));
  CHECK(px != original);
  std::vector<uint8_t> letter(30 * 30 * 4, 0x55);
  CHECK(replace_button_image(kLetterX, h, 30, 30, letter));
  CHECK(blank(letter));

  // With an Xbox controller the game's own images are right, until a button is moved; a PlayStation one has other signs.
  h.keyboard = false;
  px = original;
  CHECK(replace_button_image(kX, h, 45, 45, px));
  CHECK(px == original);
  h.controls.bind(Action::Craft, PadInput::LeftBumper);
  CHECK(pad_hint(PadElement::X, h.controls) == PadInput::LeftBumper);
  CHECK(replace_button_image(kX, h, 45, 45, px));
  CHECK(px != original);
  h = hints(PadScreen::World);
  h.keyboard = false;
  h.style = PadStyle::PlayStation;
  px = original;
  CHECK(replace_button_image(kX, h, 45, 45, px));
  CHECK(px != original);
}
