// SPDX-License-Identifier: MIT
// Walking the XMA2 packets (runtime/audio/xma_stream.h) with synthetic streams.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

#include "runtime/audio/xma_stream.h"
#include "support/xma_builder.h"

using namespace lr::audio;
using lr::testing::get_bits;
using lr::testing::xma_frame;
using lr::testing::xma_packets;
using lr::testing::XmaTestFrame;

namespace {

XmaInput one_buffer(const std::vector<uint8_t>& data) {
  XmaInput in;
  in.data[0] = data.data();
  in.packets[0] = static_cast<uint32_t>(data.size() / 2048);
  return in;
}

std::vector<XmaTestFrame> frames_of(uint32_t count, uint32_t bits, uint32_t first_id = 1) {
  std::vector<XmaTestFrame> f;
  for (uint32_t i = 0; i < count; ++i) f.push_back({first_id + i, bits});
  return f;
}

// Reads every frame from `pos` until the stream needs data; returns the ids and checks every bit. As the decoder, it
// drops a buffer once the position leaves it.
std::vector<uint32_t> read_all(XmaInput in, XmaPosition pos, uint32_t bits, XmaPosition* end = nullptr) {
  std::vector<uint32_t> ids;
  XmaFrame frame;
  while (ids.size() < 100) {
    const XmaRead r = read_xma_frame(in, pos, frame);
    if (r != XmaRead::Frame) {
      CHECK(r == XmaRead::NeedData);
      break;
    }
    CHECK(frame.bits == bits);
    const uint32_t id = get_bits(frame.data.data(), 15, 16);
    const std::vector<uint8_t> want = xma_frame(id, bits);
    for (uint32_t i = 0; i < bits; ++i) REQUIRE(get_bits(frame.data.data(), i, 1) == get_bits(want.data(), i, 1));
    ids.push_back(id);
    if (frame.next.buffer != pos.buffer) in.data[pos.buffer] = nullptr;
    pos = frame.next;
  }
  if (end != nullptr) *end = frame.next;
  return ids;
}

std::vector<uint32_t> iota(uint32_t first, uint32_t count) {
  std::vector<uint32_t> v;
  for (uint32_t i = 0; i < count; ++i) v.push_back(first + i);
  return v;
}

}  // namespace

TEST_CASE("frames are read in order across packets, split frames included", "[unit][audio][xma]") {
  const auto data = xma_packets(frames_of(20, 3001));  // 60020 bits: 4 packets, frames straddle them
  REQUIRE(data.size() == 4 * 2048);
  CHECK(read_all(one_buffer(data), {0, 32}, 3001) == iota(1, 20));
  CHECK(read_all(one_buffer(data), {0, 0}, 3001) == iota(1, 20));  // the header is skipped
}

TEST_CASE("a frame longer than a packet and a length field cut in two", "[unit][audio][xma]") {
  CHECK(read_all(one_buffer(xma_packets(frames_of(5, 20011))), {0, 32}, 20011) == iota(1, 5));
  // 16352 - 7 bits of payload left: the next frame's 15-bit length is cut.
  const auto data = xma_packets({{1, 16345}, {2, 16345}, {3, 16345}});
  CHECK(read_all(one_buffer(data), {0, 32}, 16345) == iota(1, 3));
}

TEST_CASE("the skip count jumps over the other streams' packets", "[unit][audio][xma]") {
  const auto data = xma_packets(frames_of(12, 4001), 2);
  CHECK(read_all(one_buffer(data), {0, 32}, 4001) == iota(1, 12));
}

TEST_CASE("decoding can start in the middle of a stream", "[unit][audio][xma]") {
  const auto data = xma_packets(frames_of(20, 3001));
  XmaFrame frame;
  REQUIRE(read_xma_frame(one_buffer(data), {0, 32 + 2 * 3001}, frame) == XmaRead::Frame);
  CHECK(get_bits(frame.data.data(), 15, 16) == 3);
  // Packet 1 starts with the end of frame 6: its first frame is 7.
  REQUIRE(read_xma_frame(one_buffer(data), {0, 16384}, frame) == XmaRead::Frame);
  CHECK(get_bits(frame.data.data(), 15, 16) == 7);
  CHECK(frame.at.offset > 16384 + 32);
}

TEST_CASE("the stream continues in the other buffer", "[unit][audio][xma]") {
  const auto data = xma_packets(frames_of(20, 3001));
  XmaInput in;
  in.data[0] = data.data();
  in.packets[0] = 2;
  // Without the second buffer, frame 11 (straddling packets 1 and 2) cannot be completed.
  XmaPosition end{};
  CHECK(read_all(in, {0, 32}, 3001, &end) == iota(1, 10));
  CHECK(end.buffer == 0);
  in.data[1] = data.data() + 2 * 2048;
  in.packets[1] = 2;
  in.data[0] = data.data();
  CHECK(read_all(in, end, 3001, &end) == iota(11, 10));
  CHECK(end.buffer == 0);  // both used up: the position is at the start of the next buffer 0
  CHECK(end.offset == 32);
}

TEST_CASE("a position past a buffer's end moves to the other one", "[unit][audio][xma]") {
  const auto first = xma_packets(frames_of(4, 4088)), second = xma_packets(frames_of(4, 4088, 5));
  XmaInput in;
  in.data[0] = first.data();
  in.packets[0] = 1;
  in.data[1] = second.data();
  in.packets[1] = 1;
  CHECK(read_all(in, {0, 32}, 4088) == iota(1, 8));
  XmaPosition p{0, 16384};
  normalize_xma_position(in, p);
  CHECK(p.buffer == 1);
  CHECK(p.offset == 32);
}

TEST_CASE("corrupt lengths are reported and skip the packet", "[unit][audio][xma]") {
  auto data = xma_packets(frames_of(20, 3001));
  lr::testing::put_bits(data, 32 + 3001, 7, 15);  // shorter than a length field
  XmaFrame frame;
  REQUIRE(read_xma_frame(one_buffer(data), {0, 32}, frame) == XmaRead::Frame);
  REQUIRE(read_xma_frame(one_buffer(data), frame.next, frame) == XmaRead::Corrupt);
  REQUIRE(read_xma_frame(one_buffer(data), frame.next, frame) == XmaRead::Frame);
  CHECK(get_bits(frame.data.data(), 15, 16) == 7);
}
