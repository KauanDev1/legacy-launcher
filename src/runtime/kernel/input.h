// SPDX-License-Identifier: MIT
// The one controller the guest sees (user 0), fed by the host's keyboard, mouse and gamepad, or by a script (--press). XamInput*
// (exports/input.cpp) answers from it. No SDL here: keys are USB HID usages, the values of SDL_Scancode.
#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

#include "common/result.h"

namespace lr::kernel {

// Everything on the controller a key can press. The order is that of the table in input.cpp.
enum class PadElement : uint8_t {
  DpadUp, DpadDown, DpadLeft, DpadRight, Start, Back, LeftStick, RightStick, LeftBumper, RightBumper, A, B, X, Y,
  LeftTrigger, RightTrigger,
  LeftUp, LeftDown, LeftLeft, LeftRight, RightUp, RightDown, RightLeft, RightRight,
};

inline constexpr const char* kKeyboardHelp =
    "WASD left stick, IJKL right stick (camera), arrows D-pad, Space/Enter A, Q/Backspace B, C X, E Y, "
    "U/O triggers, 1/2 bumpers, V/Left Shift stick clicks, Esc Start, Tab Back; click the window for the mouse: camera, "
    "left RT, right LT, wheel bumpers (Esc gives it back)";

// Mouse buttons as keys (Input::key), past every USB HID usage.
inline constexpr uint32_t kMouseLeft = 0x10001, kMouseRight = 0x10002, kMouseMiddle = 0x10003;

// The element a key presses, or nullopt for a key with no meaning.
std::optional<PadElement> pad_element_for_key(uint32_t scancode);

inline constexpr uint64_t kPressSwaps = 10;
struct ScriptedPress {
  uint64_t swap = 0;  // held for swaps [swap, swap + duration)
  PadElement element = PadElement::A;
  uint64_t duration = kPressSwaps;
};

std::optional<PadElement> pad_element_by_name(std::string_view name);
// "<swap>:<button>": swap > 0 in decimal; buttons up, down, left, right, start, back, ls, rs, lb, rb, a, b, x, y, lt,
// rt, and the sticks lup, ldown, lleft, lright, rup, rdown, rleft, rright.
Result<ScriptedPress> parse_press(std::string_view text);

struct PadState {
  uint32_t packet = 0;  // changes whenever anything else does
  uint16_t buttons = 0;  // XINPUT_GAMEPAD_*
  uint8_t left_trigger = 0, right_trigger = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
  bool operator==(const PadState&) const = default;
};

struct PadKeystroke {
  uint16_t virtual_key = 0;  // VK_PAD_*
  bool down = false;
};

// Thread-safe: keys come from the window thread, scripted presses from the GPU thread, reads from guest threads.
class Input {
 public:
  void connect();
  bool connected() const;

  void key(uint32_t scancode, bool down);  // unmapped keys and the host's key repeat change nothing
  void release_all();  // every key and the mouse's motion (the window lost the focus); not the script or the gamepad
  // Relative mouse motion, in pixels. The right stick follows the mouse's speed over the last kMouseWindow: the guest
  // turns at a rate that grows with the square of the deflection and reads the stick 20 times a second.
  void mouse_move(int dx, int dy);
  static constexpr std::chrono::milliseconds kMouseWindow{50};
  // A physical gamepad's state (`packet` ignored), added to the keys; the default PadState when it is unplugged.
  void gamepad(const PadState& pad);
  // XamInputSetState's motor speeds; the handler runs on a guest thread.
  void set_rumble_handler(std::function<void(uint16_t left, uint16_t right)> handler);
  void rumble(uint16_t left, uint16_t right);
  void set_script(std::vector<ScriptedPress> script);  // connects the controller
  // Adds a press of `element` that starts at the next swap and lasts `swaps` of them (--remote).
  void press_next(PadElement element, uint64_t swaps);
  void on_swap(uint64_t swaps);

  PadState state() const;
  // The oldest press or release not read yet. The newest kMaxKeystrokes are kept: a guest that never asks does not
  // grow the queue, one that starts asking late does not replay old input.
  std::optional<PadKeystroke> next_keystroke();
  static constexpr size_t kMaxKeystrokes = 32;

 private:
  void refresh();  // under mutex_: elements -> state, keystrokes for what changed

  mutable std::mutex mutex_;
  bool connected_ = false;
  std::set<uint32_t> keys_;  // held, mapped keys
  using Clock = std::chrono::steady_clock;
  struct Motion {
    Clock::time_point at;
    int dx, dy;
  };
  PadState pad_;  // the physical gamepad
  mutable std::deque<Motion> mouse_;
  mutable uint32_t mouse_packet_ = 0;  // the right stick moves without an event: a packet per read while it does
  std::function<void(uint16_t, uint16_t)> rumble_;
  std::vector<ScriptedPress> script_;
  uint64_t swaps_ = 0;
  uint32_t scripted_ = 0;  // elements the script holds, one bit per PadElement
  uint32_t elements_ = 0;  // elements pressed as of the last refresh
  PadState state_;
  std::deque<PadKeystroke> keystrokes_;
};

}  // namespace lr::kernel
