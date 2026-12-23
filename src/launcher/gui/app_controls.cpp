// SPDX-License-Identifier: MIT
// App's "Controles" dialog: what each key, mouse button and gamepad button does (common/controls.h). Every change is saved
// at once; the game reads the file when it starts.
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

#include "imgui.h"
#include "launcher/gui/app.h"
#include "launcher/gui/theme.h"
#include "launcher/gui/widgets.h"

namespace lr::gui {
namespace {

using controls::Action;
using controls::PadInput;
using controls::PadStyle;
using theme::px;
using theme::rgb;

constexpr uint32_t kEsc = 41;

struct Group {
  const char* title;
  std::array<Action, 6> actions;
  size_t count;
};
constexpr Group kGroups[] = {
    {"Andar", {Action::Forward, Action::Back, Action::Left, Action::Right, Action::Jump, Action::Sneak}, 6},
    {"Menus", {Action::Inventory, Action::Craft, Action::QuickMove, Action::Pause, Action::Players}, 5},
    {"Jogar", {Action::Attack, Action::Use, Action::Drop, Action::PreviousItem, Action::NextItem, Action::Camera}, 6},
    {"Olhar sem o mouse", {Action::LookUp, Action::LookDown, Action::LookLeft, Action::LookRight}, 4},
    {"Direcional", {Action::DpadUp, Action::DpadDown, Action::DpadLeft, Action::DpadRight}, 4},
};

// An unknown gamepad's inputs, in the order they are asked for, with SDL's name for each.
struct SetupStep {
  const char* field;
  const char* what;
};
constexpr SetupStep kSetup[] = {
    {"a", "o botão de baixo (dos quatro da direita)"},
    {"b", "o botão da direita"},
    {"x", "o botão da esquerda"},
    {"y", "o botão de cima"},
    {"leftshoulder", "o botão superior esquerdo (L1)"},
    {"rightshoulder", "o botão superior direito (R1)"},
    {"lefttrigger", "o gatilho esquerdo (L2)"},
    {"righttrigger", "o gatilho direito (R2)"},
    {"back", "Select"},
    {"start", "Start"},
    {"leftstick", "o analógico esquerdo, para dentro (L3)"},
    {"rightstick", "o analógico direito, para dentro (R3)"},
    {"dpup", "o direcional para cima"},
    {"dpdown", "o direcional para baixo"},
    {"dpleft", "o direcional para a esquerda"},
    {"dpright", "o direcional para a direita"},
    {"leftx", "o analógico esquerdo para a direita"},
    {"lefty", "o analógico esquerdo para baixo"},
    {"rightx", "o analógico direito para a direita"},
    {"righty", "o analógico direito para baixo"},
};

// The end of an action's row: leaves it with nothing.
bool reset_button(Action action, float side, bool enabled) {
  const std::string id = std::string("##reset_") + controls::info(action).id;
  const bool clicked =
      widgets::button(id.c_str(), ImVec2(side, side), widgets::ButtonKind::Ghost, enabled, widgets::ButtonIcon::Reset);
  widgets::tooltip_for_last_item(enabled ? "Zerar: deixar esta ação vazia" : "Esta ação já está vazia");
  return clicked;
}

}  // namespace

void App::cleared(Action action) {
  stop_listening();
  controls_status_ = std::string("\"") + controls::info(action).name + "\" ficou vazio.";
  save_controls();
}

void App::show_controls(bool gamepad) {
  controls_dialog_.open = true;
  controls_gamepad_ = gamepad;
  page_tween_.position = 1.0f;
  controls_status_.clear();
  stop_listening();
}

void App::save_controls() {
  const auto r = controls::save(settings_.controls_file, controls_);
  controls_failed_ = !r;
  if (!r) controls_status_ = "Não foi possível salvar: " + r.error().message;
}

void App::stop_listening() { listening_ = false; }

std::string App::key_text(uint32_t key) const {
  if (key < 0x10000 && settings_.layout_name)
    if (std::string own = settings_.layout_name(key); !own.empty()) return own;
  return controls::key_name(key);
}

void App::key_pressed(uint32_t key) {
  if (!wants_key()) return;
  stop_listening();
  controls_status_.clear();
  controls_failed_ = false;
  // Esc cancels, except for the action that has it.
  if (key == kEsc && listen_action_ != Action::Pause) return;
  if (const auto lost = controls_.bind(listen_action_, listen_slot_, key))
    controls_status_ = key_text(key) + " saiu de \"" + controls::info(*lost).name + "\".";
  save_controls();
}

void App::pad_pressed(PadInput input) {
  if (!listening_ || !controls_gamepad_) return;
  stop_listening();
  controls_status_.clear();
  controls_failed_ = false;
  if (const auto other = controls_.bind(listen_action_, input))
    controls_status_ = std::string("Trocado com \"") + controls::info(*other).name + "\".";
  save_controls();
}

void App::pad_connected(const std::string& name, const std::string& guid, PadStyle style, bool known) {
  pad_ = Pad{name, guid, style, known};
  shown_style_ = style;
  setup_step_ = -1;
}

void App::pad_disconnected() {
  pad_.reset();
  setup_step_ = -1;
  if (controls_gamepad_) stop_listening();
}

void App::raw_input_pressed(const std::string& input) {
  if (setup_step_ < 0 || !pad_) return;
  if (!input.empty()) {
    // One input, one place; and a moment for the finger to go: some triggers are a button and an axis at once.
    constexpr double kPause = 0.4;
    if (std::ranges::find(setup_inputs_, input) != setup_inputs_.end() || ImGui::GetTime() - setup_time_ < kPause) return;
    setup_time_ = ImGui::GetTime();
  }
  setup_inputs_.push_back(input);
  if (++setup_step_ < static_cast<int>(std::size(kSetup))) return;
  std::string name = pad_->name;
  std::ranges::replace(name, ',', ' ');
  std::string mapping = pad_->guid + "," + name + ",";
  for (size_t i = 0; i < std::size(kSetup); ++i)
    if (!setup_inputs_[i].empty()) mapping += std::string(kSetup[i].field) + ":" + setup_inputs_[i] + ",";
  mapping += "platform:Linux,";
  controls_.mappings[pad_->guid] = mapping;
  setup_step_ = -1;
  save_controls();
  if (!controls_failed_) controls_status_ = "Controle configurado.";
  if (settings_.add_mapping) settings_.add_mapping(mapping);
}

void App::raw_axis_moved(int axis, bool positive, bool from_end) {
  if (setup_step_ < 0) return;
  const std::string_view field = kSetup[setup_step_].field;
  const std::string name = "a" + std::to_string(axis);
  if (field.ends_with('x') || field.ends_with('y')) {
    if (field.size() > 1) return raw_input_pressed(positive ? name : name + "~");  // a stick; ~: the other way round
  }
  raw_input_pressed(from_end ? name : (positive ? "+" : "-") + name);
}

void App::draw_controls() {
  if (!begin_dialog("Controles##controls", controls_dialog_, px(760))) return;
  const auto& f = theme::fonts();
  const float inner = ImGui::GetContentRegionAvail().x;

  // The two pages.
  for (const bool gamepad : {false, true}) {
    if (gamepad) ImGui::SameLine();
    const auto kind = gamepad == controls_gamepad_ ? widgets::ButtonKind::Primary : widgets::ButtonKind::Secondary;
    if (widgets::button(gamepad ? "Controle##page" : "Teclado e mouse##page", ImVec2(0, 0), kind) && gamepad != controls_gamepad_) {
      controls_gamepad_ = gamepad;
      controls_status_.clear();
      setup_step_ = -1;
      stop_listening();
      page_tween_ = {};
      page_tween_.step(true, 0.001f);
    }
  }
  if (page_tween_.moving()) page_tween_.step(true, ImGui::GetIO().DeltaTime);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));

  const float height = std::min(px(430), ImGui::GetMainViewport()->WorkSize.y - px(190));
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.2f + 0.8f * page_tween_.eased()));
  if (controls_gamepad_) draw_gamepad_page(height);
  else draw_keyboard_page(height);
  ImGui::PopStyleVar();

  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(2));
  if (widgets::button("Restaurar padrão##controls", ImVec2(0, 0), widgets::ButtonKind::Ghost)) {
    // Only this page's: the other device keeps what was chosen for it.
    const controls::Controls& fresh = controls::defaults();
    if (controls_gamepad_) {
      controls_.pad = fresh.pad;
      controls_.swap_sticks = fresh.swap_sticks;
    } else {
      controls_.keys = fresh.keys;
      controls_.mouse_sensitivity = fresh.mouse_sensitivity;
    }
    controls_.invert_look = fresh.invert_look;
    stop_listening();
    controls_status_ = "De volta ao padrão.";
    save_controls();
  }
  const float close_w = widgets::button_size("Concluir", nullptr).x, row_y = ImGui::GetItemRectMin().y;
  std::string status = controls_status_;
  if (status.empty() && game_running_) status = "Vale da próxima vez que o jogo abrir.";
  if (!status.empty()) {
    ImGui::SameLine(0.0f, px(12));
    const float room = inner - (ImGui::GetCursorScreenPos().x - ImGui::GetWindowPos().x - px(20)) - close_w - px(12);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(9));
    widgets::text(f.small, rgb(controls_failed_ ? theme::kError : theme::kMuted), widgets::fit_text(f.small, status, room, false));
  }
  ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x + px(20) + inner - close_w, row_y));
  const bool esc = !listening_ && setup_step_ < 0 && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  if (widgets::button("Concluir##controls", ImVec2(0, 0), widgets::ButtonKind::Primary) || esc) {
    controls_dialog_.open = false;
    setup_step_ = -1;
    stop_listening();
  }
  end_dialog(controls_dialog_);
}

void App::draw_keyboard_page(float height) {
  const auto& f = theme::fonts();
  ImGui::BeginChild("keys", ImVec2(0, height), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  const float slot_w = px(150), space = px(8), row_h = widgets::button_size("X", nullptr).y;
  const float end = ImGui::GetContentRegionAvail().x - px(12), right = end - row_h - space;  // the row's reset is last
  for (const Group& g : kGroups) {
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));
    widgets::text(f.strong, rgb(theme::kText), g.title);
    for (size_t i = 0; i < g.count; ++i) {
      const Action action = g.actions[i];
      const float y = ImGui::GetCursorPosY();
      ImGui::SetCursorPosY(y + (row_h - f.body->FontSize * ImGui::GetIO().FontGlobalScale) * 0.5f);
      widgets::text(f.body, rgb(theme::kSoftText), controls::info(action).name);
      for (int slot = 0; slot < controls::Controls::kKeysPerAction; ++slot) {
        ImGui::SetCursorPos(ImVec2(right - slot_w * static_cast<float>(2 - slot) - space * static_cast<float>(1 - slot), y));
        const uint32_t key = controls_.keys[static_cast<size_t>(action)][static_cast<size_t>(slot)];
        const bool here = listening_ && listen_action_ == action && listen_slot_ == slot;
        const std::string text = here ? "Aperte…" : key != 0 ? key_text(key) : "+";
        const std::string label = widgets::fit_text(f.strong, text, slot_w - px(20), false) + "##" + controls::info(action).id + std::to_string(slot);
        const auto kind = here ? widgets::ButtonKind::Primary : key != 0 ? widgets::ButtonKind::Secondary : widgets::ButtonKind::Ghost;
        if (widgets::button(label.c_str(), ImVec2(slot_w, 0), kind)) {
          listening_ = !here;
          listen_action_ = action;
          listen_slot_ = slot;
          controls_status_ = here ? "" : "Aperte uma tecla, um botão do mouse ou gire a roda. Esc cancela.";
          controls_failed_ = false;
        }
        if (key != 0 && !here) {
          widgets::tooltip_for_last_item("Clique para trocar; clique com o direito para deixar vazio");
          if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            controls_.bind(action, slot, 0);
            save_controls();
          }
        }
      }
      ImGui::SetCursorPos(ImVec2(end - row_h, y));
      const auto& keys = controls_.keys[static_cast<size_t>(action)];
      if (reset_button(action, row_h, std::ranges::any_of(keys, [](uint32_t key) { return key != 0; }))) {
        for (int slot = 0; slot < controls::Controls::kKeysPerAction; ++slot) controls_.bind(action, slot, 0);
        cleared(action);
      }
    }
  }
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));
  widgets::text(f.strong, rgb(theme::kText), "Mouse");
  widgets::text(f.body, rgb(theme::kSoftText), "Sensibilidade");
  ImGui::SameLine();
  ImGui::SetCursorPosX(right - slot_w * 2 - space);
  ImGui::SetNextItemWidth(slot_w * 2 + space);
  ImGui::SliderFloat("##sensitivity", &controls_.mouse_sensitivity, controls::kMinSensitivity, controls::kMaxSensitivity, "%.1fx",
                     ImGuiSliderFlags_AlwaysClamp);
  if (ImGui::IsItemDeactivatedAfterEdit()) save_controls();
  if (widgets::check("Inverter para cima e para baixo##mouse", controls_.invert_look)) save_controls();
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(2));
  widgets::text_wrapped(f.small, rgb(theme::kMuted),
                        "Nos menus do jogo o mouse move o ponteiro, o clique seleciona, a tecla do inventário e a de pausa fecham, e as "
                        "setas e o Enter sempre funcionam.");
  ImGui::EndChild();
}

void App::draw_pad_setup() {
  const auto& f = theme::fonts();
  if (setup_step_ < 0) {
    widgets::text_wrapped(f.body, rgb(theme::kSoftText),
                          "Este controle não está na lista de conhecidos. Configure uma vez, apertando cada botão quando for pedido, e ele "
                          "passa a funcionar.");
    if (widgets::button("Configurar controle", ImVec2(0, 0), widgets::ButtonKind::Primary)) {
      setup_step_ = 0;
      setup_inputs_.clear();
      controls_status_.clear();
    }
    return;
  }
  widgets::text(f.small, rgb(theme::kMuted),
                "Passo " + std::to_string(setup_step_ + 1) + " de " + std::to_string(std::size(kSetup)));
  widgets::text(f.heading, rgb(theme::kText), std::string("Aperte ") + kSetup[setup_step_].what);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));
  if (widgets::button("Meu controle não tem##setup", ImVec2(0, 0), widgets::ButtonKind::Secondary)) {
    raw_input_pressed({});
  }
  ImGui::SameLine();
  if (widgets::button("Cancelar##setup", ImVec2(0, 0), widgets::ButtonKind::Ghost)) setup_step_ = -1;
}

void App::draw_gamepad_page(float height) {
  const auto& f = theme::fonts();
  ImGui::BeginChild("pad", ImVec2(0, height), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  widgets::text(f.strong, rgb(theme::kText), pad_ ? pad_->name : "Nenhum controle conectado");
  if (!pad_) widgets::text(f.small, rgb(theme::kMuted), "Conecte um por cabo ou Bluetooth para trocar os botões. Funciona com ele ligado depois.");
  if (pad_ && !pad_->known) {
    draw_pad_setup();
    ImGui::EndChild();
    return;
  }
  // Whose names to show: the gamepad's own, unless the player prefers others.
  constexpr std::pair<PadStyle, const char*> kStyles[] = {
      {PadStyle::Xbox, "Xbox"}, {PadStyle::PlayStation, "PlayStation"}, {PadStyle::Generic, "Genérico"}};
  for (const auto& [style, name] : kStyles) {
    if (style != PadStyle::Xbox) ImGui::SameLine();
    const auto kind = style == shown_style_ ? widgets::ButtonKind::Primary : widgets::ButtonKind::Secondary;
    if (widgets::button((std::string(name) + "##style").c_str(), ImVec2(0, 0), kind, true, widgets::ButtonIcon::None, f.label))
      shown_style_ = style;
  }

  const float slot_w = px(270), row_h = widgets::button_size("X", nullptr).y;
  const float end = ImGui::GetContentRegionAvail().x - px(12), right = end - row_h - px(8);
  for (const Group& g : kGroups) {
    if (std::ranges::none_of(g.actions.begin(), g.actions.begin() + static_cast<std::ptrdiff_t>(g.count),
                             [](Action a) { return controls::info(a).gamepad; }))
      continue;
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));
    widgets::text(f.strong, rgb(theme::kText), g.title);
    for (size_t i = 0; i < g.count; ++i) {
      const Action action = g.actions[i];
      if (!controls::info(action).gamepad) continue;
      const float y = ImGui::GetCursorPosY();
      ImGui::SetCursorPosY(y + (row_h - f.body->FontSize * ImGui::GetIO().FontGlobalScale) * 0.5f);
      widgets::text(f.body, rgb(theme::kSoftText), controls::info(action).name);
      const PadInput input = controls_.pad[static_cast<size_t>(action)];
      const bool here = listening_ && listen_action_ == action;
      ImGui::SetCursorPos(ImVec2(right - slot_w, y));
      const std::string text = here ? "Aperte um botão…" : input == PadInput::None ? "+" : controls::pad_name(input, shown_style_);
      const std::string label = widgets::fit_text(f.strong, text, slot_w - px(56), false) + "##pad" + controls::info(action).id;
      if (widgets::button(label.c_str(), ImVec2(slot_w, 0), here ? widgets::ButtonKind::Primary : widgets::ButtonKind::Secondary,
                          pad_.has_value())) {
        listening_ = !here;
        listen_action_ = action;
        controls_status_ = here ? "" : "Aperte um botão ou gatilho do controle.";
        controls_failed_ = false;
      }
      if (input != PadInput::None && !here) {
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        widgets::pad_glyph(ImGui::GetWindowDrawList(), ImVec2(a.x + px(22), (a.y + b.y) * 0.5f), px(24), input, shown_style_);
      }
      if (!pad_) widgets::tooltip_for_last_item("Conecte um controle para trocar");
      ImGui::SetCursorPos(ImVec2(end - row_h, y));
      if (reset_button(action, row_h, input != PadInput::None)) {
        controls_.bind(action, PadInput::None);
        cleared(action);
      }
    }
  }
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));
  widgets::text(f.strong, rgb(theme::kText), "Analógicos");
  if (widgets::check("Trocar os analógicos: andar com o direito, olhar com o esquerdo", controls_.swap_sticks)) save_controls();
  if (widgets::check("Inverter para cima e para baixo##pad", controls_.invert_look)) save_controls();
  ImGui::EndChild();
}

}  // namespace lr::gui
