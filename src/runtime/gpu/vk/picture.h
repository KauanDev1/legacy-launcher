// SPDX-License-Identifier: MIT
// The player's picture settings as the renderer takes them. No Vulkan types: vk_backend.h includes it.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace lr::gpu::vk {

struct Picture {
  bool sharp_pixels = false;  // enlarging: hard edges
  bool antialias = false;
  float sharpen = 0;  // 0 to 1
  float brightness = 1, contrast = 1, saturation = 1;
};

// How finished frames reach the screen. Tear: at once, wherever the screen is (vsync off). Newest: whole frames, more of
// them than the screen shows (for a game faster than it). Every: whole frames, and the game waits for the screen.
enum class Pacing : uint8_t { Every, Newest, Tear };
constexpr Pacing pacing_for(bool vsync, int fps) { return !vsync ? Pacing::Tear : fps > 60 ? Pacing::Newest : Pacing::Every; }

// Where a frame goes in a window: its aspect kept, on whole pixels.
struct Fitted {
  uint32_t x = 0, y = 0, width = 0, height = 0;
};
inline Fitted fit_picture(uint32_t frame_width, uint32_t frame_height, uint32_t window_width, uint32_t window_height) {
  if (frame_width == 0 || frame_height == 0) return {};
  const double scale = std::min(double(window_width) / frame_width, double(window_height) / frame_height);
  const uint32_t w = std::max(1u, uint32_t(frame_width * scale)), h = std::max(1u, uint32_t(frame_height * scale));
  return {(window_width - std::min(w, window_width)) / 2, (window_height - std::min(h, window_height)) / 2, w, h};
}

// The mouse's pointer, a cross, in the window's pixels.
struct PointerAt {
  bool shown = false;
  int32_t x = 0, y = 0;
  bool operator==(const PointerAt&) const = default;
};

struct OverlayPixels {
  uint32_t width = 0, height = 0;
  std::vector<uint8_t> rgba;  // straight alpha
  bool centered = false;      // in the window; else at its top left
};

}  // namespace lr::gpu::vk
