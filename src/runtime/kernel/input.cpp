// SPDX-License-Identifier: MIT
// Button bits and VK_PAD_* codes are the public XInput ones.
#include "runtime/kernel/input.h"

#include <charconv>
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

}  // namespace

std::optional<PadElement> pad_element_for_key(uint32_t scancode) {
  using E = PadElement;
  switch (scancode) {
    case 26: return E::LeftUp;       // W
    case 4: return E::LeftLeft;      // A
    case 22: return E::LeftDown;     // S
    case 7: return E::LeftRight;     // D
    case 12: return E::RightUp;      // I
    case 13: return E::RightLeft;    // J
    case 14: return E::RightDown;    // K
    case 15: return E::RightRight;   // L
    case 82: return E::DpadUp;
    case 81: return E::DpadDown;
    case 80: return E::DpadLeft;
    case 79: return E::DpadRight;
    case 44:                         // Space
    case 40: return E::A;            // Enter
    case 20:                         // Q
    case 42: return E::B;            // Backspace
    case 6: return E::X;             // C
    case 8: return E::Y;             // E
    case 24: return E::LeftTrigger;  // U
    case 18: return E::RightTrigger; // O
    case 30: return E::LeftBumper;   // 1
    case 31: return E::RightBumper;  // 2
    case 25: return E::LeftStick;    // V
    case 225: return E::RightStick;  // Left Shift
    case 41: return E::Start;        // Esc
    case 43: return E::Back;         // Tab
    default: return std::nullopt;
  }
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

void Input::key(uint32_t scancode, bool down) {
  if (!pad_element_for_key(scancode)) return;
  std::lock_guard lock(mutex_);
  if (down) keys_.insert(scancode);
  else keys_.erase(scancode);
  refresh();
}

void Input::release_all() {
  std::lock_guard lock(mutex_);
  keys_.clear();
  refresh();
}

void Input::set_script(std::vector<ScriptedPress> script) {
  std::lock_guard lock(mutex_);
  script_ = std::move(script);
  connected_ = true;
}

void Input::press_next(PadElement element, uint64_t swaps) {
  std::lock_guard lock(mutex_);
  script_.push_back({swaps_ + 1, element, swaps});
  connected_ = true;
}

void Input::on_swap(uint64_t swaps) {
  std::lock_guard lock(mutex_);
  swaps_ = swaps;
  if (script_.empty()) return;
  scripted_ = 0;
  for (const ScriptedPress& p : script_)
    if (swaps >= p.swap && swaps - p.swap < p.duration) scripted_ |= bit(p.element);
  refresh();
}

PadState Input::state() const {
  std::lock_guard lock(mutex_);
  return state_;
}

std::optional<PadKeystroke> Input::next_keystroke() {
  std::lock_guard lock(mutex_);
  if (keystrokes_.empty()) return std::nullopt;
  const PadKeystroke k = keystrokes_.front();
  keystrokes_.pop_front();
  return k;
}

void Input::refresh() {
  uint32_t now = scripted_;
  for (const uint32_t k : keys_) now |= bit(*pad_element_for_key(k));
  if (now == elements_) return;
  const uint32_t before = std::exchange(elements_, now);

  PadState s;
  s.packet = state_.packet + 1;
  for (size_t i = 0; i < std::size(kElements); ++i)
    if ((now >> i) & 1) s.buttons |= kElements[i].button;
  s.left_trigger = (now & bit(PadElement::LeftTrigger)) != 0 ? 0xFF : 0;
  s.right_trigger = (now & bit(PadElement::RightTrigger)) != 0 ? 0xFF : 0;
  const Stick l = stick(now, PadElement::LeftUp), r = stick(now, PadElement::RightUp);
  s.lx = axis(l.x, l.y != 0);
  s.ly = axis(l.y, l.x != 0);
  s.rx = axis(r.x, r.y != 0);
  s.ry = axis(r.y, r.x != 0);
  state_ = s;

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
