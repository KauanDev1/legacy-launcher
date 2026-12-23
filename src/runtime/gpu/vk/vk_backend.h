// SPDX-License-Identifier: MIT
// The Vulkan renderer behind gpu::Backend (plan B): a Device, a Presenter (SDL window swapchain, or offscreen when
// headless), the frame's command stream (stream.h), the EDRAM emulation (edram.h: host render targets, clears, tiled
// resolves into guest memory), the texture and sampler caches and the draw path (draw.h, Task 20), which draws with
// the translated shaders: binds_shaders() is true, so an untranslatable shader is fatal. A guest error a draw or a
// resolve cannot get past (an index or vertex buffer outside guest memory, an unsupported primitive type or format)
// goes to the fatal handler GpuSystem installs (guest_fatal, exit 5), named, and the backend does no more work.
//
// swap(regs, phys, w, h) decodes the w x h front buffer with the texture loader (Task 19,
// runtime/gpu/texture_format.h front_buffer_rgba8): fetch constant 0, which VdSwap wrote just before, gives its
// format, tiling, endian swap, pitch and swizzle; alpha is forced to 255. The RGBA8 result is uploaded and presented.
// A front buffer that cannot be decoded (unsupported format, not in guest memory) or a size of 0 or above 8192 skips
// the frame with one warning per distinct reason on stderr. The texture and sampler caches (textures.h,
// samplers.h) are created here; every swap starts a texture-cache frame and every resolve invalidates the textures
// it overwrote.
//
// This header has no Vulkan types: the game's main.cpp includes it through the staged headers.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "common/result.h"
#include "runtime/gpu/vk/scale.h"
#include "runtime/gpu/vk/picture.h"
#include "runtime/gpu/vk/textures.h"
#include "runtime/gpu/backend.h"
#include "runtime/gpu/pm4.h"

namespace lr::gpu::vk {

// What the draw path did (tests, --trace-gpu style diagnostics).
struct DrawStats {
  uint64_t draws = 0;              // draws recorded
  uint64_t skipped = 0;            // draws that could produce nothing (no vertex shader, no surface, empty viewport)
  uint64_t pipelines = 0;          // pipelines created so far
  bool last_fragment_stage = false;  // the last recorded draw's pipeline has a fragment stage
  uint64_t redirected = 0;  // draws through a multisampled surface drawn on the 1x surface on its tiles (draw.h)
  uint64_t submissions = 0;  // command buffers submitted so far (stream.h)
  uint64_t transfers = 0;   // EDRAM ownership transfers recorded, by draws, clears and resolves (edram.h)
};

struct VkBackendOptions {
  MemoryAccess mem;            // guest memory and the physical -> guest translation (Kernel::gpu_memory_access)
  void* sdl_window = nullptr;  // SDL_Window* created with SDL_WINDOW_VULKAN; nullptr: headless (offscreen)
  bool validation = false;     // VK_LAYER_KHRONOS_validation when installed (DeviceOptions::validation)
  // --screenshot-after N: after presenting swap N, capture it to screenshot_path and call on_screenshot (GPU thread)
  // with the result. 0: never.
  uint64_t screenshot_after = 0;
  std::filesystem::path screenshot_path;
  std::function<void(uint64_t swap, const Result<void>& written)> on_screenshot;
  // Internal resolution scale, 1, 1.5, 2 or 3 (ADR 0005 M25): the guest's 1280x720 is drawn, and presented,
  // at that many times its size on each side. What the guest reads back keeps its own size.
  Scale resolution_scale;
  // How the window shows the frames. Screenshots (screenshot_after, request_shot) are of the frames as they are drawn.
  Picture picture;
  Pacing pacing = Pacing::Every;
  bool fog = true;  // the world's (DrawPath::set_fog)
};

class VkBackend final : public Backend {
 public:
  // ErrorCode::ToolMissing (message naming the missing piece) when there is no usable Vulkan device.
  static Result<std::unique_ptr<VkBackend>> create(VkBackendOptions options);
  ~VkBackend() override;

  void load_shader(ShaderStage stage, uint32_t guest_addr, uint32_t dwords) override;
  void draw(const RegisterFile& regs, const DrawInfo& info, const ActiveShaders& shaders) override;
  void resolve(const RegisterFile& regs) override;
  void swap(const RegisterFile& regs, uint32_t frontbuffer_phys, uint32_t width, uint32_t height) override;
  uint64_t textures_created() const override;
  void wait_idle() override;
  // The draw path binds the translated shaders: an untranslatable one is fatal (exit 5).
  bool binds_shaders() const override { return true; }
  void set_fatal_handler(std::function<void(const std::string& what)> fatal) override;

  const std::string& device_name() const { return name_; }
  DrawStats draw_stats() const;
  uint64_t direct_presents() const;  // frames shown from the last resolve, without decoding guest memory (tests)
  // Any thread, any time: the per-frame fence waits (100 ms slices) give up and swap() stops submitting, so the GPU
  // thread leaves a frame in flight instead of hanging; the orderly exit calls it before GpuSystem::stop().
  void request_stop();
  // Any thread: the next frame presented is also written to `path` (PNG); the game goes on. One request at a time: a
  // newer one replaces one not served yet. The result goes to stderr ("[gpu] shot <path>" or the error).
  void request_shot(std::string path);
  // The same, of what the window shows: picture settings and performance display included.
  void request_screen_shot(std::string path);
  // Any thread: what is shown over the top left corner of the window until the next call; empty: nothing.
  void set_overlay(OverlayPixels overlay);
  void set_pointer(PointerAt pointer);   // any thread
  void set_dialog(OverlayPixels dialog);  // any thread: shown instead of the overlay until an empty one
  struct ScreenInfo {
    uint32_t frame_width = 0, frame_height = 0;    // of the last frame, at the internal resolution
    uint32_t window_width = 0, window_height = 0;  // headless: the frame's
    uint64_t video_memory = 0;                     // bytes the game has taken
  };
  ScreenInfo screen_info() const;  // any thread
  // Before the GPU thread starts: see TextureOverride (textures.h).
  void set_texture_override(TextureOverride override);
  // Waits for the device to be idle and destroys every Vulkan object (orderly exit, after GpuSystem::stop()), then
  // prints "[gpu] vulkan: shut down" on stderr; later calls do nothing. Not thread-safe against the other calls.
  void shutdown();

 private:
  struct Impl;
  explicit VkBackend(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
  std::string name_;
};

}  // namespace lr::gpu::vk
