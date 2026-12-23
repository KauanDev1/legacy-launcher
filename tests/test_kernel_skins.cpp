// SPDX-License-Identifier: MIT
// The player's skins as the game finds them: a downloadable content package (runtime/kernel/skin_package.h) behind the
// XamContent* imports. The picture here is painted by the test.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "common/skins.h"
#include "runtime/be.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/skin_package.h"
#include "runtime/kernel/status.h"
#include "support/kernel_fixture.h"

using namespace lr::kernel;
using lr::runtime::be;
using lr::testing::KernelFixture;
namespace fs = std::filesystem;

namespace {

constexpr uint32_t kMarketplace = 2, kOpenExisting = 3;

void add_skin(const fs::path& dir, const fs::path& scratch) {
  const lr::skins::Image im{64, 32, std::vector<uint8_t>(64 * 32 * 4, 200)};
  const auto png = lr::skins::to_png(im);
  std::ofstream(scratch, std::ios::binary).write(reinterpret_cast<const char*>(png.data()),
                                                 static_cast<std::streamsize>(png.size()));
  REQUIRE(lr::skins::add(dir, scratch, "Teste"));
}

struct Game : KernelFixture {
  using KernelFixture::KernelFixture;
  uint32_t rd(uint32_t a) { return *mem.translate<be<uint32_t>>(a); }
  // The downloadable packages the game is told about, each an XCONTENT_DATA.
  std::vector<uint32_t> packages() {
    const uint32_t size = alloc(4), handle = alloc(4);
    REQUIRE(call("XamContentCreateEnumerator", 0u, 0u, kMarketplace, 0u, 1u, size, handle) == ERROR_SUCCESS);
    std::vector<uint32_t> out;
    for (;;) {
      const uint32_t buf = alloc(0x134), count = alloc(4);
      if (call("XamEnumerate", rd(handle), 0u, buf, 0x134u, count, 0u) != ERROR_SUCCESS) break;
      out.push_back(buf);
    }
    return out;
  }
};

std::string slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

}  // namespace

TEST_CASE("imported skins are a downloadable pack the game can open", "[unit][kernel][skins]") {
  lr::testing::TempDir user("lr_skins_user");
  const fs::path library = lr::skins::library_dir(user.path);
  add_skin(library, user.path / "src.png");
  KernelConfig cfg;
  cfg.user_dir = user.path;
  Game g(cfg);  // the kernel publishes the pack as it starts

  const std::vector<uint32_t> found = g.packages();
  REQUIRE(found.size() == 1);
  const uint32_t data = found[0];
  CHECK(g.rd(data) == 1);  // the device
  CHECK(g.rd(data + 4) == kMarketplace);
  std::u16string name;
  for (uint32_t i = 0; *g.mem.translate<be<uint16_t>>(data + 8 + i * 2) != 0; ++i)
    name += static_cast<char16_t>(static_cast<uint16_t>(*g.mem.translate<be<uint16_t>>(data + 8 + i * 2)));
  CHECK(name == u"Minhas Skins");

  const uint32_t root = g.alloc(8), license = g.alloc(4);
  std::memcpy(g.mem.translate<char>(root), "skins", 6);
  g.put_stack_arg(8, 0);
  REQUIRE(g.call("XamContentCreateEx", 0u, root, data, kOpenExisting, 0u, license, 0u, uint64_t{0}) == ERROR_SUCCESS);
  CHECK(g.rd(license) == 0xFFFFFFFF);
  const auto file = kernel().vfs().resolve("skins:\\Skins.pck");
  REQUIRE(file);
  const std::vector<uint8_t> expected = lr::skins::pack(library);
  CHECK(slurp(file.value().host) == std::string(expected.begin(), expected.end()));
  CHECK(g.call("XamContentClose", root, 0u) == ERROR_SUCCESS);
}

TEST_CASE("the skin pack follows the library", "[unit][kernel][skins]") {
  lr::testing::TempDir user("lr_skins_user");
  const fs::path content = user.path / "content" / "00000002";
  const fs::path package = content / "LegacyRecompSkins";
  REQUIRE(publish_skin_package(user.path));
  CHECK_FALSE(fs::exists(package));

  // Someone else's downloadable content is left alone.
  fs::create_directories(content / "Other" / "data");

  const fs::path library = lr::skins::library_dir(user.path);
  add_skin(library, user.path / "src.png");
  REQUIRE(publish_skin_package(user.path));
  const std::string one = slurp(package / "data" / "Skins.pck");
  CHECK_FALSE(one.empty());
  // Left by a run that ended with the pack open.
  fs::create_directories(package / "data.work");

  add_skin(library, user.path / "src.png");
  REQUIRE(publish_skin_package(user.path));
  CHECK(slurp(package / "data" / "Skins.pck").size() > one.size());

  for (const auto& skin : lr::skins::list(library)) REQUIRE(lr::skins::remove(library, skin.id));
  REQUIRE(publish_skin_package(user.path));
  CHECK_FALSE(fs::exists(package));
  CHECK(fs::exists(content / "Other" / "data"));
}

TEST_CASE("without a user folder there is no skin pack", "[unit][kernel][skins]") {
  CHECK(publish_skin_package({}));
}
