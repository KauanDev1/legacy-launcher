// SPDX-License-Identifier: MIT
// The frame's command stream (Task 20; several submissions in flight since ADR 0005 M21): command buffers shared by
// the draws, the EDRAM clears and resolves and the render-target initialisation, submitted at sync points instead of
// once per operation. submit() hands what was recorded to the GPU and goes on recording in another command buffer, so
// the GPU works while the CPU records the rest; flush() also waits for everything submitted (a resolve needs the guest
// bytes on the CPU right away; swap, wait_idle and the texture cache's own uploads flush too).
//
// Lifetime rules:
//   - destruction of anything a recorded or submitted command may use goes through defer(): it runs once every
//     submission that was recorded before it has completed (at once when there is none);
//   - host memory and descriptors that submitted commands may read are not changed until a flush(). Descriptors that
//     no submitted command uses may be written at any time (the heaps are UPDATE_UNUSED_WHILE_PENDING).
// One render pass may be open at a time: begin() ends it (transfer, clears and compute work happen outside render
// passes), begin_render_pass() keeps it when the same (render pass, framebuffer) is asked for again.
//
// Thread-safety: GPU thread only.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "common/result.h"
#include "runtime/gpu/vk/device.h"

namespace lr::gpu::vk {

class CommandStream {
 public:
  // Submissions not yet waited for, at most: one more waits for the oldest.
  static constexpr uint32_t kSubmissionsInFlight = 8;

  // `stop` (may be null): raised, a fence wait gives up (Cancelled) and the stream is abandoned, as when the wait fails
  // (Internal: device lost): nothing more is submitted (submissions may still be running, so deferred work stays queued
  // until destruction).
  static Result<std::unique_ptr<CommandStream>> create(const Device& device, const std::atomic<bool>* stop = nullptr);
  ~CommandStream();  // waits for the device, then runs the deferred work
  CommandStream(const CommandStream&) = delete;
  CommandStream& operator=(const CommandStream&) = delete;

  // The command buffer being recorded (begun on first use), outside any render pass: an open one is ended.
  Result<VkCommandBuffer> begin();
  // The command buffer inside render pass `pass` on `framebuffer` (render area: `extent`). An open render pass with
  // the same pass and framebuffer is kept; any other is ended first.
  Result<VkCommandBuffer> begin_render_pass(VkRenderPass pass, VkFramebuffer framebuffer, VkExtent2D extent);
  void end_render_pass();
  // True while commands are recorded and not yet submitted.
  bool recording() const { return recording_; }
  // Bumped every time a new command buffer starts recording: bound state (pipeline, descriptor sets) is per value.
  uint64_t generation() const { return generation_; }

  // Submits what was recorded without waiting for it (nothing recorded: nothing). Cancelled when the GPU is stopping.
  Result<void> submit();
  // submit(), then waits for every submission in flight, running their deferred work; then the flush listeners, if
  // there was anything to wait for. With nothing recorded or in flight it only runs the deferred work.
  Result<void> flush();
  // Shutdown: drops what is recorded and not submitted (the command buffer is ended first, so destroying what it
  // uses afterwards is clean), waits for the device to be idle and runs every deferred function.
  void drain();

  // `fn` runs once the device no longer uses anything recorded so far: when the submissions holding it completed, or
  // now when nothing is recorded or in flight.
  void defer(std::function<void()> fn);
  // `fn` runs after every flush() that waited (the draw path starts its upload ring over there); the id removes it.
  uint64_t add_flush_listener(std::function<void()> fn);
  void remove_flush_listener(uint64_t id);

  bool abandoned() const { return abandoned_; }
  uint64_t submissions() const { return submissions_; }  // submissions so far (tests)

 private:
  struct Submission {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    std::vector<std::function<void()>> deferred;  // to run when this one completes
  };

  CommandStream(const Device& device, const std::atomic<bool>* stop) : device_(device), stop_(stop) {}
  Result<void> init();
  Result<void> wait_oldest();
  bool stopping() const;
  static void run(std::vector<std::function<void()>>& fns);

  const Device& device_;
  const std::atomic<bool>* stop_;
  VkCommandPool pool_ = VK_NULL_HANDLE;
  // A ring: submissions_in_flight_ from first_ on are pending, the next one is recorded into.
  std::array<Submission, kSubmissionsInFlight> slots_{};
  uint32_t first_ = 0, in_flight_ = 0;
  VkCommandBuffer cmd_ = VK_NULL_HANDLE;  // the one being recorded
  bool recording_ = false;
  bool abandoned_ = false;
  VkRenderPass open_pass_ = VK_NULL_HANDLE;
  VkFramebuffer open_framebuffer_ = VK_NULL_HANDLE;
  uint64_t generation_ = 0;
  uint64_t submissions_ = 0;
  std::vector<std::function<void()>> deferred_;  // for the submission being recorded
  std::map<uint64_t, std::function<void()>> listeners_;
  uint64_t next_listener_ = 1;
};

}  // namespace lr::gpu::vk
