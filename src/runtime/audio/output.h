// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <span>

namespace lr::audio {

// An output device for the final mix (48 kHz, interleaved stereo floats). The game's main.cpp gives the render
// driver an SDL one (runtime/audio/sdl_output.h); without one the driver only paces and decodes.
class Output {
 public:
  Output() = default;
  Output(const Output&) = delete;
  Output& operator=(const Output&) = delete;
  virtual ~Output() = default;
  virtual void write(std::span<const float> interleaved) = 0;
  // Sample frames written and not yet played.
  virtual size_t queued() const = 0;
};

}  // namespace lr::audio
