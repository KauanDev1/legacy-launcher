// SPDX-License-Identifier: MIT
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace lr::audio {

// When the render driver callback is due: once per 256 samples of 48 kHz (187.5 Hz) on the steady clock, without
// drifting. With an output device, the schedule is nudged by the number of samples still queued there, so it
// follows the device's clock. Not thread-safe.
class FramePacer {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr size_t kLowWater = 1024;   // queued samples below this: call a quarter of a period earlier
  static constexpr size_t kHighWater = 3072;  // above this: a quarter of a period later
  static constexpr uint32_t kMaxLate = 8;     // periods behind before the backlog is dropped, not caught up

  explicit FramePacer(Clock::time_point start) : origin_(start), due_(start) {}
  Clock::time_point due() const { return due_; }
  // Schedules the callback after the one that was due. `queued`: samples waiting in the output device, nullopt
  // without one. Returns how many whole periods were skipped because `now` was more than kMaxLate behind.
  uint32_t advance(Clock::time_point now, std::optional<size_t> queued);

 private:
  Clock::time_point origin_, due_;
  uint64_t frames_ = 0;
};

}  // namespace lr::audio
