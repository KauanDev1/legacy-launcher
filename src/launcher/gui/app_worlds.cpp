// SPDX-License-Identifier: MIT
// The worlds window: the player's worlds, imported from files and copied to them (pipeline/worlds.h).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <utility>

#include "common/paths.h"
#include "imgui.h"
#include "launcher/gui/app.h"
#include "launcher/gui/theme.h"
#include "launcher/gui/widgets.h"
#include "pipeline/process.h"

namespace lr::gui {
namespace {

using theme::px;
using theme::rgb;

std::filesystem::path library(const std::filesystem::path& root) {
  return worlds::library_dir(DataPaths::from_root(root).user);
}

// "23/12/2026 20:28 · 5,9 MB"
std::string details(const worlds::World& w) {
  const auto at = std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::file_clock::to_sys(w.changed));
  const std::time_t t = std::chrono::system_clock::to_time_t(at);
  std::tm tm{};
  localtime_r(&t, &tm);
  char date[32], size[32];
  std::strftime(date, sizeof date, "%d/%m/%Y %H:%M", &tm);
  std::snprintf(size, sizeof size, "%.1f MB", static_cast<double>(w.bytes) / 1048576.0);
  std::string s = size;
  std::replace(s.begin(), s.end(), '.', ',');
  return std::string(date) + "  ·  " + s;
}

}  // namespace

// The desktop's file manager, on its own: it may stay open for as long as it likes.
bool App::open_folder(const std::filesystem::path& folder) {
  const auto opener = pipeline::find_program("xdg-open");
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  if (!opener || ec) return false;
  std::thread([program = *opener, path = folder.string()] { (void)pipeline::capture_output(program, {path}); }).detach();
  return true;
}

void App::show_worlds() {
  worlds_dialog_.open = true;
  worlds_ = worlds::list(library(settings_.root));
  worlds_status_.clear();
}

void App::import_world(const std::string& path) {
  const auto r = worlds::add(library(settings_.root), path);
  worlds_failed_ = !r;
  worlds_status_ = r ? "“" + r.value().name + "” foi importado." : r.error().message;
  worlds_ = worlds::list(library(settings_.root));
}

void App::copy_world(const std::string& path) {
  std::filesystem::path to = path;
  if (to.extension() != worlds::kCopyExtension) to += worlds::kCopyExtension;
  const auto r = worlds::save_copy(library(settings_.root), copied_world_, to);
  worlds_failed_ = !r;
  worlds_status_ = r ? "Cópia salva em " + to.filename().string() + "." : r.error().message;
}

ImTextureID App::world_texture(const worlds::World& world) {
  const auto it = world_textures_.find(world.folder);
  if (it != world_textures_.end()) return it->second;
  ImTextureID texture{};
  std::ifstream in(world.thumbnail, std::ios::binary);
  const std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (auto image = skins::decode_png(file); image && settings_.make_texture)
    texture = settings_.make_texture(brand::Image{image.value().width, image.value().height, std::move(image.value().rgba)});
  return world_textures_.emplace(world.folder, texture).first->second;
}

void App::draw_worlds() {
  if (!begin_dialog("Mundos##worlds", worlds_dialog_, px(820), px(630))) return;
  const auto& f = theme::fonts();
  const float inner = ImGui::GetContentRegionAvail().x, left = ImGui::GetCursorStartPos().x;
  const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
  const bool outside = ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                       !ImGui::IsMouseHoveringRect(at, ImVec2(at.x + size.x, at.y + size.y), false);
  const bool leave = outside || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  const bool can_browse = !browse_program_.empty() && !browse_running_;

  widgets::text(f.heading, rgb(theme::kText), "Mundos");
  widgets::text(f.small, rgb(theme::kMuted), "Importe mundos salvos do Xbox 360 ou cópias feitas aqui. No jogo eles aparecem em Jogar.");
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(6));

  const ImVec2 close = widgets::button_size("Concluir", nullptr);
  const float footer = ImGui::GetWindowHeight() - px(18) - close.y;
  const float list_h = footer - px(12) - ImGui::GetCursorPosY();
  ImGui::BeginChild("worlds", ImVec2(inner, list_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  const float width = inner - ImGui::GetStyle().ScrollbarSize;
  if (worlds_.empty()) {
    ImGui::SetCursorPosY(list_h * 0.5f - px(20));
    const char* none = "Nenhum mundo ainda. Crie um no jogo ou importe um arquivo.";
    ImGui::SetCursorPosX(std::max(0.0f, (width - f.strong->CalcTextSizeA(f.strong->FontSize, FLT_MAX, 0.0f, none).x) * 0.5f));
    widgets::text(f.strong, rgb(theme::kText), none);
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float row_h = px(68), art = px(48);
  const ImVec2 copy = widgets::button_size("Salvar cópia", f.label);
  for (const worlds::World& w : worlds_) {
    ImGui::PushID(w.folder.c_str());
    const ImVec2 p = ImGui::GetCursorScreenPos(), local = ImGui::GetCursorPos();
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + row_h), rgb(theme::colors().raised), px(10));
    const ImVec2 a(p.x + px(10), p.y + (row_h - art) * 0.5f);
    if (const ImTextureID texture = world_texture(w)) dl->AddImage(texture, a, ImVec2(a.x + art, a.y + art));
    else draw_block(dl, block_, a, art);
    const float text_x = local.x + art + px(24), room = width - art - px(24) - copy.x - px(24);
    ImGui::SetCursorPos(ImVec2(text_x, local.y + px(13)));
    widgets::text(f.strong, rgb(theme::kText), widgets::fit_text(f.strong, w.name.empty() ? "Sem nome" : w.name, room, false));
    ImGui::SetCursorPos(ImVec2(text_x, local.y + px(37)));
    widgets::text(f.small, rgb(theme::kMuted), details(w));
    ImGui::SetCursorPos(ImVec2(local.x + width - copy.x - px(10), local.y + (row_h - copy.y) * 0.5f));
    if (widgets::button("Salvar cópia", ImVec2(0, 0), widgets::ButtonKind::Ghost, can_browse, widgets::ButtonIcon::None, f.label)) {
      copied_world_ = w.folder;
      browse(Pick::WorldCopy, worlds::copy_name(w));
    }
    ImGui::SetCursorPos(local);
    ImGui::Dummy(ImVec2(width, row_h));
    ImGui::PopID();
  }
  ImGui::EndChild();

  ImGui::SetCursorPos(ImVec2(left, footer));
  if (widgets::button("Importar mundo", ImVec2(0, 0), widgets::ButtonKind::Primary, can_browse && !game_running_)) browse(Pick::World);
  if (game_running_) widgets::tooltip_for_last_item("Feche o jogo primeiro.");
  float after = ImGui::GetItemRectSize().x + px(12);
  ImGui::SetCursorPos(ImVec2(left + after, footer));
  if (widgets::button("Abrir pasta##worlds", ImVec2(0, 0), widgets::ButtonKind::Ghost)) {
    worlds_failed_ = !open_folder(library(settings_.root));
    worlds_status_ = worlds_failed_ ? "Não foi possível abrir a pasta (falta o xdg-open)." : "";
  }
  after += ImGui::GetItemRectSize().x + px(12);
  const std::string status = browse_program_.empty() ? "Instale o zenity ou o kdialog para escolher arquivos." : worlds_status_;
  if (!status.empty()) {
    ImGui::SetCursorPos(ImVec2(left + after, footer + px(9)));
    const std::string shown = widgets::fit_text(f.small, status, inner - after - close.x - px(12), false);
    widgets::text(f.small, rgb(worlds_failed_ || browse_program_.empty() ? theme::kError : theme::colors().accent), shown);
    if (shown != status) widgets::tooltip_for_last_item(status.c_str());
  }
  ImGui::SetCursorPos(ImVec2(left + inner - close.x, footer));
  if (widgets::button("Concluir##worlds", ImVec2(0, 0), widgets::ButtonKind::Secondary) || leave) worlds_dialog_.open = false;
  end_dialog(worlds_dialog_);
}

}  // namespace lr::gui
