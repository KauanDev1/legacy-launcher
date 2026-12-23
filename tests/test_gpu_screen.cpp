// SPDX-License-Identifier: MIT
// What the window shows of a frame (runtime/gpu/vk/screen_pass.h), captured without a window.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <optional>
#include <vector>

#include "runtime/gpu/vk/presenter.h"
#include "support/temp_dir.h"
#include "support/vk_shader_harness.h"
#include "vk_mem_alloc.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#include "stb_image.h"

using lr::gpu::vk::Device;
using lr::gpu::vk::Pacing;
using lr::gpu::vk::pacing_for;
using lr::gpu::vk::Picture;
using lr::gpu::vk::Presenter;

namespace {

struct Rgb {
  int r = 0, g = 0, b = 0;
  bool operator==(const Rgb&) const = default;
};
bool near(Rgb a, Rgb b, int tolerance = 2) {
  return std::abs(a.r - b.r) <= tolerance && std::abs(a.g - b.g) <= tolerance && std::abs(a.b - b.b) <= tolerance;
}

struct Shot {
  int w = 0, h = 0;
  std::vector<uint8_t> px;
  Rgb at(int x, int y) const {
    const uint8_t* p = px.data() + (size_t(y) * size_t(w) + size_t(x)) * 4;
    return {p[0], p[1], p[2]};
  }
};

// A device and a frame of `w` x `h` whose pixels come from `color`, presented once.
class Screen {
 public:
  Screen(uint32_t w, uint32_t h, const Picture& picture, const std::function<Rgb(uint32_t, uint32_t)>& color)
      : device_(lr::gpu::vk::Device::create({.validation = true, .headless = true, .sdl_window = nullptr})) {
    if (!device_) return;
    lr::testing::pin_vulkan_drivers();
    Device& dev = device_.value();
    presenter_.emplace(Presenter::create(dev, nullptr));
    REQUIRE(*presenter_);
    presenter().set_picture(picture, Pacing::Every);

    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = VkDeviceSize{w} * h * 4;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info{};
    REQUIRE(vmaCreateBuffer(dev.allocator(), &bci, &aci, &buffer_, &buffer_alloc_, &info) == VK_SUCCESS);
    auto* p = static_cast<uint8_t*>(info.pMappedData);
    for (uint32_t y = 0; y < h; ++y)
      for (uint32_t x = 0; x < w; ++x, p += 4) {
        const Rgb c = color(x, y);
        p[0] = uint8_t(c.r);
        p[1] = uint8_t(c.g);
        p[2] = uint8_t(c.b);
        p[3] = 255;
      }
    vmaFlushAllocation(dev.allocator(), buffer_alloc_, 0, VK_WHOLE_SIZE);
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = {w, h, 1};
    ici.mipLevels = ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    aci.flags = 0;
    REQUIRE(vmaCreateImage(dev.allocator(), &ici, &aci, &image_, &image_alloc_, nullptr) == VK_SUCCESS);

    VkCommandPoolCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.queueFamilyIndex = dev.graphics_family();
    VkCommandPool pool = VK_NULL_HANDLE;
    REQUIRE(vkCreateCommandPool(dev.device(), &cpci, nullptr, &pool) == VK_SUCCESS);
    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = pool;
    cbai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    REQUIRE(vkAllocateCommandBuffers(dev.device(), &cbai, &cmd) == VK_SUCCESS);
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer(cmd, &begin);
    auto to = [&](VkImageLayout from, VkImageLayout layout, VkAccessFlags src, VkAccessFlags dst) {
      VkImageMemoryBarrier b{};
      b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
      b.srcAccessMask = src;
      b.dstAccessMask = dst;
      b.oldLayout = from;
      b.newLayout = layout;
      b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      b.image = image_;
      b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                           &b);
    };
    to(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd, buffer_, image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    to(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
       VK_ACCESS_TRANSFER_READ_BIT);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    REQUIRE(vkQueueSubmit(dev.graphics_queue(), 1, &si, VK_NULL_HANDLE) == VK_SUCCESS);
    vkQueueWaitIdle(dev.graphics_queue());
    vkDestroyCommandPool(dev.device(), pool, nullptr);
    REQUIRE(presenter().present(image_, w, h));
  }
  ~Screen() {
    if (!device_) return;
    vkDeviceWaitIdle(device_.value().device());
    presenter_.reset();
    vmaDestroyImage(device_.value().allocator(), image_, image_alloc_);
    vmaDestroyBuffer(device_.value().allocator(), buffer_, buffer_alloc_);
  }
  bool ok() const { return device_.ok(); }
  Presenter& presenter() { return presenter_->value(); }

  Shot shot(uint32_t w = 0, uint32_t h = 0) {
    const auto file = dir_.path / "screen.png";
    REQUIRE(presenter().capture_screen_png(file, w, h));
    Shot s;
    int channels = 0;
    uint8_t* data = stbi_load(file.c_str(), &s.w, &s.h, &channels, 4);
    REQUIRE(data != nullptr);
    s.px.assign(data, data + size_t(s.w) * size_t(s.h) * 4);
    stbi_image_free(data);
    return s;
  }

 private:
  lr::Result<Device> device_;
  std::optional<lr::Result<Presenter>> presenter_;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VmaAllocation buffer_alloc_ = nullptr;
  VkImage image_ = VK_NULL_HANDLE;
  VmaAllocation image_alloc_ = nullptr;
  lr::testing::TempDir dir_;
};

Rgb pattern(uint32_t x, uint32_t y) { return {int(x * 7 % 256), int(y * 11 % 256), int((x * 3 + y * 5) % 256)}; }

}  // namespace

TEST_CASE("frame pacing follows vsync and the frame rate", "[unit][gpu]") {
  CHECK(pacing_for(true, 60) == Pacing::Every);
  CHECK(pacing_for(true, 120) == Pacing::Newest);  // a 60 Hz screen must not hold the game back
  CHECK(pacing_for(false, 60) == Pacing::Tear);
}

TEST_CASE("neutral settings show the frame as it is", "[unit][vulkan]") {
  for (const bool sharp : {false, true}) {
    Picture picture;
    picture.sharp_pixels = sharp;
    Screen s(64, 36, picture, pattern);
    if (!s.ok()) SKIP("no Vulkan ICD installed");
    const Shot shot = s.shot();
    REQUIRE((shot.w == 64 && shot.h == 36));
    bool same = true;
    for (uint32_t y = 0; y < 36; ++y)
      for (uint32_t x = 0; x < 64; ++x) same = same && shot.at(int(x), int(y)) == pattern(x, y);
    CHECK(same);
  }
}

TEST_CASE("the frame keeps its shape in any window", "[unit][vulkan]") {
  Screen s(64, 36, {}, [](uint32_t, uint32_t) { return Rgb{200, 100, 50}; });
  if (!s.ok()) SKIP("no Vulkan ICD installed");
  const Shot tall = s.shot(64, 64), wide = s.shot(128, 36);
  CHECK(tall.at(32, 13) == Rgb{});
  CHECK(tall.at(32, 14) == Rgb{200, 100, 50});
  CHECK(tall.at(32, 49) == Rgb{200, 100, 50});
  CHECK(tall.at(32, 50) == Rgb{});
  CHECK(wide.at(31, 18) == Rgb{});
  CHECK(wide.at(32, 18) == Rgb{200, 100, 50});
  CHECK(wide.at(95, 18) == Rgb{200, 100, 50});
  CHECK(wide.at(96, 18) == Rgb{});
}

TEST_CASE("sharp pixels have hard edges, smooth ones blend", "[unit][vulkan]") {
  auto half = [](uint32_t x, uint32_t) { return x < 8 ? Rgb{} : Rgb{255, 255, 255}; };
  int greys[2] = {};
  for (const bool sharp : {false, true}) {
    Picture picture;
    picture.sharp_pixels = sharp;
    Screen s(16, 9, picture, half);
    if (!s.ok()) SKIP("no Vulkan ICD installed");
    const Shot shot = s.shot(160, 90);
    for (int x = 0; x < 160; ++x) greys[sharp] += shot.at(x, 45).r > 5 && shot.at(x, 45).r < 250;
    CHECK(shot.at(70, 45) == Rgb{});
    CHECK(shot.at(90, 45) == Rgb{255, 255, 255});
  }
  CHECK(greys[0] >= 6);
  CHECK(greys[1] <= 1);
}

TEST_CASE("a frame larger than the window is averaged", "[unit][vulkan]") {
  // One-pixel stripes: picking pixels would show some of them; the average is grey.
  Screen s(96, 54, {}, [](uint32_t x, uint32_t) { return x % 3 == 0 ? Rgb{255, 255, 255} : Rgb{}; });
  if (!s.ok()) SKIP("no Vulkan ICD installed");
  const Shot shot = s.shot(32, 18);
  bool grey = true;
  for (int x = 1; x < 31; ++x) grey = grey && near(shot.at(x, 9), {85, 85, 85}, 25);
  CHECK(grey);
}

TEST_CASE("the picture settings do what they say", "[unit][vulkan]") {
  auto flat = [](uint32_t, uint32_t) { return Rgb{100, 150, 60}; };
  auto shown = [&](const Picture& p) {
    Screen s(16, 9, p, flat);
    if (!s.ok()) SKIP("no Vulkan ICD installed");
    return s.shot().at(8, 4);
  };
  Picture p;
  p.brightness = 1.2f;
  CHECK(near(shown(p), {120, 180, 72}));
  p = {};
  p.contrast = 1.5f;
  CHECK(near(shown(p), {86, 161, 26}));
  p = {};
  p.saturation = 0.5f;
  CHECK(near(shown(p), {112, 137, 92}));  // halfway to its grey, 125
  p = {};
  p.sharpen = 1;
  p.antialias = true;
  CHECK(shown(p) == Rgb{100, 150, 60});  // nothing to sharpen or smooth
}

TEST_CASE("sharpening adds contrast to edges and antialiasing takes it from jagged ones", "[unit][vulkan]") {
  // A soft edge gets steeper.
  auto soft = [](uint32_t x, uint32_t) {
    const int v = x < 7 ? 60 : x > 8 ? 200 : x == 7 ? 100 : 160;
    return Rgb{v, v, v};
  };
  Picture p;
  p.sharpen = 1;
  Screen a(16, 9, p, soft);
  if (!a.ok()) SKIP("no Vulkan ICD installed");
  const Shot sharp = a.shot();
  CHECK(sharp.at(7, 4).r < 100);
  CHECK(sharp.at(8, 4).r > 160);
  CHECK(sharp.at(3, 4).r == 60);
  // A staircase gets steps between.
  p = {};
  p.antialias = true;
  Screen b(32, 32, p, [](uint32_t x, uint32_t y) { return x > y ? Rgb{255, 255, 255} : Rgb{}; });
  const Shot smooth = b.shot();
  const int step = smooth.at(16, 16).r;
  CHECK(step > 20);
  CHECK(step < 235);
  CHECK(smooth.at(28, 4) == Rgb{255, 255, 255});
}

TEST_CASE("the performance display sits at the top left", "[unit][vulkan]") {
  Screen s(320, 180, {}, [](uint32_t, uint32_t) { return Rgb{40, 40, 40}; });
  if (!s.ok()) SKIP("no Vulkan ICD installed");
  auto fill = [](uint32_t w, uint32_t h, uint8_t alpha) {
    lr::gpu::vk::OverlayPixels o{w, h, std::vector<uint8_t>(size_t{w} * h * 4, 240)};
    for (size_t i = 3; i < o.rgba.size(); i += 4) o.rgba[i] = alpha;
    return o;
  };
  CHECK(s.shot().at(10, 10) == Rgb{40, 40, 40});
  s.presenter().set_overlay(fill(50, 20, 255));
  Shot shot = s.shot();
  CHECK(shot.at(4, 4) == Rgb{240, 240, 240});  // 4 pixels from the corner
  CHECK(shot.at(3, 4) == Rgb{40, 40, 40});
  CHECK(shot.at(4, 3) == Rgb{40, 40, 40});
  CHECK(shot.at(53, 23) == Rgb{240, 240, 240});
  CHECK(shot.at(54, 23) == Rgb{40, 40, 40});
  CHECK(shot.at(53, 24) == Rgb{40, 40, 40});
  s.presenter().set_overlay(fill(60, 10, 128));  // another size, half transparent
  shot = s.shot();
  CHECK(near(shot.at(60, 8), {140, 140, 140}));
  CHECK(shot.at(10, 20) == Rgb{40, 40, 40});
  s.presenter().set_overlay({});
  CHECK(s.shot().at(10, 10) == Rgb{40, 40, 40});

  // A dialog takes its place, in the middle.
  s.presenter().set_overlay(fill(50, 20, 255));
  auto dialog = fill(100, 40, 255);
  dialog.centered = true;
  s.presenter().set_dialog(dialog);
  shot = s.shot();
  CHECK(shot.at(10, 10) == Rgb{40, 40, 40});
  CHECK(shot.at(110, 70) == Rgb{240, 240, 240});
  CHECK(shot.at(209, 109) == Rgb{240, 240, 240});
  CHECK(shot.at(109, 70) == Rgb{40, 40, 40});
  CHECK(shot.at(210, 109) == Rgb{40, 40, 40});
  s.presenter().set_dialog({});
  CHECK(s.shot().at(10, 10) == Rgb{240, 240, 240});
}

TEST_CASE("the mouse's cross is drawn where it points", "[unit][vulkan]") {
  Screen s(320, 180, {}, [](uint32_t, uint32_t) { return Rgb{40, 40, 40}; });
  if (!s.ok()) SKIP("no Vulkan ICD installed");
  const Rgb white{255, 255, 255}, black{}, behind{40, 40, 40};
  CHECK(s.shot().at(100, 50) == behind);
  s.presenter().set_pointer({true, 100, 50});
  Shot shot = s.shot();
  CHECK(shot.at(100, 50) == behind);  // the point itself is seen through the ring
  CHECK(shot.at(103, 50) == white);
  CHECK(shot.at(100, 40) == white);
  CHECK(shot.at(110, 50) == white);
  CHECK(shot.at(110, 51) == black);
  CHECK(shot.at(111, 50) == black);
  CHECK(shot.at(112, 50) == behind);
  s.presenter().set_pointer({true, 0, 179});  // half outside
  CHECK(s.shot().at(3, 179) == white);
  s.presenter().set_pointer({});
  CHECK(s.shot().at(103, 50) == behind);
}

TEST_CASE("a frame is fitted in the window with its aspect kept", "[unit]") {
  using lr::gpu::vk::fit_picture;
  auto same = [](lr::gpu::vk::Fitted f, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    return f.x == x && f.y == y && f.width == w && f.height == h;
  };
  CHECK(same(fit_picture(1280, 720, 1920, 1080), 0, 0, 1920, 1080));
  CHECK(same(fit_picture(1280, 720, 1920, 1200), 0, 60, 1920, 1080));
  CHECK(same(fit_picture(3840, 2160, 1600, 720), 160, 0, 1280, 720));
  CHECK(same(fit_picture(0, 0, 100, 100), 0, 0, 0, 0));
}
