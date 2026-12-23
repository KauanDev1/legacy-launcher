// SPDX-License-Identifier: MIT
#include "runtime/audio/wav_writer.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <string>

#include "runtime/audio/mix.h"

namespace lr::audio {

namespace {

constexpr uint32_t kHeaderBytes = 44;
constexpr uint32_t kChannels = 2, kBytesPerSample = 2;

std::array<uint8_t, kHeaderBytes> header(uint32_t data_bytes) {
  std::array<uint8_t, kHeaderBytes> h{};
  auto put = [&h](size_t at, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) h[at + i] = static_cast<uint8_t>(v >> (8 * i));
  };
  std::memcpy(h.data(), "RIFF", 4);
  put(4, data_bytes + kHeaderBytes - 8, 4);
  std::memcpy(h.data() + 8, "WAVEfmt ", 8);
  put(16, 16, 4);
  put(20, 1, 2);  // PCM
  put(22, kChannels, 2);
  put(24, kSampleRate, 4);
  put(28, kSampleRate * kChannels * kBytesPerSample, 4);
  put(32, kChannels * kBytesPerSample, 2);
  put(34, 8 * kBytesPerSample, 2);
  std::memcpy(h.data() + 36, "data", 4);
  put(40, data_bytes, 4);
  return h;
}

}  // namespace

Result<WavWriter> WavWriter::create(const std::filesystem::path& path) {
  std::FILE* f = std::fopen(path.c_str(), "wbe");
  if (f == nullptr)
    return Error{ErrorCode::IoError, "cannot create " + path.string() + ": " + std::strerror(errno), ""};
  WavWriter w(f);
  const auto h = header(0);
  if (std::fwrite(h.data(), 1, h.size(), f) != h.size())
    return Error{ErrorCode::IoError, "cannot write " + path.string(), ""};
  return w;
}

void WavWriter::write(std::span<const float> interleaved) {
  std::array<uint8_t, 1024> buf;
  for (size_t done = 0; done < interleaved.size();) {
    const size_t n = std::min(interleaved.size() - done, buf.size() / kBytesPerSample);
    for (size_t i = 0; i < n; ++i) {
      const auto s = static_cast<uint16_t>(to_s16(interleaved[done + i]));
      buf[2 * i] = static_cast<uint8_t>(s);
      buf[2 * i + 1] = static_cast<uint8_t>(s >> 8);
    }
    const size_t bytes = n * kBytesPerSample;
    // A RIFF size is 32 bits: stop growing at about 6 hours.
    if (data_bytes_ + bytes > 0xFFFF0000u) return;
    if (std::fwrite(buf.data(), 1, bytes, file_.get()) != bytes) failed_ = true;
    data_bytes_ += bytes;
    done += n;
  }
}

Result<void> WavWriter::flush() {
  const auto h = header(static_cast<uint32_t>(data_bytes_));
  std::FILE* f = file_.get();
  if (std::fseek(f, 0, SEEK_SET) != 0 || std::fwrite(h.data(), 1, h.size(), f) != h.size() ||
      std::fseek(f, 0, SEEK_END) != 0 || std::fflush(f) != 0 || failed_)
    return Error{ErrorCode::IoError, "cannot write the audio WAV file", ""};
  return {};
}

}  // namespace lr::audio
