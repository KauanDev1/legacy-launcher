// SPDX-License-Identifier: MIT
#include "runtime/audio/pacer.h"

#include "runtime/audio/mix.h"

namespace lr::audio {

namespace {
// 256 samples at 48 kHz are 16/3 ms: exact in nanoseconds only every third frame, so times are computed from the
// frame count.
std::chrono::nanoseconds frames_duration(uint64_t frames) {
  return std::chrono::nanoseconds(frames * kRenderFrameSamples * 1'000'000'000ULL / kSampleRate);
}
}  // namespace

uint32_t FramePacer::advance(Clock::time_point now, std::optional<size_t> queued) {
  const auto period = frames_duration(1);
  if (queued) {
    if (*queued < kLowWater) origin_ -= period / 4;
    else if (*queued > kHighWater) origin_ += period / 4;
  }
  due_ = origin_ + frames_duration(++frames_);
  if (now - due_ <= period * kMaxLate) return 0;
  const auto skipped = static_cast<uint32_t>((now - due_) / period);
  origin_ = now;
  frames_ = 0;
  due_ = now;
  return skipped;
}

}  // namespace lr::audio
