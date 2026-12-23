// SPDX-License-Identifier: MIT
// The player's own skins (common/skins.h). Every image here is painted by the test.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "common/skins.h"
#include "support/temp_dir.h"

using namespace lr;
namespace fs = std::filesystem;

namespace {

using Pixel = std::array<uint8_t, 4>;
constexpr Pixel kRed{255, 0, 0, 255}, kGreen{0, 255, 0, 255}, kBlue{0, 0, 255, 255}, kClear{0, 0, 0, 0};

skins::Image blank(int w, int h, Pixel colour = kClear) {
  skins::Image im{w, h, {}};
  for (int i = 0; i < w * h; ++i) im.rgba.insert(im.rgba.end(), colour.begin(), colour.end());
  return im;
}
void fill(skins::Image& im, int x, int y, int w, int h, Pixel colour) {
  for (int j = y; j < y + h; ++j)
    for (int i = x; i < x + w; ++i)
      for (int c = 0; c < 4; ++c) im.rgba[static_cast<size_t>((j * im.width + i) * 4 + c)] = colour[static_cast<size_t>(c)];
}
Pixel at(const skins::Image& im, int x, int y) {
  const auto i = static_cast<size_t>((y * im.width + x) * 4);
  return {im.rgba[i], im.rgba[i + 1], im.rgba[i + 2], im.rgba[i + 3]};
}
void write_file(const fs::path& p, const std::vector<uint8_t>& bytes) {
  std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                           static_cast<std::streamsize>(bytes.size()));
}

// Big-endian reader of the pack.
struct Reader {
  const std::vector<uint8_t>& d;
  size_t at = 0;
  uint32_t u32() {
    REQUIRE(at + 4 <= d.size());
    const uint32_t v = uint32_t{d[at]} << 24 | uint32_t{d[at + 1]} << 16 | uint32_t{d[at + 2]} << 8 | d[at + 3];
    at += 4;
    return v;
  }
  std::u16string str() {
    const uint32_t n = u32();
    std::u16string s;
    for (uint32_t i = 0; i < n; ++i, at += 2) {
      REQUIRE(at + 2 <= d.size());
      s += static_cast<char16_t>(d[at] << 8 | d[at + 1]);
    }
    CHECK(u32() == 0);
    return s;
  }
  std::vector<uint8_t> bytes(uint32_t n) {
    REQUIRE(at + n <= d.size());
    std::vector<uint8_t> out(d.begin() + static_cast<long>(at), d.begin() + static_cast<long>(at + n));
    at += n;
    return out;
  }
};

}  // namespace

TEST_CASE("a 64x32 skin is taken as it is", "[unit][skins]") {
  skins::Image im = blank(64, 32, kRed);
  fill(im, 40, 0, 8, 8, kClear);
  const auto r = skins::from_png(skins::to_png(im));
  REQUIRE(r);
  CHECK(r.value() == im);
}

TEST_CASE("a 64x64 skin keeps its top half, with the second layer painted over it", "[unit][skins]") {
  skins::Image im = blank(64, 64);
  fill(im, 0, 16, 56, 16, kRed);     // legs, body, right arm
  fill(im, 20, 36, 2, 2, kGreen);    // jacket, over the front of the body
  fill(im, 44, 36, 1, 1, kBlue);     // right sleeve
  fill(im, 4, 36, 1, 1, kBlue);      // right trouser leg
  fill(im, 20, 52, 4, 12, kGreen);   // left leg: no place for it
  fill(im, 16, 48, 32, 16, kGreen);  // left limbs
  const auto r = skins::to_classic(im);
  REQUIRE(r);
  const skins::Image& out = r.value();
  CHECK(out.width == 64);
  CHECK(out.height == 32);
  CHECK(at(out, 20, 20) == kGreen);
  CHECK(at(out, 22, 20) == kRed);
  CHECK(at(out, 44, 20) == kBlue);
  CHECK(at(out, 4, 20) == kBlue);
  CHECK(at(out, 5, 20) == kRed);
}

TEST_CASE("a half transparent second layer is mixed with what is under it", "[unit][skins]") {
  skins::Image im = blank(64, 64);
  fill(im, 0, 16, 56, 16, kRed);
  fill(im, 20, 36, 1, 1, Pixel{0, 0, 255, 128});
  const auto r = skins::to_classic(im);
  REQUIRE(r);
  const Pixel p = at(r.value(), 20, 20);
  CHECK(p[0] == 127);
  CHECK(p[2] == 128);
  CHECK(p[3] == 255);
}

TEST_CASE("the thin arms of a slim 64x64 skin are widened", "[unit][skins]") {
  skins::Image im = blank(64, 64);
  fill(im, 0, 16, 40, 16, kRed);
  // A slim right arm: 3 wide faces. Top and bottom at (44,16) and (47,16); the sides from y 20: right 40..43,
  // front 44..46, left 47..50, back 51..53. Columns 54 and 55 stay empty.
  fill(im, 44, 16, 6, 4, kBlue);
  fill(im, 40, 20, 4, 12, kRed);
  fill(im, 44, 20, 1, 12, kGreen);  // front: green, red, blue
  fill(im, 45, 20, 1, 12, kRed);
  fill(im, 46, 20, 1, 12, kBlue);
  fill(im, 47, 20, 4, 12, kRed);
  fill(im, 51, 20, 3, 12, kBlue);
  const auto r = skins::to_classic(im);
  REQUIRE(r);
  const skins::Image& out = r.value();
  CHECK(at(out, 44, 20) == kGreen);  // the front, now 4 wide
  CHECK(at(out, 47, 20) == kBlue);
  CHECK(at(out, 48, 20) == kRed);    // the left side starts at 48
  CHECK(at(out, 51, 20) == kRed);
  CHECK(at(out, 52, 20) == kBlue);   // the back
  CHECK(at(out, 55, 20) == kBlue);
  CHECK(at(out, 51, 16) == kBlue);   // the bottom of the arm reaches x 51
}

TEST_CASE("a picture that cannot be a skin says why", "[unit][skins]") {
  const auto wrong = skins::from_png(skins::to_png(blank(128, 128, kRed)));
  REQUIRE_FALSE(wrong);
  CHECK(wrong.error().code == ErrorCode::InvalidFormat);
  CHECK(wrong.error().message.find("128x128") != std::string::npos);
  CHECK(wrong.error().message.find("64x32") != std::string::npos);
  CHECK(wrong.error().message.find("64x64") != std::string::npos);

  const std::vector<uint8_t> text{'h', 'i'};
  REQUIRE_FALSE(skins::from_png(text));
  std::vector<uint8_t> cut = skins::to_png(blank(64, 32, kRed));
  cut.resize(cut.size() / 2);
  REQUIRE_FALSE(skins::from_png(cut));
  std::vector<uint8_t> huge = skins::to_png(blank(64, 32, kRed));
  huge.resize(skins::kMaxFileBytes + 1);
  REQUIRE_FALSE(skins::from_png(huge));
}

TEST_CASE("the front view of a skin", "[unit][skins]") {
  skins::Image im = blank(64, 32);
  fill(im, 8, 8, 8, 8, kRed);      // face
  fill(im, 40, 8, 1, 1, kGreen);   // hat
  fill(im, 20, 20, 8, 12, kBlue);  // body
  fill(im, 44, 20, 1, 12, kGreen); // right arm, its outer column
  fill(im, 4, 20, 4, 12, kRed);    // right leg
  const skins::Image v = skins::front_view(im);
  CHECK(v.width == 16);
  CHECK(v.height == 32);
  CHECK(at(v, 4, 0) == kGreen);
  CHECK(at(v, 5, 0) == kRed);
  CHECK(at(v, 4, 8) == kBlue);
  CHECK(at(v, 0, 8) == kGreen);   // the right arm, on the viewer's left
  CHECK(at(v, 15, 8) == kGreen);  // the left one mirrored
  CHECK(at(v, 1, 8) == kClear);
  CHECK(at(v, 4, 20) == kRed);
  CHECK(at(v, 11, 31) == kRed);
  CHECK(at(v, 0, 0) == kClear);
}

TEST_CASE("imported skins are kept, listed and removed", "[unit][skins]") {
  lr::testing::TempDir t("lr_skins");
  const fs::path dir = skins::library_dir(t.path / "user");
  CHECK(dir == t.path / "user" / "skins");
  CHECK(skins::list(dir).empty());
  CHECK(skins::pack(dir).empty());

  write_file(t.path / "Meu herói.png", skins::to_png(blank(64, 64, kRed)));
  write_file(t.path / "big.png", skins::to_png(blank(32, 32, kRed)));
  const auto a = skins::add(dir, t.path / "Meu herói.png");
  REQUIRE(a);
  CHECK(a.value().name == "Meu herói");
  CHECK(a.value().id == skins::kFirstId);
  const auto bad = skins::add(dir, t.path / "big.png");
  REQUIRE_FALSE(bad);
  CHECK(bad.error().code == ErrorCode::InvalidFormat);
  const auto none = skins::add(dir, t.path / "nothing.png");
  REQUIRE_FALSE(none);
  CHECK(none.error().code == ErrorCode::IoError);
  const auto b = skins::add(dir, t.path / "Meu herói.png", "  Outro\n nome  ");
  REQUIRE(b);
  CHECK(b.value().name == "Outro nome");

  // The source can go: the library has its own copy, already converted.
  fs::remove(t.path / "Meu herói.png");
  std::vector<skins::Skin> all = skins::list(dir);
  REQUIRE(all.size() == 2);
  CHECK(all[0].id == a.value().id);
  CHECK(all[1].name == "Outro nome");
  std::ifstream f(all[0].png, std::ios::binary);
  const std::vector<uint8_t> png((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  const auto stored = skins::from_png(png);
  REQUIRE(stored);
  CHECK(stored.value().height == 32);

  REQUIRE(skins::remove(dir, b.value().id));
  CHECK(skins::remove(dir, b.value().id).error().code == ErrorCode::NotFound);
  write_file(t.path / "c.png", skins::to_png(blank(64, 32, kRed)));
  const auto c = skins::add(dir, t.path / "c.png");
  REQUIRE(c);
  CHECK(c.value().id > b.value().id);  // the game may remember the removed one
  CHECK(skins::list(dir).size() == 2);

  write_file(dir / "notes.txt", {1});
  REQUIRE(skins::remove_all(dir));
  CHECK(skins::list(dir).empty());
  CHECK(fs::exists(dir / "notes.txt"));  // not ours
  REQUIRE(skins::remove_all(dir));       // nothing left: fine
  const auto d = skins::add(dir, t.path / "c.png");
  REQUIRE(d);
  CHECK(d.value().id > c.value().id);
}

TEST_CASE("long names are cut between characters", "[unit][skins]") {
  lr::testing::TempDir t("lr_skins");
  write_file(t.path / "a.png", skins::to_png(blank(64, 32, kRed)));
  std::string name;
  for (int i = 0; i < 40; ++i) name += "é";
  const auto r = skins::add(t.path / "skins", t.path / "a.png", name);
  REQUIRE(r);
  CHECK(r.value().name.size() == skins::kMaxNameChars * 2);
}

TEST_CASE("the skin pack lists every skin with its name and its picture", "[unit][skins]") {
  lr::testing::TempDir t("lr_skins");
  const fs::path dir = t.path / "skins";
  write_file(t.path / "a.png", skins::to_png(blank(64, 32, kRed)));
  write_file(t.path / "b.png", skins::to_png(blank(64, 32, kBlue)));
  REQUIRE(skins::add(dir, t.path / "a.png", "Ação"));
  REQUIRE(skins::add(dir, t.path / "b.png", "\xF0\x9F\x98\x80"));  // outside the 16-bit characters

  const std::vector<uint8_t> pack = skins::pack(dir);
  Reader r{pack};
  CHECK(r.u32() == 3);  // version
  const uint32_t keys = r.u32();
  std::vector<std::u16string> names(keys);
  for (uint32_t i = 0; i < keys; ++i) {
    const uint32_t index = r.u32();
    REQUIRE(index < keys);
    names[index] = r.str();
  }
  REQUIRE(r.u32() == 2);  // files
  std::vector<uint32_t> sizes;
  std::vector<std::u16string> files;
  for (int i = 0; i < 2; ++i) {
    sizes.push_back(r.u32());
    CHECK(r.u32() == 0);  // a skin
    files.push_back(r.str());
  }
  CHECK(files[0] == u"dlcskin00900001.png");
  CHECK(files[1] == u"dlcskin00900002.png");
  const std::u16string expected[] = {u"Ação", u"\U0001F600"};
  const Pixel colours[] = {kRed, kBlue};
  for (size_t i = 0; i < 2; ++i) {
    std::u16string display;
    bool free = false;
    const uint32_t properties = r.u32();
    for (uint32_t p = 0; p < properties; ++p) {
      const uint32_t key = r.u32();
      REQUIRE(key < keys);
      const std::u16string value = r.str();
      if (names[key] == u"DISPLAYNAME") display = value;
      if (names[key] == u"FREE") free = true;
    }
    CHECK(display == expected[i]);
    CHECK(free);
    const auto image = skins::from_png(r.bytes(sizes[i]));
    REQUIRE(image);
    CHECK(at(image.value(), 0, 0) == colours[i]);
  }
  CHECK(r.at == pack.size());
}
