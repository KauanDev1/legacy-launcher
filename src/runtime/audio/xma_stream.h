// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <vector>

// Walking an XMA2 stream as the console's decoder does (docs/architecture.md, "Áudio"). The stream is a sequence of
// 2048-byte packets, each with a 32-bit header (frames starting in it: 6 bits; offset of the first one: 15;
// metadata: 3; packets of other streams to skip: 8), and of frames that begin with their own length in bits (15
// bits, counted in) and may run into the following packets. A context reads two input buffers in turn.
namespace lr::audio {

inline constexpr uint32_t kXmaPacketBytes = 2048;
inline constexpr uint32_t kXmaPacketBits = kXmaPacketBytes * 8;

struct XmaInput {
  const uint8_t* data[2] = {nullptr, nullptr};  // nullptr: the buffer is not valid
  uint32_t packets[2] = {0, 0};
};

struct XmaPosition {
  uint32_t buffer = 0;  // 0 or 1
  uint32_t offset = 0;  // in bits from the start of that buffer, packet headers included
};

struct XmaFrame {
  uint32_t bits = 0;          // length, the 15-bit length field included
  std::vector<uint8_t> data;  // those bits, from the most significant bit of data[0]
  XmaPosition at;             // where it starts
  XmaPosition next;           // where to read the following one
};

enum class XmaRead {
  Frame,     // out holds a frame
  NeedData,  // the input ran out (out.next: where to resume, once there is more)
  Corrupt,   // an impossible frame length: out.next is past that packet
};

// Reads the frame at `pos`, moving past headers, the tail of an earlier frame and empty packets first, and into the
// other buffer when `pos` or the frame runs past the current one.
XmaRead read_xma_frame(const XmaInput& in, XmaPosition pos, XmaFrame& out);

// Moves a position past the end of a valid buffer into the other one (the first buffer is then used up). Offsets
// inside a buffer are left alone, except that one on a packet header moves past it.
void normalize_xma_position(const XmaInput& in, XmaPosition& pos);

}  // namespace lr::audio
