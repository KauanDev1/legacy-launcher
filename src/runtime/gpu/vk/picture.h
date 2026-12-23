// SPDX-License-Identifier: MIT
// The player's picture settings as the renderer takes them. No Vulkan types: vk_backend.h includes it.
#pragma once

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

struct OverlayPixels {
  uint32_t width = 0, height = 0;
  std::vector<uint8_t> rgba;  // straight alpha
  bool centered = false;      // in the window; else at its top left
};

}  // namespace lr::gpu::vk
