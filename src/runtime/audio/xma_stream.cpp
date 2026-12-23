// SPDX-License-Identifier: MIT
#include "runtime/audio/xma_stream.h"

#include <algorithm>

namespace lr::audio {

namespace {

constexpr uint32_t kHeaderBits = 32;
constexpr uint32_t kLengthBits = 15;
constexpr uint32_t kNoFrame = 0x7FFF;
constexpr int kMaxPacketSteps = 1024;  // bounds the walk over empty packets of a corrupt stream

uint32_t bits_at(const uint8_t* data, uint64_t at, uint32_t bits) {
  uint32_t v = 0;
  for (uint32_t i = 0; i < bits; ++i, ++at) v = v << 1 | ((data[at / 8] >> (7 - at % 8)) & 1u);
  return v;
}

struct Header {
  uint32_t frames, first_offset, skip;
};

Header header(const uint8_t* buffer, uint32_t packet) {
  const uint8_t* p = buffer + uint64_t{packet} * kXmaPacketBytes;
  return {bits_at(p, 0, 6), bits_at(p, 6, 15), bits_at(p, 24, 8)};
}

// A packet of the current stream: buffer and index.
struct Packet {
  uint32_t buffer, index;
};

// Moves an index past a buffer's end into the other buffer. false when the needed buffer is not valid (the packet
// is left naming the buffer that is waited for, or the current one when nothing was passed).
bool resolve(const XmaInput& in, Packet& p) {
  for (int i = 0; i < 2; ++i) {
    if (in.data[p.buffer] == nullptr || in.packets[p.buffer] == 0) return false;
    if (p.index < in.packets[p.buffer]) return true;
    p.index -= in.packets[p.buffer];
    p.buffer ^= 1;
  }
  return false;
}

// Appends `count` bits of the stream, from bit `at` of packet `p` on, into `out`. `p` and `at` end up just past them.
bool gather(const XmaInput& in, Packet& p, uint32_t& at, uint32_t count, std::vector<uint8_t>& out, uint32_t& filled) {
  while (count != 0) {
    if (at >= kXmaPacketBits) {
      Packet q{p.buffer, p.index + 1 + header(in.data[p.buffer], p.index).skip};
      if (!resolve(in, q)) return false;
      p = q;
      at = kHeaderBits;
    }
    const uint8_t* packet = in.data[p.buffer] + uint64_t{p.index} * kXmaPacketBytes;
    const uint32_t n = std::min(count, kXmaPacketBits - at);
    out.resize((filled + n + 7) / 8, 0);
    for (uint32_t i = 0; i < n; ++i, ++filled)
      if ((packet[(at + i) / 8] >> (7 - (at + i) % 8)) & 1) out[filled / 8] |= static_cast<uint8_t>(0x80 >> (filled % 8));
    at += n;
    count -= n;
  }
  return true;
}

}  // namespace

void normalize_xma_position(const XmaInput& in, XmaPosition& pos) {
  Packet p{pos.buffer, pos.offset / kXmaPacketBits};
  if (!resolve(in, p) && p.buffer == pos.buffer) return;
  const uint32_t within = std::max(pos.offset % kXmaPacketBits, kHeaderBits);
  pos = {p.buffer, p.index * kXmaPacketBits + within};
}

XmaRead read_xma_frame(const XmaInput& in, XmaPosition pos, XmaFrame& out) {
  out.bits = 0;
  out.data.clear();
  out.next = pos;
  Packet p{pos.buffer & 1, pos.offset / kXmaPacketBits};
  uint32_t at = pos.offset % kXmaPacketBits;
  Header h{};
  for (int step = 0;; ++step) {
    if (!resolve(in, p) || step >= kMaxPacketSteps) {
      out.next = {p.buffer, p.index * kXmaPacketBits + at};
      return XmaRead::NeedData;
    }
    h = header(in.data[p.buffer], p.index);
    const uint32_t first = kHeaderBits + h.first_offset;
    if (h.frames != 0 && h.first_offset != kNoFrame && first < kXmaPacketBits) {
      // The frame at or after `at`: walk the lengths of the ones before it. Only a frame's last bits can leave the
      // packet, so every start is inside it.
      uint32_t start = first, index = 0;
      while (start < at && index < h.frames) {
        Packet q = p;
        uint32_t end = start;
        std::vector<uint8_t> len;
        uint32_t filled = 0;
        if (!gather(in, q, end, kLengthBits, len, filled)) break;
        const uint32_t length = bits_at(len.data(), 0, kLengthBits);
        if (length <= kLengthBits || length == kNoFrame) break;
        start += length;
        ++index;
      }
      if (index < h.frames && start < kXmaPacketBits && start >= at) {
        at = start;
        out.at = {p.buffer, p.index * kXmaPacketBits + at};
        const XmaPosition next_packet{p.buffer, (p.index + 1 + h.skip) * kXmaPacketBits};
        Packet q = p;
        uint32_t end = at, filled = 0;
        if (!gather(in, q, end, kLengthBits, out.data, filled)) {
          out.next = out.at;
          return XmaRead::NeedData;
        }
        const uint32_t length = bits_at(out.data.data(), 0, kLengthBits);
        if (length <= kLengthBits || length == kNoFrame) {
          out.data.clear();
          out.next = next_packet;
          normalize_xma_position(in, out.next);
          return XmaRead::Corrupt;
        }
        if (!gather(in, q, end, length - kLengthBits, out.data, filled)) {
          out.data.clear();
          out.next = out.at;
          return XmaRead::NeedData;
        }
        out.bits = length;
        out.next = index + 1 < h.frames && at + length < kXmaPacketBits
                       ? XmaPosition{p.buffer, p.index * kXmaPacketBits + at + length}
                       : next_packet;
        normalize_xma_position(in, out.next);
        return XmaRead::Frame;
      }
    }
    p.index += 1 + h.skip;
    at = kHeaderBits;
  }
}

}  // namespace lr::audio
