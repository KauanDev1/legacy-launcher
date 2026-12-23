// SPDX-License-Identifier: MIT
// What the player's keys, mouse and gamepad do: shared by the launcher, which edits it, and the game, which obeys it.
// No SDL here: keys are USB HID usages (the values of SDL_Scancode) and gamepad inputs follow SDL_GameControllerButton.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/result.h"

namespace lr::controls {

// Everything on the console's controller. The order is that of the tables in runtime/kernel/input.cpp.
enum class PadElement : uint8_t {
  DpadUp, DpadDown, DpadLeft, DpadRight, Start, Back, LeftStick, RightStick, LeftBumper, RightBumper, A, B, X, Y,
  LeftTrigger, RightTrigger,
  LeftUp, LeftDown, LeftLeft, LeftRight, RightUp, RightDown, RightLeft, RightRight,
};

// Mouse buttons and wheel notches as keys, past every USB HID usage. 0 is no key.
inline constexpr uint32_t kMouseLeft = 0x10001, kMouseRight = 0x10002, kMouseMiddle = 0x10003, kMouseBack = 0x10004,
                          kMouseForward = 0x10005, kWheelUp = 0x10006, kWheelDown = 0x10007;
constexpr bool is_mouse(uint32_t key) { return key >= kMouseLeft && key <= kWheelDown; }
constexpr bool is_wheel(uint32_t key) { return key == kWheelUp || key == kWheelDown; }

// The physical inputs of a gamepad, in SDL's order and by position: A is the lower button, whatever is printed on it.
enum class PadInput : uint8_t {
  A, B, X, Y, Back, Guide, Start, LeftStick, RightStick, LeftBumper, RightBumper, Up, Down, Left, Right, Misc, Paddle1,
  Paddle2, Paddle3, Paddle4, Touchpad, LeftTrigger, RightTrigger,
  None,
};
inline constexpr int kPadInputs = static_cast<int>(PadInput::None);

enum class Action : uint8_t {
  Forward, Back, Left, Right, Jump, Sneak, Sprint, Attack, Use, Inventory, Craft, Drop, PreviousItem, NextItem, Camera,
  LookUp, LookDown, LookLeft, LookRight, Pause, Players, DpadUp, DpadDown, DpadLeft, DpadRight, QuickMove,
};
inline constexpr int kActions = static_cast<int>(Action::QuickMove) + 1;

struct ActionInfo {
  const char* id;       // in the file
  const char* name;     // on screen
  PadElement element;   // what it does to the console's controller; meaningless when has_no_button()
  bool gamepad;         // a gamepad button can do it (the sticks are fixed)
};
const ActionInfo& info(Action action);
// The console's controller has no button for this action: the runtime does it to the player itself.
constexpr bool has_no_button(Action action) { return action == Action::Sprint; }

// What is printed on a gamepad.
enum class PadStyle : uint8_t { Xbox, PlayStation, Generic };
// An input's name on screen, as in "RB", "R1" or "Botão de baixo".
std::string pad_name(PadInput input, PadStyle style);
// Two characters at most, or nothing for the ones that are a symbol (the face buttons but Xbox's, the d-pad).
std::string pad_label(PadInput input, PadStyle style);

struct Controls {
  static constexpr int kKeysPerAction = 2;
  std::array<std::array<uint32_t, kKeysPerAction>, kActions> keys{};
  std::array<PadInput, kActions> pad{};
  float mouse_sensitivity = 1.0f;  // kMinSensitivity..kMaxSensitivity
  bool invert_look = false;        // mouse and right stick, up and down
  bool swap_sticks = false;
  bool sneak_toggle = false;       // the keys: press to sneak and again to stop, as the gamepad's button, or hold
  std::map<std::string, std::string> mappings;  // SDL mappings of gamepads SDL does not know, by GUID
  bool operator==(const Controls&) const = default;

  // The action of a key or gamepad input, if any.
  std::optional<Action> action_of(uint32_t key) const;
  std::optional<Action> action_of(PadInput input) const;
  // Gives `key` to `action`, taking it from the action that had it (returned). 0 clears the slot.
  std::optional<Action> bind(Action action, int slot, uint32_t key);
  // The same for a gamepad; the action that had the input gets this one's old input, so none is left without one.
  std::optional<Action> bind(Action action, PadInput input);
};
inline constexpr float kMinSensitivity = 0.2f, kMaxSensitivity = 3.0f;
const Controls& defaults();

// Names in the file: "e", "space", "mouse_left", "key_100" for the ones without a name; "a", "left_trigger"...
std::string key_id(uint32_t key);
uint32_t key_by_id(std::string_view id);  // 0: none
const char* pad_id(PadInput input);
// A key's name on screen, in Portuguese. Letters follow a US layout: with SDL, prefer the layout's own.
std::string key_name(uint32_t key);

// The settings as text, and back: unknown lines are ignored and what is missing keeps its default.
std::string write(const Controls& controls);
Controls parse(std::string_view text);

// $LEGACYRECOMP_CONTROLS, else $XDG_CONFIG_HOME/legacyrecomp/controls.toml, else ~/.config/... Pure: getenv() results.
std::filesystem::path file_path(const char* override_path, const char* xdg_config_home, const char* home);
Controls load(const std::filesystem::path& file);  // a missing or unreadable file: the defaults
Result<void> save(const std::filesystem::path& file, const Controls& controls);

}  // namespace lr::controls
