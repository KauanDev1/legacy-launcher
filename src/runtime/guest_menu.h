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

// The crafting screen goes by the d-pad alone: tabs, a row of recipes, and a column of variants through the selected one.
struct Crafting {
  struct Box {
    float x = 0, y = 0, width = 0, height = 0;
    float cx() const { return x + width / 2; }
    float cy() const { return y + height / 2; }
  };
  std::vector<Box> tabs;  // whole ones, from the left
  int tab = 0;            // the one on show
  std::vector<Box> recipes;  // the pictures on show, the selected one's too
  Box selected;              // the frame around it
  float pitch = 0;           // from a slot to the next
  Box result;                // what the selected one makes
};

// So does the one that changes the skin: a row of players, the middle one chosen, under three tabs, the middle one on show.
struct SkinPicker {
  std::vector<Crafting::Box> players;  // from the left
  size_t middle = 0;
  Crafting::Box tabs[3];
  bool on_tabs = false;  // the d-pad is moving the tabs, not the players
};

struct GuestMenu {
  uint32_t scene = 0;  // the screen that has the focus; 0: no menu
  uint32_t focus = 0;  // the control that has it
  uint32_t user = 0;   // whose focus it is, as the game's routine wants it
  std::vector<MenuControl> controls;  // the ones on show and enabled, the front one last
  std::optional<Crafting> crafting;
  std::optional<SkinPicker> skins;

  const MenuControl* at(float x, float y) const;
};

// Cheap: no controls.
uint32_t menu_scene(const uint8_t* base);
GuestMenu read_menu(const uint8_t* base);

// The menus with a pointer of their own (inventories). `pointer`: its handle. The game keeps it near the slots; the mouse takes
// it anywhere: how far its corner may go, in its parent's coordinates, for its middle to reach every edge of the screen.
struct PointerArea {
  float min_x = 0, min_y = 0, max_x = 0, max_y = 0;
};
std::optional<PointerArea> pointer_area(const uint8_t* base, uint32_t pointer);
// What is under it that it cannot press itself, with its corner at (x, y).
struct PointerTarget {
  std::optional<uint32_t> tab;  // of the creative inventory
  std::optional<controls::PadElement> press;  // a hint's button
  explicit operator bool() const { return tab || press; }
};
PointerTarget pointer_target(const uint8_t* base, uint32_t pointer, float x, float y);

// The creative inventory's page is filled from its last slot back, so one with fewer items than slots begins with a gap: moves
// it to the end. `container`: the one the slots show.
void fill_from_first_slot(uint8_t* base, uint32_t container);

// What to do for the mouse, given the menu as it is now. One per interface thread.
class MenuMouse {
 public:
  struct Actions {
    std::optional<uint32_t> focus;  // give this control the focus
    uint32_t list = 0;  // then select this list's row
    uint32_t index = 0;
    std::optional<controls::PadElement> before, press, after;  // one after the other, `press` this many times
    int times = 1;
    uint32_t slider = 0;  // set this one's value
    int value = 0;
  };
  Actions step(const GuestMenu& menu, const kernel::Input::MenuPoint& mouse);

 private:
  uint32_t dragging_ = 0;
};

}  // namespace lr::runtime
