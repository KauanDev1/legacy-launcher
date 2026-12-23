// SPDX-License-Identifier: MIT
// The world's fog of this one title (Minecraft: Xbox 360 Edition, title update 1), as its vertex shaders get it: float
// constant 12 is (end, 1 / (end - start), 1, -), distances in blocks. Found in a frame's log
// (docs/reverse-engineering/title-hooks.md).
#pragma once

#include <bit>
#include <cstdint>
#include <span>

namespace lr::gpu {

// Takes the fog off a draw, given the vertex shader's float constants. Only the one that hides the distance: the sky's
// starts at the eye and is its gradient, and that under water or lava has no end.
inline bool remove_fog(std::span<uint32_t> constants) {
  constexpr size_t kFog = 12 * 4;
  constexpr float kNowhere = 1e9f;
  if (constants.size() < kFog + 4) return false;
  const float end = std::bit_cast<float>(constants[kFog]), slope = std::bit_cast<float>(constants[kFog + 1]);
  if (std::bit_cast<float>(constants[kFog + 2]) != 1.0f || !(end > 1) || !(slope > 0) || !(end - 1 / slope > 0.5f)) return false;
  constants[kFog] = std::bit_cast<uint32_t>(kNowhere);
  return true;
}

}  // namespace lr::gpu
