// SPDX-License-Identifier: MIT
// The game's menus as the mouse sees them (runtime/guest_menu.h), read from an element tree laid out like the game's.
#include <catch2/catch_test_macros.hpp>

#include <sys/mman.h>

#include <bit>
#include <cstdint>
#include <initializer_list>
#include <utility>

#include "runtime/be.h"
#include "runtime/guest_menu.h"

using lr::controls::PadElement;
using lr::runtime::be;
using lr::runtime::GuestMenu;
using lr::runtime::menu_scene;
using lr::runtime::MenuControl;
using lr::runtime::MenuMouse;
using lr::runtime::read_menu;
using Point = lr::kernel::Input::MenuPoint;

namespace {

constexpr uint32_t kElement = 0x825868A8, kControl = 0x825868C8, kScene = 0x823723F8, kButton = 0x825868E0, kCheck = 0x825868E8,
                   kSlider = 0x82586980, kRow = 0x82586940, kList = 0x82586958;

// A guest address space with an interface in it.
class Interface {
 public:
  Interface() {
    base_ = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    REQUIRE(base_ != MAP_FAILED);
    set(0x82BBBB88, kTable);
  }
  ~Interface() { munmap(base_, kSize); }
  Interface(const Interface&) = delete;
  Interface& operator=(const Interface&) = delete;

  const uint8_t* base() const { return base_; }
  uint8_t* base() { return base_; }
  uint32_t get(uint32_t addr) const { return *reinterpret_cast<const be<uint32_t>*>(base_ + addr); }
  void set(uint32_t addr, uint32_t v) { *reinterpret_cast<be<uint32_t>*>(base_ + addr) = v; }
  void set(uint32_t addr, float v) { set(addr, std::bit_cast<uint32_t>(v)); }

  struct Made {
    uint32_t handle, element, control, own;  // the last three: the data of its parts
  };
  // An object of the classes `kinds` (the most derived first), a child of `parent`, after those it has.
  Made add(uint32_t parent, std::initializer_list<uint32_t> kinds, float x = 0, float y = 0, float w = 1280, float h = 720) {
    Made m{0x10000 + ++count_, take(0x100), take(0x40), take(0x40)};
    uint32_t first = 0, last = 0;
    auto part = [&](uint32_t kind, uint32_t data) {
      const uint32_t p = take(0x28);
      if (first == 0) first = p;
      if (last != 0) set(last + 4, p);
      last = p;
      set(p, m.handle);
      set(p + 0x0C, first);
      set(p + 0x1C, kind);
      set(p + 0x20, data);
    };
    for (const uint32_t k : kinds) part(k, k == kControl ? m.control : m.own);
    part(kElement, m.element);
    set(kTable + 12 * count_ + 4, last);  // any part leads to the first
    set(m.control + 0x10, 5u);
    set(m.element, m.handle);
    set(m.element + 0x0C, w);
    set(m.element + 0x10, h);
    set(m.element + 0xA4, 1.0f);
    set(m.element + 0xB8, 1.0f);
    set(m.element + 0xD4, x);
    set(m.element + 0xD8, y);
    show(m, true);
    if (parent != 0) {
      set(m.element + 0x28, parent);
      uint32_t link = parent + 0x18;
      while (get(link) != 0) link = get(link) + 0x20;
      set(link, m.element);
    }
    return m;
  }
  void show(const Made& m, bool on) { set(m.element + 0xF0, on ? 1u : 0u); }
  void focus(const Made& m) { set(0x82BBBA3C, m.handle); }

 private:
  static constexpr size_t kSize = size_t{1} << 32;
  static constexpr uint32_t kTable = 0x4000'1000;
  uint32_t take(uint32_t bytes) { return std::exchange(next_, next_ + bytes); }
  uint8_t* base_ = nullptr;
  uint32_t count_ = 0, next_ = 0x4001'0000;
};

// A settings screen: a check box, a slider in a scene of its own, a greyed one, a hidden button, and the hints.
struct Settings {
  Interface ui;
  Interface::Made canvas = ui.add(0, {});
  Interface::Made all = ui.add(canvas.element, {kScene, kControl});
  Interface::Made player = ui.add(all.element, {kControl});
  Interface::Made row = ui.add(player.element, {});
  Interface::Made hints[9];
  Interface::Made scene = ui.add(player.element, {kScene, kControl});
  Interface::Made check = ui.add(scene.element, {kCheck, kControl}, 390, 262, 515, 38);
  Interface::Made box = ui.add(scene.element, {kScene, kControl}, 388, 390, 515, 38);
  Interface::Made slider = ui.add(box.element, {kSlider, kControl}, 388, 390, 500, 38);
  Interface::Made grey = ui.add(scene.element, {kCheck, kControl}, 390, 322, 515, 38);
  Interface::Made hidden = ui.add(scene.element, {kButton, kControl}, 390, 262, 515, 38);

  Settings() {
    for (int i = 0; i < 9; ++i) {
      hints[i] = ui.add(row.element, {kButton, kControl}, static_cast<float>(64 + 160 * (8 - i)), 644, 150, 40);
      ui.set(hints[i].control + 0x0C, 0xFFFFFFFFu);
      ui.set(hints[i].control + 0x10, 7u);
      ui.show(hints[i], i >= 7);  // A and B
    }
    ui.set(grey.control + 0x10, 4u);
    ui.show(hidden, false);
    ui.set(slider.own + 0x14, 8u);
    ui.set(slider.own + 0x18, 2u);
    ui.focus(check);
  }
  GuestMenu menu() const { return read_menu(ui.base()); }
};

Point at(float x, float y) { return {x, y, true, false, false}; }
Point click(float x, float y) { return {x, y, true, true, true}; }
Point hold(float x, float y) { return {x, y, true, false, true}; }

}  // namespace

TEST_CASE("a menu's controls are read from the interface's tree", "[unit][menu]") {
  Settings s;
  CHECK(menu_scene(s.ui.base()) == s.scene.handle);
  const GuestMenu m = s.menu();
  CHECK(m.scene == s.scene.handle);
  CHECK(m.focus == s.check.handle);
  CHECK(m.user == 0);
  REQUIRE(m.controls.size() == 4);
  REQUIRE(m.at(400, 270) != nullptr);
  CHECK(m.at(400, 270)->handle == s.check.handle);
  CHECK(m.at(400, 330) == nullptr);  // greyed
  CHECK(m.at(904.5f, 270) != nullptr);
  CHECK(m.at(905, 270) == nullptr);
  REQUIRE(m.at(400, 400) != nullptr);
  CHECK(m.at(400, 400)->kind == MenuControl::Kind::Slider);
  CHECK(m.at(400, 400)->max == 8);
  CHECK(m.at(400, 400)->value == 2);
  REQUIRE(m.at(230, 650) != nullptr);
  CHECK(m.at(230, 650)->button == PadElement::B);
  CHECK(m.at(70, 650)->button == PadElement::A);

  // Hiding a screen hides what is in it; before a player signs in the focus is everyone's.
  s.ui.show(s.box, false);
  CHECK(s.menu().at(400, 400) == nullptr);
  s.ui.set(0x82BBBA3C, 0u);
  CHECK(menu_scene(s.ui.base()) == 0);
  s.ui.set(0x82BBBA38, s.check.handle);
  CHECK(s.menu().user == 0xFF);
}

TEST_CASE("playing is no menu", "[unit][menu]") {
  Settings s;
  s.ui.focus(s.player);  // what has the focus then is outside every screen
  CHECK(menu_scene(s.ui.base()) == 0);
  CHECK(s.menu().controls.empty());
  s.ui.set(0x82BBBA3C, 0x1FFFFu);  // nothing there
  CHECK(menu_scene(s.ui.base()) == 0);
  CHECK(menu_scene(Interface().base()) == 0);
}

TEST_CASE("the mouse gives the focus and presses", "[unit][menu]") {
  Settings s;
  MenuMouse mouse;
  auto a = mouse.step(s.menu(), at(400, 270));
  CHECK_FALSE(a.focus);  // has it already
  CHECK_FALSE(a.press);
  a = mouse.step(s.menu(), at(400, 400));
  CHECK(a.focus == s.slider.handle);
  a = mouse.step(s.menu(), {400, 400, false, false, false});  // the mouse rests: the keyboard moves the focus
  CHECK_FALSE(a.focus);
  a = mouse.step(s.menu(), click(400, 270));
  CHECK(a.press == PadElement::A);
  mouse.step(s.menu(), {400, 270, false, false, false});
  CHECK_FALSE(mouse.step(s.menu(), click(1000, 100)).press);  // beside everything
  a = mouse.step(s.menu(), click(230, 650));
  CHECK(a.press == PadElement::B);
  CHECK_FALSE(a.focus);
}

TEST_CASE("pointing at a row selects it in its list", "[unit][menu]") {
  Settings s;
  const auto list = s.ui.add(s.scene.element, {kList, kControl}, 138, 450, 500, 150);
  const auto row = s.ui.add(list.element, {kRow, kCheck, kControl}, 158, 460, 460, 60);
  const auto unused = s.ui.add(list.element, {kRow, kCheck, kControl}, 158, 520, 460, 60);
  s.ui.set(row.control + 0x0C, 7u);  // scrolled
  s.ui.show(unused, false);
  MenuMouse mouse;
  auto a = mouse.step(s.menu(), click(200, 480));
  CHECK(a.focus == row.handle);
  CHECK(a.list == list.handle);
  CHECK(a.index == 7);
  CHECK(a.press == PadElement::A);
  s.ui.focus(row);
  CHECK(mouse.step(s.menu(), at(200, 480)).list == 0);
  CHECK_FALSE(mouse.step(s.menu(), at(200, 540)).focus);
}

TEST_CASE("the mouse drags a slider", "[unit][menu]") {
  Settings s;
  MenuMouse mouse;
  auto a = mouse.step(s.menu(), click(388 + 250, 400));
  CHECK(a.focus == s.slider.handle);
  CHECK_FALSE(a.press);
  CHECK(a.slider == s.slider.own);
  CHECK(a.value == 4);
  s.ui.focus(s.slider);
  s.ui.set(s.slider.own + 0x18, 4u);
  CHECK(mouse.step(s.menu(), hold(388 + 250, 400)).slider == 0);  // there already
  a = mouse.step(s.menu(), hold(2000, 270));                      // past the end, over something else
  CHECK(a.value == 8);
  CHECK_FALSE(a.focus);
  CHECK(mouse.step(s.menu(), hold(0, 0)).value == 0);
  CHECK(mouse.step(s.menu(), at(388 + 100, 400)).slider == 0);  // let go
}

TEST_CASE("a click is A where there is nothing to point at", "[unit][menu]") {
  Settings s;
  s.ui.show(s.box, false);
  s.ui.set(s.check.control + 0x10, 4u);
  MenuMouse mouse;
  CHECK(mouse.step(s.menu(), click(600, 300)).press == PadElement::A);
}

TEST_CASE("the pointer of an inventory goes all over the screen, and finds the tabs and the hints", "[unit][menu]") {
  constexpr uint32_t kIcon = 0x82584A48;
  Settings s;
  const auto panel = s.ui.add(s.scene.element, {kControl}, 319, 115, 643, 490);
  const auto tabs = s.ui.add(panel.element, {}, 0, 23, 1280, 200);
  for (int i = 0; i < 8; ++i) s.ui.add(tabs.element, {kIcon, kControl}, static_cast<float>(336 + 80 * i), 131, 48, 48);
  for (int i = 0; i < 2; ++i) s.ui.show(s.ui.add(tabs.element, {kIcon, kControl}, 705, -80, 48, 48), false);
  const auto pointer = s.ui.add(panel.element, {kScene, kControl}, 403, 533, 42, 42);

  const auto area = lr::runtime::pointer_area(s.ui.base(), pointer.handle);
  REQUIRE(area);
  // In the panel's coordinates, of the pointer's corner: its middle reaches every edge.
  CHECK(area->min_x == -319 - 21);
  CHECK(area->max_x == 1280 - 319 - 21);
  CHECK(area->min_y == -115 - 21);
  CHECK(area->max_y == 720 - 115 - 21);

  using lr::runtime::pointer_target;
  auto over = [&](float x, float y) { return pointer_target(s.ui.base(), pointer.handle, x - 319 - 21, y - 115 - 21); };
  CHECK(over(345, 150).tab == 0);
  CHECK(over(398, 150).tab == 0);  // between two pictures
  CHECK(over(402, 120).tab == 1);
  CHECK(over(950, 150).tab == 7);
  CHECK_FALSE(over(970, 150).tab);
  CHECK_FALSE(over(500, 300));
  CHECK(over(70, 660).press == PadElement::A);
  CHECK_FALSE(lr::runtime::pointer_area(s.ui.base(), 0));
}

TEST_CASE("a creative page starts at its first slot", "[unit][menu]") {
  Interface ui;
  constexpr uint32_t kContainer = 0x4100'0000, kList = 0x4100'0100, kItems = 0x4100'0204;
  ui.set(kContainer + 0x28, kList);
  ui.set(kList, kItems);
  ui.set(kList + 4, 64u);
  auto item = [&](uint32_t slot) { return ui.get(kItems + 8 * slot); };
  for (uint32_t i = 0; i < 64; ++i) {  // 21 empty slots, 34 items, then others' slots
    ui.set(kItems + 8 * i, i < 21 ? 0u : 0x4200'0000u + i);
    ui.set(kItems + 8 * i + 4, 0x4300'0000u + i);
  }
  lr::runtime::fill_from_first_slot(ui.base(), kContainer);
  CHECK(item(0) == 0x4200'0000u + 21);
  CHECK(ui.get(kItems + 4) == 0x4300'0000u + 21);  // with its count
  CHECK(item(33) == 0x4200'0000u + 54);
  CHECK(item(34) == 0);
  CHECK(item(54) == 0);
  CHECK(ui.get(kItems + 8 * 34 + 4) == 0x4300'0000u);
  CHECK(item(55) == 0x4200'0000u + 55);
  lr::runtime::fill_from_first_slot(ui.base(), kContainer);  // again: nothing to do
  CHECK(item(0) == 0x4200'0000u + 21);
  ui.set(kList + 4, 20u);  // not a grid
  ui.set(kItems, 0u);
  lr::runtime::fill_from_first_slot(ui.base(), kContainer);
  CHECK(item(0) == 0);
}

TEST_CASE("the mouse crafts", "[unit][menu]") {
  constexpr uint32_t kIcon = 0x82584A48, kPicture = 0x825869A8;
  Settings s;
  s.ui.show(s.box, false);
  const auto panel = s.ui.add(s.scene.element, {});
  const auto markers = s.ui.add(panel.element, {});
  for (int i = 0; i < 6; ++i)
    s.ui.show(s.ui.add(markers.element, {kIcon, kControl}, 341.0f + 98.0f * static_cast<float>(i), 110, 107, 85), i == 1);
  const auto icons = s.ui.add(panel.element, {});
  for (int i = 0; i < 6; ++i) s.ui.add(icons.element, {kIcon, kControl}, 370.0f + 98.0f * static_cast<float>(i), 128, 48, 48);
  const auto slots = s.ui.add(panel.element, {});
  for (int i = 0; i < 4; ++i)  // the second one is selected
    s.ui.add(slots.element, {kScene, kIcon, kControl}, 375.0f + 54.0f * static_cast<float>(i), 259, 46, 46);
  s.ui.add(slots.element, {kPicture}, 411, 153, 80, 258);
  s.ui.add(slots.element, {kScene, kIcon, kControl}, 429, 205, 46, 46);
  s.ui.add(slots.element, {kScene, kIcon, kControl}, 429, 313, 46, 46);
  s.ui.add(slots.element, {kPicture}, 415, 246, 72, 72);
  const auto making = s.ui.add(panel.element, {});
  for (int i = 0; i < 4; ++i) s.ui.add(making.element, {kScene, kIcon, kControl}, 373.0f + 48.0f * static_cast<float>(i % 2), i < 2 ? 457 : 505, 48, 48);
  s.ui.add(making.element, {kScene, kIcon, kControl}, 523, 467, 72, 72);

  REQUIRE(s.menu().crafting);
  CHECK(s.menu().crafting->tab == 1);
  MenuMouse mouse;
  auto clicked = [&](float x, float y) {
    const auto a = mouse.step(s.menu(), click(x, y));
    CHECK_FALSE(a.focus);
    return std::pair{a.press, a.times};
  };
  using Press = std::pair<std::optional<PadElement>, int>;
  CHECK(clicked(394, 150) == Press{PadElement::LeftBumper, 1});
  CHECK(clicked(690, 120) == Press{PadElement::RightBumper, 2});
  CHECK(clicked(885, 150) == Press{PadElement::LeftBumper, 2});  // around
  CHECK(clicked(492, 150) == Press{std::nullopt, 1});
  CHECK(clicked(400, 280) == Press{PadElement::DpadLeft, 1});
  CHECK(clicked(560, 280) == Press{PadElement::DpadRight, 2});
  CHECK(clicked(452, 282) == Press{PadElement::A, 1});
  CHECK(clicked(452, 225) == Press{PadElement::DpadUp, 1});
  CHECK(clicked(452, 335) == Press{PadElement::DpadDown, 1});
  CHECK(clicked(560, 500) == Press{PadElement::A, 1});
  CHECK(clicked(700, 280) == Press{std::nullopt, 1});  // an empty slot
  CHECK(clicked(240, 660) == Press{PadElement::B, 1});
  CHECK_FALSE(mouse.step(s.menu(), at(600, 300)).focus);  // the d-pad's focus stays where it is
}

TEST_CASE("the mouse picks a skin", "[unit][menu]") {
  constexpr uint32_t kIcon = 0x82584A48;
  Settings s;
  s.ui.show(s.check, false);
  s.ui.show(s.box, false);
  s.ui.show(s.grey, false);
  const auto row = s.ui.add(s.scene.element, {});
  struct {
    float x, y, w, h;
  } const players[] = {{23, 273, 122, 150}, {155, 254, 153, 188}, {318, 231, 192, 235}, {1135, 273, 122, 150},
                       {972, 254, 153, 188}, {770, 231, 192, 235}, {520, 201, 240, 294}};
  for (const auto& p : players) s.ui.add(row.element, {kScene, kIcon, kControl}, p.x, p.y, p.w, p.h);
  const auto bar = s.ui.add(s.scene.element, {kControl}, 0, 90, 1280, 40);
  const auto before = s.ui.add(bar.element, {kButton, kControl}, 104, 90, 348, 42);
  const auto after = s.ui.add(bar.element, {kButton, kControl}, 828, 90, 348, 42);
  const auto shown = s.ui.add(bar.element, {kButton, kControl}, 466, 90, 348, 42);
  s.ui.set(before.control + 0x10, 4u);
  s.ui.set(after.control + 0x10, 4u);
  const auto name = s.ui.add(s.scene.element, {kControl}, 450, 524, 380, 50);
  s.ui.focus(name);

  REQUIRE(s.menu().skins);
  MenuMouse mouse;
  auto a = mouse.step(s.menu(), click(640, 300));
  CHECK((a.press == PadElement::A && a.times == 1 && !a.before && !a.after && !a.focus));
  a = mouse.step(s.menu(), click(870, 300));
  CHECK((a.press == PadElement::DpadRight && a.times == 1));
  a = mouse.step(s.menu(), click(80, 330));
  CHECK((a.press == PadElement::DpadLeft && a.times == 3));
  a = mouse.step(s.menu(), click(1000, 110));
  CHECK((a.before == PadElement::DpadDown && a.press == PadElement::DpadRight && a.after == PadElement::DpadUp));
  CHECK_FALSE(mouse.step(s.menu(), click(640, 110)).press);
  CHECK_FALSE(mouse.step(s.menu(), at(640, 110)).focus);
  s.ui.focus(shown);
  a = mouse.step(s.menu(), click(200, 110));
  CHECK((!a.before && a.press == PadElement::DpadLeft && a.after == PadElement::DpadUp));
  a = mouse.step(s.menu(), click(640, 300));
  CHECK((a.before == PadElement::DpadUp && a.press == PadElement::A));
}
