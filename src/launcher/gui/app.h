// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <atomic>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "common/controls.h"
#include "common/graphics.h"
#include "common/skins.h"
#include "imgui.h"
#include "launcher/gui/brand.h"
#include "launcher/gui/queue_sink.h"
#include "launcher/gui/ui_model.h"
#include "pipeline/worlds.h"
#include "pipeline/types.h"

namespace lr::gui {

// The launcher window contents (Dear ImGui). Owns the worker threads: the destructor cancels a running install and
// joins every thread, so no thread outlives the App.
class App {
 public:
  struct Settings {
    std::filesystem::path root;
    std::filesystem::path iso;  // prefilled ISO field
    // The logo (brand.h): its settings file, $XDG_DATA_HOME for the menu entry, and the program that entry runs.
    std::filesystem::path brand_file, data_home, executable;
    std::function<ImTextureID(const brand::Image&)> make_texture;  // sampled without smoothing; freed by the caller
    std::function<void(const brand::Image&)> set_icon;             // the window's, and the game's from then on
    bool customize = false;                                        // start with the customization open
    // The controls: their file, whether to start with them open, and the keyboard layout's name of a key (or "").
    std::filesystem::path controls_file;
    bool edit_controls = false;
    std::function<std::string(uint32_t key)> layout_name;
    // The picture settings: their file, and whether to start with them open.
    std::filesystem::path graphics_file;
    bool edit_graphics = false;
    bool edit_skins = false;  // start with the skins open
    bool edit_worlds = false;  // or the worlds
    bool edit_nick = false;    // or the nick
    // Gives SDL a mapping for a gamepad it does not know: it comes back as a known one (pad_connected).
    std::function<void(const std::string& mapping)> add_mapping;
  };

  explicit App(Settings settings);
  ~App();
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  // Draws one frame (between ImGui::NewFrame and ImGui::Render) covering the whole viewport.
  void frame();
  void set_iso(const std::string& path);
  void start_install();
  // The controls dialog waits for a key, a mouse button or a wheel notch (controls.h): the event is not for ImGui.
  bool wants_key() const { return listening_ && !controls_gamepad_; }
  void key_pressed(uint32_t key);
  // The gamepad: `known` when SDL has a mapping for it, else its raw inputs come through raw_input_pressed ("b3", "h0.1": SDL's
  // mapping syntax) and raw_axis_moved (past most of its travel; `from_end`: it rests at one end, as triggers do).
  void pad_connected(const std::string& name, const std::string& guid, controls::PadStyle style, bool known);
  void pad_disconnected();
  void pad_pressed(controls::PadInput input);
  void raw_input_pressed(const std::string& input);
  void raw_axis_moved(int axis, bool positive, bool from_end);
  void show_controls(bool gamepad);  // opens the settings there, on one of the devices

  bool installing() const { return worker_.joinable() && !install_done_; }
  // True while something on screen moves (install running, progress easing, text cursor): the main loop then
  // renders every vsync instead of sleeping until input.
  bool animating() const;
  // Something the threads left for the next frame() to show: a frame is due although nothing was pressed.
  bool has_news();

 private:
  struct StageRow {
    explicit StageRow(pipeline::StageId i) : id(i) {}
    pipeline::StageId id;
    StageState state = StageState::Pending;
    float fraction = 0.0f;
    float shown = 0.0f;  // eased fraction drawn on screen
    std::string message;
    bool cancelled = false;
  };
  struct LogLine {
    std::string text;
    LogTone tone = LogTone::Normal;
  };

  void pump_events();
  void handle_progress(const pipeline::Progress& p);
  void handle_finished(const std::optional<Error>& error);
  void refresh_from_disk();
  enum class Pick : uint8_t { Iso, Skin, World, WorldCopy };  // what the file dialog is for; WorldCopy: a file to write
  void browse(Pick pick = Pick::Iso, const std::string& name = {});  // `name`: what the file to write is called at first
  bool open_folder(const std::filesystem::path& folder);            // in the desktop's file manager
  void play();
  void add_log(std::string line);
  bool has_iso() const { return iso_buf_[0] != 0; }

  // Layout (one call per region of the window).
  void draw_header();
  void draw_image_card(bool compact);
  void draw_install_card(float height);
  void draw_play_card(float height);
  void draw_log_panel(float height);
  // The settings dialog: a tab for each page, all of one size.
  enum class SettingsTab : uint8_t { Graphics, Controls, Customize };
  void show_settings(SettingsTab tab);
  void draw_settings();
  // The pages. `footer`: where the bottom row starts, in window coordinates; `room`: how wide its left side may be.
  void draw_customize(float footer, float room);
  void draw_controls(float footer, float room);
  void draw_graphics(float footer, float room);
  void save_graphics();
  void draw_keyboard_page(float height);
  void draw_gamepad_page(float height);
  void draw_pad_setup();
  void save_controls();
  void stop_listening();
  void cleared(controls::Action action);  // saves and says so
  std::string key_text(uint32_t key) const;

  // The logo.
  void choose(int block);
  void draw_block(ImDrawList* dl, int block, ImVec2 top_left, float size, ImU32 tint = IM_COL32_WHITE);
  void draw_wordmark(ImDrawList* dl, int block, bool on_dark, ImVec2 top_left, float height);

  Settings settings_;
  int block_ = brand::kDefaultBlock;
  std::map<int, ImTextureID> block_textures_, wordmark_textures_;  // made when first drawn
  // A dialog fades and rises in; closing plays it backwards before the popup goes.
  struct Dialog {
    bool open = false;
    Tween tween;
  };
  bool begin_dialog(const char* title, Dialog& dialog, float width, float height);  // true: draw it, then end_dialog()
  void end_dialog(Dialog& dialog);
  Dialog settings_dialog_;
  SettingsTab settings_tab_ = SettingsTab::Graphics;
  Tween log_tween_, palette_tween_;

  // The player's skins (app_skins.cpp).
  void show_skins();
  void draw_skins();
  void import_skin(const std::string& path);
  ImTextureID skin_texture(const skins::Skin& skin);
  Dialog skins_dialog_;
  std::vector<skins::Skin> skins_;                // as listed when the window opened or changed
  std::map<uint32_t, ImTextureID> skin_textures_;  // front views, by skin id
  std::string skins_status_;
  bool skins_failed_ = false;
  bool skins_confirm_ = false;  // asking whether to delete them all
  Pick picking_ = Pick::Iso;  // set before the file dialog's thread starts

  // The player's worlds (app_worlds.cpp).
  void show_worlds();
  void draw_worlds();
  void import_world(const std::string& path);
  void copy_world(const std::string& path);  // copied_world_, to a file
  ImTextureID world_texture(const worlds::World& world);
  Dialog worlds_dialog_;
  std::vector<worlds::World> worlds_;  // as listed when the window opened or changed
  std::map<std::string, ImTextureID> world_textures_;  // by folder
  std::string worlds_status_, copied_world_;
  bool worlds_failed_ = false;

  // The player's name in the game (common/player.h).
  void show_nick();
  void draw_nick();
  Dialog nick_dialog_;
  std::array<char, 32> nick_{};  // being written
  std::string saved_nick_, nick_error_;
  bool focus_nick_ = false;

  // The picture.
  graphics::Graphics graphics_;
  std::string graphics_error_;

  // The controls.
  controls::Controls controls_;
  bool controls_gamepad_ = false;  // which device is shown
  Tween page_tween_;               // what a tab or a device shows, fading in
  bool listening_ = false;         // for what `listen_action_` (and its `listen_slot_`, on the keyboard) will be
  controls::Action listen_action_{};
  int listen_slot_ = 0;
  std::string controls_status_;
  bool controls_failed_ = false;
  struct Pad {
    std::string name, guid;
    controls::PadStyle style = controls::PadStyle::Xbox;
    bool known = true;
  };
  std::optional<Pad> pad_;
  controls::PadStyle shown_style_ = controls::PadStyle::Xbox;  // without a gamepad: the names on the page
  int setup_step_ = -1;  // setting up an unknown gamepad: the input asked for
  std::vector<std::string> setup_inputs_;
  double setup_time_ = 0;  // when the last one was taken
  brand::Palette palette_from_, palette_to_;
  std::string brand_status_;
  bool brand_failed_ = false;
  std::array<char, 1024> iso_buf_{};
  std::vector<StageRow> stages_;
  std::deque<LogLine> log_;
  bool log_scroll_ = false;
  bool log_open_ = false;      // the "Registro" panel; opens by itself when an install fails
  bool editing_path_ = false;  // the ISO path is being typed instead of browsed/dropped
  bool focus_path_ = false;
  int scroll_to_stage_ = -1;  // stepper row to bring into view (it just started or failed)
  bool sound_ready_ = true;   // FFmpeg is there for the build: without it the music is silent
  bool build_ready_ = false;  // build stage complete and bin/legacyrecomp-game present
  std::optional<Error> install_error_;
  std::optional<Error> game_error_;
  std::string install_status_;
  std::string game_status_;
  std::atomic<int> game_exit_code_{0};  // of the last game; written by game_thread_
  std::string browse_program_;  // zenity / kdialog, empty if neither is installed

  // Install worker. The Options live inside the thread's closure for the whole run (stages hold them by reference).
  std::unique_ptr<QueueSink> sink_;
  std::thread worker_;
  bool install_done_ = false;

  // Log lines from lr::log (any thread) are queued here; the sink callback never re-enters lr::log.
  QueueSink log_queue_;

  // Game launch thread.
  std::unique_ptr<QueueSink> game_sink_;
  std::thread game_thread_;
  bool game_running_ = false;

  // "Procurar..." dialog thread.
  std::thread browse_thread_;
  std::mutex browse_mutex_;
  std::optional<std::string> browse_result_;
  std::atomic<bool> browse_running_{false};  // cleared by the dialog thread, read by the UI thread
};

}  // namespace lr::gui
