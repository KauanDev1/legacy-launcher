// SPDX-License-Identifier: MIT
// Semantics follow Xenia's audio_system.cc (semantic reference only, no code copied): the callback gets a pointer to
// a guest word holding its argument, and is paced by the output, one frame per call.
#include "runtime/kernel/audio_driver.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "runtime/audio/pacer.h"
#include "runtime/be.h"
#include "runtime/guest_thread.h"
#include "runtime/kernel/glue.h"
#include "runtime/kernel/guest_structs.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/threads.h"

namespace lr::kernel {

namespace {
// The XAudio thread's console processor: one of the two XAudio2 uses by default. A guess; per-processor guest data
// only needs it to differ from the other host-side guest threads' (the kernel worker runs on 0).
constexpr uint8_t kAudioCpu = 5;
constexpr uint32_t kStackSize = 0x40000;
constexpr uint64_t kWavFlushPeriods = 188;       // about once a second
constexpr uint64_t kMaxSilencePeriods = 188 * 10;  // a stall longer than 10 s is not written out in full
constexpr uint32_t kLoggedStalls = 10;
constexpr std::chrono::milliseconds kUnregisterWait{100};
}  // namespace

AudioDriver::AudioDriver(Kernel& k) : kernel_(k) {}

AudioDriver::~AudioDriver() { shutdown(); }

void AudioDriver::set_output(std::unique_ptr<audio::Output> output) {
  std::lock_guard<std::mutex> lock(mutex_);
  output_ = std::move(output);
}

Result<void> AudioDriver::open_wav(const std::filesystem::path& path) {
  LR_TRY_ASSIGN(wav, audio::WavWriter::create(path));
  std::lock_guard<std::mutex> lock(mutex_);
  wav_.emplace(std::move(wav));
  return {};
}

void AudioDriver::set_volume(float volume) {
  std::lock_guard<std::mutex> lock(mutex_);
  volume_ = volume;
}

void AudioDriver::set_enabled(bool enabled) {
  std::lock_guard<std::mutex> lock(mutex_);
  enabled_ = enabled;
}

std::optional<uint32_t> AudioDriver::register_client(uint32_t callback, uint32_t argument) {
  const uint32_t word = kernel_.pool_alloc(4, 0x41554449 /* "AUDI" */);
  if (word == 0) return std::nullopt;
  *kernel_.memory().translate<runtime::be<uint32_t>>(word) = argument;
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it =
      std::find_if(clients_.begin(), clients_.end(), [](const Client& c) { return !c.used && !c.closing; });
  if (it == clients_.end() || (enabled_ && !start_thread_locked())) {
    kernel_.pool_free(word);
    return std::nullopt;
  }
  *it = Client{};
  it->used = true;
  it->callback = callback;
  it->argument_word = word;
  if (enabled_) {
    ever_registered_ = true;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    std::fprintf(stderr, "[audio] render driver client registered at %.3f\n", now);
  }
  cv_.notify_all();
  return kHandleBase | static_cast<uint32_t>(it - clients_.begin());
}

bool AudioDriver::unregister_client(uint32_t handle) {
  const uint32_t index = handle - kHandleBase;
  std::unique_lock<std::mutex> lock(mutex_);
  if (index >= kMaxClients || !clients_[index].used) return false;
  clients_[index].used = false;
  clients_[index].closing = true;  // the wait below lets go of the lock: nobody else may take the slot meanwhile
  // Waits for a running callback, but not forever: the caller may hold a lock that callback is waiting for.
  const bool idle = current_thread() == guest_thread_.get() ||
                    idle_cv_.wait_for(lock, kUnregisterWait, [&] { return running_callback_ != index; });
  // A callback still running may read its argument word: that word is then left allocated.
  if (idle && current_thread() != guest_thread_.get()) kernel_.pool_free(clients_[index].argument_word);
  clients_[index] = Client{};
  return true;
}

bool AudioDriver::submit(uint32_t handle, std::span<const std::byte> samples) {
  const uint32_t index = handle - kHandleBase;
  std::lock_guard<std::mutex> lock(mutex_);
  if (index >= kMaxClients || !clients_[index].used) return false;
  ++stats_.submitted;
  auto& queue = clients_[index].queue;
  if (queue.size() >= kMaxQueuedFrames) {
    ++stats_.dropped;
    return true;
  }
  audio::downmix_frame(samples, volume_, queue.emplace_back(), stats_.mix);
  return true;
}

bool AudioDriver::has_pending_work(const std::vector<WaitInfo>& waits) const {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!started_ || std::none_of(clients_.begin(), clients_.end(), [](const Client& c) { return c.used; }))
      return false;
  }
  const uint32_t token = token_.load();
  return std::none_of(waits.begin(), waits.end(), [token](const WaitInfo& w) {
    return w.thread_token == token && w.infinite && !(w.alertable && w.apc_pending);
  });
}

AudioStats AudioDriver::stats() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return stats_;
}

bool AudioDriver::start_thread_locked() {
  if (stop_) return false;
  if (started_) return true;
  auto t = create_internal_guest_thread(kStackSize, kAudioThreadId);
  if (!t) return false;
  guest_thread_ = std::move(t.value());
  kernel_.memory().translate<X_KPCR>(guest_thread_->pcr())->current_cpu = kAudioCpu;
  token_.store(guest_thread_->kthread());
  pthread_attr_t attr;
  ::pthread_attr_init(&attr);
  ::pthread_attr_setstacksize(&attr, runtime::kHostStackSize);
  const int rc = ::pthread_create(&thread_, &attr, &AudioDriver::thread_main, this);
  ::pthread_attr_destroy(&attr);
  if (rc != 0) return false;
  started_ = true;
  return true;
}

void* AudioDriver::thread_main(void* self) {
  auto* driver = static_cast<AudioDriver*>(self);
  driver->guest_thread_->run_internal(&AudioDriver::thread_body, self);
  return nullptr;
}

void AudioDriver::thread_body(void* self) { static_cast<AudioDriver*>(self)->loop(); }

// One period: the oldest queued frame of every client, added and clipped.
void AudioDriver::write_period_locked() {
  audio::StereoFrame out{};
  bool any = false;
  for (Client& c : clients_) {
    if (!c.used || c.queue.empty()) continue;
    const audio::StereoFrame& f = c.queue.front();
    for (size_t i = 0; i < out.size(); ++i) {
      const float sum = out[i] + f[i];
      if (std::fabs(sum) > 1.0f) ++stats_.mix.clipped;
      stats_.mix.peak = std::max(stats_.mix.peak, std::fabs(sum));
      out[i] = std::clamp(sum, -1.0f, 1.0f);
    }
    c.queue.pop_front();
    any = true;
  }
  if (!any) ++stats_.silent;
  if (output_) {
    if (output_primed_ && output_->queued() == 0) ++stats_.underruns;
    output_->write(out);
    output_primed_ = true;
  }
  if (wav_) wav_->write(out);
}

void AudioDriver::loop() {
  std::optional<audio::FramePacer> pacer;
  uint32_t stalls = 0;
  std::unique_lock<std::mutex> lock(mutex_);
  while (!stop_) {
    const bool idle = std::none_of(clients_.begin(), clients_.end(), [](const Client& c) { return c.used; });
    if (idle) {
      pacer.reset();
      output_primed_ = false;
      cv_.wait(lock);
      continue;
    }
    if (!pacer) pacer.emplace(std::chrono::steady_clock::now());
    if (cv_.wait_until(lock, pacer->due(), [this] { return stop_; })) break;
    for (uint32_t i = 0; i < kMaxClients && !stop_; ++i) {
      if (!clients_[i].used) continue;
      const uint32_t callback = clients_[i].callback;
      const uint64_t args[] = {clients_[i].argument_word};
      running_callback_ = i;
      ++stats_.callbacks;
      lock.unlock();
      const auto before = std::chrono::steady_clock::now();
      (void)call_guest(callback, args);
      const auto us = static_cast<uint64_t>(
          std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - before).count());
      lock.lock();
      stats_.callback_us += us;
      stats_.max_callback_us = std::max(stats_.max_callback_us, us);
      running_callback_ = kMaxClients;
      idle_cv_.notify_all();
    }
    write_period_locked();
    ++stats_.periods;
    const std::optional<size_t> queued = output_ ? std::optional<size_t>(output_->queued()) : std::nullopt;
    const uint32_t skipped = pacer->advance(std::chrono::steady_clock::now(), queued);
    if (skipped != 0) {
      if (++stalls <= kLoggedStalls)
        std::fprintf(stderr, "[audio] the render driver stalled: %u periods skipped (longest callback %.1f ms)\n",
                     skipped, static_cast<double>(stats_.max_callback_us) / 1000.0);
      stats_.skipped += skipped;
      stats_.periods += skipped;
      // The WAV file keeps the wall-clock timeline: the gap is silence, as it was on the device.
      const audio::StereoFrame silence{};
      if (wav_)
        for (uint64_t k = 0; k < std::min<uint64_t>(skipped, kMaxSilencePeriods); ++k) wav_->write(silence);
    }
    if (wav_ && stats_.periods % kWavFlushPeriods == 0) (void)wav_->flush();
  }
}

void AudioDriver::shutdown() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
    cv_.notify_all();
    if (!started_) return;
    started_ = false;
  }
  ::pthread_join(thread_, nullptr);
  guest_thread_.reset();
}

std::string AudioDriver::finish() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (wav_) {
    if (auto r = wav_->flush(); !r) std::fprintf(stderr, "warning: %s\n", r.error().message.c_str());
  }
  if (!ever_registered_) return {};
  const AudioStats& s = stats_;
  char line[640];
  std::snprintf(line, sizeof line,
                "[audio] driver: periods=%llu callbacks=%llu submitted=%llu silent=%llu skipped=%llu dropped=%llu "
                "underruns=%llu peak=%.3f clipped=%llu invalid=%llu channel_peaks=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f "
                "callback_ms=%.1f max_callback_ms=%.1f",
                static_cast<unsigned long long>(s.periods), static_cast<unsigned long long>(s.callbacks),
                static_cast<unsigned long long>(s.submitted), static_cast<unsigned long long>(s.silent),
                static_cast<unsigned long long>(s.skipped), static_cast<unsigned long long>(s.dropped),
                static_cast<unsigned long long>(s.underruns), static_cast<double>(s.mix.peak),
                static_cast<unsigned long long>(s.mix.clipped), static_cast<unsigned long long>(s.mix.invalid),
                static_cast<double>(s.mix.channel_peak[0]), static_cast<double>(s.mix.channel_peak[1]),
                static_cast<double>(s.mix.channel_peak[2]), static_cast<double>(s.mix.channel_peak[3]),
                static_cast<double>(s.mix.channel_peak[4]), static_cast<double>(s.mix.channel_peak[5]),
                static_cast<double>(s.callback_us) / 1000.0, static_cast<double>(s.max_callback_us) / 1000.0);
  return line;
}

}  // namespace lr::kernel
