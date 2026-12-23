// SPDX-License-Identifier: MIT
// App's "Gráficos" dialog: the game's picture and its performance display (common/graphics.h). Every change is saved at once;
// the game reads the file when it starts.
#include <algorithm>
#include <string>

#include "imgui.h"
#include "launcher/gui/app.h"
#include "launcher/gui/theme.h"
#include "launcher/gui/widgets.h"

namespace lr::gui {
namespace {

using graphics::Graphics;
using graphics::Preset;
using theme::px;
using theme::rgb;

// A row's name on the left; the control goes from the returned x on.
float row(const char* name, float control_height) {
  const float y = ImGui::GetCursorPosY();
  ImGui::SetCursorPosY(y + (control_height - ImGui::GetFontSize()) * 0.5f);
  widgets::text(theme::fonts().body, rgb(theme::kSoftText), name);
  const float x = ImGui::GetCursorStartPos().x + px(210);
  ImGui::SetCursorPos(ImVec2(x, y));
  return x;
}

constexpr float kChoiceWidth = 112;
// Of a whole row's controls: four choices.
float controls_width() { return px(kChoiceWidth) * 4 + ImGui::GetStyle().ItemSpacing.x * 3; }

struct Choice {
  int value;
  const char* name;
};
// Buttons side by side, the chosen one highlighted.
template <size_t N>
bool pick(const char* name, const Choice (&choices)[N], int& value) {
  row(name, widgets::button_size("X", nullptr).y);
  bool changed = false;
  for (const Choice& c : choices) {
    if (&c != choices) ImGui::SameLine();
    const auto kind = c.value == value ? widgets::ButtonKind::Primary : widgets::ButtonKind::Secondary;
    if (widgets::button((std::string(c.name) + "##" + name).c_str(), ImVec2(px(kChoiceWidth), 0), kind) && c.value != value) {
      value = c.value;
      changed = true;
    }
  }
  return changed;
}

// Returns true once the slider is let go.
bool slide(const char* name, int& value, int low, int high) {
  row(name, ImGui::GetFrameHeight());
  ImGui::SetNextItemWidth(controls_width());
  ImGui::SliderInt((std::string("##") + name).c_str(), &value, low, high, "%d%%", ImGuiSliderFlags_AlwaysClamp);
  return ImGui::IsItemDeactivatedAfterEdit();
}

}  // namespace

void App::save_graphics() {
  const auto r = graphics::save(settings_.graphics_file, graphics_);
  graphics_error_ = r ? std::string() : "Não foi possível salvar: " + r.error().message;
}

void App::draw_graphics() {
  if (!begin_dialog("Gráficos##graphics", graphics_dialog_, px(760))) return;
  const auto& f = theme::fonts();
  const float inner = ImGui::GetContentRegionAvail().x;
  bool changed = false;

  // The presets, in a menu.
  const Preset current = graphics_.preset();
  const bool menu_open = ImGui::IsPopupOpen("presets");  // Esc closes it first
  row("Pré-definição", widgets::button_size("X", nullptr).y);
  widgets::dropdown("presets", graphics::name(current), controls_width());
  const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  if (widgets::begin_menu("presets", a, b, b.x - a.x, false)) {
    for (int i = 0; i < graphics::kPresets; ++i) {
      const auto preset = static_cast<Preset>(i);
      if (widgets::menu_item(graphics::name(preset), graphics::description(preset), preset == current)) {
        graphics_.apply(preset);
        changed = true;
      }
    }
    widgets::end_menu();
  }
  ImGui::SetCursorPosX(px(210) + ImGui::GetCursorStartPos().x);
  widgets::text(f.small, rgb(theme::kMuted), graphics::description(current));
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(2));

  const float height = std::min(px(410), ImGui::GetMainViewport()->WorkSize.y - px(210));
  ImGui::BeginChild("settings", ImVec2(0, height), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  widgets::text(f.strong, rgb(theme::kText), "Desempenho");
  changed |= pick("Quadros por segundo", {{60, "60 fps"}, {120, "120 fps"}}, graphics_.fps);
  widgets::tooltip_for_last_item("O jogo original roda a 60. Com 120, o computador precisa dar conta do dobro.");
  changed |= pick("Resolução interna", {{720, "720p"}, {1080, "1080p"}, {1440, "1440p"}, {2160, "4K"}}, graphics_.resolution);
  widgets::tooltip_for_last_item("O tamanho em que o jogo é desenhado, antes de caber na janela");
  if (graphics_.resolution > 720)
    widgets::text(f.small, rgb(theme::kWarning), "Pesado para placas de vídeo integradas: se o jogo ficar lento, diminua.");
  changed |= widgets::check("Sincronizar com o monitor (VSync)", graphics_.vsync);
  widgets::tooltip_for_last_item("Evita cortes na imagem. Desligado, o jogo responde um pouco antes.");
  changed |= widgets::check("Abrir em tela cheia (F11 troca durante o jogo)", graphics_.fullscreen);

  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(6));
  widgets::text(f.strong, rgb(theme::kText), "Imagem");
  changed |= widgets::check("Suavizar serrilhado", graphics_.antialias);
  changed |= widgets::check("Pixels com borda dura ao ampliar", graphics_.sharp_pixels);
  widgets::tooltip_for_last_item("Quando a janela é maior que a resolução interna");
  changed |= slide("Nitidez", graphics_.sharpen, 0, 100);
  changed |= slide("Brilho", graphics_.brightness, graphics::kMinColor, graphics::kMaxColor);
  changed |= slide("Contraste", graphics_.contrast, graphics::kMinColor, graphics::kMaxColor);
  changed |= slide("Cores", graphics_.saturation, graphics::kMinColor, graphics::kMaxColor);

  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(6));
  widgets::text(f.strong, rgb(theme::kText), "Mostrar FPS e uso do computador");
  changed |= widgets::check("Mostrar no canto superior esquerdo (F3 mostra e esconde)", graphics_.overlay.show);
  ImGui::BeginDisabled(!graphics_.overlay.show);
  const float left = ImGui::GetCursorPosX(), top = ImGui::GetCursorPosY();
  const float line = ImGui::GetFrameHeightWithSpacing();
  constexpr int kRows = (graphics::kItems + 1) / 2;
  for (int i = 0; i < graphics::kItems; ++i) {
    ImGui::SetCursorPos(ImVec2(left + px(24) + static_cast<float>(i / kRows) * px(320), top + static_cast<float>(i % kRows) * line));
    changed |= widgets::check(graphics::info(static_cast<graphics::Item>(i)).name, graphics_.overlay.items[static_cast<size_t>(i)]);
  }
  ImGui::EndDisabled();
  ImGui::SetCursorPos(ImVec2(left, top + kRows * line));
  ImGui::Dummy(ImVec2(1, px(2)));
  ImGui::EndChild();

  if (changed) save_graphics();
  const float close_w = widgets::button_size("Concluir", nullptr).x, y = ImGui::GetCursorPosY() + px(2);
  const std::string status = !graphics_error_.empty() ? graphics_error_
                             : game_running_          ? "Vale da próxima vez que o jogo abrir."
                                                      : "";
  if (!status.empty()) {
    ImGui::SetCursorPosY(y + px(9));
    widgets::text(f.small, rgb(graphics_error_.empty() ? theme::kMuted : theme::kError),
                  widgets::fit_text(f.small, status, inner - close_w - px(12), false));
  }
  ImGui::SetCursorPos(ImVec2(ImGui::GetCursorStartPos().x + inner - close_w, y));
  if (widgets::button("Concluir##graphics", ImVec2(0, 0), widgets::ButtonKind::Primary) ||
      (!menu_open && ImGui::IsKeyPressed(ImGuiKey_Escape, false)))
    graphics_dialog_.open = false;
  end_dialog(graphics_dialog_);
}

}  // namespace lr::gui
