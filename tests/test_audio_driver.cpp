// SPDX-License-Identifier: MIT
// The XAudio render driver (runtime/kernel/audio_driver.h, exports/audio.cpp): the callback's rate and argument,
// the submitted frames reaching the output and the WAV file, unregistering, and the deadlock detector's view. The
// "guest" callback is a host function behind a test GuestGlue.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "runtime/audio/mix.h"
#include "runtime/audio/output.h"
#include "runtime/be.h"
#include "runtime/kernel/audio_driver.h"
#include "runtime/kernel/glue.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/status.h"
#include "runtime/kernel/threads.h"
#include "support/kernel_fixture.h"

using namespace lr::kernel;
using namespace lr::audio;
using lr::runtime::be;
using lr::testing::KernelFixture;
using Catch::Approx;
using namespace std::chrono_literals;

namespace {

constexpr uint32_t kCallback = 0x82001000;

std::function<void(uint32_t)> g_callback;

uint64_t call(uint8_t*, uint32_t, const uint64_t* args, int, uint32_t, uint32_t) {
  g_callback(static_cast<uint32_t>(args[0]));
  return 0;
}
bool has(uint32_t fn) { return fn == kCallback; }

// What the device would receive. Shared with the test through a pointer: the driver owns the Output.
struct Recorded {
  std::mutex mutex;
  std::vector<float> samples;
  std::atomic<size_t> frames{0};
};
class RecordingOutput final : public Output {
 public:
  explicit RecordingOutput(std::shared_ptr<Recorded> r) : r_(std::move(r)) {}
  void write(std::span<const float> s) override {
    std::lock_guard lock(r_->mutex);
    r_->samples.insert(r_->samples.end(), s.begin(), s.end());
    ++r_->frames;
  }
  size_t queued() const override { return 2000; }  // between the pacer's water marks: nominal rate
 private:
  std::shared_ptr<Recorded> r_;
};

bool wait_until(const std::function<bool()>& done, std::chrono::milliseconds limit = 5000ms) {
  const auto end = std::chrono::steady_clock::now() + limit;
  while (!done()) {
    if (std::chrono::steady_clock::now() > end) return false;
    std::this_thread::sleep_for(1ms);
  }
  return true;
}

// A render frame in guest memory with every sample of channel 0 = left and of channel 1 = right.
uint32_t make_frame(KernelFixture& f, float left, float right) {
  const uint32_t a = f.alloc(kRenderFrameBytes);
  auto* p = f.mem.translate<be<float>>(a);
  for (uint32_t i = 0; i < kRenderChannels * kRenderFrameSamples; ++i)
    p[i] = i < kRenderFrameSamples ? left : i < 2 * kRenderFrameSamples ? right : 0.0f;
  return a;
}

uint32_t register_client(KernelFixture& f, uint32_t argument) {
  set_guest_glue({call, has});
  const uint32_t cb = f.alloc(8), out = f.alloc(4);
  f.mem.translate<be<uint32_t>>(cb)[0] = kCallback;
  f.mem.translate<be<uint32_t>>(cb)[1] = argument;
  REQUIRE(f.call("XAudioRegisterRenderDriverClient", cb, out) == 0);
  return *f.mem.translate<be<uint32_t>>(out);
}

}  // namespace

TEST_CASE("the render driver calls the callback in real time and plays what it submits", "[unit][kernel][audio]") {
  KernelFixture f;
  auto recorded = std::make_shared<Recorded>();
  kernel().audio().set_output(std::make_unique<RecordingOutput>(recorded));
  const uint32_t frame = make_frame(f, 0.25f, -0.5f);
  std::atomic<uint32_t> calls{0}, argument{0}, thread_id{0};
  std::atomic<uint32_t> handle{0};
  g_callback = [&](uint32_t arg_ptr) {
    argument = *f.mem.translate<be<uint32_t>>(arg_ptr);
    thread_id = current_thread() != nullptr ? current_thread()->id() : 0;
    ++calls;
    const uint32_t h = handle.load();
    if (h != 0) kernel().audio().submit(h, {reinterpret_cast<const std::byte*>(f.mem.translate<uint8_t>(frame)),
                                            kRenderFrameBytes});
  };
  const auto start = std::chrono::steady_clock::now();
  handle = register_client(f, 0xCAFE0001);
  CHECK(handle.load() == AudioDriver::kHandleBase);
  REQUIRE(wait_until([&] { return calls >= 188; }));  // one second of frames
  const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  CHECK(elapsed > 0.9);
  CHECK(elapsed < 2.0);
  CHECK(argument == 0xCAFE0001);
  CHECK(thread_id == kAudioThreadId);
  CHECK(f.call("XAudioUnregisterRenderDriverClient", handle.load()) == 0);
  const uint32_t after = calls;
  std::this_thread::sleep_for(50ms);
  CHECK(calls == after);

  const AudioStats s = kernel().audio().stats();
  CHECK(s.callbacks == after);
  CHECK(s.submitted >= after - 1);
  std::lock_guard lock(recorded->mutex);
  REQUIRE(recorded->samples.size() >= 512 * 100);
  CHECK(recorded->samples[512 * 50] == Approx(0.25f));
  CHECK(recorded->samples[512 * 50 + 1] == Approx(-0.5f));
}

TEST_CASE("a period without a submitted frame is silence; two clients are added", "[unit][kernel][audio]") {
  KernelFixture f;
  auto recorded = std::make_shared<Recorded>();
  kernel().audio().set_output(std::make_unique<RecordingOutput>(recorded));
  const uint32_t frame = make_frame(f, 0.25f, 0.25f);
  std::atomic<bool> submit{false};
  std::atomic<uint32_t> first{0}, second{0};
  g_callback = [&](uint32_t arg_ptr) {
    if (!submit) return;
    const uint32_t which = *f.mem.translate<be<uint32_t>>(arg_ptr);
    const uint32_t h = which == 1 ? first.load() : second.load();
    if (h != 0)
      (void)f.call("XAudioSubmitRenderDriverFrame", h, frame);
  };
  first = register_client(f, 1);
  second = register_client(f, 2);
  CHECK(second == AudioDriver::kHandleBase + 1);
  REQUIRE(wait_until([&] { return recorded->frames >= 10; }));
  {
    std::lock_guard lock(recorded->mutex);
    for (size_t i = 0; i < 512 * 10; ++i) REQUIRE(recorded->samples[i] == 0.0f);
  }
  CHECK(kernel().audio().stats().silent >= 10);
  submit = true;
  REQUIRE(wait_until([&] { return recorded->frames >= 40; }));
  CHECK(f.call("XAudioUnregisterRenderDriverClient", first.load()) == 0);
  CHECK(f.call("XAudioUnregisterRenderDriverClient", second.load()) == 0);
  std::lock_guard lock(recorded->mutex);
  CHECK(recorded->samples[512 * 30] == Approx(0.5f));
}

TEST_CASE("clipping made by adding two clients is counted", "[unit][kernel][audio]") {
  KernelFixture f;
  const uint32_t frame = make_frame(f, 0.75f, 0.0f);
  std::atomic<uint32_t> first{0}, second{0};
  g_callback = [&](uint32_t arg_ptr) {
    const uint32_t which = *f.mem.translate<be<uint32_t>>(arg_ptr);
    const uint32_t h = which == 1 ? first.load() : second.load();
    if (h != 0) (void)f.call("XAudioSubmitRenderDriverFrame", h, frame);
  };
  first = register_client(f, 1);
  second = register_client(f, 2);
  REQUIRE(wait_until([&] { return kernel().audio().stats().mix.clipped >= 256; }));
  CHECK(kernel().audio().stats().mix.peak == Approx(1.5f));
}

TEST_CASE("the render driver imports refuse bad arguments", "[unit][kernel][audio]") {
  KernelFixture f;
  set_guest_glue({call, has});
  g_callback = [](uint32_t) {};
  const uint32_t cb = f.alloc(8), out = f.alloc(4);
  CHECK(static_cast<uint32_t>(f.call("XAudioRegisterRenderDriverClient", cb, out)) == X_E_INVALIDARG);  // null function
  CHECK(static_cast<uint32_t>(f.call("XAudioRegisterRenderDriverClient", 0u, out)) == X_E_INVALIDARG);
  f.mem.translate<be<uint32_t>>(cb)[0] = kCallback;
  CHECK(static_cast<uint32_t>(f.call("XAudioRegisterRenderDriverClient", cb, 0u)) == X_E_INVALIDARG);
  CHECK(static_cast<uint32_t>(f.call("XAudioUnregisterRenderDriverClient", AudioDriver::kHandleBase)) ==
        X_E_INVALIDARG);
  CHECK(static_cast<uint32_t>(f.call("XAudioSubmitRenderDriverFrame", AudioDriver::kHandleBase, make_frame(f, 0, 0))) ==
        X_E_INVALIDARG);
  CHECK(static_cast<uint32_t>(f.call("XAudioSubmitRenderDriverFrame", AudioDriver::kHandleBase, 0u)) == X_E_INVALIDARG);
  for (uint32_t i = 0; i < AudioDriver::kMaxClients; ++i) REQUIRE(f.call("XAudioRegisterRenderDriverClient", cb, out) == 0);
  CHECK(static_cast<uint32_t>(f.call("XAudioRegisterRenderDriverClient", cb, out)) == X_E_FAIL);
}

// A title may unregister while holding a lock its callback is waiting for: the wait for a running callback is bounded.
TEST_CASE("unregistering never waits forever for a callback", "[unit][kernel][audio]") {
  KernelFixture f;
  std::atomic<bool> entered{false}, release{false};
  g_callback = [&](uint32_t) {
    entered = true;
    while (!release) std::this_thread::sleep_for(1ms);
  };
  const uint32_t h = register_client(f, 0);
  REQUIRE(wait_until([&] { return entered.load(); }));
  const auto start = std::chrono::steady_clock::now();
  std::thread releaser([&] {  // so a driver that does wait fails this test instead of hanging it
    std::this_thread::sleep_for(3s);
    release = true;
  });
  CHECK(f.call("XAudioUnregisterRenderDriverClient", h) == 0);
  CHECK(std::chrono::steady_clock::now() - start < 1s);
  release = true;
  releaser.join();
}

TEST_CASE("a client registered while another is unregistering survives it", "[unit][kernel][audio]") {
  KernelFixture f;
  std::atomic<bool> entered{false}, release{false};
  std::atomic<uint32_t> second_calls{0};
  g_callback = [&](uint32_t arg_ptr) {
    if (*f.mem.translate<be<uint32_t>>(arg_ptr) == 2) {
      ++second_calls;
      return;
    }
    entered = true;
    while (!release) std::this_thread::sleep_for(1ms);
  };
  const uint32_t first = register_client(f, 1);
  REQUIRE(wait_until([&] { return entered.load(); }));
  std::thread unregistering([&] { CHECK(kernel().audio().unregister_client(first)); });
  std::this_thread::sleep_for(20ms);  // inside its wait for the callback
  const uint32_t second = register_client(f, 2);
  CHECK(second != first);
  release = true;
  unregistering.join();
  REQUIRE(wait_until([&] { return second_calls >= 3; }));
  CHECK(kernel().audio().unregister_client(second));
}

TEST_CASE("a disabled driver takes clients and never calls them", "[unit][kernel][audio]") {
  KernelFixture f;
  kernel().audio().set_enabled(false);
  std::atomic<uint32_t> calls{0};
  g_callback = [&](uint32_t) { ++calls; };
  const uint32_t h = register_client(f, 0);
  std::this_thread::sleep_for(50ms);
  CHECK(calls == 0);
  CHECK_FALSE(kernel().audio().has_pending_work({}));
  CHECK(f.call("XAudioUnregisterRenderDriverClient", h) == 0);
  CHECK(kernel().audio().finish().empty());
}

TEST_CASE("the audio thread is pending work unless it is blocked forever", "[unit][kernel][audio]") {
  KernelFixture f;
  CHECK_FALSE(kernel().audio().has_pending_work({}));
  std::atomic<uint32_t> token{0};
  g_callback = [&](uint32_t) { token = current_thread()->kthread(); };
  const uint32_t h = register_client(f, 0);
  REQUIRE(wait_until([&] { return token != 0; }));
  CHECK(kernel().audio().has_pending_work({}));
  WaitInfo w{};
  w.thread_token = token;
  w.infinite = true;
  CHECK_FALSE(kernel().audio().has_pending_work({w}));
  w.infinite = false;
  CHECK(kernel().audio().has_pending_work({w}));
  CHECK(f.call("XAudioUnregisterRenderDriverClient", h) == 0);
  CHECK_FALSE(kernel().audio().has_pending_work({}));
}

TEST_CASE("the WAV file gets the mix and the exit report names the driver", "[unit][kernel][audio]") {
  KernelFixture f;
  lr::testing::TempDir dir{"lr_audio"};
  CHECK(kernel().audio().finish().empty());
  REQUIRE(kernel().audio().open_wav(dir.path / "mix.wav"));
  std::atomic<uint32_t> calls{0};
  g_callback = [&](uint32_t) { ++calls; };
  const uint32_t h = register_client(f, 0);
  REQUIRE(wait_until([&] { return calls >= 20; }));
  CHECK(f.call("XAudioUnregisterRenderDriverClient", h) == 0);
  const std::string line = kernel().audio().finish();
  CHECK(line.find("[audio] driver: periods=") == 0);
  CHECK(std::filesystem::file_size(dir.path / "mix.wav") >= 44 + 19 * 256 * 4);
}
