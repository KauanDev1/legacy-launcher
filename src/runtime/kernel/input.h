// SPDX-License-Identifier: MIT
// The one controller the guest sees (user 0), fed by the host's keyboard, mouse and gamepad, or by a script (--press). XamInput*
// (exports/input.cpp) answers from it. No SDL here: keys are USB HID usages, the values of SDL_Scancode.
#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

#include "common/controls.h"
#include "common/result.h"

namespace lr::kernel {

// Everything on the controller a key can press, and the mouse's buttons as keys (common/controls.h).
using controls::PadElement;
using controls::kMouseLeft, controls::kMouseMiddle, controls::kMouseRight;

// What the guest is showing: in a menu some keys do what a computer player expects of them.
enum class PadScreen : uint8_t {
  World,
  List,     // a menu of buttons
  Pointer,  // a menu with a pointer (inventories): MenuPointer moves it
};

// The element a key presses, or nullopt for a key with no meaning there. In a menu the mouse and the keys that opened it
// do what a computer player expects, whatever they are bound to; Enter, Backspace, Esc and the arrows work even when
// bound to nothing. `shift`: the key that moves a stack straight to the other inventory is held.
std::optional<PadElement> pad_element_for_key(uint32_t key, PadScreen screen = PadScreen::World, bool shift = false,
                                              const controls::Controls& controls = controls::defaults());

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

// A gamepad as SDL sees it: bit i of `buttons` is controls::PadInput(i); the sticks' y grow upwards.
struct PhysicalPad {
  uint32_t buttons = 0;
  uint8_t left_trigger = 0, right_trigger = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};
PadState map_gamepad(const PhysicalPad& pad, const controls::Controls& controls);

struct PadKeystroke {
  uint16_t virtual_key = 0;  // VK_PAD_*
  bool down = false;
};

// Thread-safe: keys come from the window thread, scripted presses from the GPU thread, reads from guest threads.
class Input {
 public:
  void connect();
  bool connected() const;

  void set_controls(const controls::Controls& controls);
  controls::Controls controls() const;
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
  // One notch of the wheel: the next or previous item in the world (bumpers), entry in a list, tab in an inventory.
  void wheel(bool up);

  // Whether the guest shows a menu; asked on every key and motion, so it must be cheap and call nothing here. None (the
  // default): never.
  void set_menu_probe(std::function<bool()> probe);
  PadScreen screen() const;
  // Whether the player is walking around in a world: the mouse is the camera's. None (the default): whenever there is no
  // menu.
  void set_world_probe(std::function<bool()> probe);
  bool in_world() const;

  // The mouse over a menu of buttons, in the guest's 1280x720 (runtime/guest_menu.h).
  void menu_point(float x, float y);
  struct MenuPoint {
    float x = -1, y = -1;
    bool moved = false, pressed = false;  // since the last call
    bool held = false;
  };
  // Called once per frame by whoever makes the guest's menus follow the mouse. While the calls keep coming, the left button
  // in such a menu is for them; else it is A.
  MenuPoint take_menu_point();
  struct PointerMotion {
    double dx = 0, dy = 0;  // pixels the mouse moved since the last call
    bool stick = false;     // the left stick is off centre: it has the pointer
    bool clicked = false;   // on the target (set_pointer_target), since the last call
  };
  // Called by whoever moves the guest's menu pointer, once per frame; while the calls keep coming the menu has one.
  PointerMotion take_pointer_motion();
  // Whether the pointer is over something the guest's pointer cannot press: the left button there is `clicked`, not A.
  void set_pointer_target(bool on);
  static constexpr std::chrono::milliseconds kPointerTimeout{250};
  // The same for the view, in pixels since the last call: called once per frame by whoever can turn the guest's camera
  // itself. The stick still follows the mouse, because the guest's tutorial waits for it; whoever turns the camera drops the
  // turn the guest makes of it while mouse_turns_view().
  PointerMotion take_view_motion();
  bool mouse_turns_view() const;

  // How the player stands and walks. Called once per guest tick by whoever can set it on the player; from the first call
  // on the sneak keys are held ones (unless Controls::sneak_toggle), before it they are the controller's button, a toggle.
  struct Stance {
    std::optional<bool> sneak;  // nullopt: what the guest decides
    bool sprint = false;
  };
  Stance take_stance();

  // While on, the guest sees a controller at rest and next_diverted() has what is pressed, as in a menu: one of our own
  // dialogs is open. Turned off, the guest goes on seeing nothing until everything held then is released.
  void divert(bool on);
  std::optional<PadElement> next_diverted();

  // The last input came from the keyboard or the mouse, not from a gamepad: the hints show keys.
  bool keyboard_active() const;

  void set_script(std::vector<ScriptedPress> script);  // connects the controller
  // Adds a press of `element` that starts at the next swap, or `after` more, and lasts `swaps` of them (--remote).
  void press_next(PadElement element, uint64_t swaps, uint64_t after = 0);
  void on_swap(uint64_t swaps);

  PadState state() const;
  // The oldest press or release not read yet. The newest kMaxKeystrokes are kept: a guest that never asks does not
  // grow the queue, one that starts asking late does not replay old input.
  std::optional<PadKeystroke> next_keystroke();
  static constexpr size_t kMaxKeystrokes = 32;

 private:
  void refresh();  // under mutex_: elements -> state, keystrokes for what changed
  PadScreen screen_locked() const;

  mutable std::mutex mutex_;
  bool connected_ = false;
  // Held, mapped keys and what each pressed when it went down: a menu closing under a key does not change it.
  std::map<uint32_t, PadElement> keys_;
  bool shift_ = false;
  controls::Controls controls_ = controls::defaults();
  bool keyboard_active_ = true;
  using Clock = std::chrono::steady_clock;
  struct Motion {
    Clock::time_point at;
    int dx, dy;
  };
  PadState pad_;  // the physical gamepad
  mutable std::deque<Motion> mouse_;
  mutable uint32_t mouse_packet_ = 0;  // the right stick moves without an event: a packet per read while it does
  std::function<void(uint16_t, uint16_t)> rumble_;
  std::function<bool()> menu_probe_;
  std::function<bool()> world_probe_;
  MenuPoint menu_point_;
  std::optional<Clock::time_point> menu_point_seen_;
  PointerMotion pointer_;
  std::optional<Clock::time_point> pointer_seen_;
  bool pointer_target_ = false;
  PointerMotion view_;
  std::set<uint32_t> sneak_keys_, sprint_keys_;  // held
  bool sneaked_ = false;  // by a key, as of the last take_stance()
  bool stance_taken_ = false;
  std::optional<Clock::time_point> mouse_seen_;  // it last moved in the world
  std::vector<ScriptedPress> script_;
  uint64_t swaps_ = 0;
  uint32_t scripted_ = 0;  // elements the script holds, one bit per PadElement
  uint32_t elements_ = 0;  // elements the guest sees pressed as of the last refresh
  uint32_t held_ = 0;      // elements really pressed
  bool diverting_ = false, muted_ = false;  // muted: the guest sees nothing pressed
  std::deque<PadElement> diverted_;
  PadState state_;
  std::deque<PadKeystroke> keystrokes_;
};

// Where the guest's menu pointer goes when the mouse moves it. The game drives it with the left stick, slowly, and
// pulls it to the middle of a slot when the stick rests: once the mouse has moved, its position is kept here instead,
// until the stick is used or another menu opens.
class MenuPointer {
 public:
  struct Point {
    float x = 0, y = 0;
  };
  // `menu`: identifies the pointer (another value starts over). `game`: where the game wants it. `min`, `max`: how far
  // it may go. Returns where it goes.
  Point move(uint32_t menu, Point game, Point min, Point max, const Input::PointerMotion& motion);

 private:
  uint32_t menu_ = 0;
  bool mouse_ = false;
  Point at_;
};

}  // namespace lr::kernel
