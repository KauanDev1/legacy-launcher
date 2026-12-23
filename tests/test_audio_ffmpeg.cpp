// SPDX-License-Identifier: MIT
// XMA frames through the system's FFmpeg (runtime/audio/ffmpeg_decoder.h), with a hand-written silent frame: the
// packet format, the library loading and the decoder's answers. Skipped where FFmpeg is missing.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

#include "runtime/audio/ffmpeg_decoder.h"
#include "runtime/audio/wmapro_packet.h"
#include "support/xma_builder.h"

using namespace lr::audio;
using lr::testing::get_bits;
using lr::testing::put_bits;

namespace {

// A mono frame without coefficients: its length, one 512-sample subframe shared by all channels (bits "1" and "0"),
// the DRC gain, no trim, no extended header, the reserved bit, "no coefficients", a skipped bit and "last frame".
std::vector<uint8_t> silent_mono_frame() {
  std::vector<uint8_t> f(4, 0);
  put_bits(f, 0, 31, 15);
  put_bits(f, 15, 1, 1);  // fixed channel layout
  return f;
}
constexpr uint32_t kSilentBits = 31;

}  // namespace

TEST_CASE("a WMA Pro packet holds one XMA frame after its header", "[unit][audio][xma]") {
  const std::vector<uint8_t> frame = lr::testing::xma_frame(77, 100);
  const std::vector<uint8_t> p = wmapro_packet(frame, 100, 0x1B);
  REQUIRE(p.size() == kWmaProBlockAlign);
  CHECK(get_bits(p.data(), 0, 4) == 0xB);
  CHECK(get_bits(p.data(), 4, 17) == 0);  // nothing of a previous frame
  CHECK(get_bits(p.data(), 21, 15) == 100);
  CHECK(get_bits(p.data(), 36, 16) == 77);
  for (uint32_t i = 0; i + 1 < 100; ++i) REQUIRE(get_bits(p.data(), 21 + i, 1) == get_bits(frame.data(), i, 1));
  CHECK(get_bits(p.data(), 21 + 99, 1) == 0);  // "more frames follow" cleared
  CHECK(wmapro_packet(frame, 0, 0).empty());
  CHECK(wmapro_packet(frame, 200, 0).empty());  // longer than the data
  CHECK(wmapro_packet(std::vector<uint8_t>(4096), 32760, 0).empty());

  const std::vector<uint8_t> e = wmapro_extradata(2);
  REQUIRE(e.size() == 18);
  CHECK(e[0] == 16);
  CHECK(e[2] == 3);
  CHECK(e[14] == 0xD6);
  CHECK(e[15] == 0x10);
  CHECK(wmapro_extradata(1)[2] == 4);
}

TEST_CASE("FFmpeg decodes XMA frames one at a time", "[unit][audio][xma]") {
  auto backend = make_ffmpeg_decoder_backend();
  if (!backend) SKIP(backend.error().message);
  CHECK(backend.value()->create(48000, 3) == nullptr);
  for (const uint32_t rate : {24000u, 32000u, 44100u, 48000u}) {
    auto decoder = backend.value()->create(rate, 1);
    REQUIRE(decoder);
    XmaPcm pcm;
    for (int i = 0; i < 40; ++i) {  // past the 4-bit sequence number
      pcm.samples[0].fill(1.0f);
      REQUIRE(decoder->decode(silent_mono_frame(), kSilentBits, pcm));
      for (float v : pcm.samples[0]) REQUIRE(v == 0.0f);
    }
    // Garbage is refused and the decoder goes on.
    std::vector<uint8_t> bad(64, 0xFF);
    put_bits(bad, 0, 400, 15);
    CHECK_FALSE(decoder->decode(bad, 400, pcm));
    CHECK(decoder->decode(silent_mono_frame(), kSilentBits, pcm));
  }
  CHECK(backend.value()->create(44100, 2) != nullptr);
}
