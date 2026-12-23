// SPDX-License-Identifier: MIT
#pragma once

#include <pthread.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "common/result.h"
#include "runtime/audio/mix.h"
#include "runtime/audio/output.h"
#include "runtime/audio/wav_writer.h"
#include "runtime/kernel/dispatcher.h"

// The console's XAudio render driver (docs/architecture.md, "Áudio"). While a client is registered, a kernel
// internal guest thread calls its callback once per 256 samples of 48 kHz; the guest mixes one frame and hands it
// back with XAudioSubmitRenderDriverFrame. Each period one queued frame of every client is downmixed, added and
// written to the output device and/or the WAV file; a period without a frame is written as silence.

namespace lr::kernel {

class Kernel;
class GuestThread;

struct AudioStats {
  uint64_t periods = 0;    // 256-sample periods elapsed (callback or skipped)
  uint64_t callbacks = 0;  // guest callbacks run
  uint64_t submitted = 0;  // frames the guest submitted
  uint64_t dropped = 0;    // submitted frames over the queue limit, thrown away
  uint64_t silent = 0;     // periods with no submitted frame to play
  uint64_t skipped = 0;    // periods dropped after a stall
  uint64_t underruns = 0;  // times the output device had run dry
  uint64_t callback_us = 0;      // time spent in guest callbacks
  uint64_t max_callback_us = 0;  // the longest one
  audio::MixStats mix;
};

class AudioDriver {
 public:
  static constexpr uint32_t kHandleBase = 0x41550000;  // 'AU' << 16 | client index (as Xenia)
  static constexpr uint32_t kMaxClients = 8;
  static constexpr size_t kMaxQueuedFrames = 32;  // per client, about 170 ms

  explicit AudioDriver(Kernel& k);
  ~AudioDriver();
  AudioDriver(const AudioDriver&) = delete;
  AudioDriver& operator=(const AudioDriver&) = delete;

  // Before the guest runs.
  void set_output(std::unique_ptr<audio::Output> output);
  Result<void> open_wav(const std::filesystem::path& path);
  void set_volume(float volume);
  // false (--audio off): clients are accepted and never called, so the guest mixes and decodes nothing.
  void set_enabled(bool enabled);

  // Starts calling callback(&argument) (r3 points at a guest word holding `argument`, as the console) and returns
  // the client's handle; nullopt when all kMaxClients are taken or guest memory is out.
  std::optional<uint32_t> register_client(uint32_t callback, uint32_t argument);
  // Once it returns, the client's callback is never called again; a running one is waited for, up to 100 ms (the
  // caller may hold a lock the callback wants). false for a handle that is not registered.
  bool unregister_client(uint32_t handle);
  // Queues one render frame (audio::kRenderFrameBytes of guest memory). false for a handle that is not registered.
  bool submit(uint32_t handle, std::span<const std::byte> samples);

  // Whether the audio thread may still wake a guest thread: a client is registered and the thread is not itself
  // blocked forever in `waits` (deadlock detector).
  bool has_pending_work(const std::vector<WaitInfo>& waits) const;

  AudioStats stats() const;
  // Stops and joins the thread (Kernel's destructor). Idempotent.
  void shutdown();
  // Completes the WAV file and returns the exit report line, "" when no client ever registered.
  std::string finish();

 private:
  struct Client {
    bool used = false;
    bool closing = false;  // being unregistered: not used any more, and not free yet
    uint32_t callback = 0;
    uint32_t argument_word = 0;  // guest address of the word holding the argument
    std::deque<audio::StereoFrame> queue;
  };

  bool start_thread_locked();
  static void* thread_main(void* self);
  static void thread_body(void* self);
  void loop();
  void write_period_locked();

  Kernel& kernel_;
  mutable std::mutex mutex_;
  std::condition_variable cv_;       // the thread waits here for its next period
  std::condition_variable idle_cv_;  // signaled when a callback returns
  std::array<Client, kMaxClients> clients_;
  uint32_t running_callback_ = kMaxClients;  // index of the client whose callback is running
  std::unique_ptr<audio::Output> output_;
  std::optional<audio::WavWriter> wav_;
  float volume_ = 1.0f;
  bool enabled_ = true;
  AudioStats stats_;
  bool ever_registered_ = false;
  bool output_primed_ = false;
  bool stop_ = false;
  bool started_ = false;
  pthread_t thread_{};
  std::atomic<uint32_t> token_{0};  // the audio thread's KTHREAD (its dispatcher token)
  std::shared_ptr<GuestThread> guest_thread_;
};

}  // namespace lr::kernel
