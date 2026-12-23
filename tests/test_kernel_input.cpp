// SPDX-License-Identifier: MIT
// The virtual controller (runtime/kernel/input.h) and the XamInput* imports that answer from it.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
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
