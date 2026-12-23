// SPDX-License-Identifier: MIT
// The menu the game shows, read from its interface's element tree, and what the mouse does in it. The addresses are those of
// this one title (Minecraft: Xbox 360 Edition, title update 1), found by watching the running game
// (docs/reverse-engineering/title-hooks.md). Only title_hooks.cpp uses it, on the thread that runs the interface.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "runtime/kernel/input.h"

namespace lr::runtime {

// The interface is laid out for a screen of this size, whatever is drawn.
inline constexpr int kMenuWidth = 1280, kMenuHeight = 720;

struct MenuControl {
  enum class Kind : uint8_t {
    Press,   // a button, a check box, a row of a list, a text field: A does it
    Slider,
    Hint,    // "(B) Back" at the bottom: does what its button does
  };
  Kind kind = Kind::Press;
  uint32_t handle = 0;
  float x = 0, y = 0, width = 0, height = 0;
  uint32_t list = 0;  // of a row: the list, which keeps the focus on the row it has selected, and the row's place in it
  uint32_t index = 0;
  controls::PadElement button = controls::PadElement::A;  // a hint's
  uint32_t slider = 0;                                    // the slider's data
  int min = 0, max = 0, value = 0;
};

struct GuestMenu {
  uint32_t scene = 0;  // the screen that has the focus; 0: no menu
  uint32_t focus = 0;  // the control that has it
  uint32_t user = 0;   // whose focus it is, as the game's routine wants it
  std::vector<MenuControl> controls;  // the ones on show and enabled, the front one last

  const MenuControl* at(float x, float y) const;
};

// Cheap: no controls.
uint32_t menu_scene(const uint8_t* base);
GuestMenu read_menu(const uint8_t* base);

// What to do for the mouse, given the menu as it is now. One per interface thread.
class MenuMouse {
 public:
  struct Actions {
    std::optional<uint32_t> focus;  // give this control the focus
    uint32_t list = 0;  // then select this list's row
    uint32_t index = 0;
    std::optional<controls::PadElement> press;
    uint32_t slider = 0;  // set this one's value
    int value = 0;
  };
  Actions step(const GuestMenu& menu, const kernel::Input::MenuPoint& mouse);

 private:
  uint32_t dragging_ = 0;
};

}  // namespace lr::runtime
