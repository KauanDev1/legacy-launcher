// SPDX-License-Identifier: MIT
// The XMA decoder's contexts and registers (runtime/audio/xma_decoder.h) over synthetic streams, with a frame
// decoder that reads the frame's id back instead of decoding audio.
#include <catch2/catch_test_macros.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#include "runtime/audio/mix.h"
#include "runtime/audio/xma_context.h"
#include "runtime/audio/xma_decoder.h"
#include "runtime/audio/xma_registers.h"
#include "runtime/guest_memory.h"
#include "runtime/memory_map.h"
#include "support/xma_builder.h"

using namespace lr::audio;
using lr::testing::get_bits;
using lr::testing::xma_packets;
using lr::testing::XmaTestFrame;

namespace {

constexpr uint32_t kArray = 0xA0100000, kArrayPhysical = 0x00100000;
constexpr uint32_t kInput0 = 0x00200000, kInput1 = 0x00300000, kRing = 0x00400000;

int g_decoders = 0;
std::function<void()> g_during_decode;  // what a guest thread does while the decoder works

// Left channel: id / 1000 in every sample; right: -id / 1000.
class IdDecoder final : public FrameDecoder {
 public:
  explicit IdDecoder(uint32_t channels) : channels_(channels) {}
  bool decode(std::span<const uint8_t> frame, uint32_t, XmaPcm& out) override {
    const uint32_t id = get_bits(frame.data(), 15, 16);
    out = XmaPcm{};
    if (g_during_decode) g_during_decode();
    if (id == 666) return false;
    for (uint32_t c = 0; c < channels_; ++c) out.samples[c].fill((c == 0 ? 1.0f : -1.0f) * id / 1000.0f);
    return true;
  }

 private:
  uint32_t channels_;
};
class IdBackend final : public DecoderBackend {
 public:
  std::unique_ptr<FrameDecoder> create(uint32_t, uint32_t channels) override {
    ++g_decoders;
    return std::make_unique<IdDecoder>(channels);
  }
};

struct Rig {
  lr::runtime::GuestMemory mem = std::move(lr::runtime::GuestMemory::reserve(0x1'0000'0000ull).value());
  XmaDecoder xma{mem.base()};
  uint32_t context = 0;

  Rig() {
    g_decoders = 0;
    g_during_decode = nullptr;
    xma.set_backend(std::make_unique<IdBackend>());
    xma.set_context_array(kArray, kArrayPhysical);
    context = xma.allocate().value();
  }
  uint8_t* physical(uint32_t phys) { return mem.base() + lr::runtime::kPhysicalViewA0 + phys; }
  XmaContext load() { return XmaContext::load(mem.base() + context); }
  void store(const XmaContext& c) { c.store_all(mem.base() + context); }
  uint32_t index() const { return (context - kArray) / kXmaContextBytes; }
  void write(uint32_t reg, uint32_t i) { xma.write_register(reg + 4 * (i / 32), 1u << (i % 32)); }
  void kick() { write(XmaDecoder::kRegKick, index()); }

  // A context reading `data` from buffer 0, writing a ring of `blocks`.
  XmaContext prepare(const std::vector<uint8_t>& data, uint32_t blocks, bool stereo = false) {
    std::memcpy(physical(kInput0), data.data(), data.size());
    XmaContext c;
    c.input_address[0] = kInput0;
    c.input_packets[0] = static_cast<uint32_t>(data.size() / 2048);
    c.input_valid[0] = true;
    c.read_offset = 32;
    c.output_address = kRing;
    c.output_blocks = blocks;
    c.output_valid = true;
    c.sample_rate_code = 3;
    c.stereo = stereo;
    store(c);
    return c;
  }
  int sample(uint32_t block, uint32_t i) {
    const uint8_t* p = physical(kRing) + block * 256 + i * 2;
    return static_cast<int16_t>(p[0] << 8 | p[1]);
  }
};

std::vector<XmaTestFrame> frames(uint32_t first, uint32_t count) {
  std::vector<XmaTestFrame> f;
  for (uint32_t i = 0; i < count; ++i) f.push_back({first + i, 3000});
  return f;
}
int pcm(uint32_t id) { return to_s16(static_cast<float>(id) / 1000.0f); }

}  // namespace

TEST_CASE("the context array registers are published little-endian", "[unit][audio][xma]") {
  Rig r;
  uint32_t v;
  std::memcpy(&v, r.mem.base() + kXmaRegisterBase + XmaDecoder::kRegContextArray, 4);
  CHECK(v == kArrayPhysical);
  std::memcpy(&v, r.mem.base() + kXmaRegisterBase + XmaDecoder::kRegCurrentContext, 4);
  CHECK(v >= XmaDecoder::kContexts);
  CHECK(r.context == kArray);
}

TEST_CASE("contexts are zeroed 64-byte entries of one array, released once", "[unit][audio][xma]") {
  Rig r;
  const uint32_t second = r.xma.allocate().value();
  CHECK(second == r.context + kXmaContextBytes);
  std::memset(r.mem.base() + second, 0xAB, kXmaContextBytes);
  CHECK(r.xma.release(second));
  CHECK_FALSE(r.xma.release(second));
  CHECK_FALSE(r.xma.release(second + 4));
  CHECK_FALSE(r.xma.release(kArray + XmaDecoder::kArrayBytes));
  CHECK(r.xma.allocate().value() == second);
  CHECK(r.mem.base()[second] == 0);
  CHECK(r.xma.stats().contexts == 2);
  uint32_t taken = 2;
  while (r.xma.allocate()) ++taken;
  CHECK(taken == XmaDecoder::kContexts);
}

TEST_CASE("a kick fills the mono output ring and stops", "[unit][audio][xma]") {
  Rig r;
  r.prepare(xma_packets(frames(1, 12)), 10);
  r.kick();
  XmaContext c = r.load();
  CHECK(c.output_write_offset == 0);  // ten blocks: two frames and half of the third
  CHECK_FALSE(c.output_valid);        // full
  CHECK(c.input_valid[0]);
  for (uint32_t block = 0; block < 10; ++block) {
    CHECK(r.sample(block, 0) == pcm(1 + block / 4));
    CHECK(r.sample(block, 127) == pcm(1 + block / 4));
  }
  // The title reads four blocks and hands the ring back: the rest of frame 3, then frame 4.
  c.output_read_offset = 4;
  c.output_write_offset = 0;
  c.output_valid = true;
  r.store(c);
  r.kick();
  c = r.load();
  CHECK(c.output_write_offset == 4);
  CHECK_FALSE(c.output_valid);
  CHECK(r.sample(0, 0) == pcm(3));
  CHECK(r.sample(1, 0) == pcm(3));
  CHECK(r.sample(2, 0) == pcm(4));
  CHECK(r.sample(3, 0) == pcm(4));
  CHECK(r.xma.stats().frames == 4);
  CHECK(g_decoders == 1);
}

TEST_CASE("stereo samples are interleaved across pairs of blocks", "[unit][audio][xma]") {
  Rig r;
  XmaContext c = r.prepare(xma_packets(frames(5, 2)), 31, true);
  c.output_write_offset = c.output_read_offset = 29;  // the subframe pair wraps around the odd ring
  r.store(c);
  r.kick();
  c = r.load();
  CHECK(r.sample(29, 0) == pcm(5));
  CHECK(r.sample(29, 1) == -pcm(5));
  CHECK(r.sample(30, 126) == pcm(5));
  CHECK(r.sample(30, 127) == -pcm(5));
  CHECK(r.sample(0, 0) == pcm(5));
  // Two frames are 16 blocks; then the input is exhausted and the buffer given back.
  CHECK(c.output_write_offset == (29 + 16) % 31);
  CHECK(c.output_valid);
  CHECK_FALSE(c.input_valid[0]);
  CHECK(c.current_buffer == 1);
  CHECK(c.read_offset == 32);
}

TEST_CASE("the second buffer continues the stream", "[unit][audio][xma]") {
  Rig r;
  const auto data = xma_packets(frames(1, 20));  // 4 packets
  XmaContext c = r.prepare({data.begin(), data.begin() + 2 * 2048}, 31);
  std::memcpy(r.physical(kInput1), data.data() + 2 * 2048, 2 * 2048);
  auto drain = [&r] {
    XmaContext x = r.load();
    x.output_read_offset = x.output_write_offset;
    x.output_valid = true;
    r.store(x);
    r.kick();
  };
  r.kick();
  for (int i = 0; i < 6; ++i) drain();
  c = r.load();
  CHECK(r.xma.stats().frames == 10);  // frame 11 needs the next buffer
  CHECK(c.input_valid[0]);
  CHECK(c.current_buffer == 0);
  c.input_address[1] = kInput1;
  c.input_packets[1] = 2;
  c.input_valid[1] = true;
  r.store(c);
  for (int i = 0; i < 8; ++i) drain();
  c = r.load();
  CHECK(r.xma.stats().frames == 20);
  CHECK_FALSE(c.input_valid[0]);
  CHECK_FALSE(c.input_valid[1]);
  CHECK(c.current_buffer == 0);
  CHECK(r.xma.stats().corrupt == 0);
}

// The title's library streams through buffer 0 alone: it refills it and points current_buffer back at it. The stream
// goes on, so the decoder's state must too (a new one would give a silent frame at every refill).
TEST_CASE("refilling buffer 0 keeps the decoder; a rewritten output ring drops it", "[unit][audio][xma]") {
  Rig r;
  r.prepare(xma_packets(frames(1, 5)), 31);
  r.kick();
  XmaContext c = r.load();
  CHECK(c.current_buffer == 1);
  CHECK(c.output_write_offset == 20);
  const auto more = xma_packets(frames(6, 5));
  std::memcpy(r.physical(kInput0), more.data(), more.size());
  c.current_buffer = 0;
  c.read_offset = 32;
  c.input_valid[0] = true;
  c.output_read_offset = c.output_write_offset;
  r.store(c);
  r.kick();
  CHECK(g_decoders == 1);
  CHECK(r.sample(20, 0) == pcm(6));
  CHECK(r.xma.stats().frames == 10);
  // The context set up again for another sound (the title writes the hardware's write offset): a new decoder.
  r.prepare(xma_packets(frames(100, 3)), 31);
  r.kick();
  CHECK(g_decoders == 2);
  CHECK(r.sample(0, 0) == pcm(100));
}

// The title writes its context without locking it: what it changes while a kick is decoding must survive the write
// back of what the decoder changed.
TEST_CASE("fields the title writes during a decode are kept", "[unit][audio][xma]") {
  Rig r;
  XmaContext c = r.prepare(xma_packets(frames(1, 12)), 31);
  c.loop_count = 255;
  c.loop_start = 32;
  c.loop_end = 32 + 100 * 3000;  // never reached
  r.store(c);
  g_during_decode = [&r] {
    g_during_decode = nullptr;
    XmaContext x = r.load();
    x.input_address[1] = kInput1;
    x.input_packets[1] = 2;
    x.input_valid[1] = true;  // the second buffer handed over
    x.loop_count = 0;         // and the loop ended
    x.output_read_offset = 3;
    r.store(x);
  };
  r.kick();
  c = r.load();
  CHECK(c.input_valid[1]);
  CHECK(c.loop_count == 0);
  CHECK(c.output_read_offset == 3);
  CHECK(c.output_write_offset == 0);  // 31 blocks: full again at the offset it started from
  CHECK_FALSE(c.output_valid);
}

TEST_CASE("a loop goes back from its last frame", "[unit][audio][xma]") {
  Rig r;
  XmaContext c = r.prepare(xma_packets(frames(1, 5)), 31);
  c.loop_count = 2;
  c.loop_start = 32 + 3000;     // frame 2
  c.loop_end = 32 + 2 * 3000;  // frame 3
  r.store(c);
  std::vector<int> ids;
  for (int i = 0; i < 10; ++i) {
    XmaContext x = r.load();
    const uint32_t from = x.output_write_offset;
    x.output_read_offset = (from + 4) % 31;  // room for one frame
    x.output_valid = true;
    r.store(x);
    r.kick();
    if (r.load().output_write_offset != from) ids.push_back(r.sample(from, 0));
  }
  const std::vector<int> want = {pcm(1), pcm(2), pcm(3), pcm(2), pcm(3), pcm(2), pcm(3), pcm(4), pcm(5)};
  CHECK(ids == want);
  CHECK(r.load().loop_count == 0);
  CHECK(r.xma.stats().loops == 2);
}

TEST_CASE("clear stops a context and forgets its stream; lock and odd writes do nothing", "[unit][audio][xma]") {
  Rig r;
  r.prepare(xma_packets(frames(1, 12)), 10);
  r.kick();
  r.write(XmaDecoder::kRegLock, r.index());
  r.write(XmaDecoder::kRegClear, r.index());
  XmaContext c = r.load();
  CHECK_FALSE(c.input_valid[0]);
  CHECK_FALSE(c.output_valid);
  CHECK(c.read_offset == 0);
  CHECK(c.output_write_offset == 0);
  r.kick();  // nothing valid: nothing happens
  CHECK(r.load().output_write_offset == 0);
  r.prepare(xma_packets(frames(100, 3)), 31);
  r.kick();
  CHECK(r.sample(0, 0) == pcm(100));
  CHECK(g_decoders == 2);
  r.xma.write_register(0x10, 1);
  CHECK(r.xma.stats().unsupported_writes == 1);
}

TEST_CASE("a refused frame is silence; without a backend everything is", "[unit][audio][xma]") {
  Rig r;
  r.prepare(xma_packets({{666, 3000}, {7, 3000}}), 31);
  r.kick();
  CHECK(r.sample(0, 0) == 0);
  CHECK(r.sample(4, 0) == pcm(7));
  CHECK(r.xma.stats().failed == 1);

  r.xma.set_backend(nullptr);
  r.write(XmaDecoder::kRegClear, r.index());
  r.prepare(xma_packets(frames(1, 3)), 31);
  r.kick();
  CHECK(r.sample(0, 0) == 0);
  CHECK(r.sample(8, 0) == 0);
  CHECK(r.load().output_write_offset == 12);  // consumed all the same
  CHECK_FALSE(r.load().input_valid[0]);
}

// Contexts are created and released while others decode and while the statistics are read, from different guest
// threads: none of these may wait for another in a circle. In a child process, so a deadlock fails instead of
// hanging the run.
TEST_CASE("allocating, decoding and reading statistics at once never deadlock", "[unit][audio][xma]") {
  const pid_t pid = ::fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    ::alarm(60);
    Rig r;
    const auto data = xma_packets(frames(1, 12));
    std::atomic<bool> done{false};
    std::thread allocator([&] {
      while (!done) {
        const auto a = r.xma.allocate();
        if (a) (void)r.xma.release(*a);
        (void)r.xma.stats();
      }
    });
    for (int i = 0; i < 3000; ++i) {
      r.prepare(data, 31);
      r.kick();
      r.write(XmaDecoder::kRegClear, r.index());
    }
    done = true;
    allocator.join();
    ::_exit(0);
  }
  int status = 0;
  REQUIRE(::waitpid(pid, &status, 0) == pid);
  CHECK(WIFEXITED(status));
  CHECK(WEXITSTATUS(status) == 0);
}
