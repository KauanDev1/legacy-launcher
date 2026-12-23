// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>

#include "runtime/audio/frame_decoder.h"
#include "runtime/audio/xma_context.h"

// The console's XMA decoder (docs/architecture.md, "Áudio"): an array of 320 contexts in physical memory and
// registers that act on them by index. A kick decodes on the calling thread, at once, until the context's output
// ring is full or its input runs out, so no kick can be lost and a lock only has to wait for a decode in progress.
namespace lr::audio {

struct XmaStats {
  uint64_t contexts = 0;  // allocated and not released
  uint64_t peak_contexts = 0;
  uint64_t kicks = 0;     // per context
  uint64_t frames = 0;    // decoded
  uint64_t failed = 0;    // frames the decoder refused (silence)
  uint64_t corrupt = 0;   // impossible frame lengths
  uint64_t loops = 0;
  uint64_t busy_us = 0;  // time spent in kicks, on the storing threads
  uint64_t unsupported_writes = 0;  // register writes with no known meaning
};

class XmaDecoder {
 public:
  static constexpr uint32_t kContexts = 320;
  static constexpr uint32_t kArrayBytes = kContexts * kXmaContextBytes;
  // Byte offsets into the register block. The registers hold little-endian values. Index, not offset, in Xenia's
  // register table: offset = 4 * index.
  static constexpr uint32_t kRegContextArray = 0x600 * 4;   // physical address of the array (read by the guest)
  static constexpr uint32_t kRegCurrentContext = 0x606 * 4;  // context being decoded (read)
  static constexpr uint32_t kRegNextContext = 0x607 * 4;
  static constexpr uint32_t kRegKick = 0x650 * 4;   // 10 registers, one bit per context
  static constexpr uint32_t kRegLock = 0x690 * 4;   // 10
  static constexpr uint32_t kRegClear = 0x6A0 * 4;  // 10
  static constexpr uint32_t kRegisterBanks = kContexts / 32;

  // `guest`: the base of the guest address space (the physical views and the registers are read through it).
  explicit XmaDecoder(uint8_t* guest) : guest_(guest) {}
  XmaDecoder(const XmaDecoder&) = delete;
  XmaDecoder& operator=(const XmaDecoder&) = delete;

  // Before the guest runs. nullptr (the default): every stream decodes to silence.
  void set_backend(std::unique_ptr<DecoderBackend> backend) { backend_ = std::move(backend); }

  // The array at guest `address`, physical `physical`, kArrayBytes long and zeroed: publishes the registers.
  void set_context_array(uint32_t address, uint32_t physical);
  bool has_context_array() const { return array_ != 0; }

  // The guest address of a free, zeroed context; nullopt when all are taken or there is no array.
  std::optional<uint32_t> allocate();
  // false unless `address` is a context allocate() returned and that is not released.
  bool release(uint32_t address);

  // A guest store of register value `value` at byte `offset` of the register block.
  void write_register(uint32_t offset, uint32_t value);

  XmaStats stats() const;

 private:
  struct State {
    std::mutex mutex;
    std::unique_ptr<FrameDecoder> decoder;
    uint32_t rate = 0, channels = 0;
    XmaPcm pcm;
    uint32_t subframes = 0;  // of pcm, still to be written out
    // The output ring as the last pass left it.
    bool wrote = false;
    uint32_t write_offset = 0, output_address = 0;
  };

  void kick(uint32_t index);
  void clear(uint32_t index);
  void reset_locked(State& s);
  void decode_locked(State& s, uint8_t* context);
  bool next_frame_locked(State& s, XmaContext& c);
  const uint8_t* input_buffer(const XmaContext& c, int i) const;
  uint8_t* context_memory(uint32_t index) const { return guest_ + array_ + index * kXmaContextBytes; }
  void publish(uint32_t offset, uint32_t value);

  uint8_t* const guest_;
  std::unique_ptr<DecoderBackend> backend_;
  uint32_t array_ = 0;
  std::array<State, kContexts> states_;
  // Lock order: a context's mutex, then allocation_mutex_, never the other way round (a thread creating a context
  // while another decodes one would deadlock). The counters take no lock.
  std::mutex allocation_mutex_;
  std::array<bool, kContexts> allocated_{};
  struct Counters {
    std::atomic<uint64_t> contexts{0}, peak_contexts{0}, kicks{0}, frames{0}, failed{0}, corrupt{0}, loops{0},
        busy_us{0}, unsupported_writes{0};
  } counters_;
};

}  // namespace lr::audio
