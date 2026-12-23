// SPDX-License-Identifier: MIT
// Register and context behaviour after Xenia's xma_decoder.cc and xma_context.cc (semantic reference only, no code
// copied). Unlike the console, a kick finishes before the store that made it returns.
#include "runtime/audio/xma_decoder.h"

#include <xmmintrin.h>

#include <algorithm>
#include <chrono>
#include <cstring>

#include "runtime/audio/mix.h"
#include "runtime/audio/xma_registers.h"
#include "runtime/audio/xma_stream.h"
#include "runtime/memory_map.h"

namespace lr::audio {

namespace {

constexpr uint32_t kSubframes = kXmaFrameSamples / kXmaSubframeSamples;
constexpr uint32_t kBlockBytes = 256;  // one subframe of one channel
constexpr int kMaxFramesPerPass = 512;  // bounds a pass over a corrupt or looping stream

// The host's floating point as it starts, for the decoder library: the calling guest thread may have flush-to-zero
// or another rounding mode on.
struct HostFloat {
  const unsigned int saved = _mm_getcsr();
  HostFloat() { _mm_setcsr(0x1F80); }
  ~HostFloat() { _mm_setcsr(saved); }
};

}  // namespace

void XmaDecoder::publish(uint32_t offset, uint32_t value) {
  std::memcpy(guest_ + kXmaRegisterBase + offset, &value, 4);  // little-endian, as the hardware
}

void XmaDecoder::set_context_array(uint32_t address, uint32_t physical) {
  array_ = address;
  publish(kRegContextArray, physical);
  // No context is ever "being decoded" when the guest looks: the title's library waits for the current context to
  // differ from the one it disables.
  publish(kRegCurrentContext, kContexts);
  publish(kRegNextContext, kContexts);
}

std::optional<uint32_t> XmaDecoder::allocate() {
  if (array_ == 0) return std::nullopt;
  uint32_t i = 0;
  {
    std::lock_guard<std::mutex> lock(allocation_mutex_);
    while (i < kContexts && allocated_[i]) ++i;
    if (i == kContexts) return std::nullopt;
    allocated_[i] = true;
    const uint64_t now = ++counters_.contexts;
    if (now > counters_.peak_contexts) counters_.peak_contexts = now;
  }
  State& s = states_[i];
  std::lock_guard<std::mutex> context(s.mutex);
  reset_locked(s);
  std::memset(context_memory(i), 0, kXmaContextBytes);
  return array_ + i * kXmaContextBytes;
}

bool XmaDecoder::release(uint32_t address) {
  const uint32_t at = address - array_;
  if (array_ == 0 || at % kXmaContextBytes != 0 || at / kXmaContextBytes >= kContexts) return false;
  const uint32_t i = at / kXmaContextBytes;
  State& s = states_[i];
  std::lock_guard<std::mutex> context(s.mutex);
  std::lock_guard<std::mutex> lock(allocation_mutex_);
  if (!allocated_[i]) return false;
  allocated_[i] = false;
  --counters_.contexts;
  reset_locked(s);
  std::memset(context_memory(i), 0, kXmaContextBytes);
  return true;
}

void XmaDecoder::write_register(uint32_t offset, uint32_t value) {
  auto bank = [offset](uint32_t first) -> std::optional<uint32_t> {
    if (offset < first || offset >= first + kRegisterBanks * 4 || offset % 4 != 0) return std::nullopt;
    return (offset - first) / 4 * 32;
  };
  auto each = [value](uint32_t first, auto&& f) {
    for (uint32_t bits = value; bits != 0; bits &= bits - 1)
      f(first + static_cast<uint32_t>(__builtin_ctz(bits)));
  };
  if (const auto first = bank(kRegKick)) {
    each(*first, [this](uint32_t i) { kick(i); });
  } else if (const auto first_locked = bank(kRegLock)) {
    // The decoder lets go of the context: it is between passes once its mutex is free.
    each(*first_locked, [this](uint32_t i) { std::lock_guard<std::mutex> wait(states_[i].mutex); });
  } else if (const auto first_cleared = bank(kRegClear)) {
    each(*first_cleared, [this](uint32_t i) { clear(i); });
  } else {
    ++counters_.unsupported_writes;
  }
}

XmaStats XmaDecoder::stats() const {
  XmaStats s;
  s.contexts = counters_.contexts;
  s.peak_contexts = counters_.peak_contexts;
  s.kicks = counters_.kicks;
  s.frames = counters_.frames;
  s.failed = counters_.failed;
  s.corrupt = counters_.corrupt;
  s.loops = counters_.loops;
  s.busy_us = counters_.busy_us;
  s.unsupported_writes = counters_.unsupported_writes;
  return s;
}

void XmaDecoder::reset_locked(State& s) {
  s.decoder.reset();
  s.rate = s.channels = 0;
  s.subframes = 0;
  s.wrote = false;
}

void XmaDecoder::clear(uint32_t index) {
  if (array_ == 0) return;
  State& s = states_[index];
  std::lock_guard<std::mutex> lock(s.mutex);
  reset_locked(s);
  uint8_t* const memory = context_memory(index);
  const XmaContext loaded = XmaContext::load(memory);
  XmaContext c = loaded;
  c.input_valid[0] = c.input_valid[1] = false;
  c.output_valid = false;
  c.read_offset = 0;
  c.output_write_offset = 0;
  c.store_state(memory, loaded);
}

void XmaDecoder::kick(uint32_t index) {
  if (array_ == 0) return;
  State& s = states_[index];
  ++counters_.kicks;
  const auto before = std::chrono::steady_clock::now();
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    const HostFloat host_float;
    decode_locked(s, context_memory(index));
  }
  const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - before);
  counters_.busy_us += static_cast<uint64_t>(us.count());
}

const uint8_t* XmaDecoder::input_buffer(const XmaContext& c, int i) const {
  const uint64_t bytes = uint64_t{c.input_packets[i]} * kXmaPacketBytes;
  if (!c.input_valid[i] || bytes == 0 || c.input_address[i] + bytes > runtime::kPhysicalSize) return nullptr;
  return guest_ + runtime::kPhysicalViewA0 + c.input_address[i];
}

// Decodes the next frame of the context's input into s.pcm and moves the input position. false when the input has
// nothing (more) to give.
bool XmaDecoder::next_frame_locked(State& s, XmaContext& c) {
  XmaInput in;
  for (int i = 0; i < 2; ++i) {
    in.data[i] = input_buffer(c, i);
    in.packets[i] = c.input_packets[i];
  }
  XmaFrame frame;
  const XmaRead read = read_xma_frame(in, {c.current_buffer, c.read_offset}, frame);
  // The buffer the position leaves is used up.
  auto move_to = [&c](XmaPosition p) {
    if (p.buffer != c.current_buffer) {
      c.input_valid[c.current_buffer] = false;
      c.current_buffer = p.buffer;
    }
    c.read_offset = p.offset;
  };
  if (read == XmaRead::NeedData) {
    move_to(frame.next);
    return false;
  }
  if (read == XmaRead::Corrupt) {
    move_to(frame.next);
    ++counters_.corrupt;
    s.pcm = XmaPcm{};
    s.subframes = 0;
    return true;
  }
  if (!s.decoder || s.rate != c.sample_rate() || s.channels != (c.stereo ? 2u : 1u)) {
    s.rate = c.sample_rate();
    s.channels = c.stereo ? 2 : 1;
    s.decoder = backend_ ? backend_->create(s.rate, s.channels) : nullptr;
  }
  bool ok = true;
  if (s.decoder) ok = s.decoder->decode(frame.data, frame.bits, s.pcm);
  else s.pcm = XmaPcm{};
  s.subframes = kSubframes;
  const bool loop = c.loop_count != 0 && frame.at.buffer == c.current_buffer && frame.at.offset == c.loop_end;
  if (loop) {
    c.read_offset = c.loop_start;
    if (c.loop_count != 255) --c.loop_count;
  } else {
    move_to(frame.next);
  }
  ++counters_.frames;
  if (!ok) ++counters_.failed;
  if (loop) ++counters_.loops;
  return true;
}

void XmaDecoder::decode_locked(State& s, uint8_t* context) {
  const XmaContext loaded = XmaContext::load(context);
  XmaContext c = loaded;
  const uint32_t channels = c.stereo ? 2 : 1;
  const uint64_t ring_bytes = uint64_t{c.output_blocks} * kBlockBytes;
  if (!c.output_valid || c.output_blocks < channels || c.output_address == 0 ||
      c.output_address + ring_bytes > runtime::kPhysicalSize)
    return;
  // The write offset is the decoder's to move: a title that rewrote it, or changed the ring, set the context up for
  // another sound. Where it reads from does not tell: streaming refills a buffer and points the decoder back at it.
  if (s.wrote && (c.output_write_offset != s.write_offset || c.output_address != s.output_address)) reset_locked(s);
  uint8_t* const ring = guest_ + runtime::kPhysicalViewA0 + c.output_address;
  const uint32_t blocks = c.output_blocks, read = c.output_read_offset % blocks;
  uint32_t write = c.output_write_offset % blocks;
  // Equal offsets on a valid ring mean empty: a full one is marked invalid.
  uint32_t free = read == write ? blocks : (read + blocks - write) % blocks;
  const uint32_t chunk = std::clamp<uint32_t>(c.subframe_decode_count, 1, kSubframes);
  bool wrote = false;
  for (int frames = 0; frames < kMaxFramesPerPass;) {
    if (s.subframes == 0) {
      if (free < std::min(chunk, blocks / channels) * channels) break;
      if (!next_frame_locked(s, c)) break;
      ++frames;
      continue;
    }
    const uint32_t n = std::min({chunk, s.subframes, blocks / channels});
    if (free < n * channels) break;
    for (uint32_t k = 0; k < n; ++k, --s.subframes) {
      const uint32_t first = (kSubframes - s.subframes) * kXmaSubframeSamples;
      for (uint32_t i = 0; i < kXmaSubframeSamples * channels; ++i) {
        const auto v = static_cast<uint16_t>(to_s16(s.pcm.samples[i % channels][first + i / channels]));
        uint8_t* const p = ring + ((write + i / kXmaSubframeSamples) % blocks) * kBlockBytes +
                           (i % kXmaSubframeSamples) * 2;
        p[0] = static_cast<uint8_t>(v >> 8);
        p[1] = static_cast<uint8_t>(v);
      }
      write = (write + channels) % blocks;
      free -= channels;
      wrote = true;
    }
  }
  c.output_write_offset = write;
  if (wrote && write == read) c.output_valid = false;
  c.store_state(context, loaded);
  s.wrote = true;
  s.write_offset = c.output_write_offset;
  s.output_address = c.output_address;
}

}  // namespace lr::audio
