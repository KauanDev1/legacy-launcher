// SPDX-License-Identifier: MIT
// The frame's command stream (runtime/gpu/vk/stream.h): submissions that are not waited for, and what runs when they
// complete. GPU work is observed with events (vkCmdSetEvent), under the validation layer.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

#include "common/log.h"
#include "runtime/gpu/vk/stream.h"
#include "support/vk_shader_harness.h"

namespace vk = lr::gpu::vk;

namespace {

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

struct Events {
  Events(VkDevice d, size_t n) : device(d), events(n) {
    VkEventCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_EVENT_CREATE_INFO;
    for (VkEvent& e : events) REQUIRE(vkCreateEvent(device, &ci, nullptr, &e) == VK_SUCCESS);
  }
  ~Events() {
    for (VkEvent e : events) vkDestroyEvent(device, e, nullptr);
  }
  void set(vk::CommandStream& s, size_t i) {
    auto cmd = s.begin();
    REQUIRE(cmd);
    vkCmdSetEvent(cmd.value(), events[i], VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
  }
  bool is_set(size_t i) const { return vkGetEventStatus(device, events[i]) == VK_EVENT_SET; }
  VkDevice device;
  std::vector<VkEvent> events;
};

}  // namespace

TEST_CASE("deferred work waits for the submissions that were recorded before it", "[unit][vulkan]") {
  auto h = lr::testing::ShaderHarness::create();
  if (!h.ok()) SKIP("no Vulkan ICD installed");
  ValidationErrors vk_errors;
  {
    Events events(h.value().device().device(), 20);
    auto created = vk::CommandStream::create(h.value().device());
    REQUIRE(created);
    vk::CommandStream& s = *created.value();
    std::vector<int> ran;
    int flushes = 0;
    s.add_flush_listener([&] { ++flushes; });
    s.defer([&] { ran.push_back(-1); });  // nothing recorded, nothing pending: at once
    CHECK(ran == std::vector<int>{-1});
    REQUIRE(s.submit());  // nothing recorded: nothing to do
    CHECK(s.submissions() == 0);
    // More submissions than the stream keeps in flight, none waited for by the caller.
    for (int i = 0; i < 20; ++i) {
      events.set(s, size_t(i));
      s.defer([&, i] {
        CHECK(events.is_set(size_t(i)));
        ran.push_back(i);
      });
      REQUIRE(s.submit());
      CHECK(!s.recording());
    }
    // With a submission in flight and nothing recorded, deferred work waits for it.
    s.defer([&] { ran.push_back(20); });
    CHECK(ran.back() != 20);
    CHECK(flushes == 0);
    REQUIRE(s.flush());
    CHECK(flushes == 1);
    CHECK(s.submissions() == 20);
    std::vector<int> want{-1};
    for (int i = 0; i <= 20; ++i) want.push_back(i);
    CHECK(ran == want);
  }
  CHECK(vk_errors.errors.empty());
}
