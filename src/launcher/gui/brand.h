// SPDX-License-Identifier: MIT
// The launcher's logo: a 16x16 block with a face and the name cut out of the same materials. Everything is drawn here,
// pixel by pixel, from a few colours and a noise function (no image files, and nothing taken from the game). No SDL.
#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/result.h"

namespace lr::gui::brand {

struct Image {
  int width = 0, height = 0;
  std::vector<uint8_t> rgba;  // width * height * 4, rows top to bottom; straight alpha
};

struct Block {
  const char* id;    // stable: in the settings file and in icon file names
  const char* name;  // on screen
  uint32_t background, ink;  // 0xRRGGBB: a backdrop that suits the block, and text over it
};
std::span<const Block> blocks();

struct Face {
  const char* id;
  const char* name;
};
std::span<const Face> faces();

// Indices into blocks() and faces(). The default is the project's logo.
struct Choice {
  int block = 1;  // grass
  int face = 0;   // fire
  bool operator==(const Choice&) const = default;
};

inline constexpr int kBlockSize = 16, kWordmarkWidth = 165, kWordmarkHeight = 15;
Image block_image(Choice choice);
Image wordmark_image(int block);  // "LEGACYRECOMP", kWordmarkWidth x kWordmarkHeight on a transparent background
Image enlarged(const Image& image, int factor);

Result<void> write_png(const std::filesystem::path& path, const Image& image);
// The image as SVG paths, one per colour, each pixel a unit square at (x, y) times `scale`.
std::string svg_paths(const Image& image, double x, double y, double scale);

// "<id>-<face>", as in "grass-fire".
std::string choice_id(Choice choice);

// $XDG_CONFIG_HOME/legacyrecomp/launcher.toml, else ~/.config/... Pure: callers pass getenv() results.
std::filesystem::path settings_file(const char* xdg_config_home, const char* home);
// A missing, unreadable or unknown setting gives the default.
Choice load_choice(const std::filesystem::path& file);
Result<void> save_choice(const std::filesystem::path& file, Choice choice);

// The desktop's application menu: <data_home>/applications/legacyrecomp.desktop and its icon in <data_home>/icons.
// `data_home`: $XDG_DATA_HOME, else ~/.local/share.
std::filesystem::path data_home(const char* xdg_data_home, const char* home);
bool shortcut_installed(const std::filesystem::path& data_home);
// Writes (or rewrites, with the current icon) the entry that runs `executable`.
Result<void> install_shortcut(const std::filesystem::path& data_home, const std::filesystem::path& executable, Choice choice);

// The application id windows carry; it is also the .desktop file's name, which is how Wayland finds their icon.
inline constexpr const char* kAppId = "legacyrecomp";

}  // namespace lr::gui::brand
