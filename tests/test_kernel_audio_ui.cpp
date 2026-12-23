// SPDX-License-Identifier: MIT
// Silent audio driver (exports/audio.cpp), message box reporting and relaunch (exports/xam_ui.cpp), absent Kinect
// (exports/nui.cpp).
#include <catch2/catch_test_macros.hpp>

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

#include "runtime/be.h"
#include "runtime/kernel/kernel.h"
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

TEST_CASE("silent audio driver answers like a driver", "[unit][kernel][audio]") {
  KernelFixture f;
  const uint32_t cb = f.alloc(8), drv = f.alloc(4), vol = f.alloc(4);
  CHECK(f.call("XAudioRegisterRenderDriverClient", cb, drv) == 0);
  CHECK(rd(f, drv) == 0x41550000);
  CHECK(f.call("XAudioSubmitRenderDriverFrame", 0x41550000u, f.alloc(16)) == 0);
  CHECK(f.call("XAudioUnregisterRenderDriverClient", 0x41550000u) == 0);
  CHECK(f.call("XAudioGetVoiceCategoryVolume", 1u, vol) == 0);
  CHECK(*f.mem.translate<be<float>>(vol) == 1.0f);
  // The callback pointer is never read (as Xenia, nothing validates it); only the handle output must be writable.
  wr32(f, drv, 0);
  CHECK(f.call("XAudioRegisterRenderDriverClient", 0x1234u, drv) == 0);
  CHECK(rd(f, drv) == 0x41550000);
  CHECK(static_cast<uint32_t>(f.call("XAudioRegisterRenderDriverClient", cb, 0u)) == X_E_INVALIDARG);
}

// The game creates XMA decoder contexts before its title screen. No decoder runs them (silent, M4): a context is a
// zeroed block in physical memory the game fills itself, and releasing it frees the block.
TEST_CASE("XMA contexts are zeroed physical blocks that are never decoded", "[unit][kernel][audio]") {
  KernelFixture f;
  const uint32_t out1 = f.alloc(4), out2 = f.alloc(4);
  REQUIRE(f.call("XMACreateContext", out1) == 0);
  REQUIRE(f.call("XMACreateContext", out2) == 0);
  const uint32_t a = rd(f, out1), b = rd(f, out2);
  CHECK(a >= lr::runtime::kPhysicalViewA0);
  CHECK(b >= lr::runtime::kPhysicalViewA0);
  CHECK(a != b);
  CHECK(a % 64 == 0);
  CHECK(f.call("MmQueryAllocationSize", a) >= 64u);  // a real allocation, not a made-up address
  for (uint32_t k = 0; k < 64; k += 4) CHECK(rd(f, a + k) == 0);

  // A released context is freed; a new one is zeroed again even where the game left data.
  for (uint32_t k = 0; k < 64; k += 4) wr32(f, a + k, 0xDEADBEEF);
  CHECK(f.call("XMAReleaseContext", a) == 0);
  CHECK(f.call("MmQueryAllocationSize", a) == 0u);
  REQUIRE(f.call("XMACreateContext", out1) == 0);
  const uint32_t c = rd(f, out1);
  for (uint32_t k = 0; k < 64; k += 4) CHECK(rd(f, c + k) == 0);

  // Releasing something that is not a context is ignored; an unwritable output is an error.
  CHECK(f.call("XMAReleaseContext", 0u) == 0);
  CHECK(f.call("XMAReleaseContext", b + 4) == 0);
  CHECK(f.call("MmQueryAllocationSize", b) >= 64u);
  CHECK(static_cast<uint32_t>(f.call("XMACreateContext", 0u)) == STATUS_INVALID_PARAMETER);
}

// XMAReleaseContext only returns contexts XMACreateContext handed out: it never frees other physical memory.
TEST_CASE("XMAReleaseContext frees each context once and nothing else", "[unit][kernel][audio]") {
  KernelFixture f;
  const uint32_t out = f.alloc(4);
  constexpr uint32_t kRW = 0x04;  // PAGE_READWRITE: 4 KiB pages, like a context

  SECTION("a second release does not free the memory that reused the page") {
    REQUIRE(f.call("XMACreateContext", out) == 0);
    const uint32_t a = rd(f, out);
    CHECK(f.call("XMAReleaseContext", a) == 0);
    REQUIRE(f.call("MmQueryAllocationSize", a) == 0u);
    const uint32_t m =
        static_cast<uint32_t>(f.call("MmAllocatePhysicalMemoryEx", 0u, 0x1000u, kRW, 0u, 0xFFFFFFFFu, 0u));
    REQUIRE(m != 0u);
    CHECK(m == a);  // the top-down search hands the freed page out again
    CHECK(f.call("XMAReleaseContext", a) == 0);  // stale
    CHECK(f.call("MmQueryAllocationSize", m) == 0x1000u);
  }

  SECTION("the base of another physical allocation is not a context") {
    const uint32_t m =
        static_cast<uint32_t>(f.call("MmAllocatePhysicalMemoryEx", 0u, 0x1000u, kRW, 0u, 0xFFFFFFFFu, 0u));
    REQUIRE(m != 0u);
    CHECK(f.call("XMAReleaseContext", m) == 0);
    CHECK(f.call("MmQueryAllocationSize", m) == 0x1000u);
    // A real context next to it is still released.
    REQUIRE(f.call("XMACreateContext", out) == 0);
    const uint32_t a = rd(f, out);
    CHECK(f.call("XMAReleaseContext", a) == 0);
    CHECK(f.call("MmQueryAllocationSize", a) == 0u);
    CHECK(f.call("MmQueryAllocationSize", m) == 0x1000u);
  }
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
  kernel().set_text_prompt_handler([&](const TextPrompt& p) {
    seen = p;
    CHECK(rd(f, ov) == ERROR_IO_PENDING);
    return typed;
  });
  CHECK(f.call("XamShowKeyboardUI", 0u, 0u, text, title, 0u, buf, 32u, ov) == ERROR_IO_PENDING);
  CHECK(seen.title == "Name");
  CHECK(seen.text == "New World");
  CHECK(rd(f, ov) == ERROR_SUCCESS);
  const auto* p = f.mem.translate<be<uint16_t>>(buf);
  std::u16string got;
  for (size_t i = 0; p[i] != 0; ++i) got.push_back(static_cast<char16_t>(static_cast<uint16_t>(p[i])));
  CHECK(got == u"Caf\u00E9 \U0001F30D!");
  // Cut inside the surrogate pair: the whole character goes.
  CHECK(f.call("XamShowKeyboardUI", 0u, 0u, text, title, 0u, buf, 7u, ov) == ERROR_IO_PENDING);
  CHECK(p[4] == u' ');
  CHECK(p[5] == 0);
  typed.reset();
  CHECK(f.call("XamShowKeyboardUI", 0u, 0u, text, title, 0u, buf, 32u, ov) == ERROR_IO_PENDING);
  CHECK(rd(f, ov) == ERROR_CANCELLED);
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
