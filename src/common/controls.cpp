// SPDX-License-Identifier: MIT
#include "common/controls.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

#include "common/fs_util.h"

namespace lr::controls {
namespace {

struct Row {
  ActionInfo info;
  std::array<uint32_t, Controls::kKeysPerAction> keys;
  PadInput pad;
};
using E = PadElement;
using P = PadInput;
// In the order of Action. The gamepad's defaults are the console's own.
constexpr Row kRows[] = {
    {{"forward", "Andar para frente", E::LeftUp, false}, {26, 0}, P::None},
    {{"back", "Andar para trás", E::LeftDown, false}, {22, 0}, P::None},
    {{"left", "Andar para a esquerda", E::LeftLeft, false}, {4, 0}, P::None},
    {{"right", "Andar para a direita", E::LeftRight, false}, {7, 0}, P::None},
    {{"jump", "Pular", E::A, true}, {44, 0}, P::A},
    {{"sneak", "Agachar", E::RightStick, true}, {225, kMouseMiddle}, P::RightStick},
    {{"sprint", "Correr", E::LeftStick, false}, {224, 0}, P::None},
    {{"attack", "Minerar e atacar", E::RightTrigger, true}, {kMouseLeft, 18}, P::RightTrigger},
    {{"use", "Colocar e usar", E::LeftTrigger, true}, {kMouseRight, 24}, P::LeftTrigger},
    {{"inventory", "Inventário", E::Y, true}, {8, 0}, P::Y},
    {{"craft", "Criar", E::X, true}, {6, 0}, P::X},
    {{"drop", "Largar item", E::B, true}, {20, 0}, P::B},
    {{"previous_item", "Item anterior", E::LeftBumper, true}, {30, kWheelUp}, P::LeftBumper},
    {{"next_item", "Próximo item", E::RightBumper, true}, {31, kWheelDown}, P::RightBumper},
    {{"camera", "Mudar a câmera", E::LeftStick, true}, {25, 0}, P::LeftStick},
    {{"look_up", "Olhar para cima", E::RightUp, false}, {12, 0}, P::None},
    {{"look_down", "Olhar para baixo", E::RightDown, false}, {14, 0}, P::None},
    {{"look_left", "Olhar para a esquerda", E::RightLeft, false}, {13, 0}, P::None},
    {{"look_right", "Olhar para a direita", E::RightRight, false}, {15, 0}, P::None},
    {{"pause", "Pausar", E::Start, true}, {41, 0}, P::Start},
    {{"players", "Lista de jogadores", E::Back, true}, {43, 0}, P::Back},
    {{"dpad_up", "Direcional para cima", E::DpadUp, true}, {82, 0}, P::Up},
    {{"dpad_down", "Direcional para baixo", E::DpadDown, true}, {81, 0}, P::Down},
    {{"dpad_left", "Direcional para a esquerda", E::DpadLeft, true}, {80, 0}, P::Left},
    {{"dpad_right", "Direcional para a direita", E::DpadRight, true}, {79, 0}, P::Right},
    {{"quick_move", "Mover rápido no inventário", E::Y, false}, {21, 0}, P::None},
};
static_assert(std::size(kRows) == kActions);

struct Key {
  uint32_t code;
  const char* id;
  const char* name;
};
constexpr Key kKeys[] = {
    {40, "enter", "Enter"},
    {41, "esc", "Esc"},
    {42, "backspace", "Backspace"},
    {43, "tab", "Tab"},
    {44, "space", "Espaço"},
    {45, "minus", "-"},
    {46, "equals", "="},
    {47, "left_bracket", "["},
    {48, "right_bracket", "]"},
    {49, "backslash", "\\"},
    {51, "semicolon", ";"},
    {52, "apostrophe", "'"},
    {53, "grave", "`"},
    {54, "comma", ","},
    {55, "period", "."},
    {56, "slash", "/"},
    {57, "caps_lock", "Caps Lock"},
    {73, "insert", "Insert"},
    {74, "home", "Home"},
    {75, "page_up", "Page Up"},
    {76, "delete", "Delete"},
    {77, "end", "End"},
    {78, "page_down", "Page Down"},
    {79, "right", "Seta direita"},
    {80, "left", "Seta esquerda"},
    {81, "down", "Seta para baixo"},
    {82, "up", "Seta para cima"},
    {88, "keypad_enter", "Enter numérico"},
    {224, "left_ctrl", "Ctrl esquerdo"},
    {225, "left_shift", "Shift esquerdo"},
    {226, "left_alt", "Alt esquerdo"},
    {228, "right_ctrl", "Ctrl direito"},
    {229, "right_shift", "Shift direito"},
    {230, "right_alt", "Alt direito"},
    {kMouseLeft, "mouse_left", "Clique esquerdo"},
    {kMouseRight, "mouse_right", "Clique direito"},
    {kMouseMiddle, "mouse_middle", "Botão do meio"},
    {kMouseBack, "mouse_back", "Botão lateral 1"},
    {kMouseForward, "mouse_forward", "Botão lateral 2"},
    {kWheelUp, "wheel_up", "Roda para cima"},
    {kWheelDown, "wheel_down", "Roda para baixo"},
};
constexpr const char* kPadIds[] = {
    "a", "b", "x", "y", "back", "guide", "start", "left_stick", "right_stick", "left_bumper", "right_bumper", "up", "down", "left",
    "right", "misc", "paddle1", "paddle2", "paddle3", "paddle4", "touchpad", "left_trigger", "right_trigger"};
static_assert(std::size(kPadIds) == kPadInputs);

// Letters and digits: their own names.
constexpr char character(uint32_t key) {
  if (key >= 4 && key <= 29) return static_cast<char>('a' + key - 4);
  if (key >= 30 && key <= 38) return static_cast<char>('1' + key - 30);
  return key == 39 ? '0' : '\0';
}
constexpr bool function_key(uint32_t key) { return key >= 58 && key <= 69; }  // F1..F12

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}

std::string_view unquote(std::string_view s) {
  s = trim(s);
  if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
  return s;
}

int action_by_id(std::string_view id) {
  for (int i = 0; i < kActions; ++i)
    if (id == kRows[i].info.id) return i;
  return -1;
}

}  // namespace

const ActionInfo& info(Action action) { return kRows[static_cast<size_t>(action)].info; }

const Controls& defaults() {
  static const Controls all = [] {
    Controls c;
    for (size_t i = 0; i < std::size(kRows); ++i) {
      c.keys[i] = kRows[i].keys;
      c.pad[i] = kRows[i].pad;
    }
    return c;
  }();
  return all;
}

std::optional<Action> Controls::action_of(uint32_t key) const {
  if (key == 0) return std::nullopt;
  for (size_t i = 0; i < keys.size(); ++i)
    if (std::ranges::find(keys[i], key) != keys[i].end()) return static_cast<Action>(i);
  return std::nullopt;
}

std::optional<Action> Controls::action_of(PadInput input) const {
  if (input == PadInput::None) return std::nullopt;
  const auto it = std::ranges::find(pad, input);
  if (it == pad.end()) return std::nullopt;
  return static_cast<Action>(it - pad.begin());
}

std::optional<Action> Controls::bind(Action action, int slot, uint32_t key) {
  const auto owner = action_of(key);
  if (key != 0)
    for (auto& of_action : keys) std::ranges::replace(of_action, key, 0u);
  keys[static_cast<size_t>(action)][static_cast<size_t>(slot)] = key;
  return owner == action ? std::nullopt : owner;
}

std::optional<Action> Controls::bind(Action action, PadInput input) {
  const auto owner = action_of(input);
  PadInput& mine = pad[static_cast<size_t>(action)];
  if (owner) pad[static_cast<size_t>(*owner)] = mine;
  mine = input;
  return owner == action ? std::nullopt : owner;
}

std::string key_id(uint32_t key) {
  if (const char c = character(key)) return {c};
  if (function_key(key)) return "f" + std::to_string(key - 57);
  for (const Key& k : kKeys)
    if (k.code == key) return k.id;
  return "key_" + std::to_string(key);
}

uint32_t key_by_id(std::string_view id) {
  for (uint32_t key = 4; key < 70; ++key)
    if (character(key) != 0 || function_key(key))
      if (key_id(key) == id) return key;
  for (const Key& k : kKeys)
    if (id == k.id) return k.code;
  if (id.starts_with("key_")) {
    const unsigned long n = std::strtoul(std::string(id.substr(4)).c_str(), nullptr, 10);
    if (n < 512) return static_cast<uint32_t>(n);  // SDL_NUM_SCANCODES
  }
  return 0;
}

const char* pad_id(PadInput input) { return input == PadInput::None ? "" : kPadIds[static_cast<size_t>(input)]; }

std::string key_name(uint32_t key) {
  if (key == 0) return {};
  if (const char c = character(key)) return {static_cast<char>(c >= 'a' ? c - 'a' + 'A' : c)};
  if (function_key(key)) return "F" + std::to_string(key - 57);
  for (const Key& k : kKeys)
    if (k.code == key) return k.name;
  return "Tecla " + std::to_string(key);
}

std::string pad_label(PadInput input, PadStyle style) {
  const bool xbox = style == PadStyle::Xbox, ps = style == PadStyle::PlayStation;
  switch (input) {
    case P::A: return xbox ? "A" : "";
    case P::B: return xbox ? "B" : "";
    case P::X: return xbox ? "X" : "";
    case P::Y: return xbox ? "Y" : "";
    case P::LeftBumper: return xbox ? "LB" : "L1";
    case P::RightBumper: return xbox ? "RB" : "R1";
    case P::LeftTrigger: return xbox ? "LT" : "L2";
    case P::RightTrigger: return xbox ? "RT" : "R2";
    case P::LeftStick: return xbox ? "LS" : "L3";
    case P::RightStick: return xbox ? "RS" : "R3";
    case P::Back: return ps ? "SH" : "BK";
    case P::Start: return ps ? "OP" : "ST";
    case P::Guide: return "GD";
    case P::Misc: return "M1";
    case P::Paddle1: return "P1";
    case P::Paddle2: return "P2";
    case P::Paddle3: return "P3";
    case P::Paddle4: return "P4";
    case P::Touchpad: return "TP";
    default: return {};
  }
}

std::string pad_name(PadInput input, PadStyle style) {
  const bool xbox = style == PadStyle::Xbox, ps = style == PadStyle::PlayStation;
  switch (input) {
    case P::None: return {};
    case P::A: return xbox ? "A" : ps ? "Xis" : "Botão de baixo";
    case P::B: return xbox ? "B" : ps ? "Bolinha" : "Botão da direita";
    case P::X: return xbox ? "X" : ps ? "Quadrado" : "Botão da esquerda";
    case P::Y: return xbox ? "Y" : ps ? "Triângulo" : "Botão de cima";
    case P::Back: return xbox ? "View" : ps ? "Share" : "Select";
    case P::Start: return xbox ? "Menu" : ps ? "Options" : "Start";
    case P::Guide: return xbox ? "Xbox" : ps ? "PS" : "Home";
    case P::LeftStick: return ps ? "L3" : "Apertar analógico esquerdo";
    case P::RightStick: return ps ? "R3" : "Apertar analógico direito";
    case P::Up: return "Direcional para cima";
    case P::Down: return "Direcional para baixo";
    case P::Left: return "Direcional para a esquerda";
    case P::Right: return "Direcional para a direita";
    case P::Misc: return ps ? "Microfone" : "Botão extra";
    case P::Paddle1: return "Aleta 1";
    case P::Paddle2: return "Aleta 2";
    case P::Paddle3: return "Aleta 3";
    case P::Paddle4: return "Aleta 4";
    case P::Touchpad: return "Touchpad";
    default: return pad_label(input, style);
  }
}

std::string write(const Controls& c) {
  std::string out = "# LegacyRecomp: o que cada tecla e botão faz (launcher, Controles)\n[keyboard]\n";
  for (size_t i = 0; i < std::size(kRows); ++i) {
    out += std::string(kRows[i].info.id) + " = [";
    bool first = true;
    for (const uint32_t key : c.keys[i]) {
      if (key == 0) continue;
      out += (first ? "\"" : ", \"") + key_id(key) + "\"";
      first = false;
    }
    out += "]\n";
  }
  out += "\n[gamepad]\n";
  for (size_t i = 0; i < std::size(kRows); ++i)
    if (kRows[i].info.gamepad) out += std::string(kRows[i].info.id) + " = \"" + pad_id(c.pad[i]) + "\"\n";
  char number[32];
  std::snprintf(number, sizeof number, "%.2f", static_cast<double>(c.mouse_sensitivity));
  out += std::string("\n[options]\nmouse_sensitivity = ") + number + "\ninvert_look = " + (c.invert_look ? "true" : "false") +
         "\nswap_sticks = " + (c.swap_sticks ? "true" : "false") + "\nsneak_toggle = " + (c.sneak_toggle ? "true" : "false") + "\n";
  if (!c.mappings.empty()) out += "\n[mappings]\n";
  for (const auto& [guid, mapping] : c.mappings) out += "\"" + guid + "\" = \"" + mapping + "\"\n";
  return out;
}

Controls parse(std::string_view text) {
  Controls c = defaults();
  std::string section;
  std::array<bool, kActions> given{};
  while (!text.empty()) {
    const size_t end = text.find('\n');
    const std::string_view line = trim(text.substr(0, end));
    text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
    if (line.empty() || line.front() == '#') continue;
    if (line.front() == '[' && line.back() == ']') {
      section = line.substr(1, line.size() - 2);
      continue;
    }
    const size_t equals = line.find('=');
    if (equals == std::string_view::npos) continue;
    const std::string_view name = unquote(line.substr(0, equals)), value = trim(line.substr(equals + 1));
    if (section == "keyboard") {
      const int action = action_by_id(name);
      if (action < 0 || value.size() < 2 || value.front() != '[' || value.back() != ']') continue;
      auto& keys = c.keys[static_cast<size_t>(action)];
      given[static_cast<size_t>(action)] = true;
      keys = {};
      std::string_view list = value.substr(1, value.size() - 2);
      for (size_t slot = 0; slot < keys.size() && !list.empty();) {
        const size_t comma = list.find(',');
        if (const uint32_t key = key_by_id(unquote(list.substr(0, comma)))) keys[slot++] = key;
        list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
      }
    } else if (section == "gamepad") {
      const int action = action_by_id(name);
      if (action < 0 || !kRows[action].info.gamepad) continue;
      const auto id = std::ranges::find(kPadIds, unquote(value));
      if (id != std::end(kPadIds)) c.pad[static_cast<size_t>(action)] = static_cast<PadInput>(id - kPadIds);
      else if (unquote(value).empty()) c.pad[static_cast<size_t>(action)] = PadInput::None;
    } else if (section == "options") {
      if (name == "mouse_sensitivity") {
        const float v = std::strtof(std::string(value).c_str(), nullptr);
        if (v > 0) c.mouse_sensitivity = std::clamp(v, kMinSensitivity, kMaxSensitivity);
      }
      if (name == "invert_look") c.invert_look = value == "true";
      if (name == "swap_sticks") c.swap_sticks = value == "true";
      if (name == "sneak_toggle") c.sneak_toggle = value == "true";
    } else if (section == "mappings") {
      c.mappings[std::string(name)] = unquote(value);
    }
  }
  // An action the file does not know (it is from before it) does not take a key the player gave to another.
  for (size_t i = 0; i < given.size(); ++i)
    for (uint32_t& key : c.keys[i])
      for (size_t other = 0; other < given.size() && !given[i]; ++other)
        if (given[other] && std::ranges::find(c.keys[other], key) != c.keys[other].end()) key = 0;
  return c;
}

std::filesystem::path file_path(const char* override_path, const char* xdg_config_home, const char* home) {
  if (override_path != nullptr && *override_path != 0) return override_path;
  const std::filesystem::path base = xdg_config_home != nullptr && *xdg_config_home != 0
                                         ? std::filesystem::path(xdg_config_home)
                                         : std::filesystem::path(home != nullptr && *home != 0 ? home : ".") / ".config";
  return base / "legacyrecomp/controls.toml";
}

Controls load(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return defaults();
  return parse(std::string(std::istreambuf_iterator<char>(in), {}));
}

Result<void> save(const std::filesystem::path& file, const Controls& controls) {
  const std::string text = write(controls);
  return atomic_write(file, std::as_bytes(std::span(text.data(), text.size())));
}

}  // namespace lr::controls
