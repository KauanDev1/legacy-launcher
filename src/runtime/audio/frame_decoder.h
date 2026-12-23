// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>

// Decoding of single XMA frames. The project ships no decoder: the game's main.cpp provides one over the system's
// FFmpeg when there is one (runtime/audio/ffmpeg_decoder.h, ADR 0006); without a backend the XMA streams are still
// consumed, as silence.
namespace lr::audio {

inline constexpr uint32_t kXmaFrameSamples = 512;  // per channel
inline constexpr uint32_t kXmaSubframeSamples = 128;

struct XmaPcm {
  std::array<std::array<float, kXmaFrameSamples>, 2> samples{};  // one array per channel, nominal [-1, 1]
};

// The decoder state of one stream (a frame's output overlaps the previous one).
class FrameDecoder {
 public:
  FrameDecoder() = default;
  FrameDecoder(const FrameDecoder&) = delete;
  FrameDecoder& operator=(const FrameDecoder&) = delete;
  virtual ~FrameDecoder() = default;
  // `frame` holds `bits` bits of one XMA frame, its length field first. Writes silence where the frame gives no
  // samples (the first one after a start). false when the frame could not be decoded (out is silence).
  virtual bool decode(std::span<const uint8_t> frame, uint32_t bits, XmaPcm& out) = 0;
};

class DecoderBackend {
 public:
  DecoderBackend() = default;
  DecoderBackend(const DecoderBackend&) = delete;
  DecoderBackend& operator=(const DecoderBackend&) = delete;
  virtual ~DecoderBackend() = default;
  // nullptr when no decoder can be made for this format. channels: 1 or 2.
  virtual std::unique_ptr<FrameDecoder> create(uint32_t sample_rate, uint32_t channels) = 0;
};

}  // namespace lr::audio
