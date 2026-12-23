// SPDX-License-Identifier: MIT
#include "runtime/overlay.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <sstream>

#include "runtime/pixel_font.h"

namespace lr::runtime {
namespace {

using graphics::Item;

template <class... T>
std::string format(const char* pattern, T... values) {
  char text[64];
  std::snprintf(text, sizeof text, pattern, values...);
  return text;
}

std::string bytes(uint64_t n) {
  const double mib = static_cast<double>(n) / (1 << 20);
  return mib < 1000 ? format("%.0fMB", mib) : format("%.1fGB", mib / 1024);
}

constexpr uint32_t kAdvance = 6, kLineHeight = 9, kPadding = 3, kGap = 3, kPartGap = 7;  // font pixels

}  // namespace

std::string short_name(std::string_view name) {
  std::string s(name.substr(0, name.find('@')));
  while (true) {  // "(R)", "(TM)", "(ADL GT2)"
    const size_t open = s.find('('), close = s.find(')', open);
    if (open == std::string::npos || close == std::string::npos) break;
    s.replace(open, close - open + 1, " ");
  }
  std::istringstream words(s);
  std::string out;
  for (std::string word; words >> word;) {
    constexpr std::string_view kNoise[] = {"Gen", "Intel", "AMD", "NVIDIA", "Core", "CPU", "Processor", "Graphics", "GeForce"};
    if (std::ranges::find(kNoise, word) != std::end(kNoise) || word.ends_with("-Core") || word.ends_with("th")) continue;
    out += (out.empty() ? "" : " ") + word;
  }
  return out.empty() ? std::string(name) : out;
}

std::vector<OverlayLine> overlay_lines(const graphics::Overlay& overlay, const Stats& s) {
  std::vector<OverlayLine> lines;
  if (!overlay.show) return lines;
  auto on = [&](Item item) { return overlay.items[static_cast<size_t>(item)]; };
  auto line = [&](OverlayLine parts) {
    if (!parts.empty()) lines.push_back(std::move(parts));
  };
  OverlayLine speed, cpu, gpu, names;
  if (on(Item::Fps)) speed.push_back({"FPS", format("%.0f", s.fps)});
  if (on(Item::FrameTime)) speed.push_back({"", format("%.1fMS", s.frame_ms)});
  if (on(Item::Resolution) && s.width != 0) speed.push_back({"", format("%uX%u", s.width, s.height)});
  if (on(Item::Cpu)) cpu.push_back({"CPU", format("%.0f%%", s.cpu_percent)});
  if (on(Item::Ram)) cpu.push_back({"RAM", bytes(s.ram_bytes)});
  if (on(Item::Gpu) && s.gpu_percent) gpu.push_back({"GPU", format("%.0f%%", *s.gpu_percent)});
  if (on(Item::Vram) && s.vram_bytes) gpu.push_back({"VRAM", bytes(*s.vram_bytes)});
  if (on(Item::CpuName) && !s.cpu_name.empty()) names.push_back({"", short_name(s.cpu_name)});
  if (on(Item::GpuName) && !s.gpu_name.empty()) names.push_back({"", short_name(s.gpu_name)});
  line(std::move(speed));
  line(std::move(cpu));
  line(std::move(gpu));
  line(std::move(names));
  return lines;
}

uint32_t overlay_scale(uint32_t window_height) { return std::max(1u, (window_height + 60) / 360); }

OverlayImage render_overlay(const std::vector<OverlayLine>& lines, uint32_t scale) {
  OverlayImage image;
  if (lines.empty() || scale == 0) return image;
  static constexpr size_t kLongest = 24;  // letters: a name can be a sentence
  auto width_of = [](const std::string& text) { return static_cast<uint32_t>(std::min(text.size(), kLongest)) * kAdvance; };
  // Where each part of a line starts, and where the line ends.
  auto each_part = [&](const OverlayLine& line, auto&& f) {
    uint32_t x = 0;
    for (const OverlayPart& part : line) {
      if (x != 0) x += kPartGap - 1;
      const uint32_t value_x = x + (part.label.empty() ? 0 : width_of(part.label) + kGap - 1);
      f(part, x, value_x);
      x = value_x + width_of(part.value);
    }
    return x - 1;  // without the last letter's space
  };
  uint32_t columns = 0;
  for (const OverlayLine& l : lines) columns = std::max(columns, each_part(l, [](auto&...) {}));
  image.width = (columns + 2 * kPadding) * scale;
  image.height = (static_cast<uint32_t>(lines.size()) * kLineHeight - 2 + 2 * kPadding) * scale;
  image.rgba.resize(size_t{image.width} * image.height * 4);
  for (size_t i = 3; i < image.rgba.size(); i += 4) image.rgba[i] = 150;  // the box

  auto draw = [&](const std::string& text, uint32_t x, uint32_t y, uint32_t rgb) {
    for (const char c : std::string_view(text).substr(0, kLongest)) {
      const PixelGlyph rows = pixel_glyph(c);
      for (uint32_t row = 0; row < rows.size() * scale; ++row)
        for (uint32_t column = 0; column < 5 * scale; ++column) {
          if ((rows[row / scale] >> (4 - column / scale) & 1) == 0) continue;
          uint8_t* p = image.rgba.data() + (size_t{y * scale + row} * image.width + x * scale + column) * 4;
          p[0] = static_cast<uint8_t>(rgb >> 16);
          p[1] = static_cast<uint8_t>(rgb >> 8);
          p[2] = static_cast<uint8_t>(rgb);
          p[3] = 255;
        }
      x += kAdvance;
    }
  };
  constexpr uint32_t kLabel = 0x9BE070, kValue = 0xFFFFFF, kName = 0xC8C8C8;
  for (size_t i = 0; i < lines.size(); ++i) {
    const uint32_t y = kPadding + static_cast<uint32_t>(i) * kLineHeight;
    each_part(lines[i], [&](const OverlayPart& part, uint32_t x, uint32_t value_x) {
      draw(part.label, kPadding + x, y, kLabel);
      draw(part.value, kPadding + value_x, y, part.label.empty() ? kName : kValue);
    });
  }
  return image;
}

}  // namespace lr::runtime
