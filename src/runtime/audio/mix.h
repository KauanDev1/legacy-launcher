// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

// The console's render driver frame and its downmix to the host's stereo output (docs/architecture.md, "Áudio").
namespace lr::audio {

inline constexpr uint32_t kSampleRate = 48000;
inline constexpr uint32_t kRenderFrameSamples = 256;  // per channel and per callback
inline constexpr uint32_t kRenderChannels = 6;        // front left/right, centre, LFE, back left/right
inline constexpr uint32_t kRenderFrameBytes = kRenderChannels * kRenderFrameSamples * 4;

// One frame of the host output: kRenderFrameSamples interleaved left/right pairs, nominal range [-1, 1].
using StereoFrame = std::array<float, size_t{kRenderFrameSamples} * 2>;

struct MixStats {
  float peak = 0.0f;      // loudest output sample before clipping
  uint64_t clipped = 0;   // output samples over full scale
  uint64_t invalid = 0;   // NaN or infinite input samples (counted as silence)
  std::array<float, kRenderChannels> channel_peak{};  // loudest input sample of each channel
};

// Adds nothing to `out`: writes it. `samples` is a guest render frame (kRenderChannels planar blocks of
// kRenderFrameSamples big-endian floats); it must hold kRenderFrameBytes. ITU downmix (centre and back at -3 dB,
// LFE dropped), times `volume`, clipped to [-1, 1]. `stats` accumulates across calls.
void downmix_frame(std::span<const std::byte> samples, float volume, StereoFrame& out, MixStats& stats);

// [-1, 1] to signed 16-bit, rounded to nearest; values outside saturate.
int16_t to_s16(float v);

}  // namespace lr::audio
