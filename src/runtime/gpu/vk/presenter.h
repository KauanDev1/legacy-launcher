// SPDX-License-Identifier: MIT
// Puts finished frames on screen (an SDL window's swapchain) or, headless, only keeps them offscreen; either way
// the last presented frame stays in an image of its own that capture_png reads back (--screenshot-after).
//
// present(frame, w, h): `frame` is a VK_FORMAT_R8G8B8A8_UNORM image of at least w x h, in
// VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, written by earlier submissions on Device::graphics_queue() (transfer,
// colour attachment or compute writes; present() makes them visible with a barrier of its own). It stays in that
// layout. present() copies it to the presenter's last-frame image and, with a window, draws that image
// on the acquired swapchain image (screen_pass.h: scaled to fit, aspect kept, black bars, the player's picture settings and
// the performance display) and queues it for presentation (picture.h, Pacing). Each call
// waits first for the submission of the one before (in 100 ms slices, giving up once the stop flag is raised:
// wait_fence) and does not wait for its own, so at most one present is in flight and the GPU thread goes on with the
// next frame. `frame` must outlive that submission (wait()); later writes to it on the same queue need only a barrier
// after its transfer reads. A swapchain that is out of date or suboptimal, or whose window's drawable size
// changed, is recreated on the next present (oldSwapchain passed, semaphores kept while the image count is the same);
// a minimised window (extent 0) skips the window part.
//
// Every call comes from one thread at a time (the GPU thread); the Device must outlive the Presenter. Destruction
// waits for the device to be idle first.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "common/result.h"
#include "runtime/gpu/vk/device.h"
#include "runtime/gpu/vk/picture.h"
#include "runtime/gpu/vk/screen_pass.h"

struct VmaAllocation_T;  // same declaration as VK_DEFINE_HANDLE(VmaAllocation) in vk_mem_alloc.h

namespace lr::gpu::vk {

class Presenter {
 public:
  // sdl_window: the SDL_Window* the Device was created for (Device::surface()), or nullptr for headless.
  static Result<Presenter> create(Device& device, void* sdl_window /*nullptr = headless*/);

  Presenter(Presenter&& other) noexcept;
  Presenter& operator=(Presenter&& other) noexcept;
  Presenter(const Presenter&) = delete;
  Presenter& operator=(const Presenter&) = delete;
  ~Presenter();

  // Errors: Cancelled when the stop flag ended the wait; Internal when the submission or its wait failed (device lost).
  // Window problems (a swapchain that cannot be created, acquired or presented) are logged and only skip the window.
  Result<void> present(VkImage frame, uint32_t w, uint32_t h);
  // Waits for the submission of the last present(), which reads the frame given to it: before destroying that image.
  // Errors as present().
  Result<void> wait();
  // The last presented frame as an RGBA PNG (runtime/gpu/screenshot.h). Error before the first present().
  Result<void> capture_png(const std::filesystem::path& path);

  // The same, as the window shows it (picture settings, performance display), at a size (0: the window's, else the frame's).
  Result<void> capture_screen_png(const std::filesystem::path& path, uint32_t width = 0, uint32_t height = 0);

  // Before the first present().
  void set_picture(const Picture& picture, Pacing pacing) {
    picture_ = picture;
    pacing_ = pacing;
  }
  void set_overlay(OverlayPixels overlay);  // any thread: over the next frame, until the next one; empty: none
  void set_dialog(OverlayPixels dialog);    // the same, shown instead of the overlay while there is one
  void set_pointer(PointerAt pointer);      // any thread: where the next frames show the mouse
  VkExtent2D window_extent() const { return extent_; }
  uint32_t frame_width() const { return last_w_; }
  uint32_t frame_height() const { return last_h_; }

  bool headless() const { return window_ == nullptr; }
  uint64_t frames_presented() const { return frames_; }
  // Fence waits give up once *stop is true (VkBackend::request_stop): the frame is abandoned, the exit goes on.
  void set_stop_flag(const std::atomic<bool>* stop) { stop_ = stop; }

 private:
  Presenter() = default;
  void destroy();
  Result<void> create_swapchain();
  void destroy_swapchain();
  Result<void> draw_screen(const ScreenPass::Target& target);
  Result<void> capture(const std::filesystem::path& path, const ScreenPass::Target* screen);
  Result<void> ensure_last_frame(uint32_t w, uint32_t h);
  void drawable_size(int& w, int& h) const;  // the SDL window's drawable size; 0 x 0 headless

  struct Shared {
    std::mutex mutex;
    OverlayPixels overlay, dialog;
    PointerAt pointer;
    bool changed = false;  // since the screen pass took one
  };
  std::unique_ptr<Shared> shared_ = std::make_unique<Shared>();  // movable
  std::optional<ScreenPass> screen_;
  Picture picture_;
  Pacing pacing_ = Pacing::Every;

  Device* device_ = nullptr;
  void* window_ = nullptr;
  VkCommandPool pool_ = VK_NULL_HANDLE;
  VkCommandBuffer cmd_ = VK_NULL_HANDLE;
  VkFence fence_ = VK_NULL_HANDLE;
  VkSemaphore acquired_ = VK_NULL_HANDLE;  // one frame in flight at most: one acquire semaphore is enough
  bool pending_ = false;                   // the last present()'s submission has not been waited for

  // The last presented frame (R8G8B8A8_UNORM, TRANSFER_SRC_OPTIMAL once written).
  VkImage last_ = VK_NULL_HANDLE;
  VmaAllocation_T* last_alloc_ = nullptr;
  uint32_t last_w_ = 0, last_h_ = 0;
  uint64_t frames_ = 0;

  // Window only.
  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  VkFormat swapchain_format_ = VK_FORMAT_UNDEFINED;
  VkExtent2D extent_{0, 0};
  std::vector<VkImage> images_;
  std::vector<VkSemaphore> rendered_;  // one per swapchain image: presentation may still hold the previous one
  bool recreate_ = false;
  int drawable_w_ = 0, drawable_h_ = 0;  // the window's drawable size when the swapchain was created
  const std::atomic<bool>* stop_ = nullptr;
  bool abandoned_ = false;  // a fence wait gave up (stopping): nothing more is submitted
};

}  // namespace lr::gpu::vk
