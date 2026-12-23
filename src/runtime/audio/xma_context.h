// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

// The 64-byte XMA hardware context in guest memory: 16 big-endian words the title's XMA library fills and reads,
// and the decoder updates. Field layout after Xenia's XMA_CONTEXT_DATA (semantic reference only, no code copied).
namespace lr::audio {

inline constexpr uint32_t kXmaContextBytes = 64;

struct XmaContext {
  // Input: two buffers of 2048-byte packets, used in turn.
  uint32_t input_packets[2] = {0, 0};
  bool input_valid[2] = {false, false};
  uint32_t input_address[2] = {0, 0};  // physical
  uint32_t current_buffer = 0;
  uint32_t read_offset = 0;  // in bits from the start of the current buffer
  // Loop: after the frame at loop_end, back to loop_start; 255 = forever.
  uint32_t loop_count = 0, loop_start = 0, loop_end = 0;
  // Output: a ring of 256-byte blocks of 16-bit big-endian PCM, stereo interleaved.
  uint32_t output_address = 0;  // physical
  uint32_t output_blocks = 0;
  uint32_t output_write_offset = 0, output_read_offset = 0;  // in blocks
  bool output_valid = false;
  uint32_t subframe_decode_count = 0;
  uint32_t sample_rate_code = 0;  // 0..3: 24000, 32000, 44100, 48000 Hz
  bool stereo = false;

  uint32_t sample_rate() const {
    constexpr uint32_t kRates[4] = {24000, 32000, 44100, 48000};
    return kRates[sample_rate_code & 3];
  }

  static XmaContext load(const uint8_t* context);
  // Writes back what the hardware changed since `loaded` (read position, current buffer, input buffers given up,
  // loop count, output write offset and validity): only the fields that differ, merged into each word atomically, so
  // what the title wrote meanwhile stays.
  void store_state(uint8_t* context, const XmaContext& loaded) const;
  // Writes every field (tests and the context's initial state).
  void store_all(uint8_t* context) const;
};

}  // namespace lr::audio
