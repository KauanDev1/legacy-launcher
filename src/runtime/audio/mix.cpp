// SPDX-License-Identifier: MIT
#include "runtime/audio/mix.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace lr::audio {

namespace {
constexpr float kMinus3dB = 0.70710678f;
constexpr float kKnee = 0.8f;  // of the limiter
}

void downmix_frame(std::span<const std::byte> samples, float volume, StereoFrame& out, MixStats& stats) {
  if (samples.size() < kRenderFrameBytes) {
    out.fill(0.0f);
    return;
  }
  for (uint32_t i = 0; i < kRenderFrameSamples; ++i) {
    float ch[kRenderChannels];
    for (uint32_t c = 0; c < kRenderChannels; ++c) {
      uint32_t bits;
      std::memcpy(&bits, samples.data() + (size_t{c} * kRenderFrameSamples + i) * 4, 4);
      bits = __builtin_bswap32(bits);
      std::memcpy(&ch[c], &bits, 4);
      if (!std::isfinite(ch[c])) {
        ++stats.invalid;
        ch[c] = 0.0f;
      }
      stats.channel_peak[c] = std::max(stats.channel_peak[c], std::fabs(ch[c]));
    }
    const float mixed[2] = {(ch[0] + kMinus3dB * (ch[2] + ch[4])) * volume,
                            (ch[1] + kMinus3dB * (ch[2] + ch[5])) * volume};
    out[i * 2] = mixed[0];
    out[i * 2 + 1] = mixed[1];
  }
}

void limit_frame(StereoFrame& frame, MixStats& stats) {
  for (float& v : frame) {
    const float a = std::fabs(v);
    stats.peak = std::max(stats.peak, a);
    if (a > 1.0f) ++stats.clipped;
    if (a > kKnee) v = std::copysign(kKnee + (1.0f - kKnee) * std::tanh((a - kKnee) / (1.0f - kKnee)), v);
  }
}

int16_t to_s16(float v) {
  if (!(v > -1.0f)) return v <= -1.0f ? int16_t{-32767} : int16_t{0};  // NaN: silence
  if (v >= 1.0f) return 32767;
  return static_cast<int16_t>(std::lrintf(v * 32767.0f));
}

}  // namespace lr::audio
