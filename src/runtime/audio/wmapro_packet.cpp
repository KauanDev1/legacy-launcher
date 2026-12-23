// SPDX-License-Identifier: MIT
#include "runtime/audio/wmapro_packet.h"

namespace lr::audio {

namespace {
constexpr uint32_t kHeaderBits = 4 + 2 + 15;
}

std::vector<uint8_t> wmapro_extradata(uint32_t channels) {
  std::vector<uint8_t> e(18, 0);
  e[0] = 16;                        // bits per sample
  e[2] = channels == 1 ? 0x4 : 0x3;  // channel mask: front centre, or front left and right
  e[14] = static_cast<uint8_t>(kXmaDecodeFlags);
  e[15] = static_cast<uint8_t>(kXmaDecodeFlags >> 8);
  return e;
}

std::vector<uint8_t> wmapro_packet(std::span<const uint8_t> frame, uint32_t bits, uint32_t sequence) {
  if (bits == 0 || uint64_t{bits} > uint64_t{frame.size()} * 8 || bits > kWmaProBlockAlign * 8 - kHeaderBits) return {};
  std::vector<uint8_t> p(kWmaProBlockAlign, 0);
  p[0] = static_cast<uint8_t>((sequence & 0xF) << 4);
  for (uint32_t i = 0; i + 1 < bits; ++i) {
    if ((frame[i / 8] >> (7 - i % 8)) & 1) {
      const uint32_t at = kHeaderBits + i;
      p[at / 8] |= static_cast<uint8_t>(0x80 >> (at % 8));
    }
  }
  return p;
}

}  // namespace lr::audio
