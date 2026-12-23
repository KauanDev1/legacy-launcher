// SPDX-License-Identifier: MIT
// The runtime's own message boxes (runtime/dialog.h), their font (runtime/text_font.h) and the controller while one is open.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "runtime/dialog.h"
#include "runtime/kernel/input.h"
#include "runtime/text_font.h"

using lr::controls::PadElement;
using lr::kernel::Input;
using lr::kernel::MessageBox;
using lr::runtime::Dialog;
using lr::runtime::text_glyphs;

namespace {
constexpr uint32_t kEnter = 40, kEsc = 41, kDown = 81;
MessageBox question() {
  return {"Iniciar Jogo",
          "Se criares, carregares ou guardares um mundo no Modo Criativo, as actualizações de feitos e classificações serão "
          "desactivadas nesse mundo. Tens a certeza de que queres continuar?",
          {"OK", "Cancelar"},
          0};
}
}  // namespace

TEST_CASE("the dialog font writes the languages of the game's Latin menus", "[unit][dialog]") {
  for (const char* text : {"The quick brown fox jumps over the lazy dog 0123456789", "THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG",
                           "àáâãäåçèéêëìíîïñòóôõöùúûüýÿ", "ÀÁÂÃÄÅÇÈÉÊËÌÍÎÏÑÒÓÔÕÖÙÚÛÜÝ", "ßæœøÆŒØ «»ºª°€·• ¡! ¿?",
                           "\"#$%&'()*+,-./:;<=>@[\\]^_`{|}~", "“a” ‘b’ „c“ – — … ® © ™"})
    CHECK(text_glyphs(text).has_value());
  CHECK_FALSE(text_glyphs("日本語"));
  CHECK_FALSE(text_glyphs("\xC3"));
  CHECK_FALSE(text_glyphs("\xF0\x9F\x98\x80"));
  const auto plain = text_glyphs("e").value(), accent = text_glyphs("é").value();
  REQUIRE(accent.size() == 1);
  CHECK(accent[0].rows != plain[0].rows);
  CHECK(text_glyphs("i").value()[0].width == 1);
  CHECK(text_glyphs("…").value().size() == 3);
}

TEST_CASE("a dialog fits in the window at any size", "[unit][dialog]") {
  const auto d = Dialog::open(question());
  REQUIRE(d);
  for (const auto& [w, h] : {std::pair{1280u, 720u}, {1920u, 1080u}, {3840u, 2160u}, {640u, 360u}, {200u, 150u}, {20u, 20u}, {1u, 1u}}) {
    const auto v = d->render(w, h);
    CHECK(v.image.width <= w);
    CHECK(v.image.height <= h);
    CHECK(v.image.rgba.size() == size_t{v.image.width} * v.image.height * 4);
    CHECK(v.buttons.size() == 2);
  }
  CHECK(d->render(0, 720).image.rgba.empty());
  MessageBox odd = question();
  odd.text = std::string(3000, 'w') + "\n\n  x";
  odd.title.clear();
  CHECK(Dialog::open(odd)->render(1280, 720).image.height <= 720);
  odd.text = "日本語";
  CHECK_FALSE(Dialog::open(odd));
}

TEST_CASE("a dialog is answered with the controller", "[unit][dialog]") {
  auto d = Dialog::open(question()).value();
  CHECK(d.focus() == 0);
  CHECK_FALSE(d.press(PadElement::DpadUp));
  CHECK(d.focus() == 0);
  CHECK_FALSE(d.press(PadElement::LeftDown));
  CHECK_FALSE(d.press(PadElement::DpadDown));
  CHECK(d.focus() == 1);
  CHECK_FALSE(d.press(PadElement::X));
  CHECK(d.press(PadElement::A));
  CHECK(d.answer() == 1u);
  CHECK(d.press(PadElement::B));
  CHECK(d.answer() == std::nullopt);
  MessageBox bare{"T", "X", {}, 9};  // no buttons, a focus that is not there
  auto ok = Dialog::open(bare).value();
  CHECK(ok.press(PadElement::A));
  CHECK(ok.answer() == 0u);
}

TEST_CASE("a dialog is answered with the mouse", "[unit][dialog]") {
  auto d = Dialog::open(question()).value();
  const auto v = d.render(1280, 720);
  const int x = static_cast<int>((1280 - v.image.width) / 2 + v.buttons[1].x + 5);
  const int y = static_cast<int>((720 - v.image.height) / 2 + v.buttons[1].y + 5);
  CHECK_FALSE(d.mouse(v, 1280, 720, 2, 2, true));  // outside
  CHECK_FALSE(d.mouse(v, 1280, 720, x, y, false));
  CHECK(d.focus() == 1);
  CHECK(d.mouse(v, 1280, 720, x, y, true));
  CHECK(d.answer() == 1u);
}

TEST_CASE("the guest's controller rests while a dialog has the input", "[unit][dialog][input]") {
  Input in;
  in.connect();
  in.key(kEnter, true);  // outside a menu Enter may mean anything: only what the guest sees matters
  while (in.next_keystroke()) {}
  in.divert(true);
  CHECK(in.state().buttons == 0);
  CHECK_FALSE(in.next_diverted());  // held since before
  in.key(kEnter, false);
  in.key(kEnter, true);
  CHECK(in.next_diverted() == PadElement::A);
  in.key(kDown, true);
  CHECK(in.next_diverted() == PadElement::DpadDown);
  in.key(kEsc, true);
  CHECK(in.next_diverted() == PadElement::B);
  in.mouse_move(50, 0);
  CHECK(in.state().rx == 0);
  CHECK(in.state().buttons == 0);

  lr::kernel::PadState pad;
  pad.buttons = 0x1000;  // A, held when the dialog closes
  in.gamepad(pad);
  CHECK(in.next_diverted() == std::nullopt);  // Enter already holds it
  in.divert(false);
  in.gamepad(pad);
  CHECK(in.state().buttons == 0);
  in.gamepad({});
  in.gamepad(pad);
  CHECK(in.state().buttons == 0x1000);
}
