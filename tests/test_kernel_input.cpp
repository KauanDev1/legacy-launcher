// SPDX-License-Identifier: MIT
// The virtual controller (runtime/kernel/input.h) and the XamInput* imports that answer from it.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "runtime/be.h"
#include "runtime/kernel/input.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/status.h"
#include "runtime/kernel/xam.h"
#include "support/kernel_fixture.h"

using namespace lr::kernel;
using lr::runtime::be;
using lr::testing::KernelFixture;

namespace {

// USB HID usages, the values of SDL_Scancode.
constexpr uint32_t kKeyA = 4, kKeyD = 7, kKeyW = 26, kKeyEsc = 41, kKeySpace = 44, kKeyF12 = 69;
constexpr uint32_t kAnyUserGamepad = 0x400000FF;  // the flags the game passes

struct Pad {
  uint32_t packet;
  uint16_t buttons;
  uint8_t lt, rt;
  int16_t lx, ly, rx, ry;
};

Pad state(KernelFixture& f) {
  const uint32_t p = f.alloc(sizeof(X_INPUT_STATE));
  REQUIRE(f.call("XamInputGetState", 0u, 0u, p) == ERROR_SUCCESS);
  const auto& s = *f.mem.translate<X_INPUT_STATE>(p);
  return {s.packet_number, s.gamepad.buttons, s.gamepad.left_trigger, s.gamepad.right_trigger,
          s.gamepad.thumb_lx, s.gamepad.thumb_ly, s.gamepad.thumb_rx, s.gamepad.thumb_ry};
}

void key(uint32_t scancode, bool down) {
  REQUIRE(pad_element_for_key(scancode));
  kernel().input().key(scancode, down);
}

}  // namespace

TEST_CASE("keys drive the controller state", "[unit][kernel][input]") {
  KernelFixture f;
  kernel().input().connect();
  const Pad idle = state(f);
  CHECK(idle.buttons == 0);
  CHECK(idle.lx == 0);

  key(kKeySpace, true);
  key(kKeyW, true);
  const Pad p = state(f);
  CHECK(p.buttons == 0x1000);  // A
  CHECK(p.ly == 32767);
  CHECK(p.lx == 0);
  CHECK(p.packet != idle.packet);
  CHECK(state(f).packet == p.packet);  // unchanged state, same packet

  key(kKeySpace, false);
  key(kKeyW, false);
  CHECK(state(f).buttons == 0);
  CHECK(state(f).ly == 0);
}

TEST_CASE("stick directions combine", "[unit][kernel][input]") {
  KernelFixture f;
  kernel().input().connect();
  key(kKeyW, true);
  key(kKeyD, true);
  CHECK(state(f).lx == 23170);  // on the circle, not in the corner of the square
  CHECK(state(f).ly == 23170);
  key(kKeyA, true);  // left + right cancel out
  CHECK(state(f).lx == 0);
  CHECK(state(f).ly == 32767);
}

TEST_CASE("two keys of one button release it only together", "[unit][kernel][input]") {
  KernelFixture f;
  kernel().input().connect();
  auto& in = kernel().input();
  in.key(kKeySpace, true);
  in.key(40 /* Enter */, true);
  in.key(kKeySpace, false);
  CHECK(state(f).buttons == 0x1000);
  in.key(40, false);
  CHECK(state(f).buttons == 0);
}

TEST_CASE("losing the focus releases every key", "[unit][kernel][input]") {
  KernelFixture f;
  kernel().input().connect();
  auto& in = kernel().input();
  in.key(kKeyW, true);
  in.key(kKeySpace, true);
  in.release_all();
  CHECK(state(f).buttons == 0);
  CHECK(state(f).ly == 0);
}

TEST_CASE("unmapped keys do nothing", "[unit][kernel][input]") {
  CHECK_FALSE(pad_element_for_key(kKeyF12));
  CHECK_FALSE(pad_element_for_key(0xFFFFFFFF));
}

TEST_CASE("keystrokes are queued once per press and release", "[unit][kernel][input]") {
  KernelFixture f;
  kernel().input().connect();
  const uint32_t user = f.alloc(4), out = f.alloc(sizeof(X_INPUT_KEYSTROKE));
  auto next = [&] {
    *f.mem.translate<be<uint32_t>>(user) = 0xFF;  // any user
    return f.call("XamInputGetKeystrokeEx", user, kAnyUserGamepad, out);
  };
  const auto& k = *f.mem.translate<X_INPUT_KEYSTROKE>(out);
  CHECK(next() == ERROR_EMPTY);

  auto& in = kernel().input();
  in.key(kKeyEsc, true);
  in.key(kKeyEsc, true);  // the host's key repeat
  in.key(kKeyEsc, false);
  REQUIRE(next() == ERROR_SUCCESS);
  CHECK(k.virtual_key == 0x5814);  // VK_PAD_START
  CHECK(k.flags == 1);             // key down
  CHECK(k.user_index == 0);
  CHECK(*f.mem.translate<be<uint32_t>>(user) == 0);
  REQUIRE(next() == ERROR_SUCCESS);
  CHECK(k.virtual_key == 0x5814);
  CHECK(k.flags == 2);  // key up
  CHECK(next() == ERROR_EMPTY);
}

TEST_CASE("only user 0 has the controller", "[unit][kernel][input]") {
  KernelFixture f;
  const uint32_t buf = f.alloc(32);
  CHECK(f.call("XamInputGetState", 0u, 0u, buf) == ERROR_DEVICE_NOT_CONNECTED);  // not connected yet
  kernel().input().connect();
  for (const char* import : {"XamInputGetState", "XamInputGetCapabilities", "XamInputSetState"}) {
    INFO(import);
    CHECK(f.call(import, 0u, 0u, buf) == ERROR_SUCCESS);
    CHECK(f.call(import, 0xFFu, 0u, buf) == ERROR_SUCCESS);
    CHECK(f.call(import, 1u, 0u, buf) == ERROR_DEVICE_NOT_CONNECTED);
    CHECK(f.call(import, 0u, 2u, buf) == ERROR_DEVICE_NOT_CONNECTED);  // flags ask for a keyboard, not a gamepad
  }
  const auto& caps = *f.mem.translate<X_INPUT_CAPABILITIES>(buf);
  REQUIRE(f.call("XamInputGetCapabilities", 0u, 1u, buf) == ERROR_SUCCESS);
  CHECK(caps.type == 1);
  CHECK(caps.sub_type == 1);
  CHECK((caps.gamepad.buttons & 0xF3FF) == 0xF3FF);
}

TEST_CASE("a remote press starts at the next swap", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  in.on_swap(50);
  in.press_next(*pad_element_by_name("rt"), 3);
  CHECK(state(f).rt == 0);
  in.on_swap(51);
  CHECK(state(f).rt == 0xFF);
  in.on_swap(53);
  CHECK(state(f).rt == 0xFF);
  in.on_swap(54);
  CHECK(state(f).rt == 0);
  CHECK_FALSE(pad_element_by_name("nope"));
}

TEST_CASE("one press can follow another", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  in.press_next(PadElement::A, 2);
  in.press_next(PadElement::A, 2, 4);
  std::string seen;
  for (uint64_t swap = 1; swap <= 8; ++swap) {
    in.on_swap(swap);
    seen += state(f).buttons != 0 ? '#' : '.';
  }
  CHECK(seen == "##..##..");
}

TEST_CASE("scripted presses follow the swap count", "[unit][kernel][input]") {
  auto press = parse_press("300:start");
  REQUIRE(press);
  CHECK(press.value().swap == 300);
  for (const char* bad : {"", "300", ":a", "x:a", "300:nope", "0:a", "-1:a", "300:"}) {
    INFO(bad);
    CHECK_FALSE(parse_press(bad));
  }
  KernelFixture f;
  auto& in = kernel().input();
  in.set_script({press.value()});  // connects the controller
  in.on_swap(299);
  CHECK(state(f).buttons == 0);
  in.on_swap(300);
  CHECK(state(f).buttons == 0x10);
  in.on_swap(309);
  CHECK(state(f).buttons == 0x10);
  in.on_swap(310);
  CHECK(state(f).buttons == 0);
}

TEST_CASE("the mouse turns the right stick for as long as it moves", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  in.connect();
  const uint32_t before = state(f).packet;
  in.mouse_move(10, 0);
  const Pad slow = state(f);
  CHECK(slow.rx > 8689);  // past the dead zone
  CHECK(slow.ry == 0);
  CHECK(slow.packet != before);
  in.mouse_move(1000, -1000);
  const Pad fast = state(f);
  CHECK(fast.rx == 32767);
  CHECK(fast.ry == 32767);  // up
  std::this_thread::sleep_for(Input::kMouseWindow + std::chrono::milliseconds(20));
  CHECK(state(f).rx == 0);
  in.mouse_move(50, 0);
  in.release_all();
  CHECK(state(f).rx == 0);
}

TEST_CASE("mouse buttons are the triggers", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  in.connect();
  in.key(kMouseLeft, true);
  CHECK(state(f).rt == 0xFF);
  in.key(kMouseLeft, false);
  in.key(kMouseRight, true);
  CHECK(state(f).rt == 0);
  CHECK(state(f).lt == 0xFF);
}

TEST_CASE("a gamepad and the keyboard play together", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  PadState pad;
  pad.buttons = 0x2000;  // B
  pad.left_trigger = 100;
  pad.lx = -12000;
  pad.ly = 20000;
  in.gamepad(pad);  // plugging one in connects the controller
  Pad p = state(f);
  CHECK(p.buttons == 0x2000);
  CHECK(p.lt == 100);
  CHECK(p.lx == -12000);
  in.key(kKeySpace, true);
  in.key(kKeyD, true);
  p = state(f);
  CHECK(p.buttons == 0x3000);
  CHECK(p.lx == 32767);  // the key wins over the stick
  CHECK(p.ly == 0);

  std::vector<uint16_t> virtual_keys;
  while (const auto k = in.next_keystroke()) virtual_keys.push_back(k->virtual_key);
  CHECK(std::count(virtual_keys.begin(), virtual_keys.end(), 0x5801) == 1);  // VK_PAD_B once
  in.gamepad({});
  in.release_all();
  CHECK(state(f).buttons == 0);
  CHECK(state(f).ly == 0);
}

TEST_CASE("vibration reaches the gamepad's motors", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  in.connect();
  uint32_t seen = 0;
  in.set_rumble_handler([&](uint16_t left, uint16_t right) { seen = uint32_t{left} << 16 | right; });
  const uint32_t v = f.alloc(4);
  *f.mem.translate<be<uint32_t>>(v) = 0x12345678;
  CHECK(f.call("XamInputSetState", 0u, 0u, v) == ERROR_SUCCESS);
  CHECK(seen == 0x12345678);
}

TEST_CASE("in a menu the keys do what a computer player expects", "[unit][kernel][input]") {
  constexpr uint32_t kKeyE = 8, kKeyShift = 225;
  constexpr uint16_t kStart = 0x0010, kRightStick = 0x0080, kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000;
  KernelFixture f;
  auto& in = kernel().input();
  in.connect();
  bool menu = false;
  in.set_menu_probe([&menu] { return menu; });
  auto tap = [&](uint32_t k) {
    in.key(k, true);
    const uint16_t b = state(f).buttons;
    in.key(k, false);
    return b;
  };
  CHECK(in.screen() == PadScreen::World);
  CHECK(tap(kKeyE) == kY);
  CHECK(tap(kKeyEsc) == kStart);
  CHECK(tap(kKeyShift) == kRightStick);
  menu = true;
  CHECK(in.screen() == PadScreen::List);
  CHECK(tap(kKeyE) == kB);
  CHECK(tap(21) == kY);  // R
  CHECK(tap(kKeyEsc) == kB);
  CHECK(tap(kMouseLeft) == kA);
  CHECK(tap(kMouseRight) == kB);
  in.take_pointer_motion();  // something moves a pointer: an inventory
  CHECK(in.screen() == PadScreen::Pointer);
  CHECK(tap(kMouseLeft) == kA);
  CHECK(tap(kMouseRight) == kX);
  in.key(kKeyShift, true);
  CHECK(tap(kMouseLeft) == kY);
  in.key(kKeyShift, false);
  // A key keeps its meaning until it is released, whatever closes meanwhile.
  in.key(kKeyE, true);
  menu = false;
  in.key(kKeyE, true);  // key repeat
  CHECK(state(f).buttons == kB);
  in.key(kKeyE, false);
  CHECK(state(f).buttons == 0);
  in.set_menu_probe(nullptr);
}

TEST_CASE("in a menu the mouse moves the pointer, not the camera", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  in.connect();
  bool menu = true;
  in.set_menu_probe([&menu] { return menu; });
  in.mouse_move(500, 500);
  CHECK(in.take_pointer_motion().dx == 0);  // moved before there was a pointer
  in.mouse_move(3, 4);
  in.mouse_move(2, -1);
  CHECK(state(f).rx == 0);
  auto m = in.take_pointer_motion();
  CHECK(m.dx == 5);
  CHECK(m.dy == 3);
  CHECK_FALSE(m.stick);
  CHECK(in.take_pointer_motion().dx == 0);
  key(kKeyD, true);
  CHECK(in.take_pointer_motion().stick);
  key(kKeyD, false);
  menu = false;
  in.mouse_move(50, 0);
  CHECK(state(f).rx > 0);
  in.set_menu_probe(nullptr);
}

TEST_CASE("the menu pointer follows the mouse within its limits", "[unit][kernel][input]") {
  MenuPointer p;
  const MenuPointer::Point min{-42, -40}, max{473, 456};
  auto at = p.move(1, {10, 20}, min, max, {});
  CHECK(at.x == 10);  // no mouse: the game's position
  at = p.move(1, {10, 20}, min, max, {5, -3, false});
  CHECK(at.x == 15);
  CHECK(at.y == 17);
  at = p.move(1, {12, 19}, min, max, {});  // the game pulls it to a slot: refused
  CHECK(at.x == 15);
  CHECK(at.y == 17);
  at = p.move(1, {15, 17}, min, max, {-5000, 5000, false});
  CHECK(at.x == -42);
  CHECK(at.y == 456);
  at = p.move(1, {30, 40}, min, max, {0, 0, true});  // the stick takes it back
  CHECK(at.x == 30);
  at = p.move(1, {31, 40}, min, max, {});
  CHECK(at.x == 31);
  p.move(1, {31, 40}, min, max, {1, 0, false});
  at = p.move(2, {7, 8}, min, max, {});  // another menu
  CHECK(at.x == 7);
}

TEST_CASE("the hints follow the device in use", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  CHECK(in.keyboard_active());
  PadState pad;
  pad.lx = 3000;  // a stick at rest
  in.gamepad(pad);
  CHECK(in.keyboard_active());
  pad.buttons = 0x1000;
  in.gamepad(pad);
  CHECK_FALSE(in.keyboard_active());
  in.mouse_move(1, 0);
  CHECK(in.keyboard_active());
}

TEST_CASE("the mouse turns the view by itself, and the stick only tells the guest", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  in.connect();
  bool menu = false;
  in.set_menu_probe([&menu] { return menu; });
  CHECK_FALSE(in.mouse_turns_view());
  in.mouse_move(10, 4);
  in.mouse_move(-3, 0);
  CHECK(in.mouse_turns_view());
  CHECK(state(f).rx != 0);
  auto m = in.take_view_motion();
  CHECK(m.dx == 7);
  CHECK(m.dy == 4);
  CHECK(in.take_view_motion().dx == 0);
  // Keys that look around are the guest's to turn.
  key(15, true);
  CHECK_FALSE(in.mouse_turns_view());
  CHECK(in.take_view_motion().stick);
  key(15, false);
  lr::controls::Controls c = lr::controls::defaults();
  c.mouse_sensitivity = 2;
  c.invert_look = true;
  in.set_controls(c);
  in.mouse_move(10, 4);
  m = in.take_view_motion();
  CHECK(m.dx == 20);
  CHECK(m.dy == -8);
  in.mouse_move(10, 4);
  menu = true;
  CHECK(in.take_view_motion().dx == 0);
  menu = false;
  CHECK(in.take_view_motion().dx == 0);
  in.set_menu_probe(nullptr);
}

TEST_CASE("in a menu that follows the mouse a click is for the menu", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  in.connect();
  bool menu = true, world = false;
  in.set_menu_probe([&menu] { return menu; });
  in.set_world_probe([&world] { return world; });
  CHECK_FALSE(in.in_world());
  in.key(kMouseLeft, true);  // nobody moves the menu's focus: A
  CHECK(state(f).buttons == 0x1000);
  in.key(kMouseLeft, false);
  in.take_menu_point();
  in.menu_point(10, 20);
  in.key(kMouseLeft, true);
  CHECK(state(f).buttons == 0);
  auto p = in.take_menu_point();
  CHECK(p.x == 10);
  CHECK(p.y == 20);
  CHECK(p.moved);
  CHECK(p.pressed);
  CHECK(p.held);
  p = in.take_menu_point();
  CHECK_FALSE(p.moved);
  CHECK_FALSE(p.pressed);
  CHECK(p.held);
  in.key(kMouseLeft, false);
  CHECK_FALSE(in.take_menu_point().held);
  in.key(kMouseLeft, true);
  in.release_all();
  p = in.take_menu_point();
  CHECK_FALSE(p.pressed);
  CHECK_FALSE(p.held);
  menu = false;
  CHECK_FALSE(in.in_world());  // between screens
  world = true;
  CHECK(in.in_world());
  in.key(kMouseLeft, true);  // the player's attack
  CHECK(state(f).rt == 0xFF);
  in.key(kMouseLeft, false);
  in.set_menu_probe(nullptr);
  in.set_world_probe(nullptr);
}

TEST_CASE("sneaking lasts while the key is held, and sprinting while walking", "[unit][kernel][input]") {
  constexpr uint32_t kShift = 225, kCtrl = 224;
  KernelFixture f;
  auto& in = kernel().input();
  in.connect();
  bool menu = false;
  in.set_menu_probe([&menu] { return menu; });
  in.key(kShift, true);  // nobody sets the player's stance: the controller's button, which toggles
  CHECK(state(f).buttons == 0x0080);
  in.key(kShift, false);

  auto s = in.take_stance();
  CHECK_FALSE(s.sneak);  // no key: the game's own
  CHECK_FALSE(s.sprint);
  in.key(kShift, true);
  CHECK(state(f).buttons == 0);
  CHECK(in.take_stance().sneak == true);
  CHECK(in.take_stance().sneak == true);
  in.key(kMouseMiddle, true);  // the action's other key
  in.key(kShift, false);
  CHECK(in.take_stance().sneak == true);
  in.key(kMouseMiddle, false);
  CHECK(in.take_stance().sneak == false);
  CHECK_FALSE(in.take_stance().sneak);

  in.key(kShift, true);
  in.take_stance();
  in.release_all();
  CHECK(in.take_stance().sneak == false);

  in.key(kCtrl, true);
  CHECK_FALSE(in.take_stance().sprint);  // standing
  in.key(kKeyW, true);
  CHECK(in.take_stance().sprint);
  in.key(kCtrl, false);
  CHECK_FALSE(in.take_stance().sprint);
  in.key(kKeyW, false);

  menu = true;  // there it moves stacks
  in.key(kShift, true);
  CHECK_FALSE(in.take_stance().sneak);
  in.key(kShift, false);
  menu = false;

  auto c = lr::controls::defaults();
  c.sneak_toggle = true;
  in.set_controls(c);
  in.take_stance();
  in.key(kShift, true);
  CHECK(state(f).buttons == 0x0080);
  CHECK_FALSE(in.take_stance().sneak);
  in.key(kShift, false);
  in.set_controls(lr::controls::defaults());
  in.set_menu_probe(nullptr);
}

TEST_CASE("a click on something only we can press is not one in the game", "[unit][kernel][input]") {
  KernelFixture f;
  auto& in = kernel().input();
  in.connect();
  in.set_menu_probe([] { return true; });
  in.take_pointer_motion();
  in.key(kMouseLeft, true);
  CHECK(state(f).buttons == 0x1000);
  in.key(kMouseLeft, false);
  CHECK_FALSE(in.take_pointer_motion().clicked);
  in.set_pointer_target(true);
  in.key(kMouseLeft, true);
  CHECK(state(f).buttons == 0);
  in.key(kMouseLeft, false);
  CHECK(in.take_pointer_motion().clicked);
  CHECK_FALSE(in.take_pointer_motion().clicked);
  in.set_pointer_target(false);
  in.key(kMouseLeft, true);
  CHECK(state(f).buttons == 0x1000);
  in.key(kMouseLeft, false);
  in.set_menu_probe(nullptr);
}

TEST_CASE("a gamepad at rest leaves the menu's pointer to the mouse", "[input]") {
  Input input;
  input.connect();
  input.set_menu_probe([] { return true; });
  input.take_pointer_motion();
  lr::kernel::PadState pad;
  pad.ly = -1;  // SDL's 0 with y turned upwards
  input.gamepad(pad);
  input.mouse_move(30, -200);
  auto motion = input.take_pointer_motion();
  CHECK_FALSE(motion.stick);
  CHECK(motion.dy == -200);
  lr::kernel::MenuPointer pointer;
  CHECK(pointer.move(1, {100, 400}, {0, 0}, {1280, 720}, motion).y == 200);
  CHECK(pointer.move(1, {100, 400}, {0, 0}, {1280, 720}, input.take_pointer_motion()).y == 200);  // and there it stays

  pad.lx = 5000, pad.ly = -5000;  // worn sticks rest this far off
  input.gamepad(pad);
  CHECK_FALSE(input.take_pointer_motion().stick);
  pad.lx = 12000;
  input.gamepad(pad);
  CHECK(input.take_pointer_motion().stick);
}
