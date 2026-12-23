// SPDX-License-Identifier: MIT
// Synthetic XMA2 streams for the decoder tests: frames of a given length whose payload carries an id, laid out in
// 2048-byte packets with their headers. No real audio: the fake frame decoder reads the id back.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lr::testing {

inline void put_bits(std::vector<uint8_t>& out, size_t at, uint32_t value, uint32_t bits) {
  for (uint32_t i = 0; i < bits; ++i, ++at) {
    const uint8_t mask = static_cast<uint8_t>(0x80 >> (at % 8));
    if ((value >> (bits - 1 - i)) & 1) out[at / 8] |= mask;
    else out[at / 8] &= static_cast<uint8_t>(~mask);
  }
}

inline uint32_t get_bits(const uint8_t* data, size_t at, uint32_t bits) {
  uint32_t v = 0;
  for (uint32_t i = 0; i < bits; ++i, ++at) v = v << 1 | ((data[at / 8] >> (7 - at % 8)) & 1);
  return v;
}

// A frame of `bits` bits: its 15-bit length, the 16-bit `id`, a pattern derived from the id and a last bit of 1.
inline std::vector<uint8_t> xma_frame(uint32_t id, uint32_t bits) {
  std::vector<uint8_t> f((bits + 7) / 8, 0);
  put_bits(f, 0, bits, 15);
  put_bits(f, 15, id, 16);
  for (uint32_t i = 31; i < bits - 1; ++i) put_bits(f, i, ((i * 7 + id) >> 2) & 1, 1);
  put_bits(f, bits - 1, 1, 1);
  return f;
}

struct XmaTestFrame {
  uint32_t id, bits;
};

constexpr size_t kXmaPacketBits = 2048 * 8, kXmaPayloadBits = kXmaPacketBits - 32;

// The packets of one stream holding `frames` back to back. `skip`: the packet_skip_count of every header; skipped
// packets are filled with 0xEE (another stream's data).
inline std::vector<uint8_t> xma_packets(const std::vector<XmaTestFrame>& frames, uint32_t skip = 0) {
  size_t total = 0;
  for (const auto& f : frames) total += f.bits;
  const size_t count = (total + kXmaPayloadBits - 1) / kXmaPayloadBits;
  const size_t stride = 1 + skip;
  std::vector<uint8_t> out(count * stride * 2048, 0xEE);
  std::vector<uint32_t> frame_count(count, 0), first(count, 0x7FFF);
  auto payload_bit = [&](size_t at) { return (at / kXmaPayloadBits) * stride * kXmaPacketBits + 32 + at % kXmaPayloadBits; };
  for (size_t p = 0; p < count; ++p)
    for (size_t i = 0; i < 2048; ++i) out[p * stride * 2048 + i] = 0;
  size_t at = 0;
  for (const auto& f : frames) {
    const size_t p = at / kXmaPayloadBits;
    if (frame_count[p]++ == 0) first[p] = static_cast<uint32_t>(at % kXmaPayloadBits);
    const std::vector<uint8_t> bytes = xma_frame(f.id, f.bits);
    for (uint32_t i = 0; i < f.bits; ++i) put_bits(out, payload_bit(at + i), get_bits(bytes.data(), i, 1), 1);
    at += f.bits;
  }
  for (size_t p = 0; p < count; ++p) {
    const size_t header = p * stride * kXmaPacketBits;
    put_bits(out, header, frame_count[p], 6);
    put_bits(out, header + 6, first[p], 15);
    put_bits(out, header + 21, 1, 3);  // metadata: XMA2
    put_bits(out, header + 24, skip, 8);
  }
  return out;
}

}  // namespace lr::testing
