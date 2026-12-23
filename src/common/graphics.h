// SPDX-License-Identifier: MIT
// How the game looks and what it shows about itself: shared by the launcher, which edits it, and the game, which reads it
// when it starts.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

#include "common/result.h"

namespace lr::graphics {

// What the performance display can show, in its order on screen.
enum class Item : uint8_t { Fps, FrameTime, Cpu, Ram, Gpu, Vram, Resolution, CpuName, GpuName };
inline constexpr int kItems = static_cast<int>(Item::GpuName) + 1;
struct ItemInfo {
  const char* id;    // in the file
  const char* name;  // in the launcher
};
const ItemInfo& info(Item item);

struct Overlay {
  bool show = false;
  std::array<bool, kItems> items{true, false, true, true, true, true, false, false, false};
  bool operator==(const Overlay&) const = default;
};

enum class Preset : uint8_t { Original, Performance, Balanced, Beautiful, Maximum, Custom };
inline constexpr int kPresets = static_cast<int>(Preset::Custom);  // the ones to choose from

struct Graphics {
  // A preset sets these.
  int fps = 60;             // 60 or 120
  bool vsync = true;
  int resolution = 720;     // the lines drawn: one of kResolutions
  bool sharp_pixels = false;  // enlarging to the window: hard edges instead of smooth ones
  bool antialias = false;
  int sharpen = 0;          // percent, 0 to 100
  int brightness = 100, contrast = 100, saturation = 100;  // percent, kMinColor to kMaxColor
  // A preset leaves these alone.
  bool fog = true;  // the game's, that hides the distance
  bool fullscreen = false;
  Overlay overlay;
  bool operator==(const Graphics&) const = default;

  Preset preset() const;     // the one these settings are, or Custom
  void apply(Preset preset);  // Custom: nothing
};
inline constexpr int kMinColor = 50, kMaxColor = 150;
inline constexpr int kResolutions[] = {720, 1080, 1440, 2160};
const char* name(Preset preset);
const char* description(Preset preset);

// The settings as text, and back: unknown lines are ignored, what is missing or out of range is the default or the limit.
std::string write(const Graphics& graphics);
Graphics parse(std::string_view text);

// $LEGACYRECOMP_GRAPHICS, else graphics.toml next to controls.toml (common/controls.h). Pure: getenv() results.
std::filesystem::path file_path(const char* override_path, const char* xdg_config_home, const char* home);
Graphics load(const std::filesystem::path& file);  // a missing or unreadable file: the defaults
Result<void> save(const std::filesystem::path& file, const Graphics& graphics);

}  // namespace lr::graphics
