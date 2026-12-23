// SPDX-License-Identifier: MIT
// Saved games: XamContent* over host folders (runtime/kernel/content.h).
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "runtime/be.h"
#include "runtime/kernel/content.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/status.h"
#include "runtime/kernel/xam.h"
#include "support/kernel_fixture.h"

using namespace lr::kernel;
using lr::runtime::be;
using lr::testing::KernelFixture;
namespace fs = std::filesystem;

namespace {

constexpr uint32_t kCreateNew = 1, kCreateAlways = 2, kOpenExisting = 3, kOpenAlways = 4;

struct Saves : KernelFixture {
  using KernelFixture::KernelFixture;
  uint32_t rd(uint32_t a) { return *mem.translate<be<uint32_t>>(a); }
  uint32_t cstr(const std::string& s) {
    const uint32_t a = alloc(static_cast<uint32_t>(s.size() + 1));
    std::memcpy(mem.translate<char>(a), s.c_str(), s.size() + 1);
    return a;
  }
  uint32_t content(const std::string& file) {
    const uint32_t a = alloc(0x134);
    *mem.translate<be<uint32_t>>(a) = 1;
    *mem.translate<be<uint32_t>>(a + 4) = 1;
    *mem.translate<be<uint16_t>>(a + 8) = u'W';
    std::memcpy(mem.translate<char>(a + 0x108), file.data(), std::min<size_t>(file.size(), 42));
    return a;
  }
  uint32_t open(const std::string& root, const std::string& file, uint32_t mode, uint32_t* disposition = nullptr) {
    const uint32_t d = alloc(4);
    put_stack_arg(8, 0);
    const auto r = static_cast<uint32_t>(
        call("XamContentCreateEx", 0u, cstr(root), content(file), mode, d, 0u, 0u, uint64_t{0}));
    if (disposition != nullptr) *disposition = rd(d);
    return r;
  }
  uint32_t close(const std::string& root) { return static_cast<uint32_t>(call("XamContentClose", cstr(root), 0u)); }
  // Through the guest's own path.
  fs::path host(const std::string& guest) {
    auto r = kernel().vfs().resolve(guest);
    return r ? r.value().host : fs::path();
  }
  void write(const std::string& guest, const std::string& text) { std::ofstream(host(guest)) << text; }
  std::string read(const std::string& guest) {
    std::ifstream f(host(guest));
    return {std::istreambuf_iterator<char>(f), {}};
  }
};

}  // namespace

TEST_CASE("a saved game survives a restart", "[unit][kernel][content]") {
  lr::testing::TempDir user("lr_saves");
  KernelConfig cfg;
  cfg.user_dir = user.path;
  {
    Saves f(cfg);
    uint32_t disposition = 0;
    CHECK(f.open("save", "World1", kOpenExisting) == ERROR_PATH_NOT_FOUND);
    REQUIRE(f.open("save", "World1", kCreateNew, &disposition) == ERROR_SUCCESS);
    CHECK(disposition == 1);
    f.write("save:\\game.dat", "blocks");
    CHECK(f.close("save") == ERROR_SUCCESS);
    CHECK(f.host("save:\\game.dat").empty());  // closed: the name is gone
    CHECK(f.close("save") == ERROR_PATH_NOT_FOUND);
    CHECK(f.open("save", "World1", kCreateNew) == ERROR_ALREADY_EXISTS);
  }
  Saves f(cfg);
  uint32_t disposition = 0;
  REQUIRE(f.open("SAVE", "World1", kOpenAlways, &disposition) == ERROR_SUCCESS);
  CHECK(disposition == 2);
  CHECK(f.read("save:\\GAME.DAT") == "blocks");
  CHECK(f.close("save") == ERROR_SUCCESS);

  const uint32_t size = f.alloc(4), handle = f.alloc(4), buf = f.alloc(0x134), count = f.alloc(4);
  REQUIRE(f.call("XamContentCreateEnumerator", 0u, 1u, 1u, 0u, 1u, size, handle) == ERROR_SUCCESS);
  REQUIRE(f.call("XamEnumerate", f.rd(handle), 0u, buf, 0x134u, count, 0u) == ERROR_SUCCESS);
  CHECK(std::string(f.mem.translate<char>(buf + 0x108)) == "World1");
  CHECK(*f.mem.translate<be<uint16_t>>(buf + 8) == u'W');
  CHECK(f.call("XamEnumerate", f.rd(handle), 0u, buf, 0x134u, count, 0u) == ERROR_NO_MORE_FILES);

  CHECK(f.call("XamContentDelete", 0u, f.content("World1"), 0u) == ERROR_SUCCESS);
  CHECK(f.open("save", "World1", kOpenExisting) == ERROR_PATH_NOT_FOUND);
}

TEST_CASE("an overlapped open reports what it did as the result's length", "[unit][kernel][content]") {
  Saves f;
  const uint32_t ov = f.alloc(sizeof(XAM_OVERLAPPED)), length = f.alloc(4);
  auto open = [&] {
    f.put_stack_arg(8, ov);
    REQUIRE(f.call("XamContentCreateEx", 0u, f.cstr("save"), f.content("Index"), kOpenAlways, 0u, 0u, 0u, uint64_t{0}) ==
            ERROR_IO_PENDING);
    REQUIRE(f.call("XamGetOverlappedResult", ov, length, 1u) == ERROR_SUCCESS);
    REQUIRE(f.close("save") == ERROR_SUCCESS);
    return f.rd(length);
  };
  CHECK(open() == 1);  // created
  CHECK(open() == 2);  // opened: the game rebuilt its index of saves for ever while this was not said
}

TEST_CASE("a save interrupted halfway leaves the last one", "[unit][kernel][content]") {
  lr::testing::TempDir user("lr_saves");
  KernelConfig cfg;
  cfg.user_dir = user.path;
  {
    Saves f(cfg);
    REQUIRE(f.open("save", "World1", kCreateAlways) == ERROR_SUCCESS);
    f.write("save:\\game.dat", "good");
    REQUIRE(f.close("save") == ERROR_SUCCESS);
    REQUIRE(f.open("save", "World1", kCreateAlways) == ERROR_SUCCESS);  // starts empty
    CHECK(f.read("save:\\game.dat").empty());
    f.write("save:\\game.dat", "ha");
  }  // the process ends here
  {
    Saves f(cfg);
    REQUIRE(f.open("save", "World1", kOpenExisting) == ERROR_SUCCESS);
    CHECK(f.read("save:\\game.dat") == "good");
    f.write("save:\\game.dat", "flushed");
    CHECK(f.call("XamContentFlush", f.cstr("save"), 0u) == ERROR_SUCCESS);
    f.write("save:\\game.dat", "lost");
  }
  // Stopped between the two renames of a commit.
  const fs::path p = user.path / "content" / "00000001" / "World1";
  fs::rename(p / "data", p / "data.old");
  Saves f(cfg);
  REQUIRE(f.open("save", "World1", kOpenExisting) == ERROR_SUCCESS);
  CHECK(f.read("save:\\game.dat") == "flushed");
}

TEST_CASE("save names cannot leave the content folder", "[unit][kernel][content]") {
  lr::testing::TempDir user("lr_saves");
  KernelConfig cfg;
  cfg.user_dir = user.path / "user";
  Saves f(cfg);
  for (const char* name : {"..", "../../evil", "a/b", ".hidden", "nul\x01", "caf\xe9"}) {
    INFO(name);
    REQUIRE(f.open("save", name, kCreateNew) == ERROR_SUCCESS);
    REQUIRE(f.close("save") == ERROR_SUCCESS);
    CHECK(f.open("save", name, kCreateNew) == ERROR_ALREADY_EXISTS);
  }
  size_t packages = 0;
  for (const auto& e : fs::directory_iterator(user.path / "user" / "content" / "00000001")) packages += e.is_directory();
  CHECK(packages == 6);
  size_t outside = 0;
  for ([[maybe_unused]] const auto& e : fs::directory_iterator(user.path)) ++outside;
  CHECK(outside == 1);
}

TEST_CASE("save thumbnails", "[unit][kernel][content]") {
  Saves f;
  const uint32_t c = f.content("World1"), png = f.cstr("PNGDATA"), size = f.alloc(4), buf = f.alloc(16);
  CHECK(f.call("XamContentSetThumbnail", 0u, c, png, 7u, 0u) == ERROR_PATH_NOT_FOUND);  // no such save
  REQUIRE(f.open("save", "World1", kCreateNew) == ERROR_SUCCESS);
  CHECK(f.call("XamContentGetThumbnail", 0u, c, 0u, size, 0u) == ERROR_FILE_NOT_FOUND);
  CHECK(f.call("XamContentSetThumbnail", 0u, c, png, 7u, 0u) == ERROR_SUCCESS);
  CHECK(f.call("XamContentGetThumbnail", 0u, c, 0u, size, 0u) == ERROR_SUCCESS);
  CHECK(f.rd(size) == 7);
  CHECK(f.call("XamContentGetThumbnail", 0u, c, buf, size, 0u) == ERROR_SUCCESS);
  CHECK(std::memcmp(f.mem.translate<char>(buf), "PNGDATA", 7) == 0);
  *f.mem.translate<be<uint32_t>>(size) = 3;
  CHECK(f.call("XamContentGetThumbnail", 0u, c, buf, size, 0u) == ERROR_INSUFFICIENT_BUFFER);
}
