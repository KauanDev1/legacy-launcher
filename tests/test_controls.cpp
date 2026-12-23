// SPDX-License-Identifier: MIT
// The player's key and button bindings (common/controls.h) and what the virtual controller makes of them.
#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

#include "common/controls.h"
#include "runtime/kernel/input.h"
#include "support/temp_dir.h"

using namespace lr::controls;
using lr::kernel::map_gamepad;
using lr::kernel::pad_element_for_key;
using lr::kernel::PadScreen;
using lr::kernel::PhysicalPad;

namespace {
constexpr uint32_t kE = 8, kF = 9, kG = 10, kEsc = 41, kEnter = 40;
constexpr uint32_t bit(PadInput i) { return 1u << static_cast<uint32_t>(i); }
}  // namespace

TEST_CASE("no two actions share a key or a button by default", "[unit][input]") {
  std::set<uint32_t> keys;
  std::set<PadInput> inputs;
  std::set<std::string> ids;
  for (int i = 0; i < kActions; ++i) {
    for (const uint32_t k : defaults().keys[static_cast<size_t>(i)])
      if (k != 0) CHECK(keys.insert(k).second);
    if (const PadInput p = defaults().pad[static_cast<size_t>(i)]; p != PadInput::None) CHECK(inputs.insert(p).second);
    CHECK(ids.insert(info(static_cast<Action>(i)).id).second);
    CHECK(info(static_cast<Action>(i)).gamepad == (defaults().pad[static_cast<size_t>(i)] != PadInput::None));
  }
}

TEST_CASE("binding a key takes it from the action that had it", "[unit][input]") {
  Controls c = defaults();
  CHECK_FALSE(c.bind(Action::Inventory, 0, kF));  // free
  CHECK(c.action_of(kF) == Action::Inventory);
  CHECK_FALSE(c.action_of(kE));
  CHECK(c.bind(Action::Jump, 1, kF) == Action::Inventory);
  CHECK(c.action_of(kF) == Action::Jump);
  CHECK(c.keys[static_cast<size_t>(Action::Inventory)][0] == 0);
  CHECK_FALSE(c.bind(Action::Jump, 0, kF));  // from its own other slot
  CHECK(c.keys[static_cast<size_t>(Action::Jump)] == std::array<uint32_t, 2>{kF, 0});
  CHECK_FALSE(c.bind(Action::Jump, 0, 0));
  CHECK_FALSE(c.action_of(kF));
}

TEST_CASE("binding a gamepad button swaps it", "[unit][input]") {
  Controls c = defaults();
  CHECK(c.bind(Action::Inventory, PadInput::A) == Action::Jump);
  CHECK(c.action_of(PadInput::A) == Action::Inventory);
  CHECK(c.action_of(PadInput::Y) == Action::Jump);
  CHECK_FALSE(c.bind(Action::Inventory, PadInput::A));
  CHECK(c.action_of(PadInput::A) == Action::Inventory);
}

TEST_CASE("an action can be left with nothing, and stays so", "[unit][input]") {
  Controls c = defaults();
  for (int slot = 0; slot < Controls::kKeysPerAction; ++slot) CHECK_FALSE(c.bind(Action::Attack, slot, 0));
  CHECK_FALSE(c.bind(Action::Attack, PadInput::None));
  CHECK_FALSE(c.bind(Action::Use, PadInput::None));  // two empty ones do not swap
  CHECK(c.pad[static_cast<size_t>(Action::Attack)] == PadInput::None);
  CHECK(c.pad[static_cast<size_t>(Action::Use)] == PadInput::None);
  CHECK_FALSE(c.action_of(PadInput::RightTrigger));
  CHECK_FALSE(c.action_of(kMouseLeft));
  CHECK(c.pad[static_cast<size_t>(Action::Jump)] == PadInput::A);
  CHECK(parse(write(c)) == c);
  CHECK_FALSE(c.bind(Action::Attack, PadInput::RightTrigger));
  CHECK(c.action_of(PadInput::RightTrigger) == Action::Attack);
}

TEST_CASE("every key and button has a name of its own in the file", "[unit][input]") {
  std::set<std::string> ids;
  for (uint32_t k = 1; k < 300; ++k) {
    CHECK(key_by_id(key_id(k)) == k);
    CHECK(ids.insert(key_id(k)).second);
    CHECK_FALSE(key_name(k).empty());
  }
  for (uint32_t k = kMouseLeft; k <= kWheelDown; ++k) CHECK(key_by_id(key_id(k)) == k);
  CHECK(key_id(kE) == "e");
  CHECK(key_id(58) == "f1");
  CHECK(key_name(44) == "Espaço");
  CHECK(key_by_id("nonsense") == 0);
  CHECK(key_by_id("key_99999") == 0);
}

TEST_CASE("the controls survive the file", "[unit][input]") {
  lr::testing::TempDir dir("lr_controls");
  const auto file = file_path(nullptr, (dir.path / "cfg").c_str(), "/home/x");
  CHECK(file == dir.path / "cfg/legacyrecomp/controls.toml");
  CHECK(file_path("/tmp/c.toml", "/cfg", "/home/x") == "/tmp/c.toml");
  CHECK(file_path("", "", "/home/x") == "/home/x/.config/legacyrecomp/controls.toml");
  CHECK(load(file) == defaults());
  Controls c = defaults();
  c.bind(Action::Inventory, 0, kF);
  c.bind(Action::Drop, 0, 0);
  c.bind(Action::Craft, 1, kMouseBack);
  c.bind(Action::Attack, PadInput::RightBumper);
  c.mouse_sensitivity = 1.5f;
  c.invert_look = c.swap_sticks = true;
  c.mappings["030000005e0400008e02000010010000"] = "030000005e0400008e02000010010000,Pad,a:b0,b:b1,platform:Linux,";
  REQUIRE(save(file, c).ok());
  CHECK(load(file) == c);
}

TEST_CASE("a damaged file keeps what can be read", "[unit][input]") {
  const Controls c = parse("[keyboard]\ninventory = [\"f\", \"bogus\"]\nfly = [\"g\"]\njump = broken\n[gamepad]\njump = \"nope\"\n"
                           "forward = \"a\"\n[options]\nmouse_sensitivity = 900\ninvert_look = maybe\n[what\n===\n");
  CHECK(c.keys[static_cast<size_t>(Action::Inventory)] == std::array<uint32_t, 2>{kF, 0});
  CHECK(c.keys[static_cast<size_t>(Action::Jump)] == defaults().keys[static_cast<size_t>(Action::Jump)]);
  CHECK(c.pad == defaults().pad);
  CHECK(c.mouse_sensitivity == kMaxSensitivity);
  CHECK_FALSE(c.invert_look);
}

TEST_CASE("the inventory's new key opens it and closes it", "[unit][input]") {
  Controls c = defaults();
  c.bind(Action::Inventory, 0, kF);
  CHECK(pad_element_for_key(kF, PadScreen::World, false, c) == PadElement::Y);
  CHECK(pad_element_for_key(kF, PadScreen::Pointer, false, c) == PadElement::B);
  CHECK_FALSE(pad_element_for_key(kE, PadScreen::World, false, c));
  c.bind(Action::Pause, 0, kG);
  CHECK(pad_element_for_key(kG, PadScreen::World, false, c) == PadElement::Start);
  CHECK(pad_element_for_key(kG, PadScreen::List, false, c) == PadElement::B);
  // No way to lock oneself out of the menus.
  CHECK(pad_element_for_key(kEsc, PadScreen::World, false, c) == PadElement::Start);
  CHECK(pad_element_for_key(kEsc, PadScreen::List, false, c) == PadElement::B);
  CHECK(pad_element_for_key(kEnter, PadScreen::List, false, c) == PadElement::A);
  c.bind(Action::Attack, 0, kE);
  CHECK(pad_element_for_key(kMouseLeft, PadScreen::List, false, c) == PadElement::A);  // the mouse is still a mouse
  CHECK_FALSE(pad_element_for_key(kMouseLeft, PadScreen::World, false, c));
}

TEST_CASE("a gamepad's inputs reach the console's controller through the bindings", "[unit][input]") {
  constexpr uint16_t kA = 0x1000, kY = 0x8000, kRb = 0x0200;
  PhysicalPad p;
  p.buttons = bit(PadInput::A) | bit(PadInput::RightBumper);
  p.left_trigger = 60;
  p.lx = 1000;
  p.ry = 32767;
  auto s = map_gamepad(p, defaults());
  CHECK(s.buttons == (kA | kRb));
  CHECK(s.left_trigger == 60);  // still analogue
  CHECK(s.lx == 1000);
  CHECK(s.ry == 32767);
  Controls c = defaults();
  c.bind(Action::Inventory, PadInput::A);
  c.bind(Action::Attack, PadInput::RightBumper);
  c.invert_look = c.swap_sticks = true;
  s = map_gamepad(p, c);
  CHECK(s.buttons == kY);
  CHECK(s.right_trigger == 0xFF);
  CHECK(s.rx == 1000);
  CHECK(s.ly == 32767);
  CHECK(s.ry == -1);
  c.bind(Action::Jump, PadInput::LeftTrigger);
  p = {};
  p.left_trigger = 60;
  CHECK(map_gamepad(p, c).buttons == 0);
  p.left_trigger = 200;
  CHECK(map_gamepad(p, c).buttons == kA);
}

TEST_CASE("sprinting is a key of its own, and presses nothing on the controller", "[unit][input]") {
  constexpr uint32_t kLeftCtrl = 224;
  CHECK(defaults().action_of(kLeftCtrl) == Action::Sprint);
  CHECK_FALSE(pad_element_for_key(kLeftCtrl, PadScreen::World));
  CHECK_FALSE(pad_element_for_key(kLeftCtrl, PadScreen::List));
  Controls c = defaults();
  c.sneak_toggle = true;
  CHECK(parse(write(c)) == c);
  // A file from before the action: its key stays with who has it.
  c = parse("[keyboard]\ndrop = [\"left_ctrl\"]\n");
  CHECK(c.action_of(kLeftCtrl) == Action::Drop);
  CHECK(c.keys[static_cast<size_t>(Action::Sprint)][0] == 0);
  CHECK_FALSE(c.sneak_toggle);
}
