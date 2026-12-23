// SPDX-License-Identifier: MIT
#include "runtime/gpu/vk/screen_pass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

#include "lr_gpu_shaders.h"
#include "vk_mem_alloc.h"

namespace lr::gpu::vk {
namespace {

// The push constants of shaders/screen.frag.
struct Push {
  float picture[4], overlay[4], pointer[4];
  float frame[2];
  float brightness, contrast, saturation, sharpen;
  uint32_t sharp_pixels, antialias;
};
static_assert(sizeof(Push) == 80);

template <class T>
T make(VkStructureType type) {
  T s{};
  s.sType = type;
  return s;
}

Error vk_error(const char* what, VkResult r) {
  return Error{ErrorCode::Internal, std::string(what) + " failed (VkResult " + std::to_string(r) + ")", ""};
}

void barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src_access,
             VkAccessFlags dst_access, VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
  auto b = make<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
  b.srcAccessMask = src_access;
  b.dstAccessMask = dst_access;
  b.oldLayout = from;
  b.newLayout = to;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = image;
  b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

Result<VkShaderModule> module_of(VkDevice d, const char* name) {
  for (std::size_t i = 0; i < shaders::kBuiltinShaderCount; ++i) {
    const auto& s = shaders::kBuiltinShaders[i];
    if (std::strcmp(s.name, name) != 0) continue;
    auto ci = make<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    ci.codeSize = s.word_count * sizeof(uint32_t);
    ci.pCode = s.words;
    VkShaderModule m = VK_NULL_HANDLE;
    if (VkResult r = vkCreateShaderModule(d, &ci, nullptr, &m); r != VK_SUCCESS) return vk_error("vkCreateShaderModule", r);
    return m;
  }
  return Error{ErrorCode::Internal, std::string("built-in shader ") + name + " is missing", ""};
}

}  // namespace

Result<ScreenPass> ScreenPass::create(Device& device) {
  ScreenPass p;
  p.device_ = &device;
  const VkDevice d = device.device();
  auto sci = make<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
  sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
  sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  if (VkResult r = vkCreateSampler(d, &sci, nullptr, &p.linear_); r != VK_SUCCESS) return vk_error("vkCreateSampler", r);

  std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
  for (uint32_t i = 0; i < bindings.size(); ++i)
    bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  auto dslci = make<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
  dslci.bindingCount = uint32_t(bindings.size());
  dslci.pBindings = bindings.data();
  if (VkResult r = vkCreateDescriptorSetLayout(d, &dslci, nullptr, &p.set_layout_); r != VK_SUCCESS)
    return vk_error("vkCreateDescriptorSetLayout", r);
  const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, uint32_t(bindings.size())};
  auto dpci = make<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
  dpci.maxSets = 1;
  dpci.poolSizeCount = 1;
  dpci.pPoolSizes = &size;
  if (VkResult r = vkCreateDescriptorPool(d, &dpci, nullptr, &p.pool_); r != VK_SUCCESS)
    return vk_error("vkCreateDescriptorPool", r);
  auto dsai = make<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
  dsai.descriptorPool = p.pool_;
  dsai.descriptorSetCount = 1;
  dsai.pSetLayouts = &p.set_layout_;
  if (VkResult r = vkAllocateDescriptorSets(d, &dsai, &p.set_); r != VK_SUCCESS)
    return vk_error("vkAllocateDescriptorSets", r);

  const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
  auto plci = make<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
  plci.setLayoutCount = 1;
  plci.pSetLayouts = &p.set_layout_;
  plci.pushConstantRangeCount = 1;
  plci.pPushConstantRanges = &range;
  if (VkResult r = vkCreatePipelineLayout(d, &plci, nullptr, &p.layout_); r != VK_SUCCESS)
    return vk_error("vkCreatePipelineLayout", r);
  return p;
}

void ScreenPass::swap(ScreenPass& o) noexcept {
  std::swap(device_, o.device_);
  std::swap(linear_, o.linear_);
  std::swap(set_layout_, o.set_layout_);
  std::swap(pool_, o.pool_);
  std::swap(set_, o.set_);
  std::swap(layout_, o.layout_);
  std::swap(format_, o.format_);
  std::swap(render_pass_, o.render_pass_);
  std::swap(pipeline_, o.pipeline_);
  std::swap(targets_, o.targets_);
  std::swap(frame_, o.frame_);
  std::swap(frame_view_, o.frame_view_);
  std::swap(overlay_, o.overlay_);
  std::swap(pointer_, o.pointer_);
  std::swap(overlay_changed_, o.overlay_changed_);
  std::swap(overlay_image_, o.overlay_image_);
  std::swap(overlay_alloc_, o.overlay_alloc_);
  std::swap(overlay_view_, o.overlay_view_);
  std::swap(staging_, o.staging_);
  std::swap(staging_alloc_, o.staging_alloc_);
  std::swap(staging_map_, o.staging_map_);
  std::swap(overlay_w_, o.overlay_w_);
  std::swap(overlay_h_, o.overlay_h_);
}

ScreenPass::ScreenPass(ScreenPass&& other) noexcept { swap(other); }
ScreenPass& ScreenPass::operator=(ScreenPass&& other) noexcept {
  if (this != &other) {
    destroy();
    swap(other);
  }
  return *this;
}
ScreenPass::~ScreenPass() { destroy(); }

void ScreenPass::destroy() {
  if (device_ == nullptr) return;
  const VkDevice d = device_->device();
  forget_images();
  destroy_overlay();
  vkDestroyPipeline(d, pipeline_, nullptr);
  vkDestroyRenderPass(d, render_pass_, nullptr);
  vkDestroyPipelineLayout(d, layout_, nullptr);
  vkDestroyDescriptorPool(d, pool_, nullptr);  // frees set_
  vkDestroyDescriptorSetLayout(d, set_layout_, nullptr);
  vkDestroySampler(d, linear_, nullptr);
  pipeline_ = VK_NULL_HANDLE;
  render_pass_ = VK_NULL_HANDLE;
  layout_ = VK_NULL_HANDLE;
  pool_ = VK_NULL_HANDLE;
  set_layout_ = VK_NULL_HANDLE;
  linear_ = VK_NULL_HANDLE;
  format_ = VK_FORMAT_UNDEFINED;
  device_ = nullptr;
}

void ScreenPass::forget_images() {
  const VkDevice d = device_->device();
  for (const auto& [image, bound] : targets_) {
    vkDestroyFramebuffer(d, bound.framebuffer, nullptr);
    vkDestroyImageView(d, bound.view, nullptr);
  }
  targets_.clear();
  vkDestroyImageView(d, frame_view_, nullptr);
  frame_view_ = VK_NULL_HANDLE;
  frame_ = VK_NULL_HANDLE;
}

void ScreenPass::destroy_overlay() {
  vkDestroyImageView(device_->device(), overlay_view_, nullptr);
  if (overlay_image_) vmaDestroyImage(device_->allocator(), overlay_image_, overlay_alloc_);
  if (staging_) vmaDestroyBuffer(device_->allocator(), staging_, staging_alloc_);
  overlay_view_ = VK_NULL_HANDLE;
  overlay_image_ = VK_NULL_HANDLE;
  staging_ = VK_NULL_HANDLE;
  overlay_w_ = overlay_h_ = 0;
}

void ScreenPass::set_overlay(OverlayPixels overlay) {
  if (overlay.rgba.size() != size_t{overlay.width} * overlay.height * 4) overlay = {};
  overlay_ = std::move(overlay);
  overlay_changed_ = true;
}

Result<VkImageView> ScreenPass::view_of(VkImage image, VkFormat format) {
  auto vci = make<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
  vci.image = image;
  vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
  vci.format = format;
  vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkImageView view = VK_NULL_HANDLE;
  if (VkResult r = vkCreateImageView(device_->device(), &vci, nullptr, &view); r != VK_SUCCESS)
    return vk_error("vkCreateImageView (screen)", r);
  return view;
}

Result<void> ScreenPass::prepare_format(VkFormat format) {
  if (format == format_ && pipeline_ != VK_NULL_HANDLE) return {};
  const VkDevice d = device_->device();
  forget_images();  // the framebuffers are of the old render pass
  vkDestroyPipeline(d, pipeline_, nullptr);
  vkDestroyRenderPass(d, render_pass_, nullptr);
  pipeline_ = VK_NULL_HANDLE;
  render_pass_ = VK_NULL_HANDLE;

  VkAttachmentDescription att{};
  att.format = format;
  att.samples = VK_SAMPLE_COUNT_1_BIT;
  att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;  // every pixel is drawn
  att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  att.initialLayout = att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub{};
  sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  sub.colorAttachmentCount = 1;
  sub.pColorAttachments = &ref;
  auto rpci = make<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
  rpci.attachmentCount = 1;
  rpci.pAttachments = &att;
  rpci.subpassCount = 1;
  rpci.pSubpasses = &sub;
  if (VkResult r = vkCreateRenderPass(d, &rpci, nullptr, &render_pass_); r != VK_SUCCESS)
    return vk_error("vkCreateRenderPass (screen)", r);

  LR_TRY_ASSIGN(vert, module_of(d, "blit.vert"));
  auto frag = module_of(d, "screen.frag");
  if (!frag) {
    vkDestroyShaderModule(d, vert, nullptr);
    return frag.error();
  }
  std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
  stages[0] = make<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vert;
  stages[0].pName = "main";
  stages[1] = stages[0];
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = frag.value();
  const auto vi = make<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
  auto ia = make<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  auto vp = make<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
  vp.viewportCount = vp.scissorCount = 1;
  auto rs = make<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.lineWidth = 1.0f;
  auto ms = make<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = 0xF;
  auto cb = make<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;
  const std::array<VkDynamicState, 2> dynamic{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  auto ds = make<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
  ds.dynamicStateCount = uint32_t(dynamic.size());
  ds.pDynamicStates = dynamic.data();
  auto gpci = make<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
  gpci.stageCount = uint32_t(stages.size());
  gpci.pStages = stages.data();
  gpci.pVertexInputState = &vi;
  gpci.pInputAssemblyState = &ia;
  gpci.pViewportState = &vp;
  gpci.pRasterizationState = &rs;
  gpci.pMultisampleState = &ms;
  gpci.pColorBlendState = &cb;
  gpci.pDynamicState = &ds;
  gpci.layout = layout_;
  gpci.renderPass = render_pass_;
  const VkResult made = vkCreateGraphicsPipelines(d, VK_NULL_HANDLE, 1, &gpci, nullptr, &pipeline_);
  vkDestroyShaderModule(d, vert, nullptr);
  vkDestroyShaderModule(d, frag.value(), nullptr);
  if (made != VK_SUCCESS) return vk_error("vkCreateGraphicsPipelines (screen)", made);
  format_ = format;
  return {};
}

Result<void> ScreenPass::upload_overlay(VkCommandBuffer cmd) {
  const uint32_t w = std::max(1u, overlay_.width), h = std::max(1u, overlay_.height);
  const VkDeviceSize bytes = VkDeviceSize{w} * h * 4;
  if (overlay_image_ == VK_NULL_HANDLE || overlay_w_ != w || overlay_h_ != h) {
    destroy_overlay();
    auto ici = make<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = {w, h, 1};
    ici.mipLevels = ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    if (VkResult r = vmaCreateImage(device_->allocator(), &ici, &aci, &overlay_image_, &overlay_alloc_, nullptr);
        r != VK_SUCCESS)
      return vk_error("vmaCreateImage (overlay)", r);
    LR_TRY_ASSIGN(view, view_of(overlay_image_, ici.format));
    overlay_view_ = view;
    auto bci = make<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bci.size = bytes;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info{};
    if (VkResult r = vmaCreateBuffer(device_->allocator(), &bci, &aci, &staging_, &staging_alloc_, &info); r != VK_SUCCESS)
      return vk_error("vmaCreateBuffer (overlay)", r);
    staging_map_ = info.pMappedData;
    overlay_w_ = w;
    overlay_h_ = h;
    const VkDescriptorImageInfo image{linear_, overlay_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    auto write = make<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    write.dstSet = set_;
    write.dstBinding = 1;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(device_->device(), 1, &write, 0, nullptr);
  }
  if (overlay_.rgba.empty()) std::memset(staging_map_, 0, static_cast<size_t>(bytes));
  else std::memcpy(staging_map_, overlay_.rgba.data(), overlay_.rgba.size());
  vmaFlushAllocation(device_->allocator(), staging_alloc_, 0, VK_WHOLE_SIZE);
  barrier(cmd, overlay_image_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
          VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent = {w, h, 1};
  vkCmdCopyBufferToImage(cmd, staging_, overlay_image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  barrier(cmd, overlay_image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
          VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
          VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
  overlay_changed_ = false;
  return {};
}

Result<void> ScreenPass::record(VkCommandBuffer cmd, VkImage frame, uint32_t w, uint32_t h, const Target& target,
                                const Picture& picture) {
  const VkDevice d = device_->device();
  LR_TRY(prepare_format(target.format));
  if (frame != frame_) {
    vkDestroyImageView(d, frame_view_, nullptr);
    frame_view_ = VK_NULL_HANDLE;
    LR_TRY_ASSIGN(view, view_of(frame, VK_FORMAT_R8G8B8A8_UNORM));
    frame_view_ = view;
    frame_ = frame;
    const VkDescriptorImageInfo image{linear_, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    auto write = make<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    write.dstSet = set_;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(d, 1, &write, 0, nullptr);
  }
  if (overlay_changed_) LR_TRY(upload_overlay(cmd));
  Bound& bound = targets_[target.image];
  if (bound.view == VK_NULL_HANDLE) {
    LR_TRY_ASSIGN(view, view_of(target.image, target.format));
    bound.view = view;
  }
  if (bound.framebuffer == VK_NULL_HANDLE) {
    auto fbci = make<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
    fbci.renderPass = render_pass_;
    fbci.attachmentCount = 1;
    fbci.pAttachments = &bound.view;
    fbci.width = target.extent.width;
    fbci.height = target.extent.height;
    fbci.layers = 1;
    if (VkResult r = vkCreateFramebuffer(d, &fbci, nullptr, &bound.framebuffer); r != VK_SUCCESS)
      return vk_error("vkCreateFramebuffer (screen)", r);
  }

  const uint32_t tw = target.extent.width, th = target.extent.height;
  const Fitted at = fit_picture(w, h, tw, th);
  Push push{};
  push.picture[0] = float(at.x);
  push.picture[1] = float(at.y);
  push.picture[2] = float(at.width);
  push.picture[3] = float(at.height);
  if (!overlay_.rgba.empty()) {
    const uint32_t margin = std::max(4u, th / 90);
    push.overlay[0] = float(!overlay_.centered ? margin : tw > overlay_w_ ? (tw - overlay_w_) / 2 : 0);
    push.overlay[1] = float(!overlay_.centered ? margin : th > overlay_h_ ? (th - overlay_h_) / 2 : 0);
    push.overlay[2] = float(overlay_w_);
    push.overlay[3] = float(overlay_h_);
  }
  if (pointer_.shown) {
    push.pointer[0] = float(pointer_.x);
    push.pointer[1] = float(pointer_.y);
    push.pointer[2] = std::max(1.0f, std::floor(float(at.height) / 720.0f + 0.5f));  // whole: its edges stay sharp
  }
  push.frame[0] = float(w);
  push.frame[1] = float(h);
  push.brightness = picture.brightness;
  push.contrast = picture.contrast;
  push.saturation = picture.saturation;
  push.sharpen = picture.sharpen;
  push.sharp_pixels = picture.sharp_pixels;
  push.antialias = picture.antialias;

  // A swapchain image's acquire semaphore is waited at this stage: the layout change comes after it.
  barrier(cmd, target.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0,
          VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
          VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
  auto begin = make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
  begin.renderPass = render_pass_;
  begin.framebuffer = bound.framebuffer;
  begin.renderArea.extent = target.extent;
  vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
  const VkViewport viewport{0, 0, float(tw), float(th), 0, 1};
  vkCmdSetViewport(cmd, 0, 1, &viewport);
  vkCmdSetScissor(cmd, 0, 1, &begin.renderArea);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set_, 0, nullptr);
  vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, &push);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRenderPass(cmd);
  return {};
}

}  // namespace lr::gpu::vk
