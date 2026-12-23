// SPDX-License-Identifier: MIT
// The output side of audio, without the game or a device: downmix, WAV file and callback pacing.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <vector>

#include "runtime/audio/mix.h"
#include "runtime/audio/pacer.h"
#include "runtime/audio/wav_writer.h"
#include "support/temp_dir.h"

using namespace lr::audio;
using Catch::Approx;

namespace {

// A render frame as the guest holds it: six planar blocks of 256 big-endian floats.
struct GuestFrame {
  std::vector<std::byte> bytes = std::vector<std::byte>(kRenderFrameBytes, std::byte{0});
  void set(uint32_t channel, uint32_t sample, float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    bits = __builtin_bswap32(bits);
    std::memcpy(bytes.data() + (channel * kRenderFrameSamples + sample) * 4, &bits, 4);
  }
};

std::vector<uint8_t> read_bytes(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
uint32_t le32(const std::vector<uint8_t>& b, size_t at) {
  return b[at] | b[at + 1] << 8 | b[at + 2] << 16 | uint32_t{b[at + 3]} << 24;
}
int16_t le16(const std::vector<uint8_t>& b, size_t at) { return static_cast<int16_t>(b[at] | b[at + 1] << 8); }

}  // namespace

TEST_CASE("downmix keeps the front pair and folds centre and back into it", "[unit][audio]") {
  GuestFrame f;
  f.set(0, 0, 0.5f);   // front left
  f.set(1, 0, -0.25f);  // front right
  f.set(2, 1, 0.5f);   // centre
  f.set(3, 2, 0.9f);   // low frequency: dropped
  f.set(4, 3, 0.5f);   // back left
  f.set(5, 4, 0.5f);   // back right
  StereoFrame out{};
  MixStats stats;
  downmix_frame(f.bytes, 1.0f, out, stats);
  CHECK(out[0] == Approx(0.5f));
  CHECK(out[1] == Approx(-0.25f));
  CHECK(out[2] == Approx(0.5f * 0.7071f).margin(1e-4));
  CHECK(out[3] == Approx(0.5f * 0.7071f).margin(1e-4));
  CHECK(out[4] == 0.0f);
  CHECK(out[5] == 0.0f);
  CHECK(out[6] == Approx(0.5f * 0.7071f).margin(1e-4));
  CHECK(out[7] == 0.0f);
  CHECK(out[9] == Approx(0.5f * 0.7071f).margin(1e-4));
  CHECK(stats.channel_peak[3] == Approx(0.9f));
}

TEST_CASE("downmix adds, applies the volume and drops non-finite samples", "[unit][audio]") {
  GuestFrame f;
  f.set(0, 0, 0.8f);
  f.set(2, 0, 0.8f);  // 0.8 + 0.57 is over full scale: left for the limiter
  f.set(0, 1, std::numeric_limits<float>::quiet_NaN());
  f.set(1, 1, std::numeric_limits<float>::infinity());
  StereoFrame out{};
  MixStats stats;
  downmix_frame(f.bytes, 1.0f, out, stats);
  CHECK(out[0] == Approx(0.8f + 0.8f * 0.7071f).margin(1e-4));
  CHECK(out[2] == 0.0f);
  CHECK(out[3] == 0.0f);
  CHECK(stats.invalid == 2);
  StereoFrame half{};
  downmix_frame(f.bytes, 0.5f, half, stats);
  CHECK(half[0] == Approx((0.8f + 0.8f * 0.7071f) * 0.5f).margin(1e-4));
}

// The title mixes some sounds well over full scale (a hurt sound in the centre channel reaches 1.9): the sum is
// rounded off above 0.8 instead of cut.
TEST_CASE("the limiter leaves quiet samples alone and bends loud ones under full scale", "[unit][audio]") {
  StereoFrame f{};
  f[0] = 0.5f;
  f[1] = -0.8f;
  f[2] = 0.9f;
  f[3] = -1.43f;
  f[4] = 40.0f;
  f[5] = 1.0f;
  MixStats stats;
  limit_frame(f, stats);
  CHECK(f[0] == 0.5f);
  CHECK(f[1] == -0.8f);
  CHECK(f[2] > 0.88f);
  CHECK(f[2] < 0.9f);
  CHECK(f[3] < -0.99f);
  CHECK(f[3] >= -1.0f);
  CHECK(f[4] <= 1.0f);
  CHECK(f[5] > f[2]);  // still louder stays louder
  CHECK(f[5] < 1.0f);
  CHECK(stats.clipped == 2);  // the two over full scale
  CHECK(stats.peak == 40.0f);
}

TEST_CASE("the WAV writer keeps a valid file after every flush", "[unit][audio]") {
  lr::testing::TempDir dir{"lr_wav"};
  const auto path = dir.path / "mix.wav";
  auto w = WavWriter::create(path);
  REQUIRE(w);
  const std::vector<float> samples = {0.0f, 1.0f, -1.0f, 0.5f};
  w.value().write(samples);
  REQUIRE(w.value().flush());
  auto b = read_bytes(path);
  REQUIRE(b.size() == 44 + 8);
  CHECK(std::memcmp(b.data(), "RIFF", 4) == 0);
  CHECK(le32(b, 4) == b.size() - 8);
  CHECK(std::memcmp(b.data() + 8, "WAVEfmt ", 8) == 0);
  CHECK(le16(b, 20) == 1);       // PCM
  CHECK(le16(b, 22) == 2);       // stereo
  CHECK(le32(b, 24) == 48000);
  CHECK(le16(b, 34) == 16);
  CHECK(le32(b, 40) == 8);
  CHECK(le16(b, 44) == 0);
  CHECK(le16(b, 46) == 32767);
  CHECK(le16(b, 48) == -32767);
  CHECK(le16(b, 50) == 16384);

  w.value().write(samples);
  REQUIRE(w.value().flush());
  b = read_bytes(path);
  CHECK(b.size() == 44 + 16);
  CHECK(le32(b, 40) == 16);
  CHECK_FALSE(WavWriter::create(dir.path / "no" / "such" / "dir.wav"));
}

TEST_CASE("the pacer calls every 256 samples of 48 kHz without drifting", "[unit][audio]") {
  using namespace std::chrono;
  const auto start = FramePacer::Clock::time_point{} + seconds(10);
  FramePacer p(start);
  CHECK(p.due() == start);
  for (int i = 0; i < 1875; ++i) CHECK(p.advance(p.due(), std::nullopt) == 0);
  CHECK(p.due() - start == seconds(10));  // 1875 frames of 256 samples are exactly 10 s
}

TEST_CASE("the pacer follows the device queue and drops a long stall", "[unit][audio]") {
  using namespace std::chrono;
  const auto period = nanoseconds(256'000'000'000LL / 48000);
  const auto start = FramePacer::Clock::time_point{} + seconds(10);
  FramePacer low(start), high(start), mid(start);
  low.advance(start, 0);
  high.advance(start, FramePacer::kHighWater + 1);
  mid.advance(start, (FramePacer::kLowWater + FramePacer::kHighWater) / 2);
  CHECK(low.due() < mid.due());
  CHECK(mid.due() < high.due());
  CHECK(mid.due() - start == period);

  // 100 periods late: the frames in between are reported as skipped and the next one is due now.
  FramePacer stalled(start);
  const auto late = start + period * 100;
  const uint32_t skipped = stalled.advance(late, std::nullopt);
  CHECK(skipped >= 98);
  CHECK(skipped <= 100);
  CHECK(stalled.due() == late);
  // A short delay is caught up, not skipped.
  FramePacer behind(start);
  CHECK(behind.advance(start + period * 3, std::nullopt) == 0);
  CHECK(behind.due() == start + period);
}
