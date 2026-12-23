// SPDX-License-Identifier: MIT
// EDRAM emulation (Task 18): host render targets, clears and resolves into guest memory in the Xenos tiled layout.
// The expected guest bytes come from the CPU tiling reference (support/xenos_tiling.h), an implementation
// independent of the resolve compute shader.
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "common/log.h"
#include "lr_gpu_shaders.h"
#include "runtime/gpu/pm4.h"
#include "runtime/gpu/registers.h"
#include "runtime/gpu/vk/edram.h"
#include "support/vk_shader_harness.h"
#include "support/xenos_tiling.h"

using lr::gpu::MemoryAccess;
using lr::gpu::RegisterFile;
using lr::gpu::vk::Edram;
using lr::gpu::vk::RenderTarget;
using lr::gpu::vk::RenderTargetKey;
using lr::gpu::vk::ResolveRect;
namespace edram = lr::gpu::vk::edram;
namespace reg = lr::gpu;

namespace {

constexpr uint32_t kGuestSize = 1u << 20;
constexpr uint8_t kSentinel = 0xEE;

template <class T>
T make(VkStructureType type) {
  T s{};
  s.sType = type;
  return s;
}

#define EDRAM_VK(expr) REQUIRE((expr) == VK_SUCCESS)

// Collects the Vulkan validation-layer errors (Device logs them with log::error) for the scope.
class ValidationErrors {
 public:
  ValidationErrors() {
    previous_ = lr::log::set_sink([this](lr::log::Level level, std::string_view msg) {
      if (level == lr::log::Level::Error) errors.emplace_back(msg);
      std::fprintf(stderr, "%.*s\n", static_cast<int>(msg.size()), msg.data());
    });
  }
  ~ValidationErrors() { lr::log::set_sink(std::move(previous_)); }
  std::vector<std::string> errors;

 private:
  lr::log::Sink previous_;
};

// Guest memory where physical address == guest address, size bytes reachable; `bytes` may be longer (a canary).
struct Guest {
  explicit Guest(uint32_t reachable, uint32_t extra = 0) : bytes(reachable + extra, kSentinel), size(reachable) {}
  MemoryAccess access() {
    MemoryAccess m;
    m.base = bytes.data();
    const uint64_t n = size;
    m.to_guest = [n](uint32_t phys) -> std::optional<uint32_t> {
      if (phys >= n) return std::nullopt;
      return phys;
    };
    m.size = size;
    return m;
  }
  std::vector<uint8_t> bytes;
  uint32_t size;
};

uint32_t scissor_tl(uint32_t x, uint32_t y) { return x | (y << 16) | (1u << 31); }  // window_offset_disable
uint32_t scissor_br(uint32_t x, uint32_t y) { return x | (y << 16); }

void set_scissor(RegisterFile& regs, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
  regs.write(reg::PA_SC_WINDOW_SCISSOR_TL, scissor_tl(x0, y0));
  regs.write(reg::PA_SC_WINDOW_SCISSOR_BR, scissor_br(x1, y1));
}

void set_surface(RegisterFile& regs, uint32_t pitch, uint32_t msaa) {
  regs.write(reg::RB_SURFACE_INFO, pitch | (msaa << 16));
}

// RB_COPY_CONTROL: source, sample select, clear enables, copy command.
uint32_t copy_control(uint32_t src, uint32_t sample_select, bool color_clear, bool depth_clear, uint32_t command) {
  return src | (sample_select << 4) | (uint32_t(color_clear) << 8) | (uint32_t(depth_clear) << 9) | (command << 20);
}

void set_dest(RegisterFile& regs, uint32_t base, uint32_t pitch, uint32_t height, uint32_t format, uint32_t endian) {
  regs.write(reg::RB_COPY_DEST_BASE, base);
  regs.write(reg::RB_COPY_DEST_PITCH, pitch | (height << 16));
  regs.write(reg::RB_COPY_DEST_INFO, endian | (format << 7));
}

// Little-endian bytes of `word` (how the GPU stores it into guest memory) at guest[offset].
void put_word(std::vector<uint8_t>& g, uint32_t offset, uint32_t word) { std::memcpy(g.data() + offset, &word, 4); }

std::string hex(uint32_t v) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08X", v);
  return buf;
}

// The first differing byte of two guest images, for a readable failure.
std::string first_difference(const std::vector<uint8_t>& got, const std::vector<uint8_t>& want) {
  for (size_t i = 0; i < want.size(); ++i)
    if (got[i] != want[i]) {
      char buf[96];
      std::snprintf(buf, sizeof(buf), "byte 0x%zX: got 0x%02X, want 0x%02X", i, got[i], want[i]);
      return buf;
    }
  return "none";
}

struct ColorCase {
  const char* name;
  uint32_t rt_format;
  uint32_t dest_format;
  uint32_t endian;
  uint32_t bpp_log2;
  std::array<uint32_t, 2> a;  // clear value words (RB_COLOR_CLEAR, RB_COLOR_CLEAR_LO)
  std::array<uint32_t, 2> b;
};

// Draws the whole target with one colour into the host samples of guest_mask (blit.vert + clear.frag).
void draw_samples(const lr::gpu::vk::Device& dev, const RenderTarget& rt, uint32_t guest_mask,
                  const std::array<float, 4>& color, std::optional<VkRect2D> only = std::nullopt) {
  const VkDevice d = dev.device();
  auto module = [&](const char* name) {
    for (std::size_t i = 0; i < lr::gpu::vk::shaders::kBuiltinShaderCount; ++i) {
      const auto& s = lr::gpu::vk::shaders::kBuiltinShaders[i];
      if (std::string(s.name) != name) continue;
      VkShaderModuleCreateInfo smci = make<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
      smci.codeSize = s.word_count * 4;
      smci.pCode = s.words;
      VkShaderModule m = VK_NULL_HANDLE;
      EDRAM_VK(vkCreateShaderModule(d, &smci, nullptr, &m));
      return m;
    }
    FAIL("no built-in shader " << name);
    return VkShaderModule{};
  };
  VkShaderModule vs = module("blit.vert");
  VkShaderModule fs = module("clear.frag");
  VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16};
  VkPipelineLayoutCreateInfo plci = make<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
  plci.pushConstantRangeCount = 1;
  plci.pPushConstantRanges = &range;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  EDRAM_VK(vkCreatePipelineLayout(d, &plci, nullptr, &layout));

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vs;
  stages[0].pName = "main";
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = fs;
  stages[1].pName = "main";
  VkPipelineVertexInputStateCreateInfo vi =
      make<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
  VkPipelineInputAssemblyStateCreateInfo ia =
      make<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkViewport viewport{0.0f, 0.0f, float(rt.host_width()), float(rt.host_height()), 0.0f, 1.0f};
  const VkRect2D whole{{0, 0}, {rt.host_width(), rt.host_height()}};
  const VkRect2D scissor = only.value_or(whole);
  VkPipelineViewportStateCreateInfo vp =
      make<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
  vp.viewportCount = vp.scissorCount = 1;
  vp.pViewports = &viewport;
  vp.pScissors = &scissor;
  VkPipelineRasterizationStateCreateInfo rs =
      make<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.lineWidth = 1.0f;
  const VkSampleMask mask = rt.host_sample_mask(guest_mask);
  VkPipelineMultisampleStateCreateInfo ms =
      make<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
  ms.rasterizationSamples = rt.samples;
  ms.pSampleMask = &mask;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = 0xF;
  VkPipelineColorBlendStateCreateInfo cb =
      make<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;
  VkGraphicsPipelineCreateInfo gpci = make<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
  gpci.stageCount = 2;
  gpci.pStages = stages;
  gpci.pVertexInputState = &vi;
  gpci.pInputAssemblyState = &ia;
  gpci.pViewportState = &vp;
  gpci.pRasterizationState = &rs;
  gpci.pMultisampleState = &ms;
  gpci.pColorBlendState = &cb;
  gpci.layout = layout;
  gpci.renderPass = rt.render_pass;
  VkPipeline pipeline = VK_NULL_HANDLE;
  EDRAM_VK(vkCreateGraphicsPipelines(d, VK_NULL_HANDLE, 1, &gpci, nullptr, &pipeline));

  VkCommandPoolCreateInfo cpci = make<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
  cpci.queueFamilyIndex = dev.graphics_family();
  VkCommandPool pool = VK_NULL_HANDLE;
  EDRAM_VK(vkCreateCommandPool(d, &cpci, nullptr, &pool));
  VkCommandBufferAllocateInfo cbai = make<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
  cbai.commandPool = pool;
  cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cbai.commandBufferCount = 1;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  EDRAM_VK(vkAllocateCommandBuffers(d, &cbai, &cmd));
  VkCommandBufferBeginInfo begin = make<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
  EDRAM_VK(vkBeginCommandBuffer(cmd, &begin));
  VkRenderPassBeginInfo rpbi = make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
  rpbi.renderPass = rt.render_pass;
  rpbi.framebuffer = rt.framebuffer;
  rpbi.renderArea = whole;
  vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
  vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16, color.data());
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRenderPass(cmd);
  EDRAM_VK(vkEndCommandBuffer(cmd));
  VkSubmitInfo si = make<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cmd;
  EDRAM_VK(vkQueueSubmit(dev.graphics_queue(), 1, &si, VK_NULL_HANDLE));
  EDRAM_VK(vkQueueWaitIdle(dev.graphics_queue()));
  vkDestroyCommandPool(d, pool, nullptr);
  vkDestroyPipeline(d, pipeline, nullptr);
  vkDestroyPipelineLayout(d, layout, nullptr);
  vkDestroyShaderModule(d, vs, nullptr);
  vkDestroyShaderModule(d, fs, nullptr);
}

// 20e4 (Xenos float depth) -> double, for building test values.
double from_20e4(uint32_t f) {
  const uint32_t e = (f >> 20) & 0xF, m = f & 0xFFFFF;
  return e == 0 ? std::ldexp(double(m), -34) : std::ldexp(1.0 + double(m) / 1048576.0, int(e) - 15);
}

}  // namespace

TEST_CASE("xenos tiling reference places every block once", "[unit][gpu]") {
  using lr::testing::xenos_tiled_offset_2d;
  CHECK(xenos_tiled_offset_2d(0, 0, 64, 2) == 0);
  CHECK(xenos_tiled_offset_2d(1, 0, 64, 2) == 4);
  CHECK(xenos_tiled_offset_2d(0, 1, 64, 2) == 16);  // y[0] lands on bit 4
  CHECK(xenos_tiled_offset_2d(32, 0, 64, 2) == 4096);  // the second 32x32 macro tile
  CHECK(xenos_tiled_offset_2d(0, 32, 64, 2) == 2 * 4096);
  CHECK(xenos_tiled_offset_2d(0, 32, 64, 3) == 2 * 8192);
  // Hand-computed from the bit layout (pitch 64, 4-byte pixels): pipe = {x[4] ^ y[3], x[3]} at bits 6-7, micro
  // row y[3:1] through linear[7:5] at bits 8-10, bank y[4] at bit 11.
  CHECK(xenos_tiled_offset_2d(8, 0, 64, 2) == 64);
  CHECK(xenos_tiled_offset_2d(16, 0, 64, 2) == 128);
  CHECK(xenos_tiled_offset_2d(0, 8, 64, 2) == 1152);
  CHECK(xenos_tiled_offset_2d(8, 8, 64, 2) == 1216);
  CHECK(xenos_tiled_offset_2d(0, 16, 64, 2) == 2048);
  for (uint32_t b : {2u, 3u}) {
    std::set<uint32_t> seen;
    for (uint32_t y = 0; y < 64; ++y)
      for (uint32_t x = 0; x < 64; ++x) {
        const uint32_t off = xenos_tiled_offset_2d(x, y, 64, b);
        CHECK(off % (1u << b) == 0);
        CHECK(off < (64u * 64u) << b);
        // Every 32x32 macro tile is its own contiguous range.
        const uint32_t origin = lr::testing::xenos_tile_origin_2d(x, y, 64, b);
        CHECK(off >= origin);
        CHECK(off < origin + (1024u << b));
        seen.insert(off);
      }
    CHECK(seen.size() == 64u * 64u);
  }
}

TEST_CASE("Xenos MSAA samples map to the Vulkan sample order", "[unit][gpu]") {
  RenderTarget rt;
  SECTION("1x") {
    rt.key.msaa = edram::kMsaa1x;
    rt.samples = VK_SAMPLE_COUNT_1_BIT;
    CHECK(rt.host_sample(0) == 0);
    CHECK(rt.host_sample_mask(0x1) == 0x1);
    CHECK(rt.host_sample_mask(0xF) == 0x1);
  }
  SECTION("native 2x: Xenos (top, bottom), Vulkan (bottom, top)") {
    rt.key.msaa = edram::kMsaa2x;
    rt.samples = VK_SAMPLE_COUNT_2_BIT;
    CHECK(rt.host_sample(0) == 1);
    CHECK(rt.host_sample(1) == 0);
    CHECK(rt.host_sample_mask(0x1) == 0x2);
    CHECK(rt.host_sample_mask(0x2) == 0x1);
    CHECK(rt.host_sample_mask(0x3) == 0x3);
  }
  SECTION("4x: Xenos TL, BL, TR, BR; Vulkan TL, TR, BL, BR") {
    rt.key.msaa = edram::kMsaa4x;
    rt.samples = VK_SAMPLE_COUNT_4_BIT;
    CHECK(rt.host_sample(0) == 0);
    CHECK(rt.host_sample(1) == 2);
    CHECK(rt.host_sample(2) == 1);
    CHECK(rt.host_sample(3) == 3);
    CHECK(rt.host_sample_mask(0x2) == 0x4);
    CHECK(rt.host_sample_mask(0x4) == 0x2);
    CHECK(rt.host_sample_mask(0x9) == 0x9);
    CHECK(rt.host_sample_mask(0x6) == 0x6);
    CHECK(rt.host_sample_mask(0x3) == 0x5);
  }
  SECTION("2x on a 4x host image: top half {0, 1}, bottom half {2, 3}") {
    rt.key.msaa = edram::kMsaa2x;
    rt.samples = VK_SAMPLE_COUNT_4_BIT;
    CHECK(rt.host_sample(0) == 0);
    CHECK(rt.host_sample(1) == 2);
    CHECK(rt.host_sample_mask(0x1) == 0x3);
    CHECK(rt.host_sample_mask(0x2) == 0xC);
    CHECK(rt.host_sample_mask(0x3) == 0xF);
  }
}

TEST_CASE("EDRAM render target keys and sizes follow the RB registers", "[unit][gpu]") {
  RegisterFile regs;
  set_surface(regs, 1280, edram::kMsaa1x);
  regs.write(reg::RB_COLOR_INFO, 0x0123 | (edram::kColor_8_8_8_8 << 16));
  regs.write(reg::RB_COLOR1_INFO, 0x0800 | 0x10 | (edram::kColor_16_16_16_16_FLOAT << 16));  // bit 11 ignored
  regs.write(reg::RB_DEPTH_INFO, 0x0200 | (edram::kDepth_D24FS8 << 16));
  auto k0 = lr::gpu::vk::render_target_key(regs, 0);
  REQUIRE(k0.has_value());
  CHECK(k0->base_tiles == 0x123);
  CHECK(k0->pitch == 1280);
  CHECK(k0->format == edram::kColor_8_8_8_8);
  CHECK_FALSE(k0->depth);
  CHECK(lr::gpu::vk::pitch_tiles(*k0) == 16);
  CHECK(lr::gpu::vk::surface_height(*k0) == 2048);  // 128 rows of 16-sample tiles
  auto k1 = lr::gpu::vk::render_target_key(regs, 1);
  REQUIRE(k1.has_value());
  CHECK(k1->base_tiles == 0x10);
  CHECK(lr::gpu::vk::is_64bpp(*k1));
  CHECK(lr::gpu::vk::pitch_tiles(*k1) == 32);
  CHECK(lr::gpu::vk::surface_height(*k1) == 1024);
  auto kd = lr::gpu::vk::render_target_key(regs, edram::kDepthSlot);
  REQUIRE(kd.has_value());
  CHECK(kd->depth);
  CHECK(kd->base_tiles == 0x200);
  CHECK(kd->format == edram::kDepth_D24FS8);
  set_surface(regs, 1280, edram::kMsaa4x);
  auto k4 = lr::gpu::vk::render_target_key(regs, 0);
  REQUIRE(k4.has_value());
  CHECK(lr::gpu::vk::pitch_tiles(*k4) == 32);         // 2560 samples wide
  CHECK(lr::gpu::vk::surface_height(*k4) == 64 * 8);  // 64 tile rows, 2 samples high per pixel
  CHECK_FALSE(lr::gpu::vk::render_target_key(regs, 5).has_value());
  set_surface(regs, 0, edram::kMsaa1x);
  CHECK_FALSE(lr::gpu::vk::render_target_key(regs, 0).has_value());
  set_surface(regs, 64, 3);
  CHECK_FALSE(lr::gpu::vk::render_target_key(regs, 0).has_value());
}

TEST_CASE("resolve rectangle comes from the vertices, window offset and scissor", "[unit][gpu]") {
  RegisterFile regs;
  set_surface(regs, 1280, edram::kMsaa1x);
  regs.write(reg::PA_SC_WINDOW_SCISSOR_TL, 0);  // offset applies
  regs.write(reg::PA_SC_WINDOW_SCISSOR_BR, scissor_br(1280, 720));
  SECTION("no vertex fetch constant: the scissor") {
    CHECK(lr::gpu::vk::resolve_rect(regs, nullptr) == ResolveRect{0, 0, 1280, 720});
    regs.write(reg::PA_SC_WINDOW_OFFSET, 16u | (8u << 16));
    CHECK(lr::gpu::vk::resolve_rect(regs, nullptr) == ResolveRect{16, 8, 1280, 728});
    regs.write(reg::PA_SC_WINDOW_SCISSOR_TL, 3u | (5u << 16) | (1u << 31));  // offset disabled; 8-aligned outwards
    regs.write(reg::PA_SC_WINDOW_SCISSOR_BR, scissor_br(61, 30));
    CHECK(lr::gpu::vk::resolve_rect(regs, nullptr) == ResolveRect{0, 0, 64, 32});
  }
  SECTION("Direct3D 9 rectangle vertices in vertex fetch constant 0") {
    Guest g(0x10000);
    // Three k_32_32_FLOAT vertices at phys 0x1000, big-endian, with D3D9's -0.5 pixel offset.
    const float v[6] = {63.5f, 31.5f, -0.5f, 31.5f, -0.5f, -0.5f};
    for (int i = 0; i < 6; ++i) {
      const uint32_t be = __builtin_bswap32(std::bit_cast<uint32_t>(v[i]));
      std::memcpy(g.bytes.data() + 0x1000 + 4 * i, &be, 4);
    }
    regs.write(reg::kShaderConstantFetchBase + 0, 0x1000u | 3u);  // type 3 = vertex
    regs.write(reg::kShaderConstantFetchBase + 1, (6u << 2) | lr::gpu::pm4::kEndian8in32);
    MemoryAccess mem = g.access();
    CHECK(lr::gpu::vk::resolve_rect(regs, &mem) == ResolveRect{0, 0, 64, 32});
    // Window offset applied to the vertices when vtx_window_offset_enable, and to the scissor.
    regs.write(reg::PA_SC_WINDOW_OFFSET, 64u);
    regs.write(reg::PA_SU_SC_MODE_CNTL, 1u << 16);
    CHECK(lr::gpu::vk::resolve_rect(regs, &mem) == ResolveRect{64, 0, 128, 32});
    // Clamped to the scissor.
    regs.write(reg::PA_SC_WINDOW_SCISSOR_BR, scissor_br(40, 16));  // + offset: x < 104
    CHECK(lr::gpu::vk::resolve_rect(regs, &mem) == ResolveRect{64, 0, 104, 16});
    // pix_center 1 (OpenGL): no half-pixel correction, the rectangle shrinks by the top-left rule.
    regs.write(reg::PA_SU_SC_MODE_CNTL, 0);
    regs.write(reg::PA_SC_WINDOW_OFFSET, 0);
    regs.write(reg::PA_SC_WINDOW_SCISSOR_BR, scissor_br(1280, 720));
    regs.write(reg::PA_SU_VTX_CNTL, 1);
    CHECK(lr::gpu::vk::resolve_rect(regs, &mem) == ResolveRect{0, 0, 64, 32});  // 8-aligned outwards again
    // A vertex buffer outside guest memory: falls back to the scissor.
    regs.write(reg::kShaderConstantFetchBase + 0, 0xFFF0u | 3u);
    CHECK(lr::gpu::vk::resolve_rect(regs, &mem) == ResolveRect{0, 0, 1280, 720});
  }
  SECTION("clamped to the surface pitch") {
    set_surface(regs, 100, edram::kMsaa1x);
    CHECK(lr::gpu::vk::resolve_rect(regs, nullptr) == ResolveRect{0, 0, 96, 720});
  }
}

TEST_CASE("clear then resolve writes the tiled guest surface", "[unit][vulkan]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  const ColorCase c = GENERATE(
      ColorCase{"k_8_8_8_8", edram::kColor_8_8_8_8, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndian8in32, 2,
                {0x80FF4020u, 0}, {0x11223344u, 0}},
      ColorCase{"k_2_10_10_10", edram::kColor_2_10_10_10, edram::kDest_2_10_10_10, lr::gpu::pm4::kEndian8in32, 2,
                {0xC00FFC01u, 0}, {0x5555AAAAu, 0}},
      ColorCase{"k_16_16_16_16_FLOAT", edram::kColor_16_16_16_16_FLOAT, edram::kDest_16_16_16_16_FLOAT,
                lr::gpu::pm4::kEndian8in16, 3, {0xC0003C00u, 0x7BFF3555u}, {0x38003400u, 0xBC00B800u}},
      ColorCase{"k_32_FLOAT", edram::kColor_32_FLOAT, edram::kDest_32_FLOAT, lr::gpu::pm4::kEndian8in32, 2,
                {0x3FC00000u, 0}, {0xC1200000u, 0}});
  INFO(c.name);
  ValidationErrors vk_errors;
  {
    auto e = Edram::create(h.value().device());
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    constexpr uint32_t kPitch = 64, kDestBase = 0x40000;
    RegisterFile regs;
    set_surface(regs, kPitch, edram::kMsaa1x);
    regs.write(reg::RB_COLOR_INFO, 0x40 | (c.rt_format << 16));
    regs.write(reg::RB_COLOR1_INFO, 0x40 | (c.rt_format << 16));
    Guest g(kGuestSize);
    MemoryAccess mem = g.access();

    // Clear the whole surface to A, then a rectangle to B (clears alone: RB_COPY_CONTROL copy_command 3).
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, true, false, 3));
    regs.write(reg::RB_COLOR_CLEAR, c.a[0]);
    regs.write(reg::RB_COLOR_CLEAR_LO, c.a[1]);
    set_scissor(regs, 0, 0, kPitch, 64);
    REQUIRE(edram_.clear(regs).ok());
    regs.write(reg::RB_COLOR_CLEAR, c.b[0]);
    regs.write(reg::RB_COLOR_CLEAR_LO, c.b[1]);
    set_scissor(regs, 16, 8, 48, 40);
    REQUIRE(edram_.clear(regs).ok());

    // Resolve (8, 8)-(56, 48) without clearing.
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, false, false, 0));
    set_scissor(regs, 8, 8, 56, 48);
    set_dest(regs, kDestBase, kPitch, 64, c.dest_format, c.endian);
    auto r = edram_.resolve(regs, mem);
    INFO((r.ok() ? std::string("ok") : r.error().message));
    REQUIRE(r.ok());
    CHECK(edram_.render_target_count() == 1);

    std::vector<uint8_t> want(kGuestSize, kSentinel);
    for (uint32_t y = 8; y < 48; ++y)
      for (uint32_t x = 8; x < 56; ++x) {
        const bool in_b = x >= 16 && x < 48 && y >= 8 && y < 40;
        const auto& v = in_b ? c.b : c.a;
        const uint32_t off = kDestBase + lr::testing::xenos_tiled_offset_2d(x, y, kPitch, c.bpp_log2);
        put_word(want, off, lr::gpu::pm4::gpu_swap(v[0], c.endian));
        if (c.bpp_log2 == 3) put_word(want, off + 4, lr::gpu::pm4::gpu_swap(v[1], c.endian));
      }
    INFO("first difference: " << first_difference(g.bytes, want));
    CHECK(g.bytes == want);

    // The same surface through the other slot is the same host image (same key).
    REQUIRE(edram_.bind(regs, 1).ok());
    CHECK(edram_.render_target_count() == 1);
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("a resolve over whole and part macro tiles keeps every other guest byte", "[unit][vulkan]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    auto e = Edram::create(h.value().device());
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    constexpr uint32_t kPitch = 96, kDestBase = 0x40000;
    RegisterFile regs;
    set_surface(regs, kPitch, edram::kMsaa1x);
    Guest g(kGuestSize);
    MemoryAccess mem = g.access();
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, true, false, 3));
    regs.write(reg::RB_COLOR_CLEAR, 0x04030201u);
    set_scissor(regs, 0, 0, kPitch, 128);
    REQUIRE(edram_.clear(regs).ok());
    // (32, 32)-(72, 104): whole 32x32 macro tiles, part ones at the right and bottom, and, between the rows, tiles of
    // the first column that the copy's guest range holds but the rectangle does not touch.
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, false, false, 0));
    set_scissor(regs, 32, 32, 72, 104);
    set_dest(regs, kDestBase, kPitch, 128, 6 /* k_8_8_8_8 */, lr::gpu::pm4::kEndianNone);
    REQUIRE(edram_.resolve(regs, mem).ok());
    std::vector<uint8_t> want(kGuestSize, kSentinel);
    for (uint32_t y = 32; y < 104; ++y)
      for (uint32_t x = 32; x < 72; ++x)
        put_word(want, kDestBase + lr::testing::xenos_tiled_offset_2d(x, y, kPitch, 2), 0x04030201u);
    INFO("first difference: " << first_difference(g.bytes, want));
    CHECK(g.bytes == want);
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("2x MSAA resolve averages samples", "[unit][vulkan]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const auto& dev = h.value().device();
    auto e = Edram::create(dev);
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    constexpr uint32_t kPitch = 32, kDestBase = 0x20000;
    RegisterFile regs;
    set_surface(regs, kPitch, edram::kMsaa2x);
    regs.write(reg::RB_COLOR_INFO, 0 | (edram::kColor_8_8_8_8 << 16));
    auto rt = edram_.bind(regs, 0);
    REQUIRE(rt.ok());
    CHECK(rt.value()->width == kPitch);
    CHECK(rt.value()->height == edram::kMaxHeight);  // one EDRAM tile per row: 2048 tile rows, capped
    // Guest sample 0 and 1 get different colours.
    draw_samples(dev, *rt.value(), 0x1, {0x20 / 255.0f, 0x40 / 255.0f, 0x60 / 255.0f, 0x80 / 255.0f});
    draw_samples(dev, *rt.value(), 0x2, {0x60 / 255.0f, 0x80 / 255.0f, 0xA0 / 255.0f, 0xC0 / 255.0f});

    Guest g(kGuestSize);
    MemoryAccess mem = g.access();
    set_scissor(regs, 0, 0, kPitch, 16);
    set_dest(regs, kDestBase, kPitch, 16, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndian8in32);
    auto expect = [&](uint32_t word) {
      std::vector<uint8_t> want(kGuestSize, kSentinel);
      for (uint32_t y = 0; y < 16; ++y)
        for (uint32_t x = 0; x < kPitch; ++x)
          put_word(want, kDestBase + lr::testing::xenos_tiled_offset_2d(x, y, kPitch, 2), __builtin_bswap32(word));
      return want;
    };
    SECTION("samples 0 and 1 averaged") {
      regs.write(reg::RB_COPY_CONTROL, copy_control(0, edram::kSamples01, false, false, 0));
      REQUIRE(edram_.resolve(regs, mem).ok());
      const auto want = expect(0xA0806040u);  // A B G R from the top: R 0x40, G 0x60, B 0x80, A 0xA0
      INFO("first difference: " << first_difference(g.bytes, want));
      CHECK(g.bytes == want);
    }
    SECTION("sample 1 alone") {
      regs.write(reg::RB_COPY_CONTROL, copy_control(0, edram::kSample1, false, false, 0));
      REQUIRE(edram_.resolve(regs, mem).ok());
      const auto want = expect(0xC0A08060u);
      INFO("first difference: " << first_difference(g.bytes, want));
      CHECK(g.bytes == want);
    }
    SECTION("sample 0 alone") {
      regs.write(reg::RB_COPY_CONTROL, copy_control(0, edram::kSample0, false, false, 0));
      REQUIRE(edram_.resolve(regs, mem).ok());
      const auto want = expect(0x80604020u);
      INFO("first difference: " << first_difference(g.bytes, want));
      CHECK(g.bytes == want);
    }
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("depth resolve format", "[unit][vulkan]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  struct DepthCase {
    uint32_t format;
    uint32_t msaa;
    uint32_t clear;  // RB_DEPTH_CLEAR: depth << 8 | stencil
  };
  const DepthCase c = GENERATE(DepthCase{edram::kDepth_D24S8, edram::kMsaa1x, 0x12345678u},
                               DepthCase{edram::kDepth_D24S8, edram::kMsaa4x, 0xFFFFFF01u},
                               DepthCase{edram::kDepth_D24FS8, edram::kMsaa1x, 0x3ABCDE5Au},
                               DepthCase{edram::kDepth_D24FS8, edram::kMsaa2x, 0x0001235Au},  // a 20e4 denormal
                               DepthCase{edram::kDepth_D24FS8, edram::kMsaa1x, 0xF00000C3u});
  INFO("format " << c.format << " msaa " << c.msaa << " clear " << hex(c.clear) << " (20e4 value "
                 << from_20e4(c.clear >> 8) << ")");
  ValidationErrors vk_errors;
  {
    auto e = Edram::create(h.value().device());
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    constexpr uint32_t kPitch = 48, kDestBase = 0x10000;
    RegisterFile regs;
    set_surface(regs, kPitch, c.msaa);
    regs.write(reg::RB_DEPTH_INFO, 0x100 | (c.format << 16));
    set_scissor(regs, 0, 0, kPitch, 32);
    regs.write(reg::RB_DEPTH_CLEAR, c.clear);
    regs.write(reg::RB_COPY_CONTROL, copy_control(edram::kDepthSlot, 0, false, true, 3));
    REQUIRE(edram_.clear(regs).ok());

    Guest g(kGuestSize);
    MemoryAccess mem = g.access();
    // Direct3D 9 names k_8_8_8_8 as the destination of a depth resolve; the depth word is copied as is.
    set_dest(regs, kDestBase, kPitch, 32, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndian8in32);
    regs.write(reg::RB_COPY_CONTROL, copy_control(edram::kDepthSlot, edram::kSamples0123, false, false, 0));
    auto r = edram_.resolve(regs, mem);
    INFO((r.ok() ? std::string("ok") : r.error().message));
    REQUIRE(r.ok());
    std::vector<uint8_t> want(kGuestSize, kSentinel);
    for (uint32_t y = 0; y < 32; ++y)
      for (uint32_t x = 0; x < kPitch; ++x)
        put_word(want, kDestBase + lr::testing::xenos_tiled_offset_2d(x, y, 64, 2), __builtin_bswap32(c.clear));
    INFO("first difference: " << first_difference(g.bytes, want));
    CHECK(g.bytes == want);
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("resolve never writes outside guest memory", "[unit][vulkan]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    auto e = Edram::create(h.value().device());
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    constexpr uint32_t kPitch = 64, kReachable = 0x8000, kCanary = 0x10000;
    RegisterFile regs;
    set_surface(regs, kPitch, edram::kMsaa1x);
    regs.write(reg::RB_COLOR_INFO, edram::kColor_8_8_8_8 << 16);
    set_scissor(regs, 0, 0, kPitch, 64);
    regs.write(reg::RB_COLOR_CLEAR, 0x01020304u);
    Guest g(kReachable, kCanary);  // bytes past kReachable are not guest memory
    MemoryAccess mem = g.access();
    SECTION("destination running past the end") {
      // 64x64 32bpp = 4 macro tiles of 4 KiB from 0x6000: only the first two fit.
      set_dest(regs, 0x6000, kPitch, 64, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndianNone);
      regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, true, false, 0));
      REQUIRE(edram_.clear(regs).ok());
      REQUIRE(edram_.resolve(regs, mem).ok());
      std::vector<uint8_t> want(kReachable + kCanary, kSentinel);
      for (uint32_t y = 0; y < 64; ++y)
        for (uint32_t x = 0; x < kPitch; ++x) {
          const uint32_t off = 0x6000 + lr::testing::xenos_tiled_offset_2d(x, y, kPitch, 2);
          if (off + 4 <= kReachable) put_word(want, off, 0x01020304u);
        }
      INFO("first difference: " << first_difference(g.bytes, want));
      CHECK(g.bytes == want);
    }
    SECTION("destination running past its physical allocation") {
      // Allocations [0x1000, 0x5000) and [0x5000, 0x7000); the rest is unallocated. A 64x64 32bpp resolve at 0x5000
      // (16 KiB of macro tiles) must stop at 0x7000.
      mem.allocation_end = [](uint32_t phys) -> std::optional<uint32_t> {
        if (phys >= 0x1000 && phys < 0x5000) return 0x5000u;
        if (phys >= 0x5000 && phys < 0x7000) return 0x7000u;
        return std::nullopt;
      };
      set_dest(regs, 0x5000, kPitch, 64, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndianNone);
      regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, true, false, 0));
      REQUIRE(edram_.clear(regs).ok());
      REQUIRE(edram_.resolve(regs, mem).ok());
      std::vector<uint8_t> want(kReachable + kCanary, kSentinel);
      uint32_t written = 0;
      for (uint32_t y = 0; y < 64; ++y)
        for (uint32_t x = 0; x < kPitch; ++x) {
          const uint32_t off = 0x5000 + lr::testing::xenos_tiled_offset_2d(x, y, kPitch, 2);
          if (off + 4 <= 0x7000) {
            put_word(want, off, 0x01020304u);
            ++written;
          }
        }
      CHECK(written == 2u * 1024u);  // the first two macro tiles
      INFO("first difference: " << first_difference(g.bytes, want));
      CHECK(g.bytes == want);
    }
    SECTION("destination not in a physical allocation") {
      mem.allocation_end = [](uint32_t) -> std::optional<uint32_t> { return std::nullopt; };
      set_dest(regs, 0x2000, kPitch, 64, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndianNone);
      regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, true, false, 0));
      REQUIRE(edram_.clear(regs).ok());
      REQUIRE(edram_.resolve(regs, mem).ok());
      CHECK(g.bytes == std::vector<uint8_t>(kReachable + kCanary, kSentinel));
    }
    SECTION("destination base outside guest memory") {
      set_dest(regs, 0x1FFFF000, kPitch, 64, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndianNone);
      regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, false, false, 0));
      REQUIRE(edram_.resolve(regs, mem).ok());
      CHECK(g.bytes == std::vector<uint8_t>(kReachable + kCanary, kSentinel));
    }
    SECTION("huge pitch") {
      set_dest(regs, 0x7FFC, 0x3FFF, 0x3FFF, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndianNone);
      regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, false, false, 0));
      REQUIRE(edram_.resolve(regs, mem).ok());
      CHECK(std::vector<uint8_t>(g.bytes.begin() + kReachable, g.bytes.end()) ==
            std::vector<uint8_t>(kCanary, kSentinel));
    }
  }
  CHECK(vk_errors.errors.empty());
}

// --- ownership transfers: surfaces that share EDRAM tiles --------------------------------------------------------------

namespace {

// The EDRAM through different surfaces: clears a pixel rectangle, resolves one back.
struct Surfaces {
  explicit Surfaces(Edram& e) : edram(e) {}
  Edram& edram;
  RegisterFile regs;
  Guest guest{kGuestSize};

  void use(uint32_t pitch, uint32_t msaa) {
    set_surface(regs, pitch, msaa);
    regs.write(reg::RB_DEPTH_INFO, 512);  // depth at tile 512, colour at 0
  }
  void clear(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint32_t color, uint32_t depth) {
    set_scissor(regs, x0, y0, x1, y1);
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, true, true, 3));
    regs.write(reg::RB_COLOR_CLEAR, color);
    regs.write(reg::RB_DEPTH_CLEAR, depth);
    auto r = edram.clear(regs);
    REQUIRE(r.ok());
  }
  // The w x h pixels at the origin, row-major; `sample` for MSAA surfaces, source 4 = depth.
  std::vector<uint32_t> read(uint32_t w, uint32_t h, uint32_t source, uint32_t sample = 0) {
    set_scissor(regs, 0, 0, w, h);
    regs.write(reg::RB_COPY_CONTROL, copy_control(source, sample, false, false, 0));
    set_dest(regs, 0, w, h, edram::kDest_8_8_8_8, 0);
    auto r = edram.resolve(regs, guest.access());
    REQUIRE(r.ok());
    std::vector<uint32_t> px(w * h);
    for (uint32_t y = 0; y < h; ++y)
      for (uint32_t x = 0; x < w; ++x)
        std::memcpy(&px[y * w + x], guest.bytes.data() + lr::testing::xenos_tiled_offset_2d(x, y, (w + 31) / 32 * 32, 2), 4);
    return px;
  }
};

}  // namespace

TEST_CASE("a clear through a 4x surface reaches the 1x surface on its tiles", "[unit][vulkan]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    auto e = Edram::create(h.value().device());
    REQUIRE(e.ok());
    Surfaces s(*e.value());
    s.use(160, edram::kMsaa1x);
    s.clear(0, 0, 160, 64, 0x11223344, 0x12345678);
    s.use(80, edram::kMsaa4x);  // the same 2 tiles per row: Direct3D's fast clear
    s.clear(0, 0, 80, 16, 0xAABBCCDD, 0xFFFFFF5A);
    s.use(160, edram::kMsaa1x);
    const auto color = s.read(160, 64, 0), depth = s.read(160, 64, 4);
    for (uint32_t y : {0u, 15u, 31u, 32u, 63u})
      for (uint32_t x : {0u, 1u, 79u, 80u, 159u}) {
        INFO(x << "," << y << " " << hex(color[y * 160 + x]) << " " << hex(depth[y * 160 + x]));
        CHECK(color[y * 160 + x] == (y < 32 ? 0xAABBCCDDu : 0x11223344u));
        CHECK(depth[y * 160 + x] == (y < 32 ? 0xFFFFFF5Au : 0x12345678u));  // the stencil too
      }
    // And back: the 4x surface sees what the 1x one wrote since.
    s.clear(0, 0, 160, 8, 0x01020304, 0x80000001);
    s.use(80, edram::kMsaa4x);
    const auto back = s.read(80, 16, 0), zback = s.read(80, 16, 4);
    CHECK(back[0] == 0x01020304u);
    CHECK(back[3 * 80 + 79] == 0x01020304u);
    CHECK(back[4 * 80] == 0xAABBCCDDu);
    CHECK(zback[0] == 0x80000001u);
    CHECK(zback[4 * 80] == 0xFFFFFF5Au);
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("each sample of an MSAA surface is a pixel of the 1x surface", "[unit][vulkan]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const uint32_t msaa = GENERATE(edram::kMsaa2x, edram::kMsaa4x);
    auto e = Edram::create(h.value().device());
    REQUIRE(e.ok());
    Surfaces s(*e.value());
    const uint32_t sx = msaa == edram::kMsaa4x ? 2 : 1, samples = msaa == edram::kMsaa4x ? 4 : 2;
    s.use(160 / sx, msaa);
    auto rt = e.value()->bind(s.regs, 0);
    REQUIRE(rt.ok());
    REQUIRE(e.value()->own(*rt.value(), 0, 32).ok());
    for (uint32_t g = 0; g < samples; ++g)
      draw_samples(h.value().device(), *rt.value(), 1u << g, {float(g + 1) / 255.0f, 0, 0, 0});
    s.use(160, edram::kMsaa1x);
    const auto px = s.read(160, 64, 0);
    for (uint32_t y : {0u, 1u, 17u, 62u})
      for (uint32_t x : {0u, 1u, 81u, 158u}) {
        // Xenos order: 2x top, bottom; 4x top-left, bottom-left, top-right, bottom-right.
        const uint32_t want = msaa == edram::kMsaa4x ? (x & 1) * 2 + (y & 1) + 1 : (y & 1) + 1;
        INFO("msaa " << msaa << " at " << x << "," << y);
        CHECK(px[y * 160 + x] == want);
      }
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("surfaces of different pitch share tiles by their EDRAM address", "[unit][vulkan]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    auto e = Edram::create(h.value().device());
    REQUIRE(e.ok());
    Surfaces s(*e.value());
    s.use(160, edram::kMsaa1x);
    s.clear(0, 0, 160, 32, 0x000000AA, 0);
    s.clear(80, 16, 160, 32, 0x000000BB, 0);  // tile 3
    s.use(320, edram::kMsaa1x);
    const auto px = s.read(320, 16, 0);
    CHECK(px[0] == 0xAAu);
    CHECK(px[239] == 0xAAu);
    CHECK(px[240] == 0xBBu);  // tile 3 is the fourth of the first row here
    CHECK(px[15 * 320 + 319] == 0xBBu);
  }
  CHECK(vk_errors.errors.empty());
}

// --- internal resolution scale (ADR 0005 M25) ---------------------------------------------------------------------

namespace {

// The pixels of a w x h 4-byte image in `layout` (GENERAL or TRANSFER_SRC_OPTIMAL), row-major.
std::vector<uint32_t> read_image(const lr::gpu::vk::Device& dev, VkImage image, VkImageLayout layout, uint32_t w,
                                 uint32_t h) {
  const VkDevice d = dev.device();
  const VkDeviceSize bytes = VkDeviceSize{w} * h * 4;
  VkBufferCreateInfo bci = make<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
  bci.size = bytes;
  bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VkBuffer buffer = VK_NULL_HANDLE;
  EDRAM_VK(vkCreateBuffer(d, &bci, nullptr, &buffer));
  VkMemoryRequirements req{};
  vkGetBufferMemoryRequirements(d, buffer, &req);
  VkPhysicalDeviceMemoryProperties props{};
  vkGetPhysicalDeviceMemoryProperties(dev.physical_device(), &props);
  const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  VkMemoryAllocateInfo mai = make<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
  mai.allocationSize = req.size;
  for (uint32_t i = 0; i < props.memoryTypeCount; ++i)
    if ((req.memoryTypeBits & (1u << i)) && (props.memoryTypes[i].propertyFlags & want) == want) {
      mai.memoryTypeIndex = i;
      break;
    }
  VkDeviceMemory memory = VK_NULL_HANDLE;
  EDRAM_VK(vkAllocateMemory(d, &mai, nullptr, &memory));
  EDRAM_VK(vkBindBufferMemory(d, buffer, memory, 0));
  VkCommandPoolCreateInfo cpci = make<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
  cpci.queueFamilyIndex = dev.graphics_family();
  VkCommandPool pool = VK_NULL_HANDLE;
  EDRAM_VK(vkCreateCommandPool(d, &cpci, nullptr, &pool));
  VkCommandBufferAllocateInfo cbai = make<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
  cbai.commandPool = pool;
  cbai.commandBufferCount = 1;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  EDRAM_VK(vkAllocateCommandBuffers(d, &cbai, &cmd));
  VkCommandBufferBeginInfo begin = make<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
  EDRAM_VK(vkBeginCommandBuffer(cmd, &begin));
  VkBufferImageCopy copy{};
  copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.imageExtent = {w, h, 1};
  vkCmdCopyImageToBuffer(cmd, image, layout, buffer, 1, &copy);
  EDRAM_VK(vkEndCommandBuffer(cmd));
  VkSubmitInfo si = make<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cmd;
  EDRAM_VK(vkQueueSubmit(dev.graphics_queue(), 1, &si, VK_NULL_HANDLE));
  EDRAM_VK(vkQueueWaitIdle(dev.graphics_queue()));
  void* map = nullptr;
  EDRAM_VK(vkMapMemory(d, memory, 0, bytes, 0, &map));
  std::vector<uint32_t> out(bytes / 4);
  std::memcpy(out.data(), map, bytes);
  vkDestroyCommandPool(d, pool, nullptr);
  vkDestroyBuffer(d, buffer, nullptr);
  vkFreeMemory(d, memory, nullptr);
  return out;
}

// The host pixels of a single-sampled render target (the image stays in GENERAL).
std::vector<uint32_t> read_host(const lr::gpu::vk::Device& dev, const RenderTarget& rt) {
  return read_image(dev, rt.image, VK_IMAGE_LAYOUT_GENERAL, rt.host_width(), rt.host_height());
}

}  // namespace

TEST_CASE("a scaled surface keeps guest sizes and a taller one is cut", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const uint32_t scale = GENERATE(2u, 3u);
    auto e = Edram::create(h.value().device(), nullptr, nullptr, scale);
    REQUIRE(e.ok());
    CHECK(e.value()->scale() == scale);
    RegisterFile regs;
    set_surface(regs, 160, edram::kMsaa1x);
    auto rt = e.value()->bind(regs, 0);
    REQUIRE(rt.ok());
    CHECK(rt.value()->width == 160);
    CHECK(rt.value()->scale == scale);
    CHECK(rt.value()->host_width() == 160 * scale);
    // The EDRAM holds 8192 rows at this pitch: an image that tall, times the scale, would not fit the device.
    CHECK(rt.value()->height == edram::kScaledMaxHeight);
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("a resolution scale not offered is refused", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  CHECK_FALSE(Edram::create(h.value().device(), nullptr, nullptr, 0).ok());
  CHECK_FALSE(Edram::create(h.value().device(), nullptr, nullptr, 4).ok());
  CHECK_FALSE(Edram::create(h.value().device(), nullptr, nullptr, lr::gpu::vk::Scale::from_halves(5)).ok());
}

TEST_CASE("at 1.5 every host pixel belongs to one guest pixel", "[unit][gpu][scale]") {
  constexpr auto s = lr::gpu::vk::Scale::from_halves(3);
  CHECK(s.px(1280) == 1920);
  CHECK(s.px(720) == 1080);
  for (uint32_t p = 0; p < 64; ++p) {
    CHECK(s.px(p + 1) - s.px(p) == 1 + p % 2);
    for (uint32_t h = s.px(p); h < s.px(p + 1); ++h) CHECK((2 * h + 1) / s.halves == p);  // the shaders' way back
  }
  const VkRect2D a = s.rect({{1, 3}, {4, 2}}), b = s.rect({{5, 3}, {2, 2}});
  CHECK(a.offset.x + int32_t(a.extent.width) == b.offset.x);
}

TEST_CASE("clears, transfers and resolves at 1.5 keep the guest's bytes", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    constexpr auto scale = lr::gpu::vk::Scale::from_halves(3);
    const auto& dev = h.value().device();
    auto e = Edram::create(dev, nullptr, nullptr, scale);
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    constexpr uint32_t kDestBase = 0x40000;
    RegisterFile regs;
    set_surface(regs, 160, edram::kMsaa1x);
    auto a = edram_.bind(regs, 0);
    REQUIRE(a.ok());
    CHECK(a.value()->host_width() == 240);
    REQUIRE(edram_.own(*a.value(), 0, 16).ok());
    // Guest pixels of every parity in tile 1, each in all its host pixels, and one with a single host pixel of four.
    const auto paint = [&](uint32_t x, uint32_t y, uint32_t value) {
      draw_samples(dev, *a.value(), 1, {float(value) / 255.0f, 0, 0, 0},
                   scale.rect({{int32_t(x), int32_t(y)}, {1, 1}}));
    };
    paint(80, 2, 10);
    paint(81, 2, 20);
    paint(80, 3, 30);
    paint(81, 3, 40);
    draw_samples(dev, *a.value(), 1, {200.0f / 255.0f, 0, 0, 0},
                 VkRect2D{{int32_t(scale.px(83)), int32_t(scale.px(3))}, {1, 1}});
    // At pitch 80 that tile is the second row: the pixels move, whole.
    set_surface(regs, 80, edram::kMsaa1x);
    auto b = edram_.bind(regs, 0);
    REQUIRE(b.ok());
    REQUIRE(edram_.own(*b.value(), 0, 32).ok());
    const std::vector<uint32_t> px = read_host(dev, *b.value());
    const auto host = [&](uint32_t x, uint32_t y) { return px[y * b.value()->host_width() + x]; };
    CHECK(host(0, 27) == 10);
    CHECK((host(1, 27) == 20 && host(2, 27) == 20));
    CHECK((host(0, 28) == 30 && host(0, 29) == 30));
    CHECK((host(1, 28) == 40 && host(2, 29) == 40));
    CHECK((host(4, 28) == 200 && host(5, 28) == 0));
    CHECK(host(3, 27) == 0);

    Guest g(kGuestSize);
    MemoryAccess mem = g.access();
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, false, false, 0));
    set_scissor(regs, 0, 16, 32, 32);
    set_dest(regs, kDestBase, 96, 64, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndianNone);
    REQUIRE(edram_.resolve(regs, mem).ok());
    std::vector<uint32_t> found;
    for (std::size_t i = 0; i + 4 <= g.bytes.size(); i += 4) {
      uint32_t v = 0;
      std::memcpy(&v, g.bytes.data() + i, 4);
      if (v == 10 || v == 20 || v == 30 || v == 40 || v == 50) found.push_back(v);
    }
    std::sort(found.begin(), found.end());
    CHECK(found == std::vector<uint32_t>{10, 20, 30, 40, 50});  // 50: the average of 200, 0, 0, 0
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("clears on a scaled surface resolve to the 1x guest bytes", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const uint32_t scale = GENERATE(2u, 3u);
    INFO("scale " << scale);
    auto e = Edram::create(h.value().device(), nullptr, nullptr, scale);
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    constexpr uint32_t kPitch = 64, kDestBase = 0x40000;
    RegisterFile regs;
    set_surface(regs, kPitch, edram::kMsaa1x);
    regs.write(reg::RB_COLOR_INFO, 0x40);
    Guest g(kGuestSize);
    MemoryAccess mem = g.access();
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, true, false, 3));
    regs.write(reg::RB_COLOR_CLEAR, 0x80FF4020u);
    set_scissor(regs, 0, 0, kPitch, 64);
    REQUIRE(edram_.clear(regs).ok());
    regs.write(reg::RB_COLOR_CLEAR, 0x11223344u);
    set_scissor(regs, 16, 8, 48, 40);
    REQUIRE(edram_.clear(regs).ok());
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, false, false, 0));
    set_scissor(regs, 8, 8, 56, 48);
    set_dest(regs, kDestBase, kPitch, 64, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndian8in32);
    REQUIRE(edram_.resolve(regs, mem).ok());

    std::vector<uint8_t> want(kGuestSize, kSentinel);
    for (uint32_t y = 8; y < 48; ++y)
      for (uint32_t x = 8; x < 56; ++x) {
        const bool inner = x >= 16 && x < 48 && y < 40;
        put_word(want, kDestBase + lr::testing::xenos_tiled_offset_2d(x, y, kPitch, 2),
                 lr::gpu::pm4::gpu_swap(inner ? 0x11223344u : 0x80FF4020u, lr::gpu::pm4::kEndian8in32));
      }
    INFO("first difference: " << first_difference(g.bytes, want));
    CHECK(g.bytes == want);
    // The host image holds the same picture, `scale` times larger.
    auto rt = edram_.bind(regs, 0);
    REQUIRE(rt.ok());
    const std::vector<uint32_t> host = read_host(h.value().device(), *rt.value());
    const uint32_t w = rt.value()->host_width();
    for (uint32_t gy : {0u, 8u, 39u, 40u, 63u})
      for (uint32_t gx : {0u, 15u, 16u, 47u, 48u, 63u})
        for (uint32_t sub = 0; sub < scale; ++sub) {
          INFO(gx << "," << gy << " sub " << sub);
          const bool inner = gx >= 16 && gx < 48 && gy >= 8 && gy < 40;
          CHECK(host[(gy * scale + sub) * w + gx * scale + sub] == (inner ? 0x11223344u : 0x80FF4020u));
        }
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("a resolve of a scaled surface averages the host pixels of each pixel", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const uint32_t scale = GENERATE(2u, 3u);
    INFO("scale " << scale);
    const auto& dev = h.value().device();
    auto e = Edram::create(dev, nullptr, nullptr, scale);
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    constexpr uint32_t kPitch = 32, kDestBase = 0x20000;
    RegisterFile regs;
    set_surface(regs, kPitch, edram::kMsaa1x);
    auto rt = edram_.bind(regs, 0);
    REQUIRE(rt.ok());
    // One host pixel of guest pixel (0, 0), and all of guest pixel (1, 0).
    draw_samples(dev, *rt.value(), 1, {180.0f / 255.0f, 0, 0, 0}, VkRect2D{{0, 0}, {1, 1}});
    draw_samples(dev, *rt.value(), 1, {180.0f / 255.0f, 0, 0, 0}, VkRect2D{{int32_t(scale), 0}, {scale, scale}});
    Guest g(kGuestSize);
    MemoryAccess mem = g.access();
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, false, false, 0));
    set_scissor(regs, 0, 0, kPitch, 8);
    set_dest(regs, kDestBase, kPitch, 32, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndianNone);
    REQUIRE(edram_.resolve(regs, mem).ok());
    auto word = [&](uint32_t x, uint32_t y) {
      uint32_t w = 0;
      std::memcpy(&w, g.bytes.data() + kDestBase + lr::testing::xenos_tiled_offset_2d(x, y, kPitch, 2), 4);
      return w;
    };
    CHECK(word(0, 0) == 180u / (scale * scale));
    CHECK(word(1, 0) == 180u);
    CHECK(word(2, 0) == 0u);
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("a depth resolve of a scaled surface takes one value of each pixel", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const uint32_t scale = GENERATE(2u, 3u);
    const uint32_t format = GENERATE(edram::kDepth_D24S8, edram::kDepth_D24FS8);
    INFO("scale " << scale << ", depth format " << format);
    auto e = Edram::create(h.value().device(), nullptr, nullptr, scale);
    REQUIRE(e.ok());
    constexpr uint32_t kPitch = 32, kDestBase = 0x20000;
    RegisterFile regs;
    set_surface(regs, kPitch, edram::kMsaa1x);
    regs.write(reg::RB_DEPTH_INFO, 0x100 | (format << 16));
    Guest g(kGuestSize);
    MemoryAccess mem = g.access();
    const uint32_t clear = format == edram::kDepth_D24S8 ? 0x8000005Au : 0xE000005Au;
    regs.write(reg::RB_DEPTH_CLEAR, clear);
    regs.write(reg::RB_COPY_CONTROL, copy_control(edram::kDepthSlot, 0, false, true, 3));
    set_scissor(regs, 0, 0, kPitch, 32);
    REQUIRE(e.value()->clear(regs).ok());
    regs.write(reg::RB_COPY_CONTROL, copy_control(edram::kDepthSlot, 0, false, false, 0));
    set_dest(regs, kDestBase, kPitch, 32, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndianNone);
    REQUIRE(e.value()->resolve(regs, mem).ok());
    for (uint32_t y : {0u, 9u, 31u})
      for (uint32_t x : {0u, 17u, 31u}) {
        uint32_t w = 0;
        std::memcpy(&w, g.bytes.data() + kDestBase + lr::testing::xenos_tiled_offset_2d(x, y, kPitch, 2), 4);
        INFO(x << "," << y);
        CHECK(w == clear);
      }
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("transfers between scaled surfaces keep every host pixel in its place", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const uint32_t scale = GENERATE(2u, 3u);
    INFO("scale " << scale);
    const auto& dev = h.value().device();
    auto e = Edram::create(dev, nullptr, nullptr, scale);
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    RegisterFile regs;
    set_surface(regs, 160, edram::kMsaa1x);
    auto a = edram_.bind(regs, 0);
    REQUIRE(a.ok());
    REQUIRE(edram_.own(*a.value(), 0, 16).ok());
    // Guest pixel (81, 3) is tile 1 of the first row: a different colour in each of its host pixels.
    for (uint32_t sy = 0; sy < scale; ++sy)
      for (uint32_t sx = 0; sx < scale; ++sx)
        draw_samples(dev, *a.value(), 1, {float(1 + sy * scale + sx) / 255.0f, 0, 0, 0},
                     VkRect2D{{int32_t(81 * scale + sx), int32_t(3 * scale + sy)}, {1, 1}});
    // At pitch 320 tile 1 of the first row is still pixels 80..159 of it; at pitch 80 it is the second row.
    for (const uint32_t pitch : {320u, 80u}) {
      INFO("pitch " << pitch);
      set_surface(regs, pitch, edram::kMsaa1x);
      auto b = edram_.bind(regs, 0);
      REQUIRE(b.ok());
      REQUIRE(edram_.own(*b.value(), 0, 32).ok());
      const std::vector<uint32_t> px = read_host(dev, *b.value());
      const uint32_t gx = pitch == 320 ? 81 : 1, gy = pitch == 320 ? 3 : 19;
      for (uint32_t sy = 0; sy < scale; ++sy)
        for (uint32_t sx = 0; sx < scale; ++sx) {
          INFO("sub " << sx << "," << sy);
          CHECK(px[(gy * scale + sy) * b.value()->host_width() + gx * scale + sx] == 1 + sy * scale + sx);
        }
    }
    CHECK(edram_.transfers() >= 2);
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("a clear through a 4x surface reaches the scaled 1x surface on its tiles", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const uint32_t scale = GENERATE(2u, 3u);
    INFO("scale " << scale);
    auto e = Edram::create(h.value().device(), nullptr, nullptr, scale);
    REQUIRE(e.ok());
    Surfaces s(*e.value());
    s.use(160, edram::kMsaa1x);
    s.clear(0, 0, 160, 64, 0x11223344, 0x12345678);
    s.use(80, edram::kMsaa4x);
    s.clear(0, 0, 80, 16, 0xAABBCCDD, 0xFFFFFF5A);
    s.use(160, edram::kMsaa1x);
    const auto color = s.read(160, 64, 0), depth = s.read(160, 64, 4);
    for (uint32_t y : {0u, 15u, 31u, 32u, 63u})
      for (uint32_t x : {0u, 1u, 79u, 80u, 159u}) {
        INFO(x << "," << y);
        CHECK(color[y * 160 + x] == (y < 32 ? 0xAABBCCDDu : 0x11223344u));
        CHECK(depth[y * 160 + x] == (y < 32 ? 0xFFFFFF5Au : 0x12345678u));
      }
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("a scaled MSAA surface maps each sample's host pixels to the 1x surface", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const uint32_t scale = GENERATE(2u, 3u);
    const uint32_t msaa = GENERATE(edram::kMsaa2x, edram::kMsaa4x);
    INFO("scale " << scale << ", msaa " << msaa);
    const auto& dev = h.value().device();
    auto e = Edram::create(dev, nullptr, nullptr, scale);
    REQUIRE(e.ok());
    Edram& edram_ = *e.value();
    const uint32_t sx = msaa == edram::kMsaa4x ? 2 : 1, samples = msaa == edram::kMsaa4x ? 4 : 2;
    RegisterFile regs;
    set_surface(regs, 160 / sx, msaa);
    auto rt = edram_.bind(regs, 0);
    REQUIRE(rt.ok());
    REQUIRE(edram_.own(*rt.value(), 0, 16).ok());
    // One host pixel (the last of guest pixel (3, 2)) of each sample, a value per sample.
    const VkRect2D one{{int32_t(3 * scale + scale - 1), int32_t(2 * scale + scale - 1)}, {1, 1}};
    for (uint32_t g = 0; g < samples; ++g)
      draw_samples(dev, *rt.value(), 1u << g, {float(g + 1) / 255.0f, 0, 0, 0}, one);
    set_surface(regs, 160, edram::kMsaa1x);
    auto flat = edram_.bind(regs, 0);
    REQUIRE(flat.ok());
    REQUIRE(edram_.own(*flat.value(), 0, 32).ok());
    const std::vector<uint32_t> px = read_host(dev, *flat.value());
    const uint32_t width = flat.value()->host_width();
    for (uint32_t g = 0; g < samples; ++g) {
      // Xenos order: 2x top, bottom; 4x top-left, bottom-left, top-right, bottom-right.
      const uint32_t gx = msaa == edram::kMsaa4x ? 3 * 2 + g / 2 : 3, gy = 2 * 2 + g % 2;
      INFO("sample " << g);
      CHECK(px[(gy * scale + scale - 1) * width + gx * scale + scale - 1] == g + 1);
      CHECK(px[gy * scale * width + gx * scale] == 0);  // the other host pixels of that pixel stay
    }
  }
  CHECK(vk_errors.errors.empty());
}

TEST_CASE("the picture kept for the presenter is the scaled one", "[unit][vulkan][scale]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    const uint32_t scale = GENERATE(1u, 2u, 3u);
    INFO("scale " << scale);
    const auto& dev = h.value().device();
    auto e = Edram::create(dev, nullptr, nullptr, scale);
    REQUIRE(e.ok());
    constexpr uint32_t kPitch = 32, kRows = 8, kDestBase = 0x20000;
    RegisterFile regs;
    set_surface(regs, kPitch, edram::kMsaa1x);
    auto rt = e.value()->bind(regs, 0);
    REQUIRE(rt.ok());
    draw_samples(dev, *rt.value(), 1, {200.0f / 255.0f, 0, 0, 0}, VkRect2D{{0, 0}, {1, 1}});
    Guest g(kGuestSize);
    MemoryAccess mem = g.access();
    regs.write(reg::RB_COPY_CONTROL, copy_control(0, 0, false, false, 0));
    set_scissor(regs, 0, 0, kPitch, kRows);
    set_dest(regs, kDestBase, kPitch, 32, edram::kDest_8_8_8_8, lr::gpu::pm4::kEndianNone);
    REQUIRE(e.value()->resolve(regs, mem).ok());
    // Fetch constant 0 as VdSwap would write it for this front buffer: k_8_8_8_8, tiled, 32-texel pitch.
    const uint32_t tf = reg::kShaderConstantFetchBase;
    regs.write(tf + 0, 2u | (1u << 22) | (1u << 31));
    regs.write(tf + 1, 6u | kDestBase);
    regs.write(tf + 2, (kPitch - 1) | ((kRows - 1) << 13));
    regs.write(tf + 3, (0u | (1u << 3) | (2u << 6) | (3u << 9)) << 1);
    regs.write(tf + 4, 0);
    regs.write(tf + 5, 1u << 9);
    const VkImage picture = e.value()->resolved_picture(lr::gpu::TextureFetch::from_registers(regs, 0), kDestBase,
                                                        kPitch, kRows, mem);
    REQUIRE(picture != VK_NULL_HANDLE);
    const std::vector<uint32_t> px =
        read_image(dev, picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kPitch * scale, kRows * scale);
    CHECK(px[0] == 200u);  // the single host pixel drawn, not the average the guest got
    CHECK(px[1] == 0u);
  }
  CHECK(vk_errors.errors.empty());
}

