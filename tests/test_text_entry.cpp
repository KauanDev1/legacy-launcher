// SPDX-License-Identifier: MIT
// The keyboard on the game's screen (runtime/text_entry.h).
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "runtime/text_entry.h"

using lr::controls::PadElement;
using lr::kernel::TextPrompt;
using lr::runtime::TextEntry;

namespace {
TextEntry entry(const std::string& text = "", uint32_t max = 0) {
  return TextEntry::open(TextPrompt{"Muda o Nome do Teu Mundo", "Introduz o novo nome para o teu mundo", text, max}).value();
}
void press(TextEntry& e, std::initializer_list<PadElement> elements) {
  for (const PadElement p : elements) CHECK_FALSE(e.press(p));
}
}  // namespace

TEST_CASE("a name is written with the controller alone", "[unit][dialog]") {
  using enum PadElement;
  TextEntry e = entry();
  press(e, {A, DpadRight, A, DpadDown, LeftRight, A});  // starts on Q, in capitals for one letter
  CHECK(e.text() == "Qwd");
  press(e, {Y, X, X});
  CHECK(e.text() == "Qw");
  press(e, {LeftBumper, A, RightBumper, DpadUp, DpadUp, DpadLeft, A});
  CHECK(e.text() == "QwDà");
  CHECK(e.press(Start));
  CHECK(e.answer() == "QwDà");
  CHECK(e.press(B));
  CHECK(e.answer() == std::nullopt);
}

TEST_CASE("the keyboard's rows go round and wide keys are one step", "[unit][dialog]") {
  using enum PadElement;
  TextEntry e = entry("x");
  press(e, {DpadUp, DpadUp});  // the last row: Cancelar | OK
  press(e, {DpadRight});
  CHECK(e.press(A));
  CHECK(e.answer() == "x");
  e = entry();
  e.type("x");
  press(e, {DpadUp, DpadUp, DpadUp, DpadRight, DpadRight, A});  // the space bar
  CHECK(e.text() == "x ");
  press(e, {DpadRight, A, A, A});  // Apagar, past the start
  CHECK(e.text().empty());
  press(e, {DpadDown, DpadLeft});
  CHECK(e.press(A));
  CHECK(e.answer() == std::nullopt);
}

TEST_CASE("the keys say which button of the controller does the same", "[unit][dialog]") {
  const auto view = entry().render(1280, 720);
  REQUIRE(view.buttons.size() == 46);
  const auto has = [&](size_t key, uint32_t rgb) {
    const auto& b = view.buttons[key];
    for (uint32_t y = b.y; y < b.y + b.height; ++y)
      for (uint32_t x = b.x; x < b.x + b.width; ++x) {
        const uint8_t* p = view.image.rgba.data() + (size_t{y} * view.image.width + x) * 4;
        if ((uint32_t{p[0]} << 16 | uint32_t{p[1]} << 8 | p[2]) == rgb) return true;
      }
    return false;
  };
  constexpr uint32_t kYellow = 0xB88600, kBlue = 0x1F5FC4, kRed = 0xB82020, kDark = 0x303030;
  CHECK(has(40, kDark));    // LB: capitals
  CHECK(has(41, kDark));    // RB: signs
  CHECK(has(42, kYellow));  // Y: space
  CHECK(has(43, kBlue));    // X: erase
  CHECK(has(44, kRed));     // B: cancel
  CHECK(has(45, kDark));    // Start: OK
  CHECK_FALSE(has(39, kDark));
}

TEST_CASE("the real keyboard writes too", "[unit][dialog]") {
  TextEntry e = entry("", 8);
  e.type("Ilha");
  const uint32_t before = e.revision();
  e.type(" ção\n日本");
  CHECK(e.text() == "Ilha ção");
  CHECK(e.revision() != before);
  e.type("x");
  CHECK(e.text() == "Ilha ção");  // full
  e.erase();
  e.erase();
  e.erase();
  CHECK(e.text() == "Ilha ");
  CHECK(e.accept());
  CHECK(e.answer() == "Ilha ");
  CHECK_FALSE(TextEntry::open(TextPrompt{"日本語", "", "", 0}));
}

TEST_CASE("the name a world already has is replaced by what is written", "[unit][dialog]") {
  TextEntry e = entry("Novo Mundo", 10);
  CHECK(e.text() == "Novo Mundo");
  e.type("a");
  e.type("b");
  CHECK(e.text() == "ab");
  e = entry("Novo Mundo");
  e.erase();
  CHECK(e.text().empty());
  e = entry("Novo Mundo");
  CHECK(e.accept());
  CHECK(e.answer() == "Novo Mundo");
}

TEST_CASE("the keyboard fits in the window and takes the mouse", "[unit][dialog]") {
  TextEntry e = entry(std::string(64, 'W'));
  for (const auto& [w, h] : {std::pair{1280u, 720u}, {1920u, 1080u}, {3840u, 2160u}, {640u, 360u}, {200u, 150u}, {1u, 1u}}) {
    const auto v = e.render(w, h);
    CHECK(v.image.width <= w);
    CHECK(v.image.height <= h);
    CHECK(v.image.rgba.size() == size_t{v.image.width} * v.image.height * 4);
  }
  e = entry();
  const auto v = e.render(1280, 720);
  REQUIRE(v.buttons.size() == 46);
  auto click = [&](size_t i) {
    return e.mouse(v, 1280, 720, static_cast<int>((1280 - v.image.width) / 2 + v.buttons[i].x + 4),
                   static_cast<int>((720 - v.image.height) / 2 + v.buttons[i].y + 4), true);
  };
  CHECK_FALSE(click(12));
  CHECK_FALSE(click(0));
  CHECK(e.text() == "E1");
  CHECK_FALSE(e.mouse(v, 1280, 720, 1, 1, true));
  CHECK(click(45));
  CHECK(e.answer() == "E1");
}
