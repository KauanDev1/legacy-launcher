// SPDX-License-Identifier: MIT
// The one controller the guest sees (user 0), fed by the host keyboard or by a script (--press). XamInput*
// (exports/input.cpp) answers from it. No SDL here: keys are USB HID usages, the values of SDL_Scancode.
#pragma once

#include <cstdint>
#include <deque>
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
    "U/O triggers, 1/2 bumpers, V/Left Shift stick clicks, Esc Start, Tab Back";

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
  void release_all();                      // every key (the window lost the focus); not the script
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
  std::vector<ScriptedPress> script_;
  uint64_t swaps_ = 0;
  uint32_t scripted_ = 0;  // elements the script holds, one bit per PadElement
  uint32_t elements_ = 0;  // elements pressed as of the last refresh
  PadState state_;
  std::deque<PadKeystroke> keystrokes_;
};

}  // namespace lr::kernel
