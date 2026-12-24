// SPDX-License-Identifier: MIT
#include "launcher/gui/app.h"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <span>
#include <utility>

#include "common/log.h"
#include "common/paths.h"
#include "common/player.h"
#include "imgui.h"
#include "launcher/gui/theme.h"
#include "launcher/gui/widgets.h"
#include "pipeline/game_exit.h"
#include "pipeline/pipeline.h"
#include "pipeline/process.h"
#include "pipeline/stages/build_stage.h"
#include "pipeline/state.h"

namespace lr::gui {
namespace {

using theme::px;
using theme::rgb;

constexpr size_t kMaxLogLines = 2000;
constexpr pipeline::StageId kAllStages[] = {
    pipeline::StageId::Doctor,  pipeline::StageId::Extract,   pipeline::StageId::Verify, pipeline::StageId::Patch,
    pipeline::StageId::Analyse, pipeline::StageId::Recompile, pipeline::StageId::Build};

std::string trim(std::string s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
  return s;
}

std::string home_relative(const std::filesystem::path& p) { return abbreviate_home(p, std::getenv("HOME")); }

// The end of a text file.
std::vector<std::string> last_lines(const std::filesystem::path& file, size_t count) {
  std::ifstream in(file);
  std::deque<std::string> lines;
  for (std::string line; std::getline(in, line);) {
    lines.push_back(std::move(line));
    if (lines.size() > count) lines.pop_front();
  }
  return {lines.begin(), lines.end()};
}

// `color` times the opacity of the dialog being drawn.
ImU32 faded(ImU32 color) { return ImGui::GetColorU32(color, 1.0f); }

// Vertical gap between the window's regions (bigger than ItemSpacing, which applies inside cards).
float region_gap() { return px(16); }

// Moves the cursor so the next item starts `gap` below the previous one (instead of ItemSpacing.y).
void vertical_gap(float gap) { ImGui::SetCursorPosY(ImGui::GetCursorPosY() + gap - ImGui::GetStyle().ItemSpacing.y); }

}  // namespace

App::App(Settings settings) : settings_(std::move(settings)) {
  for (auto id : kAllStages) stages_.emplace_back(id);
  std::snprintf(iso_buf_.data(), iso_buf_.size(), "%s", settings_.iso.c_str());
  if (pipeline::find_program("zenity")) browse_program_ = "zenity";
  else if (pipeline::find_program("kdialog")) browse_program_ = "kdialog";
  // Non-reentrant by contract: lr::log holds its mutex while calling the sink, so only push to the queue.
  log::set_sink([this](log::Level level, std::string_view msg) {
    std::string line = level == log::Level::Error ? "[ERROR] " : level == log::Level::Warn ? "[WARN] " : "";
    line += msg;
    log_queue_.on_log(line);
  });
  block_ = brand::load_block(settings_.brand_file);
  palette_from_ = palette_to_ = brand::palette(block_);
  theme::set_palette(palette_to_);
  if (settings_.set_icon) settings_.set_icon(brand::block_image(block_));
  if (settings_.customize) show_settings(SettingsTab::Customize);
  controls_ = controls::load(settings_.controls_file);
  if (settings_.edit_controls) show_controls(false);
  graphics_ = graphics::load(settings_.graphics_file);
  if (settings_.edit_graphics) show_settings(SettingsTab::Graphics);
  if (settings_.edit_skins) show_skins();
  if (settings_.edit_worlds) show_worlds();
  saved_nick_ = player::load_nick(DataPaths::from_root(settings_.root).user);
  if (settings_.edit_nick) show_nick();
  refresh_from_disk();
}

App::~App() {
  if (sink_) sink_->cancel();
  if (worker_.joinable()) worker_.join();
  if (game_thread_.joinable()) game_thread_.join();
  if (browse_thread_.joinable()) browse_thread_.join();
  log::set_sink({});
}

bool App::animating() const {
  if (installing() || ImGui::GetIO().WantTextInput || widgets::moving() || log_tween_.moving() || palette_tween_.moving() ||
      page_tween_.moving() || settings_dialog_.tween.moving() ||
      settings_dialog_.open != (settings_dialog_.tween.position == 1.0f) || skins_dialog_.tween.moving() ||
      skins_dialog_.open != (skins_dialog_.tween.position == 1.0f) || worlds_dialog_.tween.moving() ||
      worlds_dialog_.open != (worlds_dialog_.tween.position == 1.0f) || nick_dialog_.tween.moving() ||
      nick_dialog_.open != (nick_dialog_.tween.position == 1.0f))
    return true;
  return std::any_of(stages_.begin(), stages_.end(), [](const StageRow& r) {
    return r.state == StageState::Running && r.shown != r.fraction;
  });
}

bool App::has_news() {
  if (!log_queue_.empty() || (sink_ && !sink_->empty()) || (game_sink_ && !game_sink_->empty())) return true;
  std::lock_guard lock(browse_mutex_);
  return browse_result_.has_value();
}

void App::refresh_from_disk() {
  const DataPaths p = DataPaths::from_root(settings_.root);
  auto store = pipeline::StateStore::load(p.state_file);
  build_ready_ = false;
  sound_ready_ = pipeline::has_ffmpeg_headers();
  if (!store) {
    add_log("[ERROR] state.toml ilegível: " + store.error().message);
    return;
  }
  for (auto& row : stages_) {
    if (row.state != StageState::Pending) continue;
    if (store.value().complete_fingerprint(row.id)) {
      // Completed by an earlier run (this session or a previous one).
      row.state = StageState::Done;
      row.fraction = 1.0f;
      row.cancelled = false;
      row.message.clear();
    }
  }
  build_ready_ = store.value().complete_fingerprint(pipeline::StageId::Build).has_value() &&
                 ::access((p.bin / "legacyrecomp-game").c_str(), X_OK) == 0;
}

void App::set_iso(const std::string& path) {
  std::snprintf(iso_buf_.data(), iso_buf_.size(), "%s", path.c_str());
  editing_path_ = false;  // a dropped/browsed file replaces a path being typed
}

void App::add_log(std::string line) {
  const LogTone tone = classify_log_line(line);
  log_.push_back({std::move(line), tone});
  while (log_.size() > kMaxLogLines) log_.pop_front();
  log_scroll_ = true;
}

void App::start_install() {
  if (installing()) return;
  if (worker_.joinable()) worker_.join();
  install_error_.reset();
  game_error_.reset();
  install_status_.clear();
  install_done_ = false;
  editing_path_ = false;
  for (auto& row : stages_) row = StageRow(row.id);
  sink_ = std::make_unique<QueueSink>();
  pipeline::Options opts;
  opts.iso = has_iso() ? std::filesystem::path(iso_buf_.data()) : std::filesystem::path();
  opts.root = settings_.root;
  QueueSink* sink = sink_.get();
  // `opts` is moved into the closure, which lives as long as the thread: run() keeps references to it.
  worker_ = std::thread([sink, opts = std::move(opts)]() {
    auto r = pipeline::run(opts, *sink);
    sink->post_finished(r ? std::nullopt : std::optional<Error>(r.error()));
  });
}

void App::handle_progress(const pipeline::Progress& p) {
  for (auto& row : stages_) {
    if (row.id != p.stage) continue;
    if (p.message == "cached") {
      row.state = StageState::Cached;
      row.fraction = 1.0f;
      row.message.clear();
    } else if (p.message == "done" && p.fraction >= 1.0f) {
      row.state = StageState::Done;
      row.fraction = 1.0f;
      row.message.clear();
    } else {
      if (row.state != StageState::Running) {
        row.shown = 0.0f;
        scroll_to_stage_ = static_cast<int>(&row - stages_.data());
      }
      row.state = StageState::Running;
      row.fraction = p.fraction;
      row.message = stage_message(row.id, p.message);
    }
  }
}

void App::handle_finished(const std::optional<Error>& error) {
  install_done_ = true;
  if (error) {
    const bool cancelled = error->code == ErrorCode::Cancelled;
    for (auto& row : stages_)
      if (row.state == StageState::Running) {
        if (!cancelled) scroll_to_stage_ = static_cast<int>(&row - stages_.data());
        row.state = cancelled ? StageState::Pending : StageState::Error;
        row.cancelled = cancelled;
        row.message.clear();  // the state label says "Cancelada" / "Falhou"
      }
    if (cancelled) {
      install_status_ = "Instalação cancelada; as etapas concluídas ficam em cache.";
    } else {
      install_error_ = error;
      install_status_.clear();
      add_log("[ERROR] " + error->message);
      if (!error->hint.empty()) add_log("Dica: " + error->hint);
      log_open_ = true;
    }
  } else {
    install_status_ = "Instalação concluída.";
  }
  refresh_from_disk();
}

void App::pump_events() {
  for (auto& e : log_queue_.drain()) add_log(e.text);
  if (sink_) {
    for (auto& e : sink_->drain()) {
      switch (e.kind) {
        case QueueSink::Event::Progress: handle_progress(e.progress); break;
        case QueueSink::Event::Log: add_log(std::move(e.text)); break;
        case QueueSink::Event::Finished: handle_finished(e.error); break;
      }
    }
  }
  if (install_done_ && worker_.joinable()) worker_.join();
  if (game_sink_) {
    for (auto& e : game_sink_->drain()) {
      if (e.kind == QueueSink::Event::Log) {
        add_log(e.text);
      } else if (e.kind == QueueSink::Event::Finished) {
        game_running_ = false;
        game_status_ = exit_caption(game_exit_code_);
        if (e.error) {
          game_error_ = e.error;
          game_status_.clear();
          add_log("[ERROR] " + e.error->message);
        }
      }
    }
    if (!game_running_ && game_thread_.joinable()) game_thread_.join();
  }
  {
    std::lock_guard lock(browse_mutex_);
    if (browse_result_) {
      switch (picking_) {
        case Pick::Iso: set_iso(*browse_result_); break;
        case Pick::Skin: import_skin(*browse_result_); break;
        case Pick::World: import_world(*browse_result_); break;
        case Pick::WorldCopy: copy_world(*browse_result_); break;
      }
      browse_result_.reset();
    }
    if (!browse_running_ && browse_thread_.joinable()) browse_thread_.join();
  }
}

void App::browse(Pick pick, const std::string& name) {
  if (browse_running_ || browse_program_.empty()) return;
  if (browse_thread_.joinable()) browse_thread_.join();
  browse_running_ = true;
  picking_ = pick;
  std::string program = browse_program_;
  const char* home = std::getenv("HOME");
  const std::string suggested = (home ? std::string(home) + "/" : std::string()) + name;
  browse_thread_ = std::thread([this, program, pick, suggested] {
    const bool zenity = program == "zenity";
    // A console's saves have any name: no filter for them.
    const std::string filter = pick == Pick::Skin ? "*.png *.PNG" : pick == Pick::Iso ? "*.iso" : "";
    std::vector<std::string> args;
    if (pick == Pick::WorldCopy) {
      args = zenity ? std::vector<std::string>{"--file-selection", "--save", "--filename=" + suggested}
                    : std::vector<std::string>{"--getsavefilename", suggested};
    } else {
      args = zenity ? std::vector<std::string>{"--file-selection"} : std::vector<std::string>{"--getopenfilename", "."};
      if (!filter.empty()) args.push_back(zenity ? "--file-filter=" + filter : filter);
    }
    auto out = pipeline::capture_output(program, args);  // non-zero exit = dialog cancelled
    std::lock_guard lock(browse_mutex_);
    if (out && !trim(out.value()).empty()) browse_result_ = trim(out.value());
    browse_running_ = false;
  });
}

void App::play() {
  if (game_running_) return;
  if (game_thread_.joinable()) game_thread_.join();
  install_error_.reset();
  game_error_.reset();
  game_status_ = "Jogo em execução…";
  game_running_ = true;
  game_sink_ = std::make_unique<QueueSink>();
  QueueSink* sink = game_sink_.get();
  pipeline::Options opts;
  opts.root = settings_.root;
  game_exit_code_ = 0;
  game_thread_ = std::thread([this, sink, opts = std::move(opts)]() {
    const auto log = pipeline::game_log_file(pipeline::data_root(opts));
    auto r = pipeline::launch(opts, std::span<const std::string>{}, log);
    if (r) game_exit_code_ = r.value();
    if (r && r.value() != 0)
      for (const std::string& line : last_lines(log, 12)) sink->on_log(line);
    if (r && r.value() != 0)
      sink->on_log(pipeline::describe_game_exit(r.value(), pipeline::game_trace_file(pipeline::data_root(opts)),
                                                pipeline::ExitTextLanguage::Portuguese));
    else if (r)
      sink->on_log("O jogo terminou normalmente.");
    sink->post_finished(r ? std::nullopt : std::optional<Error>(r.error()));
  });
}

void App::choose(int block) {
  if (block == block_) return;
  block_ = block;
  palette_from_ = theme::colors();
  palette_to_ = brand::palette(block_);
  palette_tween_ = {};
  palette_tween_.step(true, 0.001f);
  brand_status_.clear();
  brand_failed_ = false;
  if (settings_.set_icon) settings_.set_icon(brand::block_image(block_));
  auto r = brand::save_block(settings_.brand_file, block_);
  if (r && brand::shortcut_installed(settings_.data_home))
    r = brand::install_shortcut(settings_.data_home, settings_.executable, block_);
  if (!r) {
    brand_failed_ = true;
    brand_status_ = "Não foi possível salvar: " + r.error().message;
    add_log("[ERROR] " + r.error().message);
  }
}

void App::draw_block(ImDrawList* dl, int block, ImVec2 p, float size, ImU32 tint) {
  if (!settings_.make_texture) return;
  auto it = block_textures_.find(block);
  if (it == block_textures_.end())
    it = block_textures_.emplace(block, settings_.make_texture(brand::block_image(block))).first;
  p = ImVec2(std::round(p.x), std::round(p.y));
  dl->AddImage(it->second, p, ImVec2(p.x + size, p.y + size), ImVec2(0, 0), ImVec2(1, 1), faded(tint));
}

void App::draw_wordmark(ImDrawList* dl, int block, bool on_dark, ImVec2 p, float height) {
  if (!settings_.make_texture) return;
  const int key = block * 2 + (on_dark ? 1 : 0);
  auto it = wordmark_textures_.find(key);
  if (it == wordmark_textures_.end())
    it = wordmark_textures_.emplace(key, settings_.make_texture(brand::wordmark_image(block, on_dark))).first;
  p = ImVec2(std::round(p.x), std::round(p.y));
  dl->AddImage(it->second, p, ImVec2(p.x + height * brand::kWordmarkWidth / brand::kWordmarkHeight, p.y + height),
               ImVec2(0, 0), ImVec2(1, 1), faded(IM_COL32_WHITE));
}

bool App::begin_dialog(const char* title, Dialog& d, float width, float height) {
  if (d.open && d.tween.position == 0.0f) ImGui::OpenPopup(title);
  d.tween.step(d.open, ImGui::GetIO().DeltaTime);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  width = std::min(width, vp->WorkSize.x - px(40));
  height = std::min(height, vp->WorkSize.y - px(24));
  const float t = d.tween.eased();
  ImVec2 center = vp->GetCenter();
  center.y += px(14) * (1.0f - t);
  ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(width, height), ImVec2(width, height));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(20), px(18)));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, px(12));
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, std::max(t, 0.01f));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::vec(theme::colors().surface));
  if (ImGui::BeginPopupModal(title, nullptr,
                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_AlwaysAutoResize))
    return true;
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);
  return false;
}

void App::end_dialog(Dialog& d) {
  if (!d.open && d.tween.position == 0.0f) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);
}

void App::show_settings(SettingsTab tab) {
  settings_dialog_.open = true;
  if (tab == settings_tab_) return;
  settings_tab_ = tab;
  if (tab == SettingsTab::Controls) controls_gamepad_ = pad_.has_value();
  setup_step_ = -1;
  stop_listening();
  controls_status_.clear();
  page_tween_ = {};
  page_tween_.step(true, 0.001f);
}

void App::draw_settings() {
  if (!begin_dialog("Configurações##settings", settings_dialog_, px(820), px(630))) return;
  const float inner = ImGui::GetContentRegionAvail().x, left = ImGui::GetCursorStartPos().x;
  // Esc or a click outside closes the menu, or leaves the key or the gamepad being set up, before the dialog.
  const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
  const bool outside = ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                       !ImGui::IsMouseHoveringRect(at, ImVec2(at.x + size.x, at.y + size.y), false);
  const bool leave = !ImGui::IsPopupOpen("presets") && !listening_ && setup_step_ < 0 &&
                     (outside || ImGui::IsKeyPressed(ImGuiKey_Escape, false));

  // The tabs, in the middle.
  constexpr std::pair<SettingsTab, const char*> kTabs[] = {
      {SettingsTab::Graphics, "Gráficos"}, {SettingsTab::Controls, "Controles"}, {SettingsTab::Customize, "Personalização"}};
  const float tab_w = std::min(px(170), inner / 3), top = ImGui::GetCursorPosY();
  float x = left + (inner - tab_w * 3) * 0.5f;
  for (const auto& [tab, name] : kTabs) {
    ImGui::SetCursorPos(ImVec2(x, top));
    if (widgets::tab(name, tab_w, tab == settings_tab_)) show_settings(tab);
    x += tab_w;
  }
  const ImVec2 line(std::round(ImGui::GetWindowPos().x + left), std::round(ImGui::GetItemRectMax().y));
  ImGui::GetWindowDrawList()->AddRectFilled(line, ImVec2(line.x + inner, line.y + std::max(1.0f, px(1))),
                                            faded(rgb(theme::colors().border_hover)));
  ImGui::SetCursorPosX(left);
  vertical_gap(px(14));

  const ImVec2 close = widgets::button_size("Concluir", nullptr);
  const float footer = ImGui::GetWindowHeight() - px(18) - close.y, room = inner - close.x - px(12);
  if (page_tween_.moving()) page_tween_.step(true, ImGui::GetIO().DeltaTime);
  const float shown = page_tween_.position == 0.0f ? 1.0f : page_tween_.eased();
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.2f + 0.8f * shown));
  switch (settings_tab_) {
    case SettingsTab::Graphics: draw_graphics(footer, room); break;
    case SettingsTab::Controls: draw_controls(footer, room); break;
    case SettingsTab::Customize: draw_customize(footer, room); break;
  }
  ImGui::PopStyleVar();

  ImGui::SetCursorPos(ImVec2(left + inner - close.x, footer));
  if (widgets::button("Concluir##settings", ImVec2(0, 0), widgets::ButtonKind::Primary) || leave) {
    settings_dialog_.open = false;
    setup_step_ = -1;
    stop_listening();
  }
  end_dialog(settings_dialog_);
}

void App::draw_customize(float footer, float room) {
  {
    const auto& f = theme::fonts();
    const auto blocks = brand::blocks();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float inner = ImGui::GetContentRegionAvail().x;

    // How it looks, over a colour that suits the block.
    {
      const brand::Block& b = blocks[static_cast<size_t>(block_)];
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float h = px(128), block = px(80), name_h = px(brand::kWordmarkHeight * 3);
      const float name_w = name_h * brand::kWordmarkWidth / brand::kWordmarkHeight, gap = px(24);
      dl->AddRectFilled(p, ImVec2(p.x + inner, p.y + h), rgb(b.background), px(10));
      const float x = p.x + (inner - block - gap - name_w) * 0.5f;
      draw_block(dl, block_, ImVec2(x, p.y + (h - block) * 0.5f), block);
      draw_wordmark(dl, block_, false, ImVec2(x + block + gap, p.y + (h - name_h) * 0.5f), name_h);
      ImGui::Dummy(ImVec2(inner, h));
    }

    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));
    widgets::text(f.strong, rgb(theme::kText), "Bloco");
    constexpr int kColumns = 9;
    const float space = px(8), cell = std::floor((inner - space * (kColumns - 1)) / kColumns), art = px(56);
    const float cell_h = art + px(34);
    for (size_t i = 0; i < blocks.size(); ++i) {
      if (i % kColumns != 0) ImGui::SameLine(0.0f, space);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::InvisibleButton("##block", ImVec2(cell, cell_h))) choose(static_cast<int>(i));
      ImGui::PopID();
      const bool selected = static_cast<int>(i) == block_, hovered = ImGui::IsItemHovered();
      if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      const ImVec2 end(p.x + cell, p.y + cell_h);
      if (selected || hovered) dl->AddRectFilled(p, end, rgb(selected ? theme::colors().raised_pressed : theme::colors().raised), px(8));
      if (selected) dl->AddRect(p, end, rgb(theme::colors().accent), px(8), ImDrawFlags_None, px(2));
      draw_block(dl, static_cast<int>(i), ImVec2(p.x + (cell - art) * 0.5f, p.y + px(8)), art);
      const std::string name = widgets::fit_text(f.small, blocks[i].name, cell - px(8), false);
      const float fs = f.small->FontSize * ImGui::GetIO().FontGlobalScale;
      const float w = f.small->CalcTextSizeA(fs, FLT_MAX, 0.0f, name.c_str()).x;
      dl->AddText(f.small, fs, ImVec2(std::round(p.x + (cell - w) * 0.5f), std::round(p.y + px(11) + art)),
                  rgb(selected ? theme::kText : theme::kMuted), name.c_str());
      if (name != blocks[i].name) widgets::tooltip_for_last_item(blocks[i].name);
    }

    ImGui::SetCursorPosY(footer);
    const bool installed = brand::shortcut_installed(settings_.data_home);
    if (widgets::button(installed ? "Atualizar atalho no menu##shortcut" : "Criar atalho no menu##shortcut", ImVec2(0, 0),
                        widgets::ButtonKind::Secondary)) {
      const auto r = brand::install_shortcut(settings_.data_home, settings_.executable, block_);
      brand_failed_ = !r;
      brand_status_ = r ? "O LegacyRecomp está no menu de aplicativos." : "Não foi possível criar o atalho: " + r.error().message;
    }
    if (!brand_status_.empty()) {
      ImGui::SameLine(0.0f, px(12));
      room -= ImGui::GetCursorPosX() - ImGui::GetCursorStartPos().x;
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(9));
      widgets::text(f.small, rgb(brand_failed_ ? theme::kError : theme::colors().accent), widgets::fit_text(f.small, brand_status_, room, false));
    }
  }
}

void App::draw_header() {
  const auto& f = theme::fonts();
  const ImVec2 top = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const float mark = px(64), name_h = px(brand::kWordmarkHeight * 2);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  draw_block(dl, block_, top, mark);
  draw_wordmark(dl, block_, true, ImVec2(top.x + mark + px(16), top.y + px(5)), name_h);

  ImGui::SetCursorScreenPos(ImVec2(top.x + mark + px(16), top.y + px(5) + name_h + px(7)));
  ImGui::BeginGroup();
  widgets::text(f.small, rgb(theme::kMuted), "Minecraft: Xbox 360 Edition · nativo no Linux");
  ImGui::EndGroup();
  const float title_end = ImGui::GetItemRectMax().x;
  const float header_h = std::max(mark, ImGui::GetItemRectMax().y - top.y);

  const StatusPill pill =
      derive_status(installing(), (install_error_ && install_error_->code != ErrorCode::Cancelled) || game_error_,
                    build_ready_);
  const ImVec2 ps = widgets::status_pill_size(pill);
  widgets::status_pill(pill, ImVec2(top.x + width - ps.x, top.y + (header_h - ps.y) * 0.5f));
  // The gear, square: the settings, where they were left.
  const float side = widgets::button_size("X", f.strong).y;
  ImGui::SetCursorScreenPos(ImVec2(top.x + width - ps.x - side - px(12), top.y + (header_h - side) * 0.5f));
  if (widgets::button("##options", ImVec2(side, side), widgets::ButtonKind::Secondary, true, widgets::ButtonIcon::Gear))
    show_settings(settings_tab_);
  widgets::tooltip_for_last_item("Configurações");
  // And the player's skins, beside it.
  ImGui::SetCursorScreenPos(ImVec2(top.x + width - ps.x - side * 2 - px(20), top.y + (header_h - side) * 0.5f));
  if (widgets::button("##skins", ImVec2(side, side), widgets::ButtonKind::Secondary, true, widgets::ButtonIcon::Shirt))
    show_skins();
  widgets::tooltip_for_last_item("Skins");
  ImGui::SetCursorScreenPos(ImVec2(top.x + width - ps.x - side * 3 - px(28), top.y + (header_h - side) * 0.5f));
  if (widgets::button("##worlds", ImVec2(side, side), widgets::ButtonKind::Secondary, true, widgets::ButtonIcon::Globe))
    show_worlds();
  widgets::tooltip_for_last_item("Mundos");
  ImGui::SetCursorScreenPos(ImVec2(top.x + width - ps.x - side * 4 - px(36), top.y + (header_h - side) * 0.5f));
  if (widgets::button("##folder", ImVec2(side, side), widgets::ButtonKind::Secondary, true, widgets::ButtonIcon::Folder) &&
      !open_folder(settings_.root))
    add_log("[ERROR] Não foi possível abrir a pasta do jogo (falta o xdg-open).");
  widgets::tooltip_for_last_item("Abrir a pasta do jogo (mundos, skins e registros)");
  // Who is playing, by name where there is room.
  const std::string who = saved_nick_ + "##nick";
  const float after = top.x + width - ps.x - side * 4 - px(44);
  const float named = widgets::button_size(who.c_str(), f.label, widgets::ButtonIcon::Person).x;
  const bool fits = after - named > title_end + px(16);
  ImGui::SetCursorScreenPos(ImVec2(after - (fits ? named : side), top.y + (header_h - side) * 0.5f));
  if (widgets::button(fits ? who.c_str() : "##nick", ImVec2(fits ? named : side, side), widgets::ButtonKind::Secondary, true,
                      widgets::ButtonIcon::Person, f.label))
    show_nick();
  widgets::tooltip_for_last_item("Mudar o nick");
  ImGui::SetCursorScreenPos(top);
  ImGui::Dummy(ImVec2(width, header_h));
}

void App::draw_image_card(bool compact) {
  const auto& f = theme::fonts();
  const bool busy = installing();
  widgets::begin_card("image", ImVec2(0, 0), true);
  widgets::card_title("Imagem do jogo");
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(2));

  const float spacing = ImGui::GetStyle().ItemSpacing.y;
  const ImVec2 zone(ImGui::GetContentRegionAvail().x, compact ? px(76) : px(132));

  if (editing_path_ && !busy) {
    // Typed path: an input field centred in the zone.
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(pos, ImVec2(pos.x + zone.x, pos.y + zone.y), rgb(theme::colors().background, 110), px(10));
    widgets::dashed_rect(dl, ImVec2(pos.x + 0.5f, pos.y + 0.5f), ImVec2(pos.x + zone.x - 0.5f, pos.y + zone.y - 0.5f),
                         rgb(theme::colors().accent, 170), px(10), px(1.25f), px(6), px(4));
    const float input_h = ImGui::GetFrameHeight();
    ImGui::SetCursorScreenPos(ImVec2(pos.x + px(20), pos.y + (zone.y - input_h) * 0.5f - px(10)));
    widgets::text(f.small, rgb(theme::kMuted), "Caminho completo do arquivo .iso");
    ImGui::SetCursorScreenPos(ImVec2(pos.x + px(20), ImGui::GetCursorScreenPos().y - spacing + px(6)));
    ImGui::SetNextItemWidth(zone.x - px(40));
    if (focus_path_) {
      ImGui::SetKeyboardFocusHere();
      focus_path_ = false;
    }
    const bool enter = ImGui::InputTextWithHint("##iso", "/caminho/para/o/jogo.iso", iso_buf_.data(), iso_buf_.size(),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    if (enter || ImGui::IsItemDeactivated()) editing_path_ = false;
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(zone);
  } else {
    std::string primary = "Arraste a ISO aqui ou clique em Procurar";
    std::string secondary = "Imagem .iso do disco original do jogo";
    ImU32 secondary_col = rgb(theme::kMuted);
    if (has_iso()) {
      const std::filesystem::path iso(iso_buf_.data());
      primary = iso.filename().string();
      secondary = home_relative(iso.parent_path());
      std::error_code ec;
      if (!std::filesystem::is_regular_file(iso, ec)) {
        secondary = "Arquivo não encontrado: " + secondary;
        secondary_col = rgb(theme::kWarning);
      }
    } else if (browse_program_.empty()) {
      primary = "Arraste a ISO aqui ou digite o caminho";
    }
    const bool clickable = !busy && !browse_program_.empty() && !browse_running_;
    if (widgets::drop_zone("##dropzone", zone, primary, secondary, has_iso(), clickable, secondary_col)) browse();
    if (has_iso()) widgets::tooltip_for_last_item(iso_buf_.data());
  }

  if (!browse_program_.empty()) {
    if (widgets::button("Procurar…", ImVec2(0, 0), widgets::ButtonKind::Secondary, !busy && !browse_running_)) browse();
    ImGui::SameLine();
  }
  if (widgets::button(editing_path_ ? "Concluir##path" : "Digitar caminho##path", ImVec2(0, 0),
                      widgets::ButtonKind::Ghost, !busy)) {
    editing_path_ = !editing_path_;
    focus_path_ = editing_path_;
  }

  const std::string root = home_relative(settings_.root);
  widgets::text(f.small, rgb(theme::kMuted),
                widgets::fit_text(f.small, "Pasta de dados: " + root, ImGui::GetContentRegionAvail().x, true));
  widgets::tooltip_for_last_item(settings_.root.c_str());
  widgets::end_card();
}

void App::draw_install_card(float height) {
  const auto& f = theme::fonts();
  const bool busy = installing();
  widgets::begin_card("install", ImVec2(0, height));

  const auto done = std::count_if(stages_.begin(), stages_.end(), [](const StageRow& r) {
    return r.state == StageState::Done || r.state == StageState::Cached;
  });
  const std::string note = std::to_string(done) + " de " + std::to_string(stages_.size()) + " etapas concluídas";
  widgets::card_title("Instalação", note.c_str());
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));

  const float button_h = widgets::button_size("Instalar", nullptr).y;
  const float footer_h = button_h + ImGui::GetStyle().ItemSpacing.y + px(6);
  ImGui::BeginChild("steps", ImVec2(0, std::max(px(60), ImGui::GetContentRegionAvail().y - footer_h)),
                    ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(2));
  if (install_error_ && install_error_->code != ErrorCode::Cancelled) {
    widgets::error_alert("install_error", "A instalação falhou", install_error_->message, install_error_->hint);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(6));
  }
  widgets::Stepper stepper;
  const float dt = ImGui::GetIO().DeltaTime;
  for (auto& row : stages_) {
    if (scroll_to_stage_ == static_cast<int>(&row - stages_.data())) {
      ImGui::SetScrollHereY(0.25f);
      scroll_to_stage_ = -1;
    }
    row.shown = row.state == StageState::Running ? approach_progress(row.shown, row.fraction, dt) : row.fraction;
    const StageText t = stage_text(row.id);
    stepper.row({t.title, t.description, row.state, row.shown, row.message, row.cancelled});
  }
  ImGui::EndChild();

  // Footer: install status on the left, the action on the right.
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(6));
  const float footer_y = ImGui::GetCursorPosY();
  const char* action = busy ? "Cancelar" : "Instalar";
  const float action_w = std::max(px(132), widgets::button_size(action, nullptr).x);
  if (!install_status_.empty()) {
    ImGui::SetCursorPosY(footer_y + (button_h - f.small->FontSize * ImGui::GetIO().FontGlobalScale) * 0.5f);
    const bool ok = install_status_ == "Instalação concluída.";
    widgets::text(f.small, ok ? rgb(theme::colors().accent) : rgb(theme::kMuted),
                  widgets::fit_text(f.small, install_status_, ImGui::GetContentRegionAvail().x - action_w - px(12),
                                    false));
    ImGui::SameLine();
  }
  ImGui::SetCursorPosY(footer_y);
  ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - action_w);
  if (busy) {
    if (widgets::button("Cancelar", ImVec2(action_w, 0), widgets::ButtonKind::Secondary) && sink_) sink_->cancel();
  } else {
    const bool has_progress = std::any_of(stages_.begin(), stages_.end(), [](const StageRow& r) {
      return r.state == StageState::Done || r.state == StageState::Cached;
    });
    const bool can_install = has_iso() || has_progress;
    // Once the game is built, "Jogar" is the one primary action; reinstalling becomes secondary.
    const auto kind = build_ready_ ? widgets::ButtonKind::Secondary : widgets::ButtonKind::Primary;
    if (widgets::button("Instalar", ImVec2(action_w, 0), kind, can_install)) start_install();
    if (!can_install) widgets::tooltip_for_last_item("Escolha a imagem ISO do jogo primeiro.");
  }
  widgets::end_card();
}

void App::show_nick() {
  nick_dialog_.open = true;
  focus_nick_ = true;
  nick_error_.clear();
  std::snprintf(nick_.data(), nick_.size(), "%s", saved_nick_.c_str());
}

void App::draw_nick() {
  if (!begin_dialog("Nick##nick", nick_dialog_, px(460), px(232))) return;
  const auto& f = theme::fonts();
  const float inner = ImGui::GetContentRegionAvail().x, left = ImGui::GetCursorStartPos().x;
  const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
  const bool outside = ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                       !ImGui::IsMouseHoveringRect(at, ImVec2(at.x + size.x, at.y + size.y), false);
  bool leave = outside || ImGui::IsKeyPressed(ImGuiKey_Escape, false);

  widgets::text(f.heading, rgb(theme::kText), "Nick");
  widgets::text(f.small, rgb(theme::kMuted), "Seu nome dentro do jogo.");
  vertical_gap(px(10));
  const auto allowed = [](ImGuiInputTextCallbackData* data) {
    const ImWchar c = data->EventChar;
    return c < 0x80 && (c == ' ' || !player::clean_nick(std::string(1, static_cast<char>(c))).empty()) ? 0 : 1;
  };
  if (std::exchange(focus_nick_, false)) ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(inner);
  bool save = ImGui::InputText("##nick", nick_.data(), player::kMaxNick + 1,
                               ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_EnterReturnsTrue |
                                   ImGuiInputTextFlags_AutoSelectAll,
                               allowed);
  const bool failed = !nick_error_.empty();
  widgets::text(f.small, rgb(failed ? theme::kError : theme::kMuted),
                failed          ? nick_error_
                : game_running_ ? std::string("O jogo está aberto: o nick novo vale quando ele reabrir.")
                                : std::string("Até 15 letras sem acento, números, espaço, _ e -."));

  const ImVec2 ok = widgets::button_size("Salvar", nullptr), cancel = widgets::button_size("Cancelar", nullptr);
  const float footer = ImGui::GetWindowHeight() - px(18) - ok.y;
  ImGui::SetCursorPos(ImVec2(left + inner - ok.x - px(10) - cancel.x, footer));
  leave = widgets::button("Cancelar##nick", ImVec2(0, 0), widgets::ButtonKind::Ghost) || leave;
  ImGui::SetCursorPos(ImVec2(left + inner - ok.x, footer));
  save = widgets::button("Salvar##nick", ImVec2(0, 0), widgets::ButtonKind::Primary) || save;
  if (save && nick_dialog_.open) {
    const auto user = DataPaths::from_root(settings_.root).user;
    if (const auto r = player::save_nick(user, nick_.data()); !r) {
      nick_error_ = r.error().message;
    } else {
      saved_nick_ = player::load_nick(user);
      leave = true;
    }
  }
  if (leave) nick_dialog_.open = false;
  end_dialog(nick_dialog_);
}

void App::draw_play_card(float height) {
  const auto& f = theme::fonts();
  const bool busy = installing();
  widgets::begin_card("play", ImVec2(0, height));
  {
    // Subtle accent glow from the top-left corner.
    const ImVec2 a = ImGui::GetWindowPos();
    const ImVec2 b(a.x + ImGui::GetWindowWidth(), a.y + ImGui::GetWindowHeight());
    const bool failed = (install_error_ && install_error_->code != ErrorCode::Cancelled) || game_error_;
    const uint32_t tint = failed ? theme::kError : build_ready_ ? theme::colors().accent : theme::kInfo;
    widgets::gradient_rect(a, b, px(12), tint,
                           build_ready_ && !failed ? 0.12f : 0.07f);
  }
  const bool has_error = (install_error_ && install_error_->code != ErrorCode::Cancelled) || game_error_;
  const char* heading = game_running_  ? "Jogo em execução"
                        : busy         ? "Instalação em andamento"
                        : has_error    ? "Algo deu errado"
                        : build_ready_ ? "Tudo pronto"
                                       : "Jogo ainda não instalado";
  // A short card (small window with the log open) keeps only the button and errors.
  const bool tight = height < px(150);
  if (!tight) {
    widgets::text(f.heading, rgb(theme::kText), heading);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - px(4));
  }
  std::string caption = game_status_;
  if (caption.empty()) {
    if (busy)
      caption = "Acompanhe as etapas ao lado. Se cancelar, as etapas concluídas ficam em cache.";
    else if (build_ready_)
      caption = "O executável nativo está em " + home_relative(DataPaths::from_root(settings_.root).bin) + ".";
    else if (has_error)
      caption = "Veja os detalhes do erro e o registro abaixo.";
    else
      caption = "Escolha a imagem ISO do jogo e clique em Instalar para gerar o executável nativo.";
  }
  if (!tight) widgets::text_wrapped(f.small, rgb(theme::kMuted), caption);
  if (!tight && !sound_ready_ && !busy && !has_error && !game_running_) {
    widgets::text_wrapped(f.small, rgb(theme::kWarning),
                          build_ready_ ? "Sem o FFmpeg, a música fica muda. Instale-o e clique em Instalar outra vez."
                                       : "Para ter música, instale o FFmpeg antes (veja o README).");
    widgets::tooltip_for_last_item("Arch, Manjaro: ffmpeg\nDebian, Ubuntu: libavcodec-dev\nFedora: libavcodec-free-devel");
  }
  if (game_error_)
    widgets::error_alert("game_error", "Não foi possível iniciar o jogo", game_error_->message, game_error_->hint);

  // The call to action sits at the bottom of the card; a faint block watermark fills the space above it.
  const float cta_h = px(56);
  const float bottom = ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - cta_h;
  {
    const float free_h = bottom - ImGui::GetCursorPosY();
    const float size = std::min(ImGui::GetWindowHeight() * 1.05f, ImGui::GetWindowWidth() * 0.8f);
    if (!tight && free_h > px(60)) {
      // Cropped by the card's right edge (clip to the card rect, away from its rounded corners).
      const ImVec2 wp = ImGui::GetWindowPos();
      const ImVec2 we(wp.x + ImGui::GetWindowWidth() - 1.0f, wp.y + ImGui::GetWindowHeight());
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->PushClipRect(wp, we, false);
      draw_block(dl, block_, ImVec2(we.x - size * 0.62f, wp.y + (ImGui::GetWindowHeight() - size) * 0.5f), size,
                 IM_COL32(255, 255, 255, build_ready_ ? 34 : 18));
      dl->PopClipRect();
    }
  }
  if (ImGui::GetCursorPosY() < bottom) ImGui::SetCursorPosY(bottom);
  const bool can_play = !busy && build_ready_ && !game_running_;
  if (widgets::button("Jogar##play", ImVec2(-1, cta_h), widgets::ButtonKind::Primary, can_play,
                      widgets::ButtonIcon::Play, f.heading))
    play();
  if (!can_play) {
    widgets::tooltip_for_last_item(game_running_ ? "O jogo já está em execução."
                                   : busy        ? "Aguarde a instalação terminar."
                                                 : "Instale o jogo primeiro: escolha a ISO e clique em Instalar.");
  }
  widgets::end_card();
}

void App::draw_log_panel(float height) {
  const auto& f = theme::fonts();
  widgets::begin_card("log", ImVec2(0, height), false, ImVec2(16, 8));
  const ImVec2 row = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 copy_size = widgets::button_size("Copiar", f.label);

  // Header row: the whole left part toggles the panel.
  ImGui::InvisibleButton("##toggle", ImVec2(width - copy_size.x - px(8), copy_size.y));
  if (ImGui::IsItemClicked()) log_open_ = !log_open_;
  const bool hovered = ImGui::IsItemHovered();
  if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float cy = row.y + copy_size.y * 0.5f;
  const ImU32 head_col = rgb(hovered ? theme::kText : theme::kSoftText);
  widgets::chevron(dl, ImVec2(row.x + px(8), cy), px(8), log_tween_.eased(), head_col);
  const float fs = f.strong->FontSize * ImGui::GetIO().FontGlobalScale;
  dl->AddText(f.strong, fs, ImVec2(row.x + px(22), std::round(cy - fs * 0.5f)), head_col, "Registro");
  const float label_w = f.strong->CalcTextSizeA(fs, FLT_MAX, 0.0f, "Registro").x;
  const std::string count = std::to_string(log_.size()) + (log_.size() == 1 ? " linha" : " linhas");
  const float ss = f.small->FontSize * ImGui::GetIO().FontGlobalScale;
  dl->AddText(f.small, ss, ImVec2(row.x + px(22) + label_w + px(10), std::round(cy - ss * 0.5f)),
              rgb(theme::kMuted), count.c_str());

  ImGui::SameLine(0.0f, px(8));
  if (widgets::button("Copiar", ImVec2(0, 0), widgets::ButtonKind::Ghost, !log_.empty(), widgets::ButtonIcon::None,
                      f.label)) {
    std::string all;
    for (const auto& l : log_) (all += l.text) += '\n';
    ImGui::SetClipboardText(all.c_str());
  }
  widgets::tooltip_for_last_item("Copiar o registro completo para a área de transferência");

  if (log_tween_.position > 0.0f) {
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - px(2));
    const ImVec2 sep = ImGui::GetCursorScreenPos();
    dl->AddLine(ImVec2(sep.x - px(16), sep.y), ImVec2(sep.x + width + px(16), sep.y), rgb(theme::colors().border));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(6));
    ImGui::PushFont(f.mono);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(8), px(3)));
    ImGui::BeginChild("lines", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    if (log_.empty()) ImGui::TextDisabled("Nada registrado ainda.");
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(log_.size()));
    while (clipper.Step()) {
      for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
        const LogLine& l = log_[static_cast<size_t>(i)];
        const ImU32 col = l.tone == LogTone::Error     ? rgb(theme::kError)
                          : l.tone == LogTone::Warning ? rgb(theme::kWarning)
                                                       : rgb(theme::kSoftText);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::TextUnformatted(l.text.c_str());
        ImGui::PopStyleColor();
      }
    }
    if (log_scroll_) {
      if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - px(40)) ImGui::SetScrollHereY(1.0f);
      log_scroll_ = false;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopFont();
  }
  widgets::end_card();
}

void App::frame() {
  widgets::begin_frame();
  pump_events();
  if (palette_tween_.moving()) {
    palette_tween_.step(true, ImGui::GetIO().DeltaTime, 0.25f);
    theme::set_palette(brand::blend(palette_from_, palette_to_, palette_tween_.eased()));
  }
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(vp->WorkSize);
  ImGui::Begin("LegacyRecomp", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);

  draw_header();
  vertical_gap(px(20));

  const float gap = region_gap();
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float log_collapsed = widgets::button_size("Copiar", theme::fonts().label).y + px(8) * 2.0f + 2.0f;
  log_tween_.step(log_open_, ImGui::GetIO().DeltaTime);
  const float log_opened = std::max(px(150), std::floor(avail.y * 0.30f));
  const float log_h = std::round(log_collapsed + (log_opened - log_collapsed) * log_tween_.eased());
  const float columns_h = std::max(px(200), avail.y - log_h - gap);
  const float left_w = std::floor((avail.x - gap) * 0.43f);

  // Left column: the ISO card (natural height) above the play card, which fills the rest.
  // Short windows (or an open log) get a compact drop zone; below that the column scrolls.
  const float play_min = px(94);  // just the button (see draw_play_card)
  ImGui::BeginChild("left", ImVec2(left_w, columns_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  draw_image_card(columns_h < px(266) + gap + px(190));
  const float image_h = ImGui::GetItemRectSize().y;
  vertical_gap(gap);
  draw_play_card(std::max(play_min, columns_h - image_h - gap));
  ImGui::EndChild();

  ImGui::SameLine(0.0f, gap);
  draw_install_card(columns_h);

  vertical_gap(gap);
  draw_log_panel(log_h);
  draw_settings();
  draw_skins();
  draw_worlds();
  draw_nick();
  ImGui::End();
}

}  // namespace lr::gui
