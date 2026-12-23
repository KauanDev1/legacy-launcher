// SPDX-License-Identifier: MIT
// The performance display: the lines chosen in the launcher (common/graphics.h), drawn as an image that the renderer puts
// over the top left corner of the window. Small on purpose: what goes together shares a line.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "common/graphics.h"
#include "runtime/host_stats.h"

namespace lr::runtime {

struct OverlayPart {
  std::string label, value;  // a name has no label
};
using OverlayLine = std::vector<OverlayPart>;
// Nothing when the display is off. What is not known is left out.
std::vector<OverlayLine> overlay_lines(const graphics::Overlay& overlay, const Stats& stats);

// A device's name without what every one of them has: "12th Gen Intel(R) Core(TM) i5-1235U" is "i5-1235U".
std::string short_name(std::string_view name);

struct OverlayImage {
  uint32_t width = 0, height = 0;
  std::vector<uint8_t> rgba;  // straight alpha
};
// `scale`: pixels a font pixel takes on each side. No lines: an empty image.
OverlayImage render_overlay(const std::vector<OverlayLine>& lines, uint32_t scale);
uint32_t overlay_scale(uint32_t window_height);

}  // namespace lr::runtime
