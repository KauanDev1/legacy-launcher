// SPDX-License-Identifier: MIT
// Button bits and VK_PAD_* codes are the public XInput ones.
#include "runtime/kernel/input.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

namespace lr::kernel {
namespace {

struct ElementInfo {
  const char* name;      // in --press
  uint16_t button;       // XINPUT_GAMEPAD_*, 0 for triggers and sticks
  uint16_t virtual_key;  // VK_PAD_*, 0 for stick directions (they combine: stick_key)
};
constexpr ElementInfo kElements[] = {
    {"up", 0x0001, 0x5810},    {"down", 0x0002, 0x5811},  {"left", 0x0004, 0x5812}, {"right", 0x0008, 0x5813},
    {"start", 0x0010, 0x5814}, {"back", 0x0020, 0x5815},  {"ls", 0x0040, 0x5816},   {"rs", 0x0080, 0x5817},
    {"lb", 0x0100, 0x5805},    {"rb", 0x0200, 0x5804},    {"a", 0x1000, 0x5800},    {"b", 0x2000, 0x5801},
    {"x", 0x4000, 0x5802},     {"y", 0x8000, 0x5803},     {"lt", 0, 0x5806},        {"rt", 0, 0x5807},
    {"lup", 0, 0},             {"ldown", 0, 0},           {"lleft", 0, 0},          {"lright", 0, 0},
    {"rup", 0, 0},             {"rdown", 0, 0},           {"rleft", 0, 0},          {"rright", 0, 0},
};
static_assert(std::size(kElements) == static_cast<size_t>(PadElement::RightRight) + 1);

constexpr uint32_t bit(PadElement e) { return 1u << static_cast<uint32_t>(e); }

struct Stick {
  int x = 0, y = 0;  // -1, 0, 1
};
// `up` is the stick's first element; down, left and right follow it.
Stick stick(uint32_t elements, PadElement up) {
  const uint32_t e = elements >> static_cast<uint32_t>(up);
  return {static_cast<int>((e >> 3) & 1) - static_cast<int>((e >> 2) & 1),
          static_cast<int>(e & 1) - static_cast<int>((e >> 1) & 1)};
}

int16_t axis(int direction, bool diagonal) {
  return static_cast<int16_t>(direction * (diagonal ? 23170 : 32767));  // 32767 / sqrt(2): on the circle
}

// VK_PAD_LTHUMB_* (`base` 0x5820) or VK_PAD_RTHUMB_* (0x5830) of a direction; 0 when centred.
uint16_t stick_key(Stick s, uint16_t base) {
  constexpr uint8_t kCodes[3][3] = {{7, 1, 6}, {3, 0xFF, 2}, {4, 0, 5}};  // [y + 1][x + 1]
  const uint8_t code = kCodes[s.y + 1][s.x + 1];
  return code == 0xFF ? uint16_t{0} : static_cast<uint16_t>(base + code);
}

// Stick deflection for a mouse motion of (x, y) pixels in `seconds`. The guest squares the deflection past its dead
// zone, so the inverse is a square root: twice the speed turns twice as fast. kFullSpeed is the speed of a full turn.
std::pair<int16_t, int16_t> mouse_stick(double x, double y, double seconds) {
  constexpr double kFullSpeed = 1500;             // pixels per second
  constexpr double kDeadZone = 8689.0 / 32767.0;  // XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE
  auto axis = [&](double d) {
    if (d == 0) return int16_t{0};
    const double t = std::min(1.0, std::sqrt(std::fabs(d) / seconds / kFullSpeed));
    return static_cast<int16_t>(std::copysign((kDeadZone + (1 - kDeadZone) * t) * 32767, d));
  };
  return {axis(x), axis(y)};
}

// The elements a gamepad holds: its buttons, and triggers and sticks past half way (for keystrokes and menus).
uint32_t elements_of(const PadState& pad) {
  uint32_t e = 0;
  for (size_t i = 0; i < std::size(kElements); ++i)
    if ((pad.buttons & kElements[i].button) != 0) e |= 1u << i;
  constexpr int kHalf = 16384;
  auto when = [&](bool on, PadElement p) { e |= on ? bit(p) : 0; };
  when(pad.left_trigger > 127, PadElement::LeftTrigger);
  when(pad.right_trigger > 127, PadElement::RightTrigger);
  when(pad.ly > kHalf, PadElement::LeftUp);
  when(pad.ly < -kHalf, PadElement::LeftDown);
  when(pad.lx < -kHalf, PadElement::LeftLeft);
  when(pad.lx > kHalf, PadElement::LeftRight);
  when(pad.ry > kHalf, PadElement::RightUp);
  when(pad.ry < -kHalf, PadElement::RightDown);
  when(pad.rx < -kHalf, PadElement::RightLeft);
  when(pad.rx > kHalf, PadElement::RightRight);
  return e;
}

}  // namespace

namespace {

constexpr uint32_t kEnter = 40, kEsc = 41, kBackspace = 42, kArrowRight = 79, kArrowLeft = 80, kArrowDown = 81, kArrowUp = 82,
                   kLeftShift = 225;

bool is_quick_modifier(uint32_t key, const controls::Controls& c) {
  return key == kLeftShift || (!controls::is_mouse(key) && c.action_of(key) == controls::Action::Sneak);
}

}  // namespace

std::optional<PadElement> pad_element_for_key(uint32_t key, PadScreen screen, bool shift, const controls::Controls& controls) {
  using E = PadElement;
  using controls::Action;
  const std::optional<Action> action = controls.action_of(key);
  if (screen != PadScreen::World) {
    const bool pointer = screen == PadScreen::Pointer;
    switch (key) {
      case kMouseLeft: return pointer && shift ? E::Y : E::A;  // straight to the other inventory
      case kMouseRight: return pointer ? E::X : E::B;          // half a stack
      case kMouseMiddle: return pointer ? E::Y : E::A;
      case kEsc: return E::B;
      default: break;
    }
    if (action == Action::Inventory || action == Action::Pause) return E::B;  // closes what it opened
    if (is_quick_modifier(key, controls)) return std::nullopt;
  }
  if (action && !controls::has_no_button(*action)) return controls::info(*action).element;
  switch (key) {
    case kEnter: return E::A;
    case kBackspace: return E::B;
    case kEsc: return E::Start;
    case kArrowUp: return E::DpadUp;
    case kArrowDown: return E::DpadDown;
    case kArrowLeft: return E::DpadLeft;
    case kArrowRight: return E::DpadRight;
    default: return std::nullopt;
  }
}

// A stick at rest is seldom at 0: XInput's dead zones for the two. Up to there it is nobody's hand.
constexpr int kLeftRest = 7849, kRightRest = 8689;
static bool pushed(int x, int y, int rest) { return x * x + y * y > rest * rest; }

PadState map_gamepad(const PhysicalPad& pad, const controls::Controls& c) {
  using controls::PadInput;
  constexpr uint8_t kPressed = 100;  // of 255: a trigger used as a button
  PadState s;
  for (int i = 0; i < controls::kActions; ++i) {
    const PadInput input = c.pad[static_cast<size_t>(i)];
    if (input == PadInput::None) continue;
    const bool left = input == PadInput::LeftTrigger, right = input == PadInput::RightTrigger;
    const uint8_t depth = left ? pad.left_trigger : right ? pad.right_trigger
                          : (pad.buttons >> static_cast<uint32_t>(input)) & 1 ? uint8_t{0xFF} : uint8_t{0};
    const PadElement element = controls::info(static_cast<controls::Action>(i)).element;
    if (element == PadElement::LeftTrigger) s.left_trigger = std::max(s.left_trigger, depth);
    else if (element == PadElement::RightTrigger) s.right_trigger = std::max(s.right_trigger, depth);
    else if (depth > kPressed) s.buttons |= kElements[static_cast<size_t>(element)].button;
  }
  s.lx = pad.lx;
  s.ly = pad.ly;
  s.rx = pad.rx;
  s.ry = pad.ry;
  if (c.swap_sticks) {
    std::swap(s.lx, s.rx);
    std::swap(s.ly, s.ry);
  }
  if (c.invert_look) s.ry = static_cast<int16_t>(-1 - s.ry);
  return s;
}

std::optional<PadElement> pad_element_by_name(std::string_view name) {
  for (size_t i = 0; i < std::size(kElements); ++i)
    if (name == kElements[i].name) return static_cast<PadElement>(i);
  return std::nullopt;
}

Result<ScriptedPress> parse_press(std::string_view text) {
  const Error bad{ErrorCode::InvalidFormat, "--press needs <swap>:<button>, for example 300:start", ""};
  const size_t colon = text.find(':');
  if (colon == std::string_view::npos) return bad;
  ScriptedPress p;
  const char* end = text.data() + colon;
  const auto [ptr, ec] = std::from_chars(text.data(), end, p.swap);
  if (ec != std::errc() || ptr != end || p.swap == 0) return bad;
  const auto element = pad_element_by_name(text.substr(colon + 1));
  if (!element) return bad;
  p.element = *element;
  return p;
}

void Input::connect() {
  std::lock_guard lock(mutex_);
  connected_ = true;
}

bool Input::connected() const {
  std::lock_guard lock(mutex_);
  return connected_;
}

void Input::set_controls(const controls::Controls& controls) {
  std::lock_guard lock(mutex_);
  controls_ = controls;
}

controls::Controls Input::controls() const {
  std::lock_guard lock(mutex_);
  return controls_;
}

void Input::key(uint32_t scancode, bool down) {
  std::lock_guard lock(mutex_);
  if (is_quick_modifier(scancode, controls_)) shift_ = down;
  if (down) keyboard_active_ = true;
  if (scancode == kMouseLeft) {
    if (!down) {
      menu_point_.held = false;
    } else if (!diverting_ && menu_point_seen_ && Clock::now() - *menu_point_seen_ < kPointerTimeout &&
               screen_locked() == PadScreen::List) {
      menu_point_.pressed = menu_point_.held = true;
      return;
    }
  }
  if (!down) {
    sneak_keys_.erase(scancode);
    sprint_keys_.erase(scancode);
  }
  if (down) {
    if (keys_.contains(scancode)) return;  // the host's key repeat
    if (scancode == kMouseLeft && pointer_target_ && screen_locked() == PadScreen::Pointer) {
      pointer_.clicked = true;
      return;
    }
    if (screen_locked() == PadScreen::World) {
      const auto action = controls_.action_of(scancode);
      if (action == controls::Action::Sprint) sprint_keys_.insert(scancode);
      if (action == controls::Action::Sneak && !controls_.sneak_toggle && stance_taken_) {
        sneak_keys_.insert(scancode);
        return;
      }
    }
    const auto e = pad_element_for_key(scancode, screen_locked(), shift_, controls_);
    if (!e) return;
    keys_.emplace(scancode, *e);
  } else if (keys_.erase(scancode) == 0) {
    return;
  }
  refresh();
}

void Input::divert(bool on) {
  std::lock_guard lock(mutex_);
  if (on == diverting_) return;
  diverting_ = on;
  muted_ = true;
  diverted_.clear();
  mouse_.clear();
  pointer_ = view_ = {};
  menu_point_.pressed = menu_point_.held = false;
  if (!on) keys_.clear();  // a key means something else to the guest: it counts when pressed again
  refresh();
}

std::optional<PadElement> Input::next_diverted() {
  std::lock_guard lock(mutex_);
  if (diverted_.empty()) return std::nullopt;
  const PadElement e = diverted_.front();
  diverted_.pop_front();
  return e;
}

void Input::release_all() {
  std::lock_guard lock(mutex_);
  keys_.clear();
  sneak_keys_.clear();
  sprint_keys_.clear();
  shift_ = false;
  mouse_.clear();
  pointer_ = view_ = {};
  menu_point_.pressed = menu_point_.held = false;
  refresh();
}

void Input::mouse_move(int dx, int dy) {
  std::lock_guard lock(mutex_);
  keyboard_active_ = true;
  if (screen_locked() != PadScreen::World) {
    pointer_.dx += dx;
    pointer_.dy += dy;
    return;
  }
  mouse_.push_back({Clock::now(), dx, dy});
  view_.dx += dx;
  view_.dy += dy;
  mouse_seen_ = Clock::now();
  if (mouse_.size() > 1024) mouse_.pop_front();  // a guest that never reads
}

void Input::wheel(bool up) {
  constexpr uint64_t kSwaps = 3;
  const PadScreen where = screen();
  std::optional<PadElement> e;
  if (where == PadScreen::List) e = up ? PadElement::DpadUp : PadElement::DpadDown;
  else if (where == PadScreen::Pointer) e = up ? PadElement::LeftBumper : PadElement::RightBumper;
  else e = pad_element_for_key(up ? controls::kWheelUp : controls::kWheelDown, where, false, controls());
  if (e) press_next(*e, kSwaps);
}

bool Input::keyboard_active() const {
  std::lock_guard lock(mutex_);
  return keyboard_active_;
}

void Input::set_menu_probe(std::function<bool()> probe) {
  std::lock_guard lock(mutex_);
  menu_probe_ = std::move(probe);
}

void Input::set_world_probe(std::function<bool()> probe) {
  std::lock_guard lock(mutex_);
  world_probe_ = std::move(probe);
}

bool Input::in_world() const {
  std::lock_guard lock(mutex_);
  return screen_locked() == PadScreen::World && (!world_probe_ || world_probe_());
}

void Input::menu_point(float x, float y) {
  std::lock_guard lock(mutex_);
  keyboard_active_ = true;
  menu_point_.x = x;
  menu_point_.y = y;
  menu_point_.moved = true;
}

Input::MenuPoint Input::take_menu_point() {
  std::lock_guard lock(mutex_);
  menu_point_seen_ = Clock::now();
  const MenuPoint p = menu_point_;
  menu_point_.moved = menu_point_.pressed = false;
  return p;
}

PadScreen Input::screen() const {
  std::lock_guard lock(mutex_);
  return screen_locked();
}

PadScreen Input::screen_locked() const {
  if (diverting_) return PadScreen::List;
  if (!menu_probe_ || !menu_probe_()) return PadScreen::World;
  return pointer_seen_ && Clock::now() - *pointer_seen_ < kPointerTimeout ? PadScreen::Pointer : PadScreen::List;
}

Input::PointerMotion Input::take_pointer_motion() {
  std::lock_guard lock(mutex_);
  const Clock::time_point now = Clock::now();
  // Motion from before the pointer was there (in another menu) is not for it.
  if (!pointer_seen_ || now - *pointer_seen_ >= kPointerTimeout) pointer_ = {};
  pointer_seen_ = now;
  PointerMotion m = std::exchange(pointer_, {});
  m.stick = pushed(state_.lx, state_.ly, kLeftRest);
  return m;
}

void Input::set_pointer_target(bool on) {
  std::lock_guard lock(mutex_);
  pointer_target_ = on;
}

Input::Stance Input::take_stance() {
  std::lock_guard lock(mutex_);
  stance_taken_ = true;
  Stance s;
  const bool sneak = !sneak_keys_.empty();
  if (std::exchange(sneaked_, sneak) || sneak) s.sneak = sneak;
  constexpr int kForward = 16384;
  s.sprint = !sprint_keys_.empty() && state_.ly > kForward;
  return s;
}

Input::PointerMotion Input::take_view_motion() {
  std::lock_guard lock(mutex_);
  PointerMotion m = std::exchange(view_, {});
  if (screen_locked() != PadScreen::World) return {};  // moved just before a menu opened
  m.dx *= static_cast<double>(controls_.mouse_sensitivity);
  m.dy *= static_cast<double>(controls_.mouse_sensitivity) * (controls_.invert_look ? -1 : 1);
  m.stick = pushed(state_.rx, state_.ry, kRightRest);
  return m;
}

bool Input::mouse_turns_view() const {
  // The guest reads the stick now and turns up to a tick (50 ms) later, for as long as the stick followed the mouse.
  constexpr std::chrono::milliseconds kLinger = kMouseWindow + std::chrono::milliseconds(150);
  std::lock_guard lock(mutex_);
  return mouse_seen_ && Clock::now() - *mouse_seen_ < kLinger && !pushed(state_.rx, state_.ry, kRightRest);
}

MenuPointer::Point MenuPointer::move(uint32_t menu, Point game, Point min, Point max,
                                     const Input::PointerMotion& motion) {
  if (menu != menu_ || motion.stick) mouse_ = false;
  menu_ = menu;
  if (motion.dx != 0 || motion.dy != 0) {
    if (!mouse_) at_ = game;
    mouse_ = !motion.stick;
    // Not std::clamp: the limits are the guest's, in any order.
    at_.x = std::max(min.x, std::min(max.x, at_.x + static_cast<float>(motion.dx)));
    at_.y = std::max(min.y, std::min(max.y, at_.y + static_cast<float>(motion.dy)));
  }
  return mouse_ ? at_ : game;
}

void Input::gamepad(const PadState& pad) {
  std::lock_guard lock(mutex_);
  // Pressed or pushed past half way: a stick at rest drifts.
  if (elements_of(pad) != 0) keyboard_active_ = false;
  pad_ = pad;
  connected_ = true;
  refresh();
}

void Input::set_rumble_handler(std::function<void(uint16_t, uint16_t)> handler) {
  std::lock_guard lock(mutex_);
  rumble_ = std::move(handler);
}

void Input::rumble(uint16_t left, uint16_t right) {
  std::function<void(uint16_t, uint16_t)> f;
  {
    std::lock_guard lock(mutex_);
    f = rumble_;
  }
  if (f) f(left, right);
}

void Input::set_script(std::vector<ScriptedPress> script) {
  std::lock_guard lock(mutex_);
  script_ = std::move(script);
  connected_ = true;
}

void Input::press_next(PadElement element, uint64_t swaps, uint64_t after) {
  std::lock_guard lock(mutex_);
  script_.push_back({swaps_ + 1 + after, element, swaps});
  connected_ = true;
}

void Input::on_swap(uint64_t swaps) {
  std::lock_guard lock(mutex_);
  swaps_ = swaps;
  if (script_.empty()) return;
  scripted_ = 0;
  for (const ScriptedPress& p : script_)
    if (swaps >= p.swap && swaps - p.swap < p.duration) scripted_ |= bit(p.element);
  std::erase_if(script_, [&](const ScriptedPress& p) { return swaps >= p.swap && swaps - p.swap >= p.duration; });
  refresh();
}

PadState Input::state() const {
  std::lock_guard lock(mutex_);
  PadState s = state_;
  const Clock::time_point since = Clock::now() - kMouseWindow;
  while (!mouse_.empty() && mouse_.front().at < since) mouse_.pop_front();
  double x = 0, y = 0;
  for (const Motion& m : mouse_) {
    x += m.dx;
    y += m.dy;
  }
  if (x != 0 || y != 0) {
    const double turn = controls_.mouse_sensitivity;
    const auto [rx, ry] = mouse_stick(x * turn, (controls_.invert_look ? y : -y) * turn, std::chrono::duration<double>(kMouseWindow).count());  // up is +y
    s.rx = rx;
    s.ry = ry;
    ++mouse_packet_;
  }
  s.packet += mouse_packet_;
  return s;
}

std::optional<PadKeystroke> Input::next_keystroke() {
  std::lock_guard lock(mutex_);
  if (keystrokes_.empty()) return std::nullopt;
  const PadKeystroke k = keystrokes_.front();
  keystrokes_.pop_front();
  return k;
}

void Input::refresh() {
  uint32_t held = scripted_;  // digital: the script and the keys
  for (const auto& [key, element] : keys_) held |= bit(element);

  PadState s = pad_;
  s.packet = state_.packet;
  for (size_t i = 0; i < std::size(kElements); ++i)
    if ((held >> i) & 1) s.buttons |= kElements[i].button;
  if ((held & bit(PadElement::LeftTrigger)) != 0) s.left_trigger = 0xFF;
  if ((held & bit(PadElement::RightTrigger)) != 0) s.right_trigger = 0xFF;
  const Stick l = stick(held, PadElement::LeftUp), r = stick(held, PadElement::RightUp);
  if (l.x != 0 || l.y != 0) {
    s.lx = axis(l.x, l.y != 0);
    s.ly = axis(l.y, l.x != 0);
  }
  if (r.x != 0 || r.y != 0) {
    s.rx = axis(r.x, r.y != 0);
    s.ry = axis(r.y, r.x != 0);
  }
  uint32_t now = held | elements_of(pad_);
  const uint32_t pressed = now & ~std::exchange(held_, now);
  if (diverting_)
    for (uint8_t i = 0; i < 32; ++i)
      if (((pressed >> i) & 1) != 0) diverted_.push_back(static_cast<PadElement>(i));
  if (!diverting_ && now == 0) muted_ = false;
  if (muted_) {
    s = PadState{};
    s.packet = state_.packet;
    now = 0;
  }
  if (s == state_) return;
  ++s.packet;
  state_ = s;

  const uint32_t before = std::exchange(elements_, now);
  auto push = [this](uint16_t vk, bool down) {
    if (vk == 0) return;
    if (keystrokes_.size() == kMaxKeystrokes) keystrokes_.pop_front();
    keystrokes_.push_back({vk, down});
  };
  for (size_t i = 0; i < std::size(kElements); ++i)
    if (((now ^ before) >> i) & 1) push(kElements[i].virtual_key, ((now >> i) & 1) != 0);
  for (const auto& [up, base] : {std::pair{PadElement::LeftUp, uint16_t{0x5820}}, {PadElement::RightUp, uint16_t{0x5830}}}) {
    const uint16_t was = stick_key(stick(before, up), base), is = stick_key(stick(now, up), base);
    if (was == is) continue;
    push(was, false);
    push(is, true);
  }
}

}  // namespace lr::kernel
