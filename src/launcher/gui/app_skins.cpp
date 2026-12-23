// SPDX-License-Identifier: MIT
// The skins window: the player's own skins, imported from PNG files (common/skins.h).
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

#include "common/paths.h"
#include "imgui.h"
#include "launcher/gui/app.h"
#include "launcher/gui/theme.h"
#include "launcher/gui/widgets.h"

namespace lr::gui {
namespace {

using theme::px;
using theme::rgb;

std::filesystem::path library(const std::filesystem::path& root) {
  return skins::library_dir(DataPaths::from_root(root).user);
}

void centred(ImFont* font, ImU32 color, const std::string& s, float left, float width) {
  const float fs = font->FontSize * ImGui::GetIO().FontGlobalScale;
  const float w = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, s.c_str()).x;
  ImGui::SetCursorPosX(std::round(left + std::max(0.0f, width - w) * 0.5f));
  widgets::text(font, color, s);
}

}  // namespace

void App::show_skins() {
  skins_dialog_.open = true;
  skins_ = skins::list(library(settings_.root));
  skins_status_.clear();
  skins_confirm_ = false;
}

void App::import_skin(const std::string& path) {
  const auto r = skins::add(library(settings_.root), path);
  skins_failed_ = !r;
  skins_status_ = r ? "“" + r.value().name + "” foi importada." : r.error().message;
  skins_ = skins::list(library(settings_.root));
}

// Made when first drawn; ids are never used twice, so what is kept stays right.
ImTextureID App::skin_texture(const skins::Skin& skin) {
  const auto it = skin_textures_.find(skin.id);
  if (it != skin_textures_.end()) return it->second;
  ImTextureID texture{};
  std::ifstream in(skin.png, std::ios::binary);
  const std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (const auto image = skins::from_png(file); image && settings_.make_texture) {
    skins::Image front = skins::front_view(image.value());
    texture = settings_.make_texture(brand::Image{front.width, front.height, std::move(front.rgba)});
  }
  return skin_textures_.emplace(skin.id, texture).first->second;
}

void App::draw_skins() {
  if (!begin_dialog("Skins##skins", skins_dialog_, px(820), px(630))) return;
  const auto& f = theme::fonts();
  const float inner = ImGui::GetContentRegionAvail().x, left = ImGui::GetCursorStartPos().x;
  const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
  const bool outside = ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                       !ImGui::IsMouseHoveringRect(at, ImVec2(at.x + size.x, at.y + size.y), false);
  const bool leave = outside || ImGui::IsKeyPressed(ImGuiKey_Escape, false);

  widgets::text(f.heading, rgb(theme::kText), "Skins");
  widgets::text(f.small, rgb(theme::kMuted),
                "No jogo: Ajuda e Opções > Alterar Skin, aba “Minhas Skins”. Mudanças valem na próxima vez que o jogo abrir.");
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(6));

  const ImVec2 close = widgets::button_size("Concluir", nullptr);
  const float footer = ImGui::GetWindowHeight() - px(18) - close.y;
  const float list_h = footer - px(12) - ImGui::GetCursorPosY();
  uint32_t removed = 0;
  ImGui::BeginChild("skins", ImVec2(inner, list_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  if (skins_.empty()) {
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::SetCursorPosY(list_h * 0.5f - px(30));
    centred(f.strong, rgb(theme::kText), "Nenhuma skin importada ainda.", 0.0f, width);
    centred(f.small, rgb(theme::kMuted), "Use “Importar skin” e escolha um PNG de 64x32 ou 64x64 pixels.", 0.0f, width);
  } else {
    constexpr int kColumns = 5;
    const float space = px(10);
    // The scrollbar's room is kept, so that the cards do not change size when it shows up.
    const float cell = std::floor((inner - ImGui::GetStyle().ScrollbarSize - space * (kColumns - 1)) / kColumns);
    const float art_w = px(64), art_h = px(128), button_h = widgets::button_size("X", f.label).y;
    const float card_h = px(12) + art_h + px(10) + px(20) + px(6) + button_h + px(8);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (size_t i = 0; i < skins_.size(); ++i) {
      const skins::Skin& skin = skins_[i];
      if (i % kColumns != 0) ImGui::SameLine(0.0f, space);
      ImGui::PushID(static_cast<int>(skin.id));
      ImGui::BeginGroup();
      const ImVec2 p = ImGui::GetCursorScreenPos(), local = ImGui::GetCursorPos();
      dl->AddRectFilled(p, ImVec2(p.x + cell, p.y + card_h), rgb(theme::colors().raised), px(10));
      const ImVec2 a(std::round(p.x + (cell - art_w) * 0.5f), p.y + px(12));
      if (const ImTextureID texture = skin_texture(skin)) dl->AddImage(texture, a, ImVec2(a.x + art_w, a.y + art_h));
      const std::string name = widgets::fit_text(f.small, skin.name, cell - px(16), false);
      ImGui::SetCursorPos(ImVec2(local.x, local.y + px(12) + art_h + px(10)));
      centred(f.small, rgb(theme::kText), name, local.x, cell);
      if (name != skin.name) widgets::tooltip_for_last_item(skin.name.c_str());
      const ImVec2 remove = widgets::button_size("Remover", f.label);
      ImGui::SetCursorPos(ImVec2(local.x + std::round((cell - remove.x) * 0.5f), local.y + card_h - button_h - px(8)));
      if (widgets::button("Remover", ImVec2(0, 0), widgets::ButtonKind::Ghost, true, widgets::ButtonIcon::None, f.label))
        removed = skin.id;
      ImGui::SetCursorPos(local);
      ImGui::Dummy(ImVec2(cell, card_h));
      ImGui::EndGroup();
      ImGui::PopID();
    }
  }
  ImGui::EndChild();

  if (removed != 0) {
    const auto r = skins::remove(library(settings_.root), removed);
    skins_failed_ = !r;
    skins_status_ = r ? "Skin removida." : r.error().message;
    skins_ = skins::list(library(settings_.root));
  }

  ImGui::SetCursorPos(ImVec2(left, footer));
  if (skins_.empty()) skins_confirm_ = false;
  if (skins_confirm_) {  // in place of the footer, so that nothing else is at hand
    const ImVec2 erase = widgets::button_size("Apagar todas", nullptr), cancel = widgets::button_size("Cancelar", nullptr);
    const std::string question = (skins_.size() == 1 ? std::string("Apagar a skin importada?")
                                                     : "Apagar as " + std::to_string(skins_.size()) + " skins?") +
                                 " Não dá para desfazer.";
    ImGui::SetCursorPos(ImVec2(left, footer + px(9)));
    widgets::text(f.strong, rgb(theme::kWarning), question);
    ImGui::SetCursorPos(ImVec2(left + inner - cancel.x - px(10) - erase.x, footer));
    const bool erased = widgets::button("Apagar todas##yes", ImVec2(0, 0), widgets::ButtonKind::Secondary);
    ImGui::SetCursorPos(ImVec2(left + inner - cancel.x, footer));
    const bool cancelled = widgets::button("Cancelar##no", ImVec2(0, 0), widgets::ButtonKind::Primary);
    if (erased) {
      const auto r = skins::remove_all(library(settings_.root));
      skins_failed_ = !r;
      skins_status_ = r ? "Todas as skins foram apagadas." : r.error().message;
      skins_ = skins::list(library(settings_.root));
    }
    if (erased || cancelled || leave) skins_confirm_ = false;
    end_dialog(skins_dialog_);
    return;
  }

  const bool can_browse = !browse_program_.empty();
  if (widgets::button("Importar skin", ImVec2(0, 0), widgets::ButtonKind::Primary, can_browse && !browse_running_))
    browse(Pick::Skin);
  float after = ImGui::GetItemRectSize().x + px(12);
  if (!skins_.empty()) {
    ImGui::SetCursorPos(ImVec2(left + after, footer));
    if (widgets::button("Apagar todas", ImVec2(0, 0), widgets::ButtonKind::Ghost, !browse_running_)) skins_confirm_ = true;
    after += ImGui::GetItemRectSize().x + px(12);
  }
  const float room = inner - after - close.x - px(12);
  const std::string status =
      can_browse ? skins_status_ : "Instale o zenity ou o kdialog para escolher o arquivo da skin.";
  if (!status.empty()) {
    ImGui::SetCursorPos(ImVec2(left + after, footer + px(9)));
    const bool failed = skins_failed_ || !can_browse;
    const std::string shown = widgets::fit_text(f.small, status, room, false);
    widgets::text(f.small, rgb(failed ? theme::kError : theme::colors().accent), shown);
    if (shown != status) widgets::tooltip_for_last_item(status.c_str());
  }

  ImGui::SetCursorPos(ImVec2(left + inner - close.x, footer));
  if (widgets::button("Concluir##skins", ImVec2(0, 0), widgets::ButtonKind::Secondary) || leave)
    skins_dialog_.open = false;
  end_dialog(skins_dialog_);
}

}  // namespace lr::gui
