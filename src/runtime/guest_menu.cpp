// SPDX-License-Identifier: MIT
#include "runtime/guest_menu.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>

#include "runtime/be.h"

namespace lr::runtime {
namespace {

using controls::PadElement;

constexpr uint32_t kFocus = 0x82BBBA38;  // u32: the focused control before a player signs in; then player 0's
constexpr uint32_t kAnyUser = 0xFF;
// Handle -> object: 12 bytes each, in blocks of 512, the object in the second word.
constexpr uint32_t kObjectBlocks = 0x82BBBB88;

// An object is a chain of parts, base class last: its handle, the next part, ..., the first part; then the part's class
// (the address of its message routine) and data.
constexpr uint32_t kPartNext = 0x04, kPartFirst = 0x0C, kPartClass = 0x1C, kPartData = 0x20;
constexpr uint32_t kElement = 0x825868A8, kControl = 0x825868C8, kScene = 0x823723F8, kButton = 0x825868E0,
                   kCheckBox = 0x825868E8, kSlider = 0x82586980, kEdit = 0x82586988, kRow = 0x82586940, kList = 0x82586958,
                   kIcon = 0x82584A48, kPicture = 0x825869A8;

// The data of an element. The matrix places it on the screen, scaled.
constexpr uint32_t kElementHandle = 0x00, kWidth = 0x0C, kHeight = 0x10, kFirstChild = 0x18, kNextSibling = 0x20, kParent = 0x28,
                   kScaleX = 0xA4, kScaleY = 0xB8, kX = 0xD4, kY = 0xD8, kFlags = 0xF0;
constexpr uint32_t kShown = 1;
// Of a control.
constexpr uint32_t kIndex = 0x0C, kState = 0x10;
constexpr uint32_t kEnabled = 1;
constexpr uint32_t kNoIndex = 0xFFFFFFFF, kHintState = 7;
// Of a slider.
constexpr uint32_t kMin = 0x10, kMax = 0x14, kValue = 0x18;

class Reader {
 public:
  explicit Reader(const uint8_t* base) : base_(base) {}

  uint32_t u32(uint32_t addr) const { return *reinterpret_cast<const be<uint32_t>*>(base_ + addr); }
  int i32(uint32_t addr) const { return static_cast<int>(u32(addr)); }
  float f32(uint32_t addr) const { return std::bit_cast<float>(u32(addr)); }
  static bool pointer(uint32_t p) { return p >= 0x4000'0000 && p < 0xC000'0000 && p % 4 == 0; }

  uint32_t object(uint32_t handle) const {
    if (handle == 0) return 0;
    const uint32_t index = handle & 0xFFFF, block = u32(kObjectBlocks + 4 * (index >> 9));
    const uint32_t part = pointer(block) ? u32(block + 12 * (index & 511) + 4) : 0;
    if (!pointer(part)) return 0;
    const uint32_t first = u32(part + kPartFirst);
    return pointer(first) ? first : part;
  }
  // The data of an object's part of class `c`; 0: it has none.
  uint32_t part(uint32_t object, uint32_t c) const {
    for (int i = 0; i < 12 && pointer(object); ++i, object = u32(object + kPartNext))
      if (u32(object + kPartClass) == c) return u32(object + kPartData);
    return 0;
  }
  bool is(uint32_t object, uint32_t c) const { return part(object, c) != 0; }
  uint32_t object_of(uint32_t element) const { return object(u32(element + kElementHandle)); }
  uint32_t parent(uint32_t element) const {
    const uint32_t p = u32(element + kParent);
    return pointer(p) ? p : 0;
  }

 private:
  const uint8_t* base_;
};

struct Focus {
  uint32_t handle = 0, user = 0;
};
Focus focus_of(const Reader& r) {
  if (const uint32_t h = r.u32(kFocus + 4)) return {h, 0};
  return {r.u32(kFocus), kAnyUser};
}

// The element of the outermost scene around the focus, not counting the one that holds every screen; the display shown while
// playing is not in one.
uint32_t scene_element(const Reader& r, uint32_t focus) {
  uint32_t scene = 0;
  uint32_t e = r.part(r.object(focus), kElement);
  for (int i = 0; i < 64 && Reader::pointer(e); ++i) {
    const uint32_t parent = r.parent(e);
    if (parent == 0) break;
    if (r.parent(parent) != 0 && r.is(r.object_of(e), kScene)) scene = e;
    e = parent;
  }
  return scene;
}

template <class F>
void for_children(const Reader& r, uint32_t element, F&& f) {
  uint32_t c = r.u32(element + kFirstChild);
  for (int i = 0; i < 512 && Reader::pointer(c); ++i, c = r.u32(c + kNextSibling)) f(c);
}

struct Walk {
  const Reader& r;
  std::vector<MenuControl>& out;
  int left = 4000;  // a tree being changed under us must not hang the game

  bool shown(uint32_t e) const { return (r.u32(e + kFlags) & kShown) != 0; }

  MenuControl place(uint32_t e, MenuControl::Kind kind, uint32_t handle) const {
    MenuControl c;
    c.kind = kind;
    c.handle = handle;
    c.x = r.f32(e + kX);
    c.y = r.f32(e + kY);
    c.width = r.f32(e + kWidth) * r.f32(e + kScaleX);
    c.height = r.f32(e + kHeight) * r.f32(e + kScaleY);
    return c;
  }

  void controls(uint32_t e, int depth) {
    if (--left < 0 || depth > 24 || !shown(e)) return;
    const uint32_t object = r.object_of(e), control = r.part(object, kControl);
    if (control != 0 && (r.u32(control + kState) & kEnabled) != 0) {
      const uint32_t handle = r.u32(object);
      if (const uint32_t data = r.part(object, kSlider)) {
        MenuControl c = place(e, MenuControl::Kind::Slider, handle);
        c.slider = data;
        c.min = r.i32(data + kMin);
        c.max = r.i32(data + kMax);
        c.value = r.i32(data + kValue);
        out.push_back(c);
      } else if (r.is(object, kButton) || r.is(object, kCheckBox) || r.is(object, kEdit)) {
        MenuControl c = place(e, MenuControl::Kind::Press, handle);
        const uint32_t parent = r.parent(e), list = parent != 0 ? r.object_of(parent) : 0;
        if (r.is(object, kRow) && r.is(list, kList)) {
          c.list = r.u32(list);
          c.index = r.u32(control + kIndex);
        }
        out.push_back(c);
      }
    }
    for_children(r, e, [&](uint32_t c) { controls(c, depth + 1); });
  }

  // The hints are one row of buttons, all there and only some shown; from the last one back: A, B, X, Y, ..., RB.
  void hints(uint32_t row) {
    if (!shown(row)) return;
    std::vector<uint32_t> buttons;
    for_children(r, row, [&](uint32_t c) {
      const uint32_t object = r.object_of(c), control = r.part(object, kControl);
      if (control != 0 && r.is(object, kButton) && r.u32(control + kIndex) == kNoIndex && r.u32(control + kState) == kHintState)
        buttons.push_back(c);
    });
    if (buttons.size() != 9) return;
    constexpr struct {
      size_t place;
      PadElement button;
    } kKnown[] = {{0, PadElement::A}, {1, PadElement::B}, {2, PadElement::X}, {3, PadElement::Y}, {6, PadElement::RightBumper}};
    for (const auto& k : kKnown) {
      const uint32_t e = buttons[buttons.size() - 1 - k.place];
      if (!shown(e)) continue;
      MenuControl c = place(e, MenuControl::Kind::Hint, r.u32(r.object_of(e)));
      c.button = k.button;
      out.push_back(c);
    }
  }

  void find_hints(uint32_t e, uint32_t scene, int depth) {
    for_children(r, e, [&](uint32_t c) {
      if (c == scene || !shown(c)) return;
      hints(c);
      if (depth < 2) find_hints(c, scene, depth + 1);
    });
  }
};

// Its parts are told apart by what they are and how they lie, in the groups under the screen's element.
std::optional<Crafting> read_crafting(const Reader& r, uint32_t scene) {
  using Box = Crafting::Box;
  constexpr size_t kFewestTabs = 4;
  constexpr float kNear = 2, kFrame = 0.75f;  // the selected slot's frame stands out of it: the slot is this much of it
  auto box = [&](uint32_t e) {
    return Box{r.f32(e + kX), r.f32(e + kY), r.f32(e + kWidth) * r.f32(e + kScaleX), r.f32(e + kHeight) * r.f32(e + kScaleY)};
  };
  auto same = [](float a, float b) { return std::abs(a - b) <= kNear; };
  Crafting c;
  std::vector<Box> icons_of_tabs, lone;
  int left = 400;
  auto group = [&](auto& self, uint32_t g, int depth) -> void {
    std::vector<Box> icons, frames;
    bool only_icons = true;
    for_children(r, g, [&](uint32_t e) {
      if (--left < 0 || (r.u32(e + kFlags) & kShown) == 0) return;
      const uint32_t object = r.object_of(e);
      if (r.is(object, kIcon)) {
        icons.push_back(box(e));
        return;
      }
      only_icons = false;
      if (r.is(object, kPicture)) frames.push_back(box(e));
      else if (depth < 3 && !r.is(object, kControl)) self(self, e, depth + 1);
    });
    if (icons.empty()) return;
    if (only_icons && icons.size() == 1) lone.push_back(icons[0]);
    if (only_icons && icons.size() >= kFewestTabs &&
        std::ranges::all_of(icons, [&](const Box& b) { return same(b.y, icons[0].y) && same(b.width, icons[0].width); })) {
      icons_of_tabs = icons;
      return;
    }
    for (const Box& f : frames)
      if (same(f.width, f.height) &&
          std::ranges::any_of(icons, [&](const Box& i) { return same(i.cx(), f.cx()) && same(i.cy(), f.cy()) && i.width < f.width; })) {
        c.selected = f;
        c.recipes = icons;
        return;
      }
    const Box largest = *std::ranges::max_element(icons, {}, &Box::width);
    if (icons.size() > 1 && std::ranges::count_if(icons, [&](const Box& b) { return same(b.width, largest.width); }) == 1) c.result = largest;
  };
  group(group, scene, 0);
  if (c.recipes.empty() || icons_of_tabs.empty()) return std::nullopt;
  c.pitch = c.selected.width * kFrame;
  const float width = icons_of_tabs[1].x - icons_of_tabs[0].x;
  for (const Box& marker : lone)  // the tab in front is a picture of its own behind its icon
    for (size_t i = 0; i < icons_of_tabs.size(); ++i) {
      const Box& icon = icons_of_tabs[i];
      if (marker.width <= icon.width || icon.cx() < marker.x || icon.cx() >= marker.x + marker.width || icon.cy() < marker.y ||
          icon.cy() >= marker.y + marker.height)
        continue;
      c.tab = static_cast<int>(i);
      for (const Box& t : icons_of_tabs) c.tabs.push_back({t.cx() - width / 2, marker.y, width, marker.height});
      return c;
    }
  return std::nullopt;
}

std::optional<SkinPicker> read_skins(const Reader& r, uint32_t scene, uint32_t focus) {
  constexpr size_t kFewestPlayers = 5;
  auto box = [&](uint32_t e) {
    return Crafting::Box{r.f32(e + kX), r.f32(e + kY), r.f32(e + kWidth) * r.f32(e + kScaleX), r.f32(e + kHeight) * r.f32(e + kScaleY)};
  };
  auto by_x = [](const Crafting::Box& a, const Crafting::Box& b) { return a.cx() < b.cx(); };
  SkinPicker s;
  std::vector<std::pair<Crafting::Box, uint32_t>> tabs;  // and the control, when it takes the focus
  int left = 400;
  auto group = [&](auto& self, uint32_t g, int depth) -> void {
    std::vector<Crafting::Box> players;
    std::vector<std::pair<Crafting::Box, uint32_t>> buttons;
    for_children(r, g, [&](uint32_t e) {
      if (--left < 0 || (r.u32(e + kFlags) & kShown) == 0) return;
      const uint32_t object = r.object_of(e), control = r.part(object, kControl);
      if (r.is(object, kIcon)) {
        if (r.is(object, kScene)) players.push_back(box(e));
      } else if (r.is(object, kButton)) {
        buttons.emplace_back(box(e), control != 0 && (r.u32(control + kState) & kEnabled) != 0 ? r.u32(object) : 0);
      } else if (depth < 4) {
        self(self, e, depth + 1);
      }
    });
    if (players.size() > s.players.size()) s.players = players;
    if (buttons.size() == 3) tabs = buttons;
  };
  group(group, scene, 0);
  if (s.players.size() < kFewestPlayers || tabs.empty()) return std::nullopt;
  std::ranges::sort(tabs, by_x, [](const auto& t) { return t.first; });
  if (tabs[1].second == 0 || tabs[0].second != 0 || tabs[2].second != 0 || tabs[0].first.y != tabs[2].first.y) return std::nullopt;
  for (size_t i = 0; i < 3; ++i) s.tabs[i] = tabs[i].first;
  s.on_tabs = tabs[1].second == focus;
  std::ranges::sort(s.players, by_x);
  s.middle = static_cast<size_t>(std::ranges::max_element(s.players, {}, &Crafting::Box::width) - s.players.begin());
  return s;
}

}  // namespace

const MenuControl* GuestMenu::at(float x, float y) const {
  for (auto c = controls.rbegin(); c != controls.rend(); ++c)
    if (x >= c->x && y >= c->y && x < c->x + c->width && y < c->y + c->height) return &*c;
  return nullptr;
}

uint32_t menu_scene(const uint8_t* base) {
  const Reader r(base);
  const uint32_t e = scene_element(r, focus_of(r).handle);
  return e == 0 ? 0 : r.u32(e + kElementHandle);
}

GuestMenu read_menu(const uint8_t* base) {
  const Reader r(base);
  const Focus focus = focus_of(r);
  GuestMenu m;
  const uint32_t scene = scene_element(r, focus.handle);
  if (scene == 0) return m;
  m.scene = r.u32(scene + kElementHandle);
  m.focus = focus.handle;
  m.user = focus.user;
  Walk walk{r, m.controls};
  walk.find_hints(r.parent(scene), scene, 0);
  walk.controls(scene, 0);
  m.crafting = read_crafting(r, scene);
  if (!m.crafting) m.skins = read_skins(r, scene, focus.handle);
  return m;
}

std::optional<PointerArea> pointer_area(const uint8_t* base, uint32_t pointer) {
  const Reader r(base);
  const uint32_t e = r.part(r.object(pointer), kElement), parent = e != 0 ? r.parent(e) : 0;
  if (parent == 0) return std::nullopt;
  const float sx = r.f32(parent + kScaleX), sy = r.f32(parent + kScaleY);
  if (!(sx > 0) || !(sy > 0)) return std::nullopt;
  const float half_w = r.f32(e + kWidth) / 2, half_h = r.f32(e + kHeight) / 2;
  PointerArea a;
  a.min_x = -r.f32(parent + kX) / sx - half_w;
  a.min_y = -r.f32(parent + kY) / sy - half_h;
  a.max_x = a.min_x + static_cast<float>(kMenuWidth) / sx;
  a.max_y = a.min_y + static_cast<float>(kMenuHeight) / sy;
  return a;
}

PointerTarget pointer_target(const uint8_t* base, uint32_t pointer, float x, float y) {
  const Reader r(base);
  PointerTarget t;
  const uint32_t e = r.part(r.object(pointer), kElement), parent = e != 0 ? r.parent(e) : 0;
  if (parent == 0) return t;
  // Its middle, on the screen.
  x = r.f32(parent + kX) + (x + r.f32(e + kWidth) / 2) * r.f32(parent + kScaleX);
  y = r.f32(parent + kY) + (y + r.f32(e + kHeight) / 2) * r.f32(parent + kScaleY);

  // The tabs are pictures in a row, in a group of their own; each stands in the middle of its tab.
  constexpr size_t kTabs = 8;
  constexpr float kAbove = 16, kBelow = 8;
  for_children(r, parent, [&](uint32_t group) {
    if ((r.u32(group + kFlags) & kShown) == 0) return;
    std::vector<uint32_t> icons;
    bool row = true;
    for_children(r, group, [&](uint32_t c) {
      if ((r.u32(c + kFlags) & kShown) == 0) return;
      row = row && r.is(r.object_of(c), kIcon) && (icons.empty() || r.f32(c + kY) == r.f32(icons[0] + kY));
      icons.push_back(c);
    });
    if (!row || icons.size() != kTabs) return;
    const float width = r.f32(icons[1] + kX) - r.f32(icons[0] + kX), size = r.f32(icons[0] + kWidth) * r.f32(icons[0] + kScaleX);
    const float left = r.f32(icons[0] + kX) - (width - size) / 2, top = r.f32(icons[0] + kY);
    if (!(width > 0) || y < top - kAbove || y >= top + size + kBelow || x < left || x >= left + width * static_cast<float>(kTabs)) return;
    t.tab = static_cast<uint32_t>((x - left) / width);
  });
  if (t.tab) return t;
  const GuestMenu menu = read_menu(base);
  if (const MenuControl* c = menu.at(x, y); c != nullptr && c->kind == MenuControl::Kind::Hint) t.press = c->button;
  return t;
}

void fill_from_first_slot(uint8_t* base, uint32_t container) {
  constexpr uint32_t kItems = 0x28, kPage = 55;  // the container's list: where it is, how long; an item is a pointer and its count
  const Reader r(base);
  const uint32_t list = r.u32(container + kItems);
  if (!Reader::pointer(list)) return;
  const uint32_t first = r.u32(list), length = r.u32(list + 4);
  if (!Reader::pointer(first) || length < kPage) return;
  uint32_t gap = 0;
  while (gap < kPage && r.u32(first + 8 * gap) == 0) ++gap;
  if (gap == 0 || gap == kPage) return;
  using Item = std::array<be<uint32_t>, 2>;
  auto* items = reinterpret_cast<Item*>(base + first);
  std::rotate(items, items + gap, items + kPage);
}

namespace {
// The presses that take the selection to what is at (x, y); A on what is selected.
void craft(const Crafting& c, float x, float y, MenuMouse::Actions& a) {
  auto in = [&](const Crafting::Box& b) { return x >= b.x && y >= b.y && x < b.x + b.width && y < b.y + b.height; };
  auto go = [&](int steps, PadElement back, PadElement forward) {
    a.press = steps == 0 ? PadElement::A : steps < 0 ? back : forward;
    a.times = std::max(1, std::abs(steps));
  };
  const int tabs = static_cast<int>(c.tabs.size());
  for (int i = 0; i < tabs; ++i) {
    if (!in(c.tabs[static_cast<size_t>(i)])) continue;
    int steps = i - c.tab;  // they go around
    if (steps > tabs / 2) steps -= tabs;
    if (steps < -tabs / 2) steps += tabs;
    if (steps != 0) go(steps, PadElement::LeftBumper, PadElement::RightBumper);
    return;
  }
  if (in(c.result)) return go(0, PadElement::A, PadElement::A);
  for (const Crafting::Box& r : c.recipes) {
    if (std::abs(x - r.cx()) > c.pitch / 2 || std::abs(y - r.cy()) > c.pitch / 2) continue;
    const int across = static_cast<int>(std::lround((r.cx() - c.selected.cx()) / c.pitch));
    const int down = static_cast<int>(std::lround((r.cy() - c.selected.cy()) / c.pitch));
    if (down == 0) go(across, PadElement::DpadLeft, PadElement::DpadRight);
    else if (across == 0) go(down, PadElement::DpadUp, PadElement::DpadDown);
    return;
  }
}

void pick_skin(const SkinPicker& s, float x, float y, MenuMouse::Actions& a) {
  auto in = [&](const Crafting::Box& b) { return x >= b.x && y >= b.y && x < b.x + b.width && y < b.y + b.height; };
  if (in(s.tabs[0]) || in(s.tabs[2])) {  // down to the tabs, over, and back up to the players
    if (!s.on_tabs) a.before = PadElement::DpadDown;
    a.press = in(s.tabs[0]) ? PadElement::DpadLeft : PadElement::DpadRight;
    a.after = PadElement::DpadUp;
    return;
  }
  // The middle one is in front of the others, and those nearer to it are in front of those further away.
  const int middle = static_cast<int>(s.middle), count = static_cast<int>(s.players.size());
  for (int away = 0; away < count; ++away)
    for (const int i : {middle - away, middle + away}) {
      if (i < 0 || i >= count || !in(s.players[static_cast<size_t>(i)])) continue;
      if (s.on_tabs) a.before = PadElement::DpadUp;
      a.press = i == middle ? PadElement::A : i < middle ? PadElement::DpadLeft : PadElement::DpadRight;
      a.times = std::max(1, away);
      return;
    }
}
}  // namespace

MenuMouse::Actions MenuMouse::step(const GuestMenu& menu, const kernel::Input::MenuPoint& mouse) {
  using Kind = MenuControl::Kind;
  Actions a;
  if (!mouse.held && !mouse.pressed) dragging_ = 0;
  if (menu.scene == 0) return a;
  const MenuControl* c = menu.at(mouse.x, mouse.y);
  if ((menu.crafting || menu.skins) && (c == nullptr || c->kind != Kind::Hint)) {
    if (mouse.pressed && menu.crafting) craft(*menu.crafting, mouse.x, mouse.y, a);
    if (mouse.pressed && menu.skins) pick_skin(*menu.skins, mouse.x, mouse.y, a);
    return a;
  }
  if (mouse.pressed) {
    dragging_ = c != nullptr && c->kind == Kind::Slider ? c->handle : 0;
    // A screen with nothing to point at (crafting): the button is A, as on the controller.
    const bool pointless = std::ranges::none_of(menu.controls, [](const MenuControl& m) { return m.kind != Kind::Hint; });
    if (c != nullptr && c->kind == Kind::Hint) a.press = c->button;
    else if (c != nullptr ? c->kind == Kind::Press : pointless) a.press = PadElement::A;
  }
  if ((mouse.moved || mouse.pressed) && c != nullptr && c->kind != Kind::Hint && (dragging_ == 0 || dragging_ == c->handle) &&
      c->handle != menu.focus) {
    a.focus = c->handle;
    a.list = c->list;
    a.index = c->index;
  }
  if (dragging_ != 0)
    for (const MenuControl& s : menu.controls) {
      if (s.handle != dragging_ || s.width <= 0 || s.max <= s.min) continue;
      const float along = std::clamp((mouse.x - s.x) / s.width, 0.0f, 1.0f);
      const int value = s.min + static_cast<int>(std::lround(along * static_cast<float>(s.max - s.min)));
      if (value != s.value) {
        a.slider = s.slider;
        a.value = value;
      }
    }
  return a;
}

}  // namespace lr::runtime
