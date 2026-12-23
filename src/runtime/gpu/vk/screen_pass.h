// SPDX-License-Identifier: MIT
// Draws the finished frame on the window's image: fitted with its aspect kept, the player's picture settings applied, and
// the performance display at the top left (shaders/screen.frag). The presenter's; one thread.
#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "common/result.h"
#include "runtime/gpu/vk/device.h"
#include "runtime/gpu/vk/picture.h"

struct VmaAllocation_T;

namespace lr::gpu::vk {

class ScreenPass {
 public:
  static Result<ScreenPass> create(Device& device);
  ScreenPass(ScreenPass&& other) noexcept;
  ScreenPass& operator=(ScreenPass&& other) noexcept;
  ScreenPass(const ScreenPass&) = delete;
  ScreenPass& operator=(const ScreenPass&) = delete;
  ~ScreenPass();  // the device must be idle

  struct Target {
    VkImage image;
    VkFormat format;
    VkExtent2D extent;
  };
  // Records the drawing of `frame` (width x height, VK_FORMAT_R8G8B8A8_UNORM, sampled in SHADER_READ_ONLY_OPTIMAL) over
  // all of `target`, which goes from any layout to COLOR_ATTACHMENT_OPTIMAL. No earlier recording may still be running.
  Result<void> record(VkCommandBuffer cmd, VkImage frame, uint32_t width, uint32_t height, const Target& target,
                      const Picture& picture);
  // The next recording shows this from then on. Empty: nothing.
  void set_overlay(OverlayPixels overlay);
  void set_pointer(PointerAt pointer) { pointer_ = pointer; }  // the same; over everything
  // Before images given to record() are destroyed (device idle).
  void forget_images();

 private:
  ScreenPass() = default;
  void swap(ScreenPass& other) noexcept;
  void destroy();
  void destroy_overlay();
  Result<void> upload_overlay(VkCommandBuffer cmd);
  struct Bound {
    VkImageView view = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
  };
  Result<VkImageView> view_of(VkImage image, VkFormat format);
  Result<void> prepare_format(VkFormat format);

  Device* device_ = nullptr;
  VkSampler linear_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkDescriptorPool pool_ = VK_NULL_HANDLE;
  VkDescriptorSet set_ = VK_NULL_HANDLE;
  VkPipelineLayout layout_ = VK_NULL_HANDLE;
  VkFormat format_ = VK_FORMAT_UNDEFINED;  // of the render pass and pipeline
  VkRenderPass render_pass_ = VK_NULL_HANDLE;
  VkPipeline pipeline_ = VK_NULL_HANDLE;
  std::map<VkImage, Bound> targets_;
  VkImage frame_ = VK_NULL_HANDLE;  // the one frame_view_ and the set refer to
  VkImageView frame_view_ = VK_NULL_HANDLE;

  OverlayPixels overlay_;
  PointerAt pointer_;
  bool overlay_changed_ = true;  // the first upload makes the empty image the set needs
  VkImage overlay_image_ = VK_NULL_HANDLE;
  VmaAllocation_T* overlay_alloc_ = nullptr;
  VkImageView overlay_view_ = VK_NULL_HANDLE;
  VkBuffer staging_ = VK_NULL_HANDLE;
  VmaAllocation_T* staging_alloc_ = nullptr;
  void* staging_map_ = nullptr;
  uint32_t overlay_w_ = 0, overlay_h_ = 0;  // of the image
};

}  // namespace lr::gpu::vk
