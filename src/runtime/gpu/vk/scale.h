// SPDX-License-Identifier: MIT
// The internal resolution scale (ADR 0005 M25): how many host pixels a guest pixel has on each side. It counts halves, so
// that 1.5 (1280x720 drawn at 1920x1080) is exact: guest pixel p owns the host pixels [px(p), px(p + 1)), which at 1.5
// are one and two by turns. Rectangles in guest pixels therefore never overlap nor leave a gap, and an 80x16 EDRAM tile
// is whole host pixels at every scale. The host pixel h belongs to the guest pixel (2h + 1) / halves.
#pragma once

#include <cstdint>

#include "runtime/gpu/vk/device.h"

namespace lr::gpu::vk {

struct Scale {
  uint32_t halves = 2;
  constexpr Scale() = default;
  constexpr Scale(uint32_t whole) : halves(whole * 2) {}  // NOLINT: a whole number is a scale
  static constexpr Scale from_halves(uint32_t halves) {
    Scale s;
    s.halves = halves;
    return s;
  }
  constexpr bool valid() const { return halves == 2 || halves == 3 || halves == 4 || halves == 6; }  // 1, 1.5, 2, 3
  constexpr uint32_t px(uint32_t guest) const { return guest * halves / 2; }
  constexpr float factor() const { return float(halves) / 2.0f; }
  // A rectangle of guest pixels in the host image's.
  VkRect2D rect(const VkRect2D& r) const {
    const uint32_t x = uint32_t(r.offset.x), y = uint32_t(r.offset.y);
    return {{int32_t(px(x)), int32_t(px(y))},
            {px(x + r.extent.width) - px(x), px(y + r.extent.height) - px(y)}};
  }
  constexpr bool operator==(const Scale&) const = default;
};

}  // namespace lr::gpu::vk
