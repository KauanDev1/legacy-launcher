// SPDX-License-Identifier: MIT
#include "runtime/audio/xma_context.h"

#include <atomic>
#include <cstring>

namespace lr::audio {

namespace {

uint32_t word(const uint8_t* c, int i) {
  uint32_t v;
  std::memcpy(&v, c + 4 * i, 4);
  return __builtin_bswap32(v);
}
void set_word(uint8_t* c, int i, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(c + 4 * i, &v, 4);
}
constexpr uint32_t field(uint32_t w, uint32_t at, uint32_t bits) { return (w >> at) & ((1u << bits) - 1); }
constexpr uint32_t put(uint32_t w, uint32_t at, uint32_t bits, uint32_t v) {
  const uint32_t mask = ((1u << bits) - 1) << at;
  return (w & ~mask) | ((v << at) & mask);
}

}  // namespace

XmaContext XmaContext::load(const uint8_t* c) {
  XmaContext x;
  const uint32_t w0 = word(c, 0), w1 = word(c, 1), w2 = word(c, 2), w3 = word(c, 3), w4 = word(c, 4), w9 = word(c, 9);
  x.input_packets[0] = field(w0, 0, 12);
  x.loop_count = field(w0, 12, 8);
  x.input_valid[0] = field(w0, 20, 1) != 0;
  x.input_valid[1] = field(w0, 21, 1) != 0;
  x.output_blocks = field(w0, 22, 5);
  x.output_write_offset = field(w0, 27, 5);
  x.input_packets[1] = field(w1, 0, 12);
  x.subframe_decode_count = field(w1, 20, 4);
  x.sample_rate_code = field(w1, 27, 2);
  x.stereo = field(w1, 29, 1) != 0;
  x.output_valid = field(w1, 31, 1) != 0;
  x.read_offset = field(w2, 0, 26);
  x.loop_start = field(w3, 0, 26);
  x.loop_end = field(w4, 0, 26);
  x.current_buffer = field(w4, 31, 1);
  x.input_address[0] = word(c, 5);
  x.input_address[1] = word(c, 6);
  x.output_address = word(c, 7);
  x.output_read_offset = field(w9, 0, 5);
  return x;
}

void XmaContext::store_state(uint8_t* c, const XmaContext& loaded) const {
  // Replaces the bits of `mask` in big-endian word i with those of `bits`.
  auto merge = [c](int i, uint32_t mask, uint32_t bits) {
    if (mask == 0) return;
    std::atomic_ref<uint32_t> word(*reinterpret_cast<uint32_t*>(c + 4 * i));
    uint32_t old = word.load();
    while (!word.compare_exchange_weak(
        old, __builtin_bswap32((__builtin_bswap32(old) & ~mask) | (bits & mask)))) {
    }
  };
  uint32_t mask = 0, bits = 0;
  auto change = [&mask, &bits](uint32_t at, uint32_t width, uint32_t was, uint32_t now) {
    if (was == now) return;
    mask = put(mask, at, width, ~0u);
    bits = put(bits, at, width, now);
  };
  change(12, 8, loaded.loop_count, loop_count);
  change(20, 1, loaded.input_valid[0], input_valid[0]);
  change(21, 1, loaded.input_valid[1], input_valid[1]);
  change(27, 5, loaded.output_write_offset, output_write_offset);
  merge(0, mask, bits);
  mask = bits = 0;
  change(31, 1, loaded.output_valid, output_valid);
  merge(1, mask, bits);
  mask = bits = 0;
  change(0, 26, loaded.read_offset, read_offset);
  merge(2, mask, bits);
  mask = bits = 0;
  change(31, 1, loaded.current_buffer, current_buffer);
  merge(4, mask, bits);
}

void XmaContext::store_all(uint8_t* c) const {
  set_word(c, 0, put(put(put(put(put(put(word(c, 0), 0, 12, input_packets[0]), 12, 8, loop_count), 20, 1,
                               input_valid[0]), 21, 1, input_valid[1]), 22, 5, output_blocks), 27, 5,
                     output_write_offset));
  set_word(c, 1, put(put(put(put(put(word(c, 1), 0, 12, input_packets[1]), 20, 4, subframe_decode_count), 27, 2,
                             sample_rate_code), 29, 1, stereo), 31, 1, output_valid));
  set_word(c, 2, put(word(c, 2), 0, 26, read_offset));
  set_word(c, 3, put(word(c, 3), 0, 26, loop_start));
  set_word(c, 4, put(put(word(c, 4), 0, 26, loop_end), 31, 1, current_buffer));
  set_word(c, 5, input_address[0]);
  set_word(c, 6, input_address[1]);
  set_word(c, 7, output_address);
  set_word(c, 9, put(word(c, 9), 0, 5, output_read_offset));
}

}  // namespace lr::audio
