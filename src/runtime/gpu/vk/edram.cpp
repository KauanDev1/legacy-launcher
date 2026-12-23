// SPDX-License-Identifier: MIT
#include "runtime/gpu/vk/edram.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "common/log.h"
#include "lr_gpu_shaders.h"
#include "vk_mem_alloc.h"

namespace lr::gpu::vk {
namespace {

template <class T>
T make(VkStructureType type) {
  T s{};
  s.sType = type;
  return s;
}

Error vk_error(const char* what, VkResult r) {
  return Error{ErrorCode::Internal, std::string("EDRAM: ") + what + " failed (VkResult " + std::to_string(r) + ")", ""};
}

uint32_t bits(uint32_t v, uint32_t lo, uint32_t count) { return (v >> lo) & ((1u << count) - 1u); }

// Sign-extended bit field.
int32_t sbits(uint32_t v, uint32_t lo, uint32_t count) {
  const uint32_t u = bits(v, lo, count);
  const uint32_t sign = 1u << (count - 1);
  return int32_t(u ^ sign) - int32_t(sign);
}

constexpr uint32_t kMaxResolveSize = (1u << 14) - edram::kResolveAlignment;  // 14-bit size fields, 8-aligned
// The largest guest range one resolve may touch (a 64bpp 2048x2048 surface is 32 MiB); larger ones are cut there.
constexpr uint64_t kMaxResolveBytes = uint64_t{64} << 20;
constexpr uint64_t kPhysicalSpace = uint64_t{pm4::kPhysicalMask} + 1;

// Destination packings, the kPack* constants of resolve_common.glsl.
enum Pack : uint32_t {
  kPack8888 = 0,
  kPack2101010 = 1,
  kPack16x2Float = 2,
  kPack16x4Float = 3,
  kPack32Float = 4,
  kPack32x2Float = 5,
  kPackDepth = 6,
};

// Must match the push constant block of resolve_common.glsl.
struct ResolvePush {
  uint32_t rect[4];
  uint32_t src_size[2];
  uint32_t dest_pitch;
  uint32_t pack;
  uint32_t endian;
  uint32_t swap_rb;
  int32_t exp_bias;
  uint32_t sample_count;
  uint32_t samples;
  uint32_t dst_lo;
  uint32_t dst_bytes;
  uint32_t depth_format;
  uint32_t scale;
};
static_assert(sizeof(ResolvePush) == 68);

// Must match the push constant block of transfer_common.glsl.
struct TransferPush {
  uint32_t dst_base, dst_pitch, dst_mode;
  uint32_t src_base, src_pitch, src_mode;
  uint32_t tile_width;
  uint32_t stencil_bit;
  uint32_t src_format, dst_format;
  uint32_t scale;
};
static_assert(sizeof(TransferPush) == 44);

// kMode* of transfer_common.glsl.
uint32_t transfer_mode(const RenderTarget& t) {
  if (t.key.msaa == edram::kMsaa4x) return 3;
  if (t.key.msaa == edram::kMsaa2x) return t.samples == VK_SAMPLE_COUNT_4_BIT ? 2 : 1;
  return 0;
}

// The passes of a transfer; each is a pipeline per destination format and sample count.
enum class TransferPass { Color, DepthStencil /* stencil export */, Depth /* and zero stencil */, StencilBit };

std::optional<Pack> dest_pack(uint32_t dest_format) {
  switch (dest_format) {
    case edram::kDest_8_8_8_8:
    case edram::kDest_8_8_8_8_A:
    case edram::kDest_8_8_8_8_AS_16_16_16_16:
      return kPack8888;
    case edram::kDest_2_10_10_10:
    case edram::kDest_2_10_10_10_AS_16_16_16_16:
      return kPack2101010;
    case edram::kDest_16_16_FLOAT:
      return kPack16x2Float;
    case edram::kDest_16_16_16_16_FLOAT:
      return kPack16x4Float;
    case edram::kDest_32_FLOAT:
      return kPack32Float;
    case edram::kDest_32_32_FLOAT:
      return kPack32x2Float;
    default:
      return std::nullopt;
  }
}

VkFormat color_vk_format(uint32_t format) {
  switch (format) {
    case edram::kColor_8_8_8_8:
    case edram::kColor_8_8_8_8_GAMMA:  // the gamma-encoded values are stored as they are
      return VK_FORMAT_R8G8B8A8_UNORM;
    case edram::kColor_2_10_10_10:
    case edram::kColor_2_10_10_10_AS_10_10_10_10:
      return VK_FORMAT_A2B10G10R10_UNORM_PACK32;  // R in bits 0-9, like the EDRAM word
    case edram::kColor_16_16_FLOAT:
      return VK_FORMAT_R16G16_SFLOAT;
    case edram::kColor_16_16_16_16_FLOAT:
      return VK_FORMAT_R16G16B16A16_SFLOAT;
    case edram::kColor_32_FLOAT:
      return VK_FORMAT_R32_SFLOAT;
    case edram::kColor_32_32_FLOAT:
      return VK_FORMAT_R32G32_SFLOAT;
    default:
      return VK_FORMAT_UNDEFINED;
  }
}

float half_to_float(uint32_t h) {
  const float sign = (h & 0x8000u) ? -1.0f : 1.0f;
  const uint32_t e = bits(h, 10, 5), m = bits(h, 0, 10);
  if (e == 0) return sign * std::ldexp(float(m), -24);
  if (e == 31) return m ? std::numeric_limits<float>::quiet_NaN() : sign * std::numeric_limits<float>::infinity();
  return sign * std::ldexp(float(1024u + m), int(e) - 25);
}

// Xenos 20e4 depth (4-bit exponent biased by 15, 20-bit mantissa, denormals at exponent 0) as a number.
double from_20e4(uint32_t f) {
  const uint32_t e = bits(f, 20, 4), m = bits(f, 0, 20);
  return e == 0 ? std::ldexp(double(m), -34) : std::ldexp(1.0 + double(m) / 1048576.0, int(e) - 15);
}

VkClearValue clear_value(const RenderTargetKey& key, uint32_t lo, uint32_t hi) {
  VkClearValue v{};
  if (key.depth) {
    const uint32_t d24 = lo >> 8;
    // D24FS8 keeps [0, 2) in host [0, 1).
    v.depthStencil.depth = key.format == edram::kDepth_D24S8 ? float(double(d24) / 16777215.0) : float(from_20e4(d24) * 0.5);
    v.depthStencil.stencil = lo & 0xFFu;
    return v;
  }
  float* c = v.color.float32;
  switch (key.format) {
    case edram::kColor_8_8_8_8:
    case edram::kColor_8_8_8_8_GAMMA:
      for (uint32_t j = 0; j < 4; ++j) c[j] = float(bits(lo, 8 * j, 8)) / 255.0f;
      break;
    case edram::kColor_2_10_10_10:
    case edram::kColor_2_10_10_10_AS_10_10_10_10:
      for (uint32_t j = 0; j < 3; ++j) c[j] = float(bits(lo, 10 * j, 10)) / 1023.0f;
      c[3] = float(bits(lo, 30, 2)) / 3.0f;
      break;
    case edram::kColor_16_16_FLOAT:
      c[0] = half_to_float(lo & 0xFFFFu);
      c[1] = half_to_float(lo >> 16);
      break;
    case edram::kColor_16_16_16_16_FLOAT:
      c[0] = half_to_float(lo & 0xFFFFu);
      c[1] = half_to_float(lo >> 16);
      c[2] = half_to_float(hi & 0xFFFFu);
      c[3] = half_to_float(hi >> 16);
      break;
    case edram::kColor_32_FLOAT:
      c[0] = std::bit_cast<float>(lo);
      break;
    case edram::kColor_32_32_FLOAT:
      c[0] = std::bit_cast<float>(lo);
      c[1] = std::bit_cast<float>(hi);
      break;
    default:
      break;
  }
  return v;
}

// The guest samples RB_COPY_CONTROL.copy_sample_select names, made valid for the MSAA mode (Xenia draw_util's
// sanitising, reimplemented): 1x reads sample 0; 2x maps 2/3 to 0/1 and the pairs past 01 to 01; 4x caps at 0123.
// Depth is never averaged: a group reads its first sample.
std::vector<uint32_t> guest_samples(uint32_t select, uint32_t msaa, bool depth) {
  if (msaa == edram::kMsaa1x) return {0};
  if (msaa == edram::kMsaa2x) {
    if (select == edram::kSample2) select = edram::kSample0;
    if (select == edram::kSample3) select = edram::kSample1;
    if (select > edram::kSamples01) select = edram::kSamples01;
  } else if (select > edram::kSamples0123) {
    select = edram::kSamples0123;
  }
  if (depth) {
    if (select == edram::kSamples01 || select == edram::kSamples0123) select = edram::kSample0;
    if (select == edram::kSamples23) select = edram::kSample2;
  }
  switch (select) {
    case edram::kSamples01:
      return {0, 1};
    case edram::kSamples23:
      return {2, 3};
    case edram::kSamples0123:
      return {0, 1, 2, 3};
    default:
      return {select};
  }
}

// Bounding box of the three vertices of vertex fetch constant 0, in 1/256 pixels (top-left rule applied later).
std::optional<std::array<int32_t, 4>> vertex_rect(const RegisterFile& regs, const MemoryAccess* mem) {
  if (!mem || !mem->base || !mem->to_guest) return std::nullopt;
  const uint32_t f0 = regs.read(kShaderConstantFetchBase), f1 = regs.read(kShaderConstantFetchBase + 1);
  if (bits(f0, 0, 2) != 3 || bits(f1, 2, 24) != 6) return std::nullopt;  // type 3 = vertex; 6 dwords
  const std::optional<uint32_t> guest = mem->to_guest((f0 & ~3u) & pm4::kPhysicalMask);
  if (!guest || uint64_t{*guest} + 24 > mem->size) return std::nullopt;
  const float half_pixel = bits(regs.read(PA_SU_VTX_CNTL), 0, 1) == 0 ? 0.5f : 0.0f;  // pix_center 0: D3D
  std::array<int32_t, 6> fixed{};
  for (uint32_t i = 0; i < 6; ++i) {
    uint32_t raw = 0;
    std::memcpy(&raw, mem->base + *guest + 4 * i, 4);
    const float f = std::bit_cast<float>(pm4::gpu_swap(raw, bits(f1, 0, 2))) + half_pixel;
    if (!std::isfinite(f) || std::fabs(f) > 65536.0f) return std::nullopt;
    fixed[i] = int32_t(std::lrint(double(f) * 256.0));
  }
  return std::array<int32_t, 4>{std::min({fixed[0], fixed[2], fixed[4]}), std::min({fixed[1], fixed[3], fixed[5]}),
                                std::max({fixed[0], fixed[2], fixed[4]}), std::max({fixed[1], fixed[3], fixed[5]})};
}

}  // namespace

bool is_64bpp(const RenderTargetKey& key) {
  return !key.depth && (key.format == 5 /* k_16_16_16_16 */ || key.format == edram::kColor_16_16_16_16_FLOAT ||
                        key.format == edram::kColor_32_32_FLOAT);
}

uint32_t pitch_tiles(const RenderTargetKey& key) {
  const uint32_t samples_x = key.msaa >= edram::kMsaa4x ? 2 : 1;
  const uint32_t tiles = (key.pitch * samples_x + edram::kTileWidthSamples - 1) / edram::kTileWidthSamples;
  return is_64bpp(key) ? tiles * 2 : tiles;
}

uint32_t surface_height(const RenderTargetKey& key) {
  const uint32_t pt = pitch_tiles(key);
  if (pt == 0) return 0;
  const uint32_t rows = std::max(edram::kTileCount / pt, 1u);
  const uint32_t samples_y = key.msaa >= edram::kMsaa2x ? 2 : 1;
  return std::min(rows * edram::kTileHeightSamples / samples_y, edram::kMaxHeight);
}

std::optional<RenderTargetKey> render_target_key(const RegisterFile& regs, uint32_t slot) {
  if (slot > edram::kDepthSlot) return std::nullopt;
  const uint32_t surface = regs.read(RB_SURFACE_INFO);
  RenderTargetKey key;
  key.pitch = bits(surface, 0, 14);
  key.msaa = bits(surface, 16, 2);
  if (key.pitch == 0 || key.msaa > edram::kMsaa4x) return std::nullopt;
  static constexpr uint32_t kColorInfo[4] = {RB_COLOR_INFO, RB_COLOR1_INFO, RB_COLOR2_INFO, RB_COLOR3_INFO};
  key.depth = slot == edram::kDepthSlot;
  const uint32_t info = regs.read(key.depth ? uint32_t{RB_DEPTH_INFO} : kColorInfo[slot]);
  key.base_tiles = bits(info, 0, 11);
  key.format = key.depth ? bits(info, 16, 1) : bits(info, 16, 4);
  return key;
}

ResolveRect resolve_rect(const RegisterFile& regs, const MemoryAccess* mem) {
  const uint32_t tl = regs.read(PA_SC_WINDOW_SCISSOR_TL), br = regs.read(PA_SC_WINDOW_SCISSOR_BR);
  const uint32_t offset = regs.read(PA_SC_WINDOW_OFFSET);
  const int32_t off_x = sbits(offset, 0, 15), off_y = sbits(offset, 16, 15);
  int32_t sx0 = int32_t(bits(tl, 0, 14)), sy0 = int32_t(bits(tl, 16, 14));
  int32_t sx1 = int32_t(bits(br, 0, 14)), sy1 = int32_t(bits(br, 16, 14));
  if (bits(tl, 31, 1) == 0) {  // window_offset_disable clear: the scissor moves with the window
    sx0 += off_x;
    sx1 += off_x;
    sy0 += off_y;
    sy1 += off_y;
  }
  sx0 = std::max(sx0, 0);
  sy0 = std::max(sy0, 0);
  sx1 = std::max(sx1, sx0);
  sy1 = std::max(sy1, sy0);
  int32_t x0 = sx0, y0 = sy0, x1 = sx1, y1 = sy1;
  if (const auto v = vertex_rect(regs, mem)) {
    // Top-left rule at 1/256 pixel: a pixel is covered when its centre is inside, an edge through it counts on the
    // top/left only.
    x0 = ((*v)[0] + 127) >> 8;
    y0 = ((*v)[1] + 127) >> 8;
    x1 = ((*v)[2] + 127) >> 8;
    y1 = ((*v)[3] + 127) >> 8;
    if (bits(regs.read(PA_SU_SC_MODE_CNTL), 16, 1)) {  // vtx_window_offset_enable
      x0 += off_x;
      x1 += off_x;
      y0 += off_y;
      y1 += off_y;
    }
    x0 = std::clamp(x0, sx0, sx1);
    x1 = std::clamp(x1, sx0, sx1);
    y0 = std::clamp(y0, sy0, sy1);
    y1 = std::clamp(y1, sy0, sy1);
  }
  const int32_t a = int32_t(edram::kResolveAlignment);
  x0 &= ~(a - 1);
  y0 &= ~(a - 1);
  x1 = (x1 + a - 1) & ~(a - 1);
  y1 = (y1 + a - 1) & ~(a - 1);
  const int32_t pitch = int32_t(bits(regs.read(RB_SURFACE_INFO), 0, 14)) & ~(a - 1);
  x0 = std::min(x0, pitch);
  x1 = std::min(x1, pitch);
  y1 = std::min(y1, y0 + int32_t(kMaxResolveSize));
  if (x1 < x0) x1 = x0;
  if (y1 < y0) y1 = y0;
  return ResolveRect{uint32_t(x0), uint32_t(y0), uint32_t(x1), uint32_t(y1)};
}

// Xenos sample order (Xenia spirv_shader_translator_rb.cc, reference only): 2x is (top, bottom); 4x is top-left,
// bottom-left, top-right, bottom-right. Vulkan's standard 2x pattern is (bottom-right, top-left), so a native 2x
// host image swaps the two; its standard 4x pattern is (top, right, left, bottom) = TL, TR, BL, BR in quadrant
// terms, so guest 4x sample s is host sample {0, 2, 1, 3}[s]. Guest 2x on a 4x host image: guest sample s covers
// the host samples of its half of the pixel, 2s and 2s+1 (0, 1 lie in the top half, 2, 3 in the bottom).
uint32_t RenderTarget::host_sample(uint32_t guest_sample) const {
  guest_sample &= 3u;
  if (key.msaa == edram::kMsaa2x) {
    if (samples == VK_SAMPLE_COUNT_4_BIT) return (guest_sample & 1u) * 2;
    return 1u - (guest_sample & 1u);
  }
  if (key.msaa == edram::kMsaa4x) {
    static constexpr uint32_t kXenos4xToVulkan[4] = {0, 2, 1, 3};
    return kXenos4xToVulkan[guest_sample];
  }
  return 0;
}

uint32_t RenderTarget::host_sample_mask(uint32_t guest_mask) const {
  const uint32_t guest_samples = key.msaa == edram::kMsaa4x ? 4 : key.msaa == edram::kMsaa2x ? 2 : 1;
  uint32_t mask = 0;
  for (uint32_t s = 0; s < guest_samples; ++s) {
    if (!(guest_mask & (1u << s))) continue;
    const uint32_t h = host_sample(s);
    mask |= 1u << h;
    if (key.msaa == edram::kMsaa2x && samples == VK_SAMPLE_COUNT_4_BIT) mask |= 1u << (h + 1);
  }
  return mask;
}

struct Edram::Impl {
  const Device& device;
  const std::atomic<bool>* stop;
  uint32_t scale = 1;  // host pixels per guest pixel, on each side
  std::unique_ptr<CommandStream> own_stream;  // tests: no shared stream, flushed after every operation
  CommandStream* stream = nullptr;
  VkCommandBuffer cmd = VK_NULL_HANDLE;  // the stream's, while an operation records
  VkSampler sampler = VK_NULL_HANDLE;
  VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
  VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
  VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
  // resolve_color, resolve_color_ms, resolve_depth, resolve_depth_ms
  std::array<VkPipeline, 4> pipelines{};

  // Host-visible mirror of the guest range a resolve writes.
  VkBuffer staging = VK_NULL_HANDLE;
  VmaAllocation staging_alloc = nullptr;
  void* staging_map = nullptr;
  VkDeviceSize staging_size = 0;

  // Ownership transfers.
  VkDescriptorSetLayout transfer_set_layout = VK_NULL_HANDLE;
  VkPipelineLayout transfer_layout = VK_NULL_HANDLE;
  VkDescriptorPool transfer_pool = VK_NULL_HANDLE;
  std::map<const RenderTarget*, VkDescriptorSet> transfer_sets;  // a target as the source
  std::map<std::tuple<TransferPass, bool, VkFormat, VkSampleCountFlagBits>, VkPipeline> transfer_pipelines;
  // The target holding each tile's contents, for colour [0] and depth [1]; null: nobody (still zero).
  std::array<std::array<RenderTarget*, edram::kTileCount>, 2> owners{};
  std::array<uint64_t, 2> owners_version{1, 1};  // bumped when a tile of the aspect changes owner

  uint64_t transfer_count = 0;

  // The last colour resolve's picture (resolved_picture).
  struct Picture {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation alloc = nullptr;
    uint32_t image_width = 0, image_height = 0;
    bool valid = false;
    uint32_t base = 0, width = 0, height = 0, pitch = 0;
    uint32_t endian = 0;
    bool swap_rb = false;
    std::vector<std::pair<uint32_t, uint32_t>> samples;  // guest address, word there after the resolve
  } picture;

  std::vector<std::unique_ptr<RenderTarget>> targets;
  uint64_t uses = 0;
  std::set<std::string> warned;
  std::function<void(uint32_t phys, uint32_t size)> on_write;
  std::function<void(const RenderTarget&)> on_evict;

  Impl(const Device& d, const std::atomic<bool>* s) : device(d), stop(s) {}
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  ~Impl() {
    const VkDevice d = device.device();
    if (stream) stream->drain();  // nothing recorded may still use a target
    if (d) vkDeviceWaitIdle(d);
    for (auto& t : targets) destroy_target(*t);
    if (picture.image) vmaDestroyImage(device.allocator(), picture.image, picture.alloc);
    if (staging) vmaDestroyBuffer(device.allocator(), staging, staging_alloc);
    for (VkPipeline p : pipelines)
      if (p) vkDestroyPipeline(d, p, nullptr);
    for (auto& [key, p] : transfer_pipelines) vkDestroyPipeline(d, p, nullptr);
    if (transfer_pool) vkDestroyDescriptorPool(d, transfer_pool, nullptr);
    if (transfer_layout) vkDestroyPipelineLayout(d, transfer_layout, nullptr);
    if (transfer_set_layout) vkDestroyDescriptorSetLayout(d, transfer_set_layout, nullptr);
    if (descriptor_pool) vkDestroyDescriptorPool(d, descriptor_pool, nullptr);
    if (pipeline_layout) vkDestroyPipelineLayout(d, pipeline_layout, nullptr);
    if (set_layout) vkDestroyDescriptorSetLayout(d, set_layout, nullptr);
    if (sampler) vkDestroySampler(d, sampler, nullptr);
    own_stream.reset();
  }

  void warn_once(const std::string& msg) {
    if (warned.insert(msg).second) log::warn("[gpu] EDRAM: " + msg);
  }

  Result<void> init() {
    const VkDevice d = device.device();

    VkSamplerCreateInfo sci = make<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (VkResult r = vkCreateSampler(d, &sci, nullptr, &sampler); r != VK_SUCCESS)
      return vk_error("vkCreateSampler", r);

    // binding 0: colour or depth source; 1: stencil source (depth only); 2: the guest-range staging buffer.
    std::array<VkDescriptorSetLayoutBinding, 3> b{};
    for (uint32_t i = 0; i < 3; ++i) {
      b[i].binding = i;
      b[i].descriptorType = i == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      b[i].descriptorCount = 1;
      b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dslci =
        make<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dslci.bindingCount = 3;
    dslci.pBindings = b.data();
    if (VkResult r = vkCreateDescriptorSetLayout(d, &dslci, nullptr, &set_layout); r != VK_SUCCESS)
      return vk_error("vkCreateDescriptorSetLayout", r);
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ResolvePush)};
    VkPipelineLayoutCreateInfo plci = make<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &set_layout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &range;
    if (VkResult r = vkCreatePipelineLayout(d, &plci, nullptr, &pipeline_layout); r != VK_SUCCESS)
      return vk_error("vkCreatePipelineLayout", r);
    std::array<VkDescriptorPoolSize, 2> sizes{{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
                                               {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}}};
    VkDescriptorPoolCreateInfo dpci = make<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    dpci.maxSets = 1;
    dpci.poolSizeCount = uint32_t(sizes.size());
    dpci.pPoolSizes = sizes.data();
    if (VkResult r = vkCreateDescriptorPool(d, &dpci, nullptr, &descriptor_pool); r != VK_SUCCESS)
      return vk_error("vkCreateDescriptorPool", r);

    static constexpr const char* kNames[4] = {"resolve_color.comp", "resolve_color_ms.comp", "resolve_depth.comp",
                                              "resolve_depth_ms.comp"};
    for (uint32_t i = 0; i < 4; ++i) {
      LR_TRY_ASSIGN(module, shader_module(kNames[i]));
      VkComputePipelineCreateInfo cpi = make<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
      cpi.stage = make<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
      cpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
      cpi.stage.module = module;
      cpi.stage.pName = "main";
      cpi.layout = pipeline_layout;
      const VkResult r = vkCreateComputePipelines(d, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipelines[i]);
      vkDestroyShaderModule(d, module, nullptr);
      if (r != VK_SUCCESS) return vk_error("vkCreateComputePipelines", r);
    }
    return init_transfers();
  }

  Result<VkShaderModule> shader_module(const char* name) const {
    const shaders::BuiltinShader* s = nullptr;
    for (std::size_t j = 0; j < shaders::kBuiltinShaderCount; ++j)
      if (std::strcmp(shaders::kBuiltinShaders[j].name, name) == 0) s = &shaders::kBuiltinShaders[j];
    if (!s) return Error{ErrorCode::Internal, std::string("EDRAM: built-in shader ") + name + " is missing", ""};
    VkShaderModuleCreateInfo smci = make<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    smci.codeSize = s->word_count * sizeof(uint32_t);
    smci.pCode = s->words;
    VkShaderModule module = VK_NULL_HANDLE;
    if (VkResult r = vkCreateShaderModule(device.device(), &smci, nullptr, &module); r != VK_SUCCESS)
      return vk_error("vkCreateShaderModule", r);
    return module;
  }

  // --- Ownership transfers ---

  Result<void> init_transfers() {
    const VkDevice d = device.device();
    std::array<VkDescriptorSetLayoutBinding, 2> b{};  // colour or depth; stencil
    for (uint32_t i = 0; i < 2; ++i)
      b[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dslci =
        make<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dslci.bindingCount = uint32_t(b.size());
    dslci.pBindings = b.data();
    if (VkResult r = vkCreateDescriptorSetLayout(d, &dslci, nullptr, &transfer_set_layout); r != VK_SUCCESS)
      return vk_error("vkCreateDescriptorSetLayout (transfer)", r);
    const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(TransferPush)};
    VkPipelineLayoutCreateInfo plci = make<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &transfer_set_layout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &range;
    if (VkResult r = vkCreatePipelineLayout(d, &plci, nullptr, &transfer_layout); r != VK_SUCCESS)
      return vk_error("vkCreatePipelineLayout (transfer)", r);
    // One set per target; evicted targets keep theirs until the stream's next flush.
    constexpr uint32_t kSets = 64;
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kSets};
    VkDescriptorPoolCreateInfo dpci = make<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    dpci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dpci.maxSets = kSets;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &size;
    if (VkResult r = vkCreateDescriptorPool(d, &dpci, nullptr, &transfer_pool); r != VK_SUCCESS)
      return vk_error("vkCreateDescriptorPool (transfer)", r);
    return {};
  }

  // `source` as the texture(s) of a transfer.
  Result<VkDescriptorSet> transfer_set(const RenderTarget& source) {
    if (const auto it = transfer_sets.find(&source); it != transfer_sets.end()) return it->second;
    VkDescriptorSetAllocateInfo ai = make<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = transfer_pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &transfer_set_layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (VkResult r = vkAllocateDescriptorSets(device.device(), &ai, &set); r != VK_SUCCESS)
      return vk_error("vkAllocateDescriptorSets (transfer)", r);
    const std::array<VkDescriptorImageInfo, 2> images{{{sampler, source.sample_view, VK_IMAGE_LAYOUT_GENERAL},
                                                       {sampler, source.stencil_view, VK_IMAGE_LAYOUT_GENERAL}}};
    std::array<VkWriteDescriptorSet, 2> w{};
    for (uint32_t i = 0; i < 2; ++i) {
      w[i] = make<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
      w[i].dstSet = set;
      w[i].dstBinding = i;
      w[i].descriptorCount = 1;
      w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      w[i].pImageInfo = &images[i];
    }
    vkUpdateDescriptorSets(device.device(), source.key.depth ? 2 : 1, w.data(), 0, nullptr);
    transfer_sets.emplace(&source, set);
    return set;
  }

  Result<VkPipeline> transfer_pipeline(TransferPass pass, bool source_ms, const RenderTarget& target) {
    const std::tuple key{pass, source_ms, target.format, target.samples};
    if (const auto it = transfer_pipelines.find(key); it != transfer_pipelines.end()) return it->second;
    const char* name = pass == TransferPass::Color          ? (source_ms ? "transfer_color_ms.frag" : "transfer_color.frag")
                       : pass == TransferPass::DepthStencil ? (source_ms ? "transfer_depth_ms.frag" : "transfer_depth.frag")
                                                            : (source_ms ? "transfer_depth_bits_ms.frag"
                                                                         : "transfer_depth_bits.frag");
    const VkDevice d = device.device();
    LR_TRY_ASSIGN(vs, shader_module("blit.vert"));
    auto fs = shader_module(name);
    if (!fs) {
      vkDestroyShaderModule(d, vs, nullptr);
      return fs.error();
    }
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    for (auto& s : stages) {
      s = make<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
      s.pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs.value();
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
    ms.rasterizationSamples = target.samples;
    ms.sampleShadingEnable = target.samples != VK_SAMPLE_COUNT_1_BIT;
    ms.minSampleShading = 1.0f;
    auto ds = make<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    ds.depthTestEnable = ds.depthWriteEnable = pass != TransferPass::StencilBit;
    ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
    ds.stencilTestEnable = VK_TRUE;
    ds.front = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xFF, 0xFF, 0};
    ds.back = ds.front;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 0xF;
    auto cb = make<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;
    const std::array<VkDynamicState, 4> dynamic{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                                VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    auto dy = make<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dy.dynamicStateCount = target.key.depth ? 4 : 2;
    dy.pDynamicStates = dynamic.data();
    auto ci = make<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    ci.stageCount = uint32_t(stages.size());
    ci.pStages = stages.data();
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = target.key.depth ? &ds : nullptr;
    ci.pColorBlendState = target.key.depth ? nullptr : &cb;
    ci.pDynamicState = &dy;
    ci.layout = transfer_layout;
    ci.renderPass = target.render_pass;
    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult r = vkCreateGraphicsPipelines(d, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline);
    vkDestroyShaderModule(d, vs, nullptr);
    vkDestroyShaderModule(d, fs.value(), nullptr);
    if (r != VK_SUCCESS) return vk_error("vkCreateGraphicsPipelines (transfer)", r);
    transfer_pipelines.emplace(key, pipeline);
    return pipeline;
  }

  // Whether source's samples can become target's: the same sample size and, for depth, the same format.
  bool transferable(const RenderTarget& source, const RenderTarget& target) {
    if (target.samples != VK_SAMPLE_COUNT_1_BIT && !device.sample_rate_shading()) {
      warn_once("a surface shares EDRAM with an MSAA one, but the device has no sampleRateShading: not transferred");
      return false;
    }
    const bool wide = is_64bpp(source.key);
    if (wide != is_64bpp(target.key) || ((wide || source.key.depth) && source.format != target.format)) {
      warn_once("EDRAM reused with an incompatible format (" + std::to_string(source.key.format) + " as " +
                std::to_string(target.key.format) + (source.key.depth ? ", depth" : ", colour") + "): not transferred");
      return false;
    }
    return true;
  }

  // A rectangle of guest pixels in the host image's.
  VkRect2D scaled(const VkRect2D& r) const {
    return {{r.offset.x * int32_t(scale), r.offset.y * int32_t(scale)}, {r.extent.width * scale, r.extent.height * scale}};
  }

  // Draws `rects` (target guest pixels) of `target` from `source`. Recording, outside a render pass.
  Result<void> transfer(const RenderTarget& source, const RenderTarget& target, const std::vector<VkRect2D>& rects) {
    LR_TRY_ASSIGN(set, transfer_set(source));
    ++transfer_count;
    const bool ms = source.samples != VK_SAMPLE_COUNT_1_BIT;
    struct Pass {
      VkPipeline pipeline;
      uint32_t stencil_bit;
    };
    std::vector<Pass> passes;
    if (!target.key.depth) {
      LR_TRY_ASSIGN(p, transfer_pipeline(TransferPass::Color, ms, target));
      passes.push_back({p, 8});
    } else if (device.shader_stencil_export()) {
      LR_TRY_ASSIGN(p, transfer_pipeline(TransferPass::DepthStencil, ms, target));
      passes.push_back({p, 8});
    } else {
      LR_TRY_ASSIGN(p, transfer_pipeline(TransferPass::Depth, ms, target));
      LR_TRY_ASSIGN(q, transfer_pipeline(TransferPass::StencilBit, ms, target));
      passes.push_back({p, 8});
      for (uint32_t b = 0; b < 8; ++b) passes.push_back({q, b});
    }
    TransferPush push{target.key.base_tiles, pitch_tiles(target.key), transfer_mode(target),
                      source.key.base_tiles, pitch_tiles(source.key), transfer_mode(source),
                      is_64bpp(target.key) ? edram::kTileWidthSamples / 2 : edram::kTileWidthSamples,
                      8, source.key.format, target.key.format, scale};
    if (source.format == target.format) push.src_format = push.dst_format;  // the host values as they are
    VkRenderPassBeginInfo rpbi = make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    rpbi.renderPass = target.render_pass;
    rpbi.framebuffer = target.framebuffer;
    rpbi.renderArea = {{0, 0}, {target.host_width(), target.host_height()}};
    vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, transfer_layout, 0, 1, &set, 0, nullptr);
    const VkViewport viewport{0.0f, 0.0f, float(target.host_width()), float(target.host_height()), 0.0f, 1.0f};
    for (const Pass& pass : passes) {
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass.pipeline);
      vkCmdSetViewport(cmd, 0, 1, &viewport);
      if (target.key.depth) {
        const uint32_t bit = pass.stencil_bit < 8 ? 1u << pass.stencil_bit : 0;
        vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, bit != 0 ? bit : 0xFFu);
        vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, bit);
      }
      push.stencil_bit = pass.stencil_bit;
      vkCmdPushConstants(cmd, transfer_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
      for (const VkRect2D& r : rects) {
        const VkRect2D host = scaled(r);
        vkCmdSetScissor(cmd, 0, 1, &host);
        vkCmdDraw(cmd, 3, 1, 0, 0);
      }
    }
    vkCmdEndRenderPass(cmd);
    full_barrier();
    return {};
  }

  Result<void> own(RenderTarget& target, uint32_t y0, uint32_t y1, uint32_t max_tiles) {
    auto& owner = owners[target.key.depth ? 1 : 0];
    const uint32_t samples_y = target.key.msaa >= edram::kMsaa2x ? 2 : 1;
    const uint32_t samples_x = target.key.msaa >= edram::kMsaa4x ? 2 : 1;
    const uint32_t tile_w = (is_64bpp(target.key) ? edram::kTileWidthSamples / 2 : edram::kTileWidthSamples) / samples_x;
    const uint32_t tile_h = edram::kTileHeightSamples / samples_y;
    const uint32_t pitch = pitch_tiles(target.key);
    y1 = std::min(y1, target.height);
    if (y0 >= y1 || pitch == 0) return {};
    max_tiles = std::min(max_tiles, edram::kTileCount);
    // Draws repeat their targets: nothing to walk when all of this was already this target's and nothing moved since.
    uint64_t& version = owners_version[target.key.depth ? 1 : 0];
    if (target.owned_version == version && y0 >= target.owned_y0 && y1 <= target.owned_y1 &&
        max_tiles <= target.owned_tiles)
      return {};
    bool moved = false;

    // What to copy: per source, runs of tiles of one row, merged with the same run of the row above.
    std::map<RenderTarget*, std::vector<VkRect2D>> copies;
    for (uint32_t row = y0 / tile_h; row <= (y1 - 1) / tile_h; ++row) {
      for (uint32_t col = 0; col < pitch;) {
        const uint32_t index = row * pitch + col;
        if (index >= max_tiles) break;
        RenderTarget* const source = owner[(target.key.base_tiles + index) % edram::kTileCount];
        uint32_t end = col;
        while (end < pitch && row * pitch + end < max_tiles) {
          RenderTarget*& o = owner[(target.key.base_tiles + row * pitch + end) % edram::kTileCount];
          if (o != source) break;
          moved = moved || o != &target;
          o = &target;
          ++end;
        }
        const uint32_t x0 = col * tile_w, x1 = std::min(end * tile_w, target.width);
        const uint32_t top = row * tile_h, bottom = std::min(top + tile_h, target.height);
        col = end;
        if (source == nullptr || source == &target || x0 >= x1 || top >= bottom) continue;
        const VkRect2D rect{{int32_t(x0), int32_t(top)}, {x1 - x0, bottom - top}};
        std::vector<VkRect2D>& rects = copies[source];
        if (!rects.empty() && rects.back().offset.x == rect.offset.x && rects.back().extent.width == rect.extent.width &&
            rects.back().offset.y + int32_t(rects.back().extent.height) == rect.offset.y)
          rects.back().extent.height += rect.extent.height;
        else
          rects.push_back(rect);
      }
    }
    if (moved) ++version;
    target.owned_version = version;
    target.owned_y0 = y0;
    target.owned_y1 = y1;
    target.owned_tiles = max_tiles;
    std::erase_if(copies, [&](const auto& c) { return !transferable(*c.first, target); });
    if (copies.empty()) return {};
    LR_TRY(begin());
    for (const auto& [source, rects] : copies) LR_TRY(transfer(*source, target, rects));
    return done();
  }

  // --- Command recording: into the stream (the frame's command buffer, or the Edram's own) ---

  Result<void> begin() {
    LR_TRY_ASSIGN(c, stream->begin());
    cmd = c;
    full_barrier();
    return {};
  }

  // Everything before (other submissions, attachment writes, shader reads) happens-before everything after.
  void full_barrier() {
    VkMemoryBarrier mb = make<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0,
                         nullptr, 0, nullptr);
  }

  // The end of an operation that does not need its result on the CPU: submitted now only on the Edram's own stream.
  Result<void> done() {
    if (own_stream) return stream->flush();
    return {};
  }

  // --- Render targets ---

  bool supports(VkFormat format, VkImageUsageFlags usage, VkSampleCountFlagBits samples) const {
    VkImageFormatProperties props{};
    if (vkGetPhysicalDeviceImageFormatProperties(device.physical_device(), format, VK_IMAGE_TYPE_2D,
                                                 VK_IMAGE_TILING_OPTIMAL, usage, 0, &props) != VK_SUCCESS)
      return false;
    return (props.sampleCounts & samples) != 0;
  }

  void destroy_target(RenderTarget& t) {
    const VkDevice d = device.device();
    if (const auto it = transfer_sets.find(&t); it != transfer_sets.end()) {
      vkFreeDescriptorSets(d, transfer_pool, 1, &it->second);
      transfer_sets.erase(it);
    }
    if (t.framebuffer) vkDestroyFramebuffer(d, t.framebuffer, nullptr);
    if (t.render_pass) vkDestroyRenderPass(d, t.render_pass, nullptr);
    if (t.stencil_view) vkDestroyImageView(d, t.stencil_view, nullptr);
    if (t.sample_view) vkDestroyImageView(d, t.sample_view, nullptr);
    if (t.attachment_view) vkDestroyImageView(d, t.attachment_view, nullptr);
    if (t.image) vmaDestroyImage(device.allocator(), t.image, t.alloc);
    t = RenderTarget{};
  }

  Result<std::unique_ptr<RenderTarget>> create_target(const RenderTargetKey& key) {
    const VkDevice d = device.device();
    const VkImageUsageFlags usage =
        (key.depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) |
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    // Guest 2x uses a host 2x image when the device has one, else 4x (lavapipe offers 1, 4 and 8).
    std::vector<VkSampleCountFlagBits> sample_choices;
    if (key.msaa == edram::kMsaa1x) sample_choices = {VK_SAMPLE_COUNT_1_BIT};
    if (key.msaa == edram::kMsaa2x) sample_choices = {VK_SAMPLE_COUNT_2_BIT, VK_SAMPLE_COUNT_4_BIT};
    if (key.msaa == edram::kMsaa4x) sample_choices = {VK_SAMPLE_COUNT_4_BIT};
    std::vector<VkFormat> formats;
    if (!key.depth) {
      const VkFormat f = color_vk_format(key.format);
      if (f == VK_FORMAT_UNDEFINED)
        return Error{ErrorCode::InvalidFormat,
                     "EDRAM colour format " + std::to_string(key.format) + " has no host render target format", ""};
      formats = {f};
    } else if (key.format == edram::kDepth_D24S8) {
      formats = {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT};
    } else {
      formats = {VK_FORMAT_D32_SFLOAT_S8_UINT};  // 20e4 needs a float host depth
    }
    auto t = std::make_unique<RenderTarget>();
    for (VkFormat f : formats) {
      for (VkSampleCountFlagBits s : sample_choices)
        if (supports(f, usage, s)) {
          t->format = f;
          t->samples = s;
          break;
        }
      if (t->format != VK_FORMAT_UNDEFINED) break;
    }
    if (t->format == VK_FORMAT_UNDEFINED)
      return Error{ErrorCode::InvalidFormat,
                   std::string("EDRAM: the Vulkan device has no ") + (key.depth ? "depth" : "colour") + " format " +
                       std::to_string(key.format) + " render target with " +
                       std::to_string(1u << key.msaa) + "x MSAA",
                   ""};
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(device.physical_device(), &props);
    t->key = key;
    // In guest pixels. Scaled, a narrow surface would otherwise be taller than the device's images: it is cut at
    // kScaledMaxHeight rows, past anything a Direct3D surface reaches.
    const uint32_t side = props.limits.maxImageDimension2D / scale;
    t->scale = scale;
    t->width = std::min(key.pitch, side);
    t->height = std::min({surface_height(key), side, scale == 1 ? edram::kMaxHeight : edram::kScaledMaxHeight});

    VkImageCreateInfo ici = make<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = t->format;
    ici.extent = {t->host_width(), t->host_height(), 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = t->samples;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    if (VkResult r = vmaCreateImage(device.allocator(), &ici, &aci, &t->image, &t->alloc, nullptr); r != VK_SUCCESS)
      return vk_error("vmaCreateImage (render target)", r);
    struct Guard {  // destroys the half-built target on an early return
      Impl* self;
      RenderTarget* t;
      ~Guard() {
        if (t) self->destroy_target(*t);
      }
    } guard{this, t.get()};

    const VkImageAspectFlags all =
        key.depth ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) : VK_IMAGE_ASPECT_COLOR_BIT;
    auto view = [&](VkImageAspectFlags aspect, VkImageView* out) -> Result<void> {
      VkImageViewCreateInfo vci = make<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
      vci.image = t->image;
      vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
      vci.format = t->format;
      vci.subresourceRange = {aspect, 0, 1, 0, 1};
      if (VkResult r = vkCreateImageView(d, &vci, nullptr, out); r != VK_SUCCESS) return vk_error("vkCreateImageView", r);
      return {};
    };
    LR_TRY(view(all, &t->attachment_view));
    LR_TRY(view(key.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, &t->sample_view));
    if (key.depth) LR_TRY(view(VK_IMAGE_ASPECT_STENCIL_BIT, &t->stencil_view));

    VkAttachmentDescription att{};
    att.format = t->format;
    att.samples = t->samples;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = key.depth ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = key.depth ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_GENERAL;
    att.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_GENERAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    if (key.depth) {
      sub.pDepthStencilAttachment = &ref;
    } else {
      sub.colorAttachmentCount = 1;
      sub.pColorAttachments = &ref;
    }
    const VkPipelineStageFlags attachment_stages =
        key.depth ? VkPipelineStageFlags(VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT)
                  : VkPipelineStageFlags(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    const VkAccessFlags attachment_access =
        key.depth ? VkAccessFlags(VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                  VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)
                  : VkAccessFlags(VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    // Before: any earlier write (clears, other passes, transfers); after: any later access (the resolve's reads).
    std::array<VkSubpassDependency, 2> deps{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    deps[0].dstStageMask = attachment_stages;
    deps[0].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    deps[0].dstAccessMask = attachment_access;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = attachment_stages;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    deps[1].srcAccessMask = attachment_access;
    deps[1].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    VkRenderPassCreateInfo rpci = make<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    rpci.attachmentCount = 1;
    rpci.pAttachments = &att;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = uint32_t(deps.size());
    rpci.pDependencies = deps.data();
    if (VkResult r = vkCreateRenderPass(d, &rpci, nullptr, &t->render_pass); r != VK_SUCCESS)
      return vk_error("vkCreateRenderPass", r);
    VkFramebufferCreateInfo fbci = make<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
    fbci.renderPass = t->render_pass;
    fbci.attachmentCount = 1;
    fbci.pAttachments = &t->attachment_view;
    fbci.width = t->host_width();
    fbci.height = t->host_height();
    fbci.layers = 1;
    if (VkResult r = vkCreateFramebuffer(d, &fbci, nullptr, &t->framebuffer); r != VK_SUCCESS)
      return vk_error("vkCreateFramebuffer", r);

    // UNDEFINED -> GENERAL, zero-filled: a surface the guest never cleared reads as zeros, not garbage.
    LR_TRY(begin());
    VkImageMemoryBarrier ib = make<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    ib.srcAccessMask = 0;
    ib.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    ib.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ib.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.image = t->image;
    ib.subresourceRange = {all, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &ib);
    if (key.depth) {
      VkClearDepthStencilValue zero{0.0f, 0};
      vkCmdClearDepthStencilImage(cmd, t->image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &ib.subresourceRange);
    } else {
      VkClearColorValue zero{};
      vkCmdClearColorImage(cmd, t->image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &ib.subresourceRange);
    }
    LR_TRY(done());
    guard.t = nullptr;
    return t;
  }

  RenderTarget* find(const RenderTargetKey& key) {
    for (auto& t : targets)
      if (t->key == key) {
        t->last_use = ++uses;
        return t.get();
      }
    return nullptr;
  }

  Result<RenderTarget*> bind(const RegisterFile& regs, uint32_t slot) {
    const std::optional<RenderTargetKey> key = render_target_key(regs, slot);
    if (!key)
      return Error{ErrorCode::InvalidFormat,
                   "EDRAM: render target slot " + std::to_string(slot) +
                       " has no valid surface (RB_SURFACE_INFO pitch 0, reserved MSAA mode or bad slot)",
                   ""};
    if (RenderTarget* const t = find(*key)) return t;
    if (targets.size() >= edram::kMaxRenderTargets) {
      // Recorded commands may still use the evicted image: its destruction waits for the next completed flush.
      auto lru = std::min_element(targets.begin(), targets.end(),
                                  [](const auto& a, const auto& b) { return a->last_use < b->last_use; });
      if (on_evict) on_evict(**lru);
      for (auto& owner : owners) std::replace(owner.begin(), owner.end(), lru->get(), static_cast<RenderTarget*>(nullptr));
      for (uint64_t& v : owners_version) ++v;
      std::shared_ptr<RenderTarget> victim(std::move(*lru));
      targets.erase(lru);
      stream->defer([this, victim] { destroy_target(*victim); });
    }
    LR_TRY_ASSIGN(t, create_target(*key));
    t->last_use = ++uses;
    targets.push_back(std::move(t));
    return targets.back().get();
  }

  // --- Clears ---

  void record_clear(const RenderTarget& t, const ResolveRect& rect, const VkClearValue& value) {
    const uint32_t x1 = std::min(rect.x1, t.width), y1 = std::min(rect.y1, t.height);
    if (rect.x0 >= x1 || rect.y0 >= y1) return;
    VkRenderPassBeginInfo rpbi = make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    rpbi.renderPass = t.render_pass;
    rpbi.framebuffer = t.framebuffer;
    rpbi.renderArea = {{0, 0}, {t.host_width(), t.host_height()}};
    vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    VkClearAttachment ca{};
    ca.aspectMask = t.key.depth ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                : VkImageAspectFlags(VK_IMAGE_ASPECT_COLOR_BIT);
    ca.colorAttachment = 0;
    ca.clearValue = value;
    VkClearRect cr{};
    cr.rect = scaled({{int32_t(rect.x0), int32_t(rect.y0)}, {x1 - rect.x0, y1 - rect.y0}});
    cr.baseArrayLayer = 0;
    cr.layerCount = 1;
    vkCmdClearAttachments(cmd, 1, &ca, 1, &cr);
    vkCmdEndRenderPass(cmd);
  }

  Result<void> clear(const RegisterFile& regs, const ResolveRect& rect) {
    const uint32_t control = regs.read(RB_COPY_CONTROL);
    const uint32_t src = bits(control, 0, 3);
    const bool color = bits(control, 8, 1) && src < edram::kDepthSlot;  // a depth copy cannot clear colour
    const bool depth = bits(control, 9, 1) != 0;
    if ((!color && !depth) || rect.empty()) return {};
    RenderTarget* color_rt = nullptr;
    RenderTarget* depth_rt = nullptr;
    if (color) {
      LR_TRY_ASSIGN(t, bind(regs, src));
      color_rt = t;
    }
    if (depth) {
      LR_TRY_ASSIGN(t, bind(regs, edram::kDepthSlot));
      depth_rt = t;
    }
    if (color_rt) LR_TRY(own(*color_rt, rect.y0, rect.y1, edram::kTileCount));
    if (depth_rt) LR_TRY(own(*depth_rt, rect.y0, rect.y1, edram::kTileCount));
    LR_TRY(begin());
    if (color_rt)
      record_clear(*color_rt, rect, clear_value(color_rt->key, regs.read(RB_COLOR_CLEAR), regs.read(RB_COLOR_CLEAR_LO)));
    if (depth_rt) record_clear(*depth_rt, rect, clear_value(depth_rt->key, regs.read(RB_DEPTH_CLEAR), 0));
    return done();
  }

  // --- The last resolve's picture ---

  // Records the copy of `r` of `rt` into picture.image, when it can stand for guest memory later. A presentation of the
  // old picture may be pending: the barrier below orders this write after its copy.
  Result<void> keep_picture(const RenderTarget& rt, const ResolveRect& r, uint32_t base, uint32_t dest_pitch, Pack pack,
                            uint32_t endian, bool swap_rb, int32_t exp_bias) {
    picture.valid = false;
    if (pack != kPack8888 || rt.samples != VK_SAMPLE_COUNT_1_BIT || rt.format != VK_FORMAT_R8G8B8A8_UNORM || r.x0 != 0 ||
        r.y0 != 0 || exp_bias != 0 || dest_pitch < r.x1)
      return {};
    const uint32_t host_w = r.x1 * scale, host_h = r.y1 * scale;
    if (picture.image_width != host_w || picture.image_height != host_h) {
      if (picture.image) {
        // A presentation submitted earlier may still copy it: it goes once what is being recorded completed.
        stream->defer([allocator = device.allocator(), image = picture.image, alloc = picture.alloc] {
          vmaDestroyImage(allocator, image, alloc);
        });
      }
      picture.image = VK_NULL_HANDLE;
      picture.image_width = picture.image_height = 0;
      VkImageCreateInfo ici = make<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
      ici.imageType = VK_IMAGE_TYPE_2D;
      ici.format = VK_FORMAT_R8G8B8A8_UNORM;
      ici.extent = {host_w, host_h, 1};
      ici.mipLevels = ici.arrayLayers = 1;
      ici.samples = VK_SAMPLE_COUNT_1_BIT;
      ici.tiling = VK_IMAGE_TILING_OPTIMAL;
      ici.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
      VmaAllocationCreateInfo aci{};
      aci.usage = VMA_MEMORY_USAGE_AUTO;
      if (VkResult vr = vmaCreateImage(device.allocator(), &ici, &aci, &picture.image, &picture.alloc, nullptr);
          vr != VK_SUCCESS)
        return vk_error("vmaCreateImage (resolved picture)", vr);
      picture.image_width = host_w;
      picture.image_height = host_h;
    }
    auto barrier = [&](VkImageLayout from, VkImageLayout to, VkAccessFlags src, VkAccessFlags dst) {
      VkImageMemoryBarrier b = make<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
      b.srcAccessMask = src;
      b.dstAccessMask = dst;
      b.oldLayout = from;
      b.newLayout = to;
      b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.image = picture.image;
      b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                           1, &b);
    };
    barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageCopy copy{};
    copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.extent = {host_w, host_h, 1};
    vkCmdCopyImage(cmd, rt.image, VK_IMAGE_LAYOUT_GENERAL, picture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT);
    picture.valid = true;
    picture.base = base & pm4::kPhysicalMask;
    picture.width = r.x1;
    picture.height = r.y1;
    picture.pitch = dest_pitch;
    picture.endian = endian;
    picture.swap_rb = swap_rb;
    picture.samples.clear();
    return {};
  }

  VkImage resolved_picture(const TextureFetch& fetch, uint32_t base, uint32_t w, uint32_t h, const MemoryAccess& mem) const {
    const Picture& p = picture;
    if (!p.valid || p.base != base || p.width != w || p.height != h) return VK_NULL_HANDLE;
    TextureFetch f = fetch;
    f.dwords[1] = (f.dwords[1] & 0xFFFu) | (base & 0xFFFFF000u);
    const auto desc = describe_texture(f);
    if (!desc || desc.value().null || format_info(desc.value().format).host != HostLayout::kR8G8B8A8 ||
        !desc.value().tiled || desc.value().pitch_texels != p.pitch || desc.value().gamma || desc.value().endian != p.endian)
      return VK_NULL_HANDLE;
    // The colour written: red in the low byte, or blue with swap_rb. The picture shows red, green and blue as they are.
    const uint32_t want = p.swap_rb ? (2u | 1u << 3 | 0u << 6) : (0u | 1u << 3 | 2u << 6);
    if ((desc.value().swizzle & 0x1FFu) != want) return VK_NULL_HANDLE;
    for (const auto& [guest, word] : p.samples) {
      uint32_t now = 0;
      std::memcpy(&now, mem.base + guest, 4);
      if (now != word) return VK_NULL_HANDLE;  // the CPU drew over it
    }
    return p.image;
  }

  // --- Resolves ---

  Result<void> ensure_staging(VkDeviceSize bytes) {
    if (staging_size >= bytes) return {};
    if (staging) vmaDestroyBuffer(device.allocator(), staging, staging_alloc);
    staging = VK_NULL_HANDLE;
    staging_size = 0;
    VkBufferCreateInfo bci = make<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bci.size = bytes;
    bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info{};
    if (VkResult r = vmaCreateBuffer(device.allocator(), &bci, &aci, &staging, &staging_alloc, &info); r != VK_SUCCESS)
      return vk_error("vmaCreateBuffer (resolve staging)", r);
    staging_map = info.pMappedData;
    staging_size = bytes;
    return {};
  }

  Result<void> copy(const RegisterFile& regs, const MemoryAccess& mem, const ResolveRect& rect) {
    const uint32_t control = regs.read(RB_COPY_CONTROL);
    const uint32_t src = bits(control, 0, 3);
    const bool depth = src >= edram::kDepthSlot;  // copy_src_select 4 (and the unused 5-7) is depth
    LR_TRY_ASSIGN(rt, bind(regs, depth ? edram::kDepthSlot : src));
    const ResolveRect r{rect.x0, rect.y0, std::min(rect.x1, rt->width), std::min(rect.y1, rt->height)};
    if (r.empty()) return {};
    LR_TRY(own(*rt, r.y0, r.y1, edram::kTileCount));

    const uint32_t info = regs.read(RB_COPY_DEST_INFO);
    const uint32_t endian = bits(info, 0, 3);
    if (bits(info, 3, 1)) {
      warn_once("resolve to a 3D/array destination (copy_dest_array) is not supported; copy skipped");
      return {};
    }
    if (endian > 4) {
      warn_once("resolve endian mode " + std::to_string(endian) + " is not supported; copy skipped");
      return {};
    }
    Pack pack = kPackDepth;
    if (!depth) {
      const std::optional<Pack> p = dest_pack(bits(info, 7, 6));
      if (!p) {
        warn_once("resolve destination format " + std::to_string(bits(info, 7, 6)) + " is not supported; copy skipped");
        return {};
      }
      pack = *p;
    }
    const uint32_t b = (pack == kPack16x4Float || pack == kPack32x2Float) ? 3 : 2;
    if (endian == 4 && b == 2)  // 8in64 has no 64-bit unit to reverse in a 32bpp pixel
      warn_once("resolve endian 8in64 on a 32bpp destination is treated as 8in32");
    const uint32_t dest_pitch = (bits(regs.read(RB_COPY_DEST_PITCH), 0, 14) + 31u) & ~31u;
    if (dest_pitch == 0) return {};

    // The guest bytes the copy may touch: whole 32x32 macro tiles, from the first to the last one in the rectangle
    // (each is a contiguous 2^(10 + b)-byte range, in row-major order).
    const uint64_t macro_pitch = dest_pitch / 32;
    const uint64_t lo = ((r.y0 / 32) * macro_pitch + r.x0 / 32) << (10 + b);
    const uint64_t hi = (((r.y1 - 1) / 32) * macro_pitch + (r.x1 - 1) / 32 + 1) << (10 + b);
    const uint32_t dest_base = regs.read(RB_COPY_DEST_BASE);
    if (dest_base & 3u) {
      warn_once("resolve destination base is not 4-byte aligned; copy skipped");
      return {};
    }
    const uint64_t phys_lo = uint64_t{dest_base & pm4::kPhysicalMask} + lo;
    const std::optional<uint32_t> guest =
        phys_lo < kPhysicalSpace && mem.to_guest ? mem.to_guest(uint32_t(phys_lo)) : std::nullopt;
    if (!guest || *guest >= mem.size || !mem.base) {
      warn_once("resolve destination is outside guest memory; copy dropped");
      return {};
    }
    uint64_t len = hi - lo;
    uint64_t room = std::min({mem.size - *guest, kPhysicalSpace - phys_lo, kMaxResolveBytes});
    if (mem.allocation_end) {
      // Never past the physical allocation holding the first byte: neighbouring allocations and unallocated
      // (uncommitted) pages stay untouched.
      const std::optional<uint32_t> end = mem.allocation_end(uint32_t(phys_lo));
      if (!end || *end <= phys_lo) {
        warn_once("resolve destination is not in a physical allocation; copy dropped");
        return {};
      }
      room = std::min(room, uint64_t{*end} - phys_lo);
    }
    if (len > room) {
      warn_once("resolve destination runs past its allocation or guest memory (or the per-resolve limit); the rest "
                "is dropped");
      len = room & ~uint64_t{3};
    }
    if (len == 0) return {};
    // The range must map linearly (the physical heap's guest view does); otherwise drop it rather than guess.
    const std::optional<uint32_t> guest_end = mem.to_guest(uint32_t(phys_lo + len - 1));
    if (!guest_end || uint64_t{*guest_end} != *guest + len - 1) {
      warn_once("resolve destination does not map to one guest range; copy dropped");
      return {};
    }

    LR_TRY(ensure_staging(len));
    uint8_t* guest_bytes = mem.base + *guest;
    // The bytes the copy does not write keep their guest value, so they are read first. A 32x32 macro tile inside the
    // rectangle is written whole and is not (a full screen resolve reads its last, partial row of tiles only).
    const uint64_t tile_bytes = uint64_t{1} << (10 + b);
    for (uint64_t at = 0; at < len; at += tile_bytes) {
      const uint64_t tile = (lo + at) / tile_bytes;
      const uint64_t x = tile % macro_pitch * 32, y = tile / macro_pitch * 32;
      if (x >= r.x0 && x + 32 <= r.x1 && y >= r.y0 && y + 32 <= r.y1) continue;
      std::memcpy(static_cast<uint8_t*>(staging_map) + at, guest_bytes + at, std::min(tile_bytes, len - at));
    }
    if (VkResult vr = vmaFlushAllocation(device.allocator(), staging_alloc, 0, len); vr != VK_SUCCESS)
      return vk_error("vmaFlushAllocation", vr);

    vkResetDescriptorPool(device.device(), descriptor_pool, 0);
    VkDescriptorSetAllocateInfo dsai = make<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    dsai.descriptorPool = descriptor_pool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &set_layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (VkResult vr = vkAllocateDescriptorSets(device.device(), &dsai, &set); vr != VK_SUCCESS)
      return vk_error("vkAllocateDescriptorSets", vr);
    VkDescriptorImageInfo source{sampler, rt->sample_view, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo stencil{sampler, rt->stencil_view, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorBufferInfo dest{staging, 0, len};
    std::array<VkWriteDescriptorSet, 3> writes{};
    uint32_t write_count = 0;
    auto add = [&](uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* image,
                   const VkDescriptorBufferInfo* buffer) {
      VkWriteDescriptorSet& w = writes[write_count++];
      w = make<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
      w.dstSet = set;
      w.dstBinding = binding;
      w.descriptorCount = 1;
      w.descriptorType = type;
      w.pImageInfo = image;
      w.pBufferInfo = buffer;
    };
    add(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &source, nullptr);
    if (depth) add(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &stencil, nullptr);
    add(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &dest);
    vkUpdateDescriptorSets(device.device(), write_count, writes.data(), 0, nullptr);

    ResolvePush push{};
    push.rect[0] = r.x0;
    push.rect[1] = r.y0;
    push.rect[2] = r.x1 - r.x0;
    push.rect[3] = r.y1 - r.y0;
    push.src_size[0] = rt->width;
    push.src_size[1] = rt->height;
    push.dest_pitch = dest_pitch;
    push.pack = pack;
    push.endian = endian;
    push.swap_rb = depth ? 0 : bits(info, 24, 1);
    push.exp_bias = depth ? 0 : sbits(info, 16, 6);
    const std::vector<uint32_t> guest_list = guest_samples(bits(control, 4, 3), rt->key.msaa, depth);
    push.sample_count = uint32_t(guest_list.size());
    for (std::size_t i = 0; i < guest_list.size(); ++i) push.samples |= rt->host_sample(guest_list[i]) << (8 * i);
    push.dst_lo = uint32_t(lo);
    push.dst_bytes = uint32_t(len);
    push.depth_format = depth ? rt->key.format : 0;
    push.scale = scale;

    const uint32_t pipeline = (depth ? 2 : 0) + (rt->samples != VK_SAMPLE_COUNT_1_BIT ? 1 : 0);
    LR_TRY(begin());
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[pipeline]);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, (push.rect[2] + 7) / 8, (push.rect[3] + 7) / 8, 1);
    LR_TRY(keep_picture(*rt, r, dest_base, dest_pitch, pack, endian, push.swap_rb != 0, push.exp_bias));
    VkMemoryBarrier mb = make<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr,
                         0, nullptr);
    LR_TRY(stream->flush());  // the guest bytes are needed now
    if (VkResult vr = vmaInvalidateAllocation(device.allocator(), staging_alloc, 0, len); vr != VK_SUCCESS)
      return vk_error("vmaInvalidateAllocation", vr);
    std::memcpy(guest_bytes, staging_map, len);
    if (picture.valid) {
      constexpr uint64_t kSamples = 251;  // prime, so the words do not line up with rows or tiles
      for (uint64_t i = 0; i < kSamples; ++i) {
        const uint64_t at = (len / 4 * i / kSamples) * 4;
        uint32_t word = 0;
        std::memcpy(&word, guest_bytes + at, 4);
        picture.samples.emplace_back(uint32_t(*guest + at), word);
      }
    }
    if (on_write) on_write(uint32_t(phys_lo), uint32_t(len));
    return {};
  }

  Result<void> resolve(const RegisterFile& regs, const MemoryAccess& mem) {
    const ResolveRect rect = resolve_rect(regs, &mem);
    const uint32_t command = bits(regs.read(RB_COPY_CONTROL), 20, 2);
    if (command == 0 || command == 1) {
      if (!rect.empty()) LR_TRY(copy(regs, mem, rect));
    } else if (command == 2) {
      warn_once("resolve copy command 2 (constant one) is not supported; nothing copied");
    }
    return clear(regs, rect);
  }
};

Result<std::unique_ptr<Edram>> Edram::create(const Device& device, const std::atomic<bool>* stop,
                                             CommandStream* stream, uint32_t scale) {
  if (scale < 1 || scale > edram::kMaxScale)
    return Error{ErrorCode::OutOfRange,
                 "EDRAM: resolution scale " + std::to_string(scale) + " is not 1 to " + std::to_string(edram::kMaxScale),
                 ""};
  auto impl = std::make_unique<Impl>(device, stop);
  impl->scale = scale;
  if (stream) {
    impl->stream = stream;
  } else {
    LR_TRY_ASSIGN(own, CommandStream::create(device, stop));
    impl->own_stream = std::move(own);
    impl->stream = impl->own_stream.get();
  }
  LR_TRY(impl->init());
  return std::unique_ptr<Edram>(new Edram(std::move(impl)));
}

Edram::Edram(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Edram::~Edram() = default;

Result<RenderTarget*> Edram::bind(const RegisterFile& regs, uint32_t slot) { return impl_->bind(regs, slot); }

RenderTarget* Edram::find(const RenderTargetKey& key) { return impl_->find(key); }

Result<void> Edram::own(RenderTarget& target, uint32_t y0, uint32_t y1, uint32_t max_tiles) {
  return impl_->own(target, y0, y1, max_tiles);
}

uint64_t Edram::transfers() const { return impl_->transfer_count; }

Result<void> Edram::clear(const RegisterFile& regs, const MemoryAccess* mem) {
  return impl_->clear(regs, resolve_rect(regs, mem));
}

Result<void> Edram::resolve(const RegisterFile& regs, const MemoryAccess& mem) { return impl_->resolve(regs, mem); }

VkImage Edram::resolved_picture(const TextureFetch& fetch, uint32_t base, uint32_t w, uint32_t h,
                                const MemoryAccess& mem) const {
  return impl_->resolved_picture(fetch, base, w, h, mem);
}

uint32_t Edram::scale() const { return impl_->scale; }

std::size_t Edram::render_target_count() const { return impl_->targets.size(); }

void Edram::set_write_observer(std::function<void(uint32_t phys, uint32_t size)> observer) {
  impl_->on_write = std::move(observer);
}

void Edram::set_evict_observer(std::function<void(const RenderTarget& target)> observer) {
  impl_->on_evict = std::move(observer);
}

}  // namespace lr::gpu::vk
