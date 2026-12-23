// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <filesystem>

#include "imgui.h"
#include "launcher/gui/brand.h"

// Visual theme of the GUI launcher: palette, fonts and ImGui style.
namespace lr::gui::theme {

// A colour to draw with, times the opacity of the dialog being drawn (ImGuiStyle::Alpha).
inline ImU32 rgb(uint32_t hex, uint8_t alpha = 255) {
  return ImGui::GetColorU32(IM_COL32((hex >> 16) & 0xFF, (hex >> 8) & 0xFF, hex & 0xFF, alpha));
}

// The colours that follow the logo (brand.h): surfaces and accent. set_palette() may be called at any time.
const brand::Palette& colors();
void set_palette(const brand::Palette& palette);
// The rest means the same whatever the logo.
inline constexpr uint32_t kText = 0xE9E9EA;
inline constexpr uint32_t kSoftText = 0xBFC2C7;
inline constexpr uint32_t kMuted = 0x93979E;
inline constexpr uint32_t kInfo = 0x60A5FA;
inline constexpr uint32_t kWarning = 0xFBBF24;
inline constexpr uint32_t kError = 0xF87171;

inline ImVec4 vec(uint32_t hex, float alpha = 1.0f) {
  return ImVec4(static_cast<float>((hex >> 16) & 0xFF) / 255.0f, static_cast<float>((hex >> 8) & 0xFF) / 255.0f,
                static_cast<float>(hex & 0xFF) / 255.0f, alpha);
}

struct Fonts {
  ImFont* body = nullptr;      // Inter Regular 16
  ImFont* small = nullptr;     // Inter Regular 13.5 (metadata, descriptions)
  ImFont* label = nullptr;     // Inter SemiBold 13.5 (pill, stage state, section labels)
  ImFont* strong = nullptr;    // Inter SemiBold 16 (labels, buttons)
  ImFont* heading = nullptr;   // Inter SemiBold 18 (card titles, file name, CTA)
  ImFont* title = nullptr;     // Inter Bold 28 (app name)
  ImFont* mono = nullptr;      // JetBrains Mono 13.5 (log)
};

// The loaded fonts (all point to ImGui's default font if the TTFs were missing).
const Fonts& fonts();
// UI scale chosen at startup (display content scale), used to scale hand-drawn geometry.
float scale();
// Shorthand: `px * scale()`.
inline float px(float v) { return v * scale(); }

// `ui_scale` multiplies every size (HiDPI), `framebuffer_scale` (drawable / window size) rasterises the fonts at
// the physical resolution. Loads the fonts from `fonts_dir` (falls back to ImGui's default font with a warning on
// stderr if a file is missing) and applies the style. Call once, after ImGui::CreateContext.
void setup(const std::filesystem::path& fonts_dir, float ui_scale, float framebuffer_scale);

}  // namespace lr::gui::theme
