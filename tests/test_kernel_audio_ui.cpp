// SPDX-License-Identifier: MIT
// Silent audio driver (exports/audio.cpp), message box reporting and relaunch (exports/xam_ui.cpp), absent Kinect
// (exports/nui.cpp).
#include <catch2/catch_test_macros.hpp>

#include <thread>
#include <chrono>
#include <atomic>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "runtime/audio/xma_registers.h"
#include "runtime/be.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/registry.h"
#include "runtime/kernel/status.h"
#include "runtime/kernel/xam.h"
#include "runtime/memory_map.h"
#include "runtime/text_dialog.h"
#include "support/kernel_fixture.h"

using namespace lr::kernel;
using lr::runtime::be;
using lr::testing::KernelFixture;

namespace {

struct ChildResult {
  int code;
  std::string err;
};

// Runs `body` in a forked child with stderr captured; returns its exit code (-1 when signaled) and stderr.
ChildResult in_child(const std::function<void()>& body) {
  int fds[2];
  REQUIRE(::pipe(fds) == 0);
  const pid_t pid = ::fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    ::dup2(fds[1], 2);
    ::close(fds[0]);
    body();
    ::_exit(99);
  }
  ::close(fds[1]);
  std::string out;
  char buf[256];
  for (ssize_t n; (n = ::read(fds[0], buf, sizeof buf)) > 0;) out.append(buf, static_cast<size_t>(n));
  ::close(fds[0]);
  int status = 0;
  REQUIRE(::waitpid(pid, &status, 0) == pid);
  return {WIFEXITED(status) ? WEXITSTATUS(status) : -1, out};
}

uint32_t wstr(KernelFixture& f, const char16_t* s) {
  const size_t n = std::char_traits<char16_t>::length(s);
  const uint32_t a = f.alloc(static_cast<uint32_t>((n + 1) * 2));
  auto* p = f.mem.translate<be<uint16_t>>(a);
  for (size_t i = 0; i < n; ++i) p[i] = static_cast<uint16_t>(s[i]);
  return a;
}

uint32_t rd(KernelFixture& f, uint32_t a) { return *f.mem.translate<be<uint32_t>>(a); }
void wr32(KernelFixture& f, uint32_t a, uint32_t v) { *f.mem.translate<be<uint32_t>>(a) = v; }

}  // namespace

// The render driver imports are tested in test_audio_driver.cpp.
TEST_CASE("every voice category plays at full volume", "[unit][kernel][audio]") {
  KernelFixture f;
  const uint32_t vol = f.alloc(4);
  CHECK(f.call("XAudioGetVoiceCategoryVolume", 1u, vol) == 0);
  CHECK(*f.mem.translate<be<float>>(vol) == 1.0f);
}

TEST_CASE("the ducker answers leave the volume alone", "[unit][kernel][audio]") {
  KernelFixture f;
  CHECK(f.call("XAudioEnableDucker", 1u) == 0);
  for (const char* name : {"XAudioGetDuckerLevel", "XAudioGetDuckerThreshold", "XAudioGetDuckerAttackTime",
                           "XAudioGetDuckerHoldTime", "XAudioGetDuckerReleaseTime"}) {
    const ImportEntry e = find_import(name);
    REQUIRE(e.fn != nullptr);
    GuestCall c;
    c.base = f.mem.base();
    e.fn(c);
    CHECK(c.has_fpr_return);
    CHECK(c.ret_fpr == 1.0);
  }
}

// The decoder behind the contexts is tested in test_audio_xma_decoder.cpp; here the imports.
TEST_CASE("XMACreateContext hands out zeroed entries of one array in physical memory", "[unit][kernel][audio]") {
  KernelFixture f;
  const uint32_t out1 = f.alloc(4), out2 = f.alloc(4);
  REQUIRE(f.call("XMACreateContext", out1) == 0);
  REQUIRE(f.call("XMACreateContext", out2) == 0);
  const uint32_t a = rd(f, out1), b = rd(f, out2);
  CHECK(a >= lr::runtime::kPhysicalViewA0);
  CHECK(b == a + 64);
  CHECK(f.call("MmQueryAllocationSize", a) >= 320u * 64);
  // The registers name the array's physical address, little-endian.
  uint32_t array;
  std::memcpy(&array, f.mem.base() + 0x7FEA1800, 4);
  CHECK(array == f.call("MmGetPhysicalAddress", a));

  for (uint32_t k = 0; k < 64; k += 4) wr32(f, a + k, 0xDEADBEEF);
  CHECK(f.call("XMAReleaseContext", a) == 0);
  CHECK(f.call("XMAReleaseContext", a) == 0);  // ignored, as is anything that is not a context
  CHECK(f.call("XMAReleaseContext", 0u) == 0);
  CHECK(f.call("XMAReleaseContext", b + 4) == 0);
  REQUIRE(f.call("XMACreateContext", out1) == 0);
  CHECK(rd(f, out1) == a);
  for (uint32_t k = 0; k < 64; k += 4) CHECK(rd(f, a + k) == 0);
  CHECK(static_cast<uint32_t>(f.call("XMACreateContext", 0u)) == STATUS_INVALID_PARAMETER);
  for (uint32_t n = 2; n < 320; ++n) REQUIRE(f.call("XMACreateContext", out1) == 0);
  CHECK(static_cast<uint32_t>(f.call("XMACreateContext", out1)) == STATUS_NO_MEMORY);
}

// A guest store into the decoder's registers (runtime/mmio_store.h) acts on the context it names.
TEST_CASE("a store into the XMA registers reaches the decoder", "[unit][kernel][audio]") {
  KernelFixture f;
  const uint32_t out = f.alloc(4);
  REQUIRE(f.call("XMACreateContext", out) == 0);
  const uint32_t a = rd(f, out);
  wr32(f, a + 4, 0x80000000u);  // output valid
  // The guest writes its registers byte-reversed (stwbrx): the value PPC_STORE_U32 gets is swapped.
  xma_register_write(0x7FEA0000u + 0x1A80, __builtin_bswap32(1u));  // clear context 0
  CHECK(rd(f, a + 4) == 0);
}

TEST_CASE("XamShowMessageBoxUI reports to the terminal and presses the focused button", "[unit][kernel][xam]") {
  KernelFixture f;
  const uint32_t title = wstr(f, u"Title"), text = wstr(f, u"Caf\u00E9 failed");
  const uint32_t buttons = f.alloc(8), result = f.alloc(4), ov = f.alloc(sizeof(XAM_OVERLAPPED));
  *f.mem.translate<be<uint32_t>>(buttons) = wstr(f, u"OK");
  *f.mem.translate<be<uint32_t>>(buttons + 4) = wstr(f, u"Cancel");
  *f.mem.translate<be<uint32_t>>(result) = 7;

  SECTION("with an overlapped") {
    auto r = in_child([&] {
      const uint64_t rc = f.call("XamShowMessageBoxUI", 0u, title, text, 2u, buttons, 1u, 0u, result, ov);
      ::_exit(rc == ERROR_IO_PENDING && rd(f, result) == 1 && rd(f, ov) == ERROR_SUCCESS ? 0 : 1);
    });
    CHECK(r.code == 0);
    CHECK(r.err == "[game] message box: Title \xE2\x80\x94 Caf\xC3\xA9 failed [OK, Cancel]\n");
  }
  SECTION("without an overlapped") {
    auto r = in_child([&] {
      const uint64_t rc = f.call("XamShowMessageBoxUI", 0u, title, text, 2u, buttons, 1u, 0u, result, 0u);
      ::_exit(rc == ERROR_SUCCESS && rd(f, result) == 1 ? 0 : 1);
    });
    CHECK(r.code == 0);
    CHECK(r.err.find("[OK, Cancel]") != std::string::npos);
  }
}

TEST_CASE("a message box handler answers for the player", "[unit][kernel][xam]") {
  KernelFixture f;
  const uint32_t title = wstr(f, u"Title"), text = wstr(f, u"Text");
  const uint32_t buttons = f.alloc(8), result = f.alloc(4), ov = f.alloc(sizeof(XAM_OVERLAPPED));
  *f.mem.translate<be<uint32_t>>(buttons) = wstr(f, u"Yes");
  *f.mem.translate<be<uint32_t>>(buttons + 4) = wstr(f, u"No");
  MessageBox seen;
  std::optional<uint32_t> answer = 1u;
  kernel().set_message_box_handler([&](const MessageBox& box) {
    seen = box;
    return answer;
  });
  CHECK(f.call("XamShowMessageBoxUI", 0u, title, text, 2u, buttons, 0u, 0u, result, ov) == ERROR_IO_PENDING);
  CHECK(seen.title == "Title");
  CHECK(seen.text == "Text");
  CHECK(seen.buttons == std::vector<std::string>{"Yes", "No"});
  CHECK(seen.focus == 0);
  CHECK(rd(f, result) == 1);
  CHECK(rd(f, ov) == ERROR_SUCCESS);

  answer.reset();  // closed without an answer
  CHECK(f.call("XamShowMessageBoxUI", 0u, title, text, 2u, buttons, 0u, 0u, result, ov) == ERROR_IO_PENDING);
  CHECK(rd(f, ov) == ERROR_CANCELLED);
  CHECK(f.call("XamShowMessageBoxUI", 0u, title, text, 2u, buttons, 0u, 0u, result, 0u) == ERROR_CANCELLED);
}

TEST_CASE("a message box is pending until it is answered", "[unit][kernel][xam]") {
  KernelFixture f;
  const uint32_t title = wstr(f, u"T"), text = wstr(f, u"X"), buttons = f.alloc(8), result = f.alloc(4);
  const uint32_t ov = f.alloc(sizeof(XAM_OVERLAPPED));  // zeroed: reads as a finished success until the call marks it
  *f.mem.translate<be<uint32_t>>(buttons) = wstr(f, u"Yes");
  *f.mem.translate<be<uint32_t>>(buttons + 4) = wstr(f, u"No");
  uint32_t seen = 0;
  kernel().set_message_box_handler([&](const MessageBox&) {
    seen = rd(f, ov);  // what a guest thread polling the overlapped sees while the player decides
    return std::optional<uint32_t>(1);
  });
  f.call("XamShowMessageBoxUI", 0u, title, text, 2u, buttons, 0u, 0u, result, ov);
  CHECK(seen == ERROR_IO_PENDING);
  CHECK(rd(f, ov) == ERROR_SUCCESS);
  CHECK(rd(f, result) == 1);
}

TEST_CASE("a choice between Xbox LIVE and offline is always offline", "[unit][kernel][xam]") {
  KernelFixture f;
  const uint32_t title = wstr(f, u"T"), text = wstr(f, u"X"), buttons = f.alloc(8), result = f.alloc(4);
  const uint32_t live = wstr(f, u"Ligar ao Xbox LIVE"), offline = wstr(f, u"Continuar a jogar offline");
  int asked = 0;
  kernel().set_message_box_handler([&](const MessageBox&) {
    ++asked;
    return std::optional<uint32_t>(0);
  });
  auto press = [&](uint32_t first, uint32_t second) {
    *f.mem.translate<be<uint32_t>>(buttons) = first;
    *f.mem.translate<be<uint32_t>>(buttons + 4) = second;
    f.call("XamShowMessageBoxUI", 0u, title, text, 2u, buttons, 0u, 0u, result, 0u);
    return rd(f, result);
  };
  CHECK(press(live, offline) == 1);
  CHECK(press(offline, live) == 0);
  CHECK(asked == 0);
  press(offline, offline);  // no LIVE button: the player decides
  CHECK(asked == 1);
}

TEST_CASE("XamShowSigninUI finds the local profile already signed in", "[unit][kernel][xam]") {
  KernelFixture f;
  CHECK(f.call("XamShowSigninUI", 1u, 0u) == ERROR_SUCCESS);
}

TEST_CASE("XamShowKeyboardUI accepts the default text", "[unit][kernel][xam]") {
  KernelFixture f;
  const uint32_t text = wstr(f, u"New World"), buf = f.alloc(16), ov = f.alloc(sizeof(XAM_OVERLAPPED));
  std::memset(f.mem.translate<uint8_t>(buf), 0xAB, 16);
  CHECK(f.call("XamShowKeyboardUI", 0u, 0u, text, 0u, 0u, buf, 5u, ov) == ERROR_IO_PENDING);
  CHECK(rd(f, ov) == ERROR_SUCCESS);
  const auto* p = f.mem.translate<be<uint16_t>>(buf);
  CHECK(p[0] == u'N');
  CHECK(p[3] == u' ');
  CHECK(p[4] == 0);       // cut to the buffer, terminated
  CHECK(p[5] == 0xABAB);  // nothing past it
  CHECK(f.call("XamShowKeyboardUI", 0u, 0u, 0u, 0u, 0u, buf, 5u, 0u) == ERROR_SUCCESS);
  CHECK(p[0] == 0);  // no default: empty
}

TEST_CASE("XamShowDeviceSelectorUI chooses the host disk", "[unit][kernel][xam]") {
  KernelFixture f;
  const uint32_t id = f.alloc(4), ov = f.alloc(sizeof(XAM_OVERLAPPED));
  CHECK(f.call("XamShowDeviceSelectorUI", 0u, 1u, 0u, uint64_t{0}, id, ov) == ERROR_IO_PENDING);
  CHECK(rd(f, ov) == ERROR_SUCCESS);
  CHECK(rd(f, id) == 1);
}

TEST_CASE("NetDll_XNetRandom fills the buffer", "[unit][kernel][xam][net]") {
  KernelFixture f;
  const uint32_t buf = f.alloc(64);
  CHECK(f.call("NetDll_XNetRandom", 1u, buf, 32u) == 0);
  uint32_t set = 0;
  for (uint32_t i = 0; i < 32; ++i) set += *f.mem.translate<uint8_t>(buf + i) != 0 ? 1 : 0;
  CHECK(set > 16);
  for (uint32_t i = 32; i < 64; ++i) CHECK(*f.mem.translate<uint8_t>(buf + i) == 0);
}

TEST_CASE("XamLoaderLaunchTitle is guest fatal", "[unit][kernel][xam]") {
  KernelFixture f;
  auto r = in_child([&] { f.call("XamLoaderLaunchTitle", 0u, 0u); });
  CHECK(r.code == 5);
  CHECK(r.err.find("Guest fatal: the game asked to relaunch itself (XamLoaderLaunchTitle)") != std::string::npos);
}

TEST_CASE("XamNuiGetDeviceStatus reports no Kinect sensor", "[unit][kernel][xam]") {
  KernelFixture f;
  const uint32_t status = f.alloc(24);
  std::memset(f.mem.translate<uint8_t>(status), 0xAB, 24);
  CHECK(f.call("XamNuiGetDeviceStatus", status) == 0);
  for (uint32_t i = 0; i < 24; i += 4) CHECK(rd(f, status + i) == 0);  // status (offset 12) 0: not connected
}

TEST_CASE("there is no session to open without Xbox LIVE", "[unit][kernel][xam]") {
  KernelFixture f;
  const uint32_t out = f.alloc(4);
  *f.mem.translate<be<uint32_t>>(out) = 0xABABABABu;
  CHECK(f.call("XamSessionCreateHandle", out) == ERROR_FUNCTION_FAILED);
  CHECK(rd(f, out) == 0);
  CHECK(f.call("XamSessionCreateHandle", 0u) == ERROR_FUNCTION_FAILED);
  *f.mem.translate<be<uint32_t>>(out) = 0xABABABABu;
  CHECK(f.call("XamSessionRefObjByHandle", 0u, out) == ERROR_FUNCTION_FAILED);
  CHECK(rd(f, out) == 0);
}

TEST_CASE("the console's own screens fail to open", "[unit][kernel][xam]") {
  KernelFixture f;
  for (const char* name : {"XamShowAchievementsUI", "XamShowFriendsUI", "XamShowMarketplaceUI"})
    CHECK(f.call(name, 0u, 0u) == ERROR_FUNCTION_FAILED);
}

TEST_CASE("what the player types reaches the guest", "[unit][kernel][xam]") {
  KernelFixture f;
  const uint32_t text = wstr(f, u"New World"), title = wstr(f, u"Name"), buf = f.alloc(64),
                 ov = f.alloc(sizeof(XAM_OVERLAPPED));
  std::optional<std::string> typed = "Caf\xC3\xA9 \xF0\x9F\x8C\x8D!";  // two, then four byte characters
  TextPrompt seen;
  std::atomic<bool> hold{true};  // the player takes their time
  kernel().set_text_prompt_handler([&](const TextPrompt& p) {
    seen = p;
    while (hold) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return typed;
  });
  const auto finished = [&] {
    for (int i = 0; i < 5000 && rd(f, ov) == ERROR_IO_PENDING; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::atomic_thread_fence(std::memory_order_acquire);
    return rd(f, ov);
  };
  CHECK(f.call("XamShowKeyboardUI", 0u, 0u, text, title, 0u, buf, 32u, ov) == ERROR_IO_PENDING);
  CHECK(rd(f, ov) == ERROR_IO_PENDING);  // and the guest goes on
  hold = false;
  CHECK(finished() == ERROR_SUCCESS);
  CHECK(seen.max_length == 31);
  CHECK(seen.title == "Name");
  CHECK(seen.text == "New World");
  const auto* p = f.mem.translate<be<uint16_t>>(buf);
  std::u16string got;
  for (size_t i = 0; p[i] != 0; ++i) got.push_back(static_cast<char16_t>(static_cast<uint16_t>(p[i])));
  CHECK(got == u"Caf\u00E9 \U0001F30D!");
  // Cut inside the surrogate pair: the whole character goes.
  CHECK(f.call("XamShowKeyboardUI", 0u, 0u, text, title, 0u, buf, 7u, ov) == ERROR_IO_PENDING);
  CHECK(finished() == ERROR_SUCCESS);
  CHECK(p[4] == u' ');
  CHECK(p[5] == 0);
  typed.reset();
  CHECK(f.call("XamShowKeyboardUI", 0u, 0u, text, title, 0u, buf, 32u, ov) == ERROR_IO_PENDING);
  CHECK(finished() == ERROR_CANCELLED);
  CHECK(p[0] == u'C');  // untouched
}

TEST_CASE("the text dialog runs zenity, then kdialog", "[unit]") {
  lr::testing::TempDir bin("lr_dialog");
  const std::string old = ::getenv("PATH");
  auto script = [&](const char* name, const std::string& body) {
    std::ofstream(bin.path / name) << "#!/bin/sh\n" << body;
    std::filesystem::permissions(bin.path / name, std::filesystem::perms::owner_all);
  };
  ::setenv("PATH", bin.path.c_str(), 1);
  const auto none = lr::runtime::ask_text("T", "L", "x");
  script("kdialog", "echo \"k:$5\"\n");
  const auto kde = lr::runtime::ask_text("T", "L", "a b; $(exit 9)");
  script("zenity", "echo \"z:$4\"\n");
  const auto gnome = lr::runtime::ask_text("T", "L", "x");
  script("zenity", "exit 1\n");
  const auto cancelled = lr::runtime::ask_text("T", "L", "x");
  ::setenv("PATH", old.c_str(), 1);
  REQUIRE_FALSE(none.ok());
  CHECK(none.error().code == lr::ErrorCode::ToolMissing);
  REQUIRE(kde.ok());
  CHECK(kde.value() == "k:a b; $(exit 9)");  // no shell in between
  REQUIRE(gnome.ok());
  CHECK(gnome.value() == "z:--entry-text=x");
  REQUIRE(cancelled.ok());
  CHECK_FALSE(cancelled.value().has_value());
}

TEST_CASE("leaving the game reaches the title exit handler", "[unit][kernel][xam]") {
  struct Left {
    std::string image;
  };
  KernelFixture f;
  kernel().set_title_exit_handler([](const std::string& image) { throw Left{image}; });
  const auto leave = [&](uint32_t image) {
    try {
      f.call("XamLoaderLaunchTitle", image, 0u);
    } catch (const Left& l) {
      return l.image;
    }
    return std::string("stayed");
  };
  CHECK(leave(0).empty());  // the dashboard
  const uint32_t name = f.alloc(32);
  std::memcpy(f.mem.translate<char>(name), "default.xex", 12);
  CHECK(leave(name) == "default.xex");
}
