// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <span>

#include "common/result.h"

namespace lr::audio {

// A 48 kHz, 16-bit, stereo PCM WAV file (the --audio-wav diagnostic). flush() rewrites the header sizes, so the
// file is complete after every flush, however the process ends. Not thread-safe.
class WavWriter {
 public:
  static Result<WavWriter> create(const std::filesystem::path& path);

  // Appends interleaved left/right samples in [-1, 1]. Write errors are reported by the next flush().
  void write(std::span<const float> interleaved);
  Result<void> flush();

 private:
  struct Closer {
    void operator()(std::FILE* f) const { std::fclose(f); }
  };
  explicit WavWriter(std::FILE* f) : file_(f) {}
  std::unique_ptr<std::FILE, Closer> file_;
  uint64_t data_bytes_ = 0;
  bool failed_ = false;
};

}  // namespace lr::audio
