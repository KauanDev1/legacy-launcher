// SPDX-License-Identifier: MIT
// The keys drawn over the controller's buttons in the game's hints (runtime/key_glyphs.h).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <vector>

#include "runtime/key_glyphs.h"

using namespace lr::runtime;
using lr::kernel::PadElement;
using lr::kernel::PadScreen;

TEST_CASE("every hint names a key that works where it is shown", "[unit][input]") {
  // USB HID usages, the values of SDL_Scancode.
  const std::map<KeyGlyph, uint32_t> keys{
      {KeyGlyph::C, 6},      {KeyGlyph::E, 8},      {KeyGlyph::O, 18},     {KeyGlyph::Q, 20},
      {KeyGlyph::R, 21},     {KeyGlyph::U, 24},     {KeyGlyph::One, 30},   {KeyGlyph::Two, 31},
      {KeyGlyph::Esc, 41},   {KeyGlyph::Space, 44}, {KeyGlyph::Enter, 40}, {KeyGlyph::MouseLeft, lr::kernel::kMouseLeft},
      {KeyGlyph::MouseRight, lr::kernel::kMouseRight}};
  for (const PadScreen screen : {PadScreen::World, PadScreen::List, PadScreen::Pointer})
    for (const PadElement e : {PadElement::A, PadElement::B, PadElement::X, PadElement::Y, PadElement::LeftTrigger,
                               PadElement::RightTrigger, PadElement::LeftBumper, PadElement::RightBumper}) {
      INFO("screen " << int(screen) << " element " << int(e));
      const auto key = keys.find(key_glyph(e, screen));
      REQUIRE(key != keys.end());
      CHECK(lr::kernel::pad_element_for_key(key->second, screen) == e);
      // In a text the triggers are always about the world, and the rest works on this screen too.
      const auto text = keys.find(text_glyph(e, screen));
      REQUIRE(text != keys.end());
      const bool trigger = e == PadElement::LeftTrigger || e == PadElement::RightTrigger;
      CHECK(lr::kernel::pad_element_for_key(text->second, trigger ? PadScreen::World : screen) == e);
    }
}

TEST_CASE("keys are drawn inside the image, each one different", "[unit][input]") {
  constexpr uint32_t w = 45, h = 45;
  std::vector<std::vector<uint8_t>> seen;
  for (int g = int(KeyGlyph::C); g <= int(KeyGlyph::Mouse); ++g) {
    std::vector<uint8_t> px(w * h * 4, 0x55);
    draw_key(KeyGlyph(g), w, h, false, px);
    CHECK(px[3] == 0);                          // the corner is transparent
    CHECK(px[(h / 2 * w + w / 2) * 4 + 3] == 255);  // the middle is not
    CHECK(std::ranges::find(seen, px) == seen.end());
    seen.push_back(px);
    std::vector<uint8_t> dim(w * h * 4);
    draw_key(KeyGlyph(g), w, h, true, dim);
    CHECK(dim[(h / 2 * w + w / 2) * 4 + 3] < 255);
  }
  std::vector<uint8_t> none(w * h * 4, 0x55);
  draw_key(KeyGlyph::None, w, h, false, none);
  CHECK(std::ranges::all_of(none, [](uint8_t b) { return b == 0; }));
  std::vector<uint8_t> tiny(4, 0x55);
  draw_key(KeyGlyph::Esc, 1, 1, false, tiny);  // no size is out of bounds
  draw_key(KeyGlyph::C, w, h, false, tiny);
}

TEST_CASE("only the game's button images are drawn over", "[unit][input]") {
  std::vector<uint8_t> px(45 * 45 * 4, 0x55);
  CHECK_FALSE(replace_button_image(0x1234, PadScreen::World, 45, 45, px));
  CHECK(std::ranges::all_of(px, [](uint8_t b) { return b == 0x55; }));
  constexpr uint64_t kX = 0x734DE7C0FDC5B742, kLetterX = 0xDCE00CB803720319;
  CHECK(is_button_image(kX));
  CHECK(replace_button_image(kX, PadScreen::World, 45, 45, px));
  CHECK_FALSE(std::ranges::all_of(px, [](uint8_t b) { return b == 0x55; }));
  std::vector<uint8_t> letter(30 * 30 * 4, 0x55);
  CHECK(replace_button_image(kLetterX, PadScreen::World, 30, 30, letter));
  CHECK(std::ranges::all_of(letter, [](uint8_t b) { return b == 0; }));
}
