// SPDX-License-Identifier: MIT
// The launcher's logo (launcher/gui/brand.h).
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>

#include "common/sha256.h"
#include "launcher/gui/brand.h"
#include "support/temp_dir.h"

namespace brand = lr::gui::brand;
namespace fs = std::filesystem;

namespace {
std::string slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
}  // namespace

TEST_CASE("every block and face gives its own opaque picture", "[unit][gui]") {
  std::set<std::vector<uint8_t>> seen;
  for (int b = 0; b < static_cast<int>(brand::blocks().size()); ++b)
    for (int f = 0; f < static_cast<int>(brand::faces().size()); ++f) {
      const brand::Image i = brand::block_image({b, f});
      REQUIRE(i.width == 16);
      REQUIRE(i.rgba.size() == 16u * 16 * 4);
      for (size_t p = 3; p < i.rgba.size(); p += 4) REQUIRE(i.rgba[p] == 255);
      seen.insert(i.rgba);
      CHECK(brand::block_image({b, f}).rgba == i.rgba);  // the same every time
    }
  CHECK(seen.size() == brand::blocks().size() * brand::faces().size());
  CHECK(brand::block_image({99, -1}).rgba == brand::block_image({}).rgba);
}

TEST_CASE("the default logo is grass with a mouth of fire", "[unit][gui]") {
  CHECK(brand::choice_id({}) == "grass-fire");
  const brand::Image i = brand::block_image({});
  const auto pixel = [&](int x, int y) { return static_cast<const uint8_t*>(&i.rgba[static_cast<size_t>((y * 16 + x) * 4)]); };
  CHECK(pixel(5, 1)[1] > pixel(5, 1)[0]);  // green on top
  CHECK(pixel(7, 13)[0] == 0xFF);          // the fire's core
  CHECK(pixel(7, 13)[1] == 0xE0);
}

TEST_CASE("the name reads in every material", "[unit][gui]") {
  const brand::Image grass = brand::wordmark_image(1);
  CHECK(grass.width == brand::kWordmarkWidth);
  CHECK(grass.height == brand::kWordmarkHeight);
  CHECK(grass.rgba[3] == 255);           // the L's corner
  CHECK(grass.rgba[4 * 5 + 3] == 0);     // beside its stem
  CHECK(brand::wordmark_image(4).rgba != grass.rgba);
}

TEST_CASE("pictures are enlarged by whole pixels", "[unit][gui]") {
  const brand::Image one{2, 1, {1, 2, 3, 255, 4, 5, 6, 0}};
  const brand::Image two = brand::enlarged(one, 2);
  CHECK(two.width == 4);
  CHECK(two.height == 2);
  CHECK(two.rgba[4 * 1] == 1);
  CHECK(two.rgba[4 * 2] == 4);
  CHECK(two.rgba[4 * 7] == 4);
  CHECK(brand::svg_paths(one, 10, 0, 2) == "<path fill=\"#010203\" d=\"M10 0h2v2h-2z\"/>\n");  // the clear pixel is skipped
}

TEST_CASE("the chosen logo is kept, and anything unknown is the default", "[unit][gui]") {
  lr::testing::TempDir dir("lr_brand");
  const fs::path file = brand::settings_file((dir.path / "config").c_str(), "/home/x");
  CHECK(file == dir.path / "config/legacyrecomp/launcher.toml");
  CHECK(brand::settings_file("", "/home/x") == "/home/x/.config/legacyrecomp/launcher.toml");
  CHECK(brand::load_choice(file) == brand::Choice{});
  REQUIRE(brand::save_choice(file, {15, 2}).ok());
  CHECK(brand::load_choice(file) == brand::Choice{15, 2});
  std::ofstream(file) << "[logo]\nblock = \"bedrock\"\nface = \"fire\"\n";
  CHECK(brand::load_choice(file) == brand::Choice{});
  std::ofstream(file) << "not toml [";
  CHECK(brand::load_choice(file) == brand::Choice{});
}

TEST_CASE("the menu entry runs the launcher with the chosen icon", "[unit][gui]") {
  lr::testing::TempDir dir("lr_brand");
  const fs::path data = dir.path / "data", icons = data / "icons/hicolor/256x256/apps";
  CHECK_FALSE(brand::shortcut_installed(data));
  REQUIRE(brand::install_shortcut(data, "/opt/my \"games\"/50%/legacyrecomp-gui", {}).ok());
  CHECK(brand::shortcut_installed(data));
  const std::string entry = slurp(data / "applications/legacyrecomp.desktop");
  CHECK(entry.find("\nExec=\"/opt/my \\\\\"games\\\\\"/50%%/legacyrecomp-gui\"\n") != std::string::npos);
  CHECK(entry.find("\nIcon=legacyrecomp-grass-fire\n") != std::string::npos);
  CHECK(slurp(icons / "legacyrecomp-grass-fire.png").starts_with("\x89PNG"));
  std::ofstream(icons / "other.png") << "x";
  REQUIRE(brand::install_shortcut(data, "/opt/legacyrecomp-gui", {3, 1}).ok());
  CHECK(slurp(data / "applications/legacyrecomp.desktop").find("Icon=legacyrecomp-snow-smile\n") != std::string::npos);
  CHECK(fs::exists(icons / "legacyrecomp-snow-smile.png"));
  CHECK_FALSE(fs::exists(icons / "legacyrecomp-grass-fire.png"));  // the old one goes
  CHECK(fs::exists(icons / "other.png"));                          // others' stay
}

TEST_CASE("the launcher's colours follow the block and stay readable", "[unit][gui]") {
  constexpr uint32_t kText = 0xE9E9EA, kMuted = 0x93979E;  // theme.h
  CHECK(brand::contrast(0x000000, 0xFFFFFF) > 20.9);
  for (int b = 0; b < static_cast<int>(brand::blocks().size()); ++b) {
    const brand::Palette p = brand::palette(b);
    INFO(brand::blocks()[static_cast<size_t>(b)].id);
    CHECK(brand::contrast(p.on_accent, p.accent) >= 4.5);
    CHECK(brand::contrast(p.on_accent, p.accent_hover) >= 4.5);
    CHECK(brand::contrast(p.accent, p.surface) >= 4.5);
    CHECK(brand::contrast(kText, p.raised_pressed) >= 7);
    CHECK(brand::contrast(kMuted, p.surface) >= 4.5);
    for (int other = 0; other < b; ++other) CHECK_FALSE(p == brand::palette(other));
  }
  // Over the window the name is lifted off the dark.
  const brand::Image name = brand::wordmark_image(15, true);
  for (size_t i = 0; i < name.rgba.size(); i += 4)
    if (name.rgba[i + 3] != 0)
      REQUIRE(brand::contrast(uint32_t{name.rgba[i]} << 16 | uint32_t{name.rgba[i + 1]} << 8 | name.rgba[i + 2],
                              brand::palette(15).background) >= 2.4);
  CHECK(brand::palette(-1) == brand::palette(brand::Choice{}.block));
}
