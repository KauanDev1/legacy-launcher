// SPDX-License-Identifier: MIT
#include "launcher/gui/brand.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <map>
#include <system_error>
#include <utility>

#include "common/fs_util.h"
#include "toml++/toml.hpp"

namespace lr::gui::brand {
namespace {

namespace fs = std::filesystem;

using Colour = uint32_t;  // 0xRRGGBB
using Two = std::array<Colour, 2>;    // main, dark
using Three = std::array<Colour, 3>;  // main, dark, light

// A repeatable random number in [0, 1) for a pixel.
double noise(int x, int y, int seed) {
  auto n = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u +
           static_cast<uint32_t>(seed) * 1274126177u;
  n = (n ^ (n >> 13)) * 1274126177u;
  return (n ^ (n >> 16)) / 4294967296.0;
}

Colour mix(Colour a, Colour b, double t) {
  Colour out = 0;
  for (const int shift : {16, 8, 0}) {
    const double from = (a >> shift) & 0xFF, to = (b >> shift) & 0xFF;
    out |= static_cast<Colour>(std::floor(from + (to - from) * t + 0.5)) << shift;
  }
  return out;
}

struct Canvas {
  explicit Canvas(int w, int h) { image = {w, h, std::vector<uint8_t>(static_cast<size_t>(w) * static_cast<size_t>(h) * 4)}; }
  size_t at(int x, int y) const { return (static_cast<size_t>(y) * static_cast<size_t>(image.width) + static_cast<size_t>(x)) * 4; }
  void put(int x, int y, Colour c) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height) return;
    uint8_t* p = image.rgba.data() + at(x, y);
    p[0] = static_cast<uint8_t>(c >> 16);
    p[1] = static_cast<uint8_t>(c >> 8);
    p[2] = static_cast<uint8_t>(c);
    p[3] = 255;
  }
  Colour get(int x, int y) const {
    const uint8_t* p = image.rgba.data() + at(x, y);
    return Colour{p[0]} << 16 | Colour{p[1]} << 8 | p[2];
  }
  void rect(int x, int y, int w, int h, Colour c) {
    for (int j = y; j < y + h; ++j)
      for (int i = x; i < x + w; ++i) put(i, j, c);
  }
  Image image;
};

template <class F>
void each_pixel(F f) {
  for (int y = 0; y < kBlockSize; ++y)
    for (int x = 0; x < kBlockSize; ++x) f(x, y);
}

// --- textures -----------------------------------------------------------------------------------------------------

void soil(Canvas& c, Two top, Three earth, int seed, int depth) {
  each_pixel([&](int x, int y) {
    const double n = noise(x, y, seed);
    const int edge = depth + (noise(x, 99, seed) > .5) + (noise(x, 98, seed) > .8);
    c.put(x, y, y < edge ? top[n > .68] : earth[n < .2 ? 1 : n > .86 ? 2 : 0]);
  });
}

void stone(Canvas& c, Three s, int seed) {
  each_pixel([&](int x, int y) {
    const double n = noise(x >> 1, y, seed);
    c.put(x, y, s[n < .24 ? 1 : n > .8 && noise(x, y, seed + 5) > .3 ? 2 : 0]);
  });
}

void grain(Canvas& c, Three s, int seed) {
  each_pixel([&](int x, int y) {
    const double n = noise(x, y, seed);
    c.put(x, y, s[n < .24 ? 1 : n > .82 ? 2 : 0]);
  });
}

void metal(Canvas& c, Three s) {
  each_pixel([&](int x, int y) { c.put(x, y, s[(x + y) % 11 < 2 ? 2 : noise(x >> 1, y, 8) < .14 ? 1 : 0]); });
  c.rect(1, 1, 14, 1, s[2]);
  c.rect(1, 1, 1, 14, s[2]);
  c.rect(1, 14, 14, 1, s[1]);
  c.rect(14, 1, 1, 14, s[1]);
}

void cactus(Canvas& c) {
  each_pixel([&](int x, int y) { c.put(x, y, x % 4 == 0 ? 0x3F7A35 : x % 4 == 2 ? 0x6AAE52 : 0x569642); });
  for (int y = 1; y < 16; y += 3)
    for (int x = 1 + (y % 2) * 2; x < 16; x += 4) c.put(x, y, 0xE9F2C8);
}

void planks(Canvas& c) {
  constexpr int kJoint[] = {5, 12, 8, 14};
  each_pixel([&](int x, int y) {
    const int row = y >> 2;
    const double n = noise(x >> 2, y, row + 3);
    c.put(x, y, y % 4 == 3 || x == kJoint[row] ? 0x7D5A30 : n < .3 ? 0xA57C45 : n > .8 ? 0xCDA268 : 0xB98F55);
  });
}

void bark(Canvas& c) {
  each_pixel([&](int x, int y) {
    const double n = noise(x, y >> 2, 9);
    c.put(x, y, n < .3 ? 0x4A3823 : n > .75 ? 0x7A6040 : 0x614A2E);
  });
}

void leaves(Canvas& c) {
  each_pixel([&](int x, int y) {
    const double n = noise(x, y, 17);
    c.put(x, y, n < .22 ? 0x2C5C24 : n < .55 ? 0x4A8A38 : n < .85 ? 0x5FA546 : 0x86C763);
  });
  for (const auto& [x, y] : {std::pair{2, 1}, {13, 6}, {7, 1}, {1, 11}, {14, 12}}) c.put(x, y, 0xE5402F);
}

void mossy_cobble(Canvas& c) {
  constexpr Three kStones{0x8D8F93, 0x7B7D82, 0x9FA1A5};
  each_pixel([&](int x, int y) {
    // Cells around scattered points: a pixel about as near to two of them is mortar.
    double nearest = 99, second = 99;
    int id = 0;
    for (int j = -1; j < 5; ++j)
      for (int i = -1; i < 5; ++i) {
        const double px = i * 4 + noise(i, j, 31) * 3.4, py = j * 4 + noise(i, j, 37) * 3.4;
        const double d = std::hypot(x - px, (y - py) * 1.15);
        if (d < nearest) {
          second = nearest;
          nearest = d;
          id = i * 7 + j;
        } else if (d < second) {
          second = d;
        }
      }
    c.put(x, y, second - nearest < .75 ? 0x55575B : kStones[static_cast<size_t>(noise(id, 3, 5) * 3)]);
  });
  each_pixel([&](int x, int y) {
    if (noise(x >> 1, y >> 1, 41) > .66 && noise(x, y, 42) > .25) c.put(x, y, noise(x, y, 43) > .5 ? 0x5F8F3E : 0x4B7631);
  });
}

void bricks(Canvas& c) {
  each_pixel([&](int x, int y) {
    const int row = y >> 2, along = x + (row % 2 ? 4 : 0);
    const double n = noise(along >> 3, row, 6);
    c.put(x, y, y % 4 == 3 || along % 8 == 7 ? 0xD3C3B2 : n < .35 ? 0x93402F : n > .7 ? 0xB9604A : 0xA64D39);
  });
}

void ore(Canvas& c) {
  stone(c, {0x6B7079, 0x565A63, 0x848A94}, 9);
  constexpr std::pair<int, int> kSpots[] = {{1, 1},  {2, 1},  {2, 2},  {7, 1},  {8, 2},   {13, 1},  {14, 2},  {14, 7}, {0, 7},
                                            {1, 8},  {7, 6},  {8, 6},  {0, 13}, {1, 14},  {7, 15},  {14, 13}, {14, 14}, {8, 3}};
  int i = 0;
  for (const auto& [x, y] : kSpots) c.put(x, y, i++ % 3 ? 0x63D8EE : 0xE2FBFF);
}

void obsidian(Canvas& c) {
  each_pixel([&](int x, int y) {
    const double n = noise(x >> 1, y, 23);
    c.put(x, y, n > .85 ? 0x5B3F8A : n > .6 ? 0x2F2148 : noise(x, y, 24) < .2 ? 0x0F0A1A : 0x1B132B);
  });
}

void pumpkin(Canvas& c) {
  each_pixel([&](int x, int y) { c.put(x, y, x % 5 == 0 ? 0xB8620F : x % 5 == 2 ? 0xF0983A : 0xDD8022); });
  for (int i = 0; i < 22; ++i)
    c.put(static_cast<int>(noise(i, 1, 3) * 16), static_cast<int>(noise(i, 2, 3) * 16), 0xC9711A);
  c.rect(6, 0, 4, 1, 0x5F8F3E);
  c.rect(7, 1, 2, 1, 0x4B7631);
}

void mushroom(Canvas& c) {
  grain(c, {0xCF2F2C, 0xB32422, 0xDE4540}, 27);
  constexpr int kDots[][4] = {{1, 1, 2, 2}, {7, 0, 3, 2},  {14, 2, 2, 2}, {0, 7, 1, 3}, {14, 8, 2, 2},
                              {7, 6, 2, 2}, {0, 13, 2, 2}, {7, 15, 3, 1}, {14, 13, 1, 2}};
  for (const auto& d : kDots) c.rect(d[0], d[1], d[2], d[3], 0xFFF3EA);
}

// --- the blocks ---------------------------------------------------------------------------------------------------

struct Word {  // the name's layers, top to bottom, and the specks in the lowest
  Two top;
  Three middle, bottom;
  Colour speck;
};
struct Look {
  std::function<void(Canvas&)> texture;
  Three fire;  // main, dark, light
  Word word;
};

constexpr Three kFire{0xFF8A2A, 0xD95D12, 0xFFE07A};
constexpr Two kGrass{0x6CB544, 0x4F9433};
constexpr Three kDirt{0x8A5F3E, 0x704A2F, 0xA5764F}, kStone{0x8D8F93, 0x74767B, 0xA6A8AC};
constexpr Three kFrozen{0x7D6252, 0x64503F, 0x977A66}, kFurnace{0x7D7F83, 0x66686D, 0x95979B};

// Same order in both tables.
constexpr Block kBlocks[] = {
    {"furnace", "Fornalha", 0xD8D3C6, 0x26241F},   {"grass", "Grama", 0x8FC9E8, 0x14303F},
    {"dirt", "Terra", 0xE9C9A0, 0x3A2413},         {"snow", "Neve", 0xB9D5E6, 0x1E3547},
    {"sand", "Areia", 0x7CC6C0, 0x123C3A},         {"cactus", "Cacto", 0xF2C66D, 0x3C260F},
    {"planks", "Tábuas", 0x3F6B52, 0xF4E6C4},      {"log", "Tronco", 0xCFE0B4, 0x2A2A18},
    {"leaves", "Folhas", 0xF4B9A7, 0x3B1A14},      {"mossy", "Pedregulho musgoso", 0x4B5A4A, 0xE6EDDC},
    {"bricks", "Tijolo", 0xF1E3D0, 0x4A1C14},      {"ore", "Minério", 0x17191D, 0xE8F7FB},
    {"diamond", "Diamante", 0x0F3A48, 0xD9FBFF},   {"gold", "Ouro", 0x5A1F3A, 0xFFEEB0},
    {"nether", "Nether", 0x2A1014, 0xF9D7BD},      {"obsidian", "Obsidiana", 0xC9B3EC, 0x1F1236},
    {"pumpkin", "Abóbora", 0x33422A, 0xFFE3B8},    {"mushroom", "Cogumelo", 0xEAD9EC, 0x4A1420},
};
// The interface's accent for each block, same order.
constexpr Colour kAccents[] = {0xFF8A2A, 0x7CC653, 0xC98F5A, 0x8FD3F0, 0xECD79A, 0x6AAE52, 0xCDA268, 0xB8A05A, 0x86C763, 0xA3C46E, 0xE39A74, 0x63D8EE, 0x5FD9D3, 0xF5C93B, 0xFF8A4C, 0xBC8CFF, 0xF0983A, 0xFFA3B1};
static_assert(std::size(kAccents) == std::size(kBlocks));
constexpr Face kFaces[] = {{"fire", "Boca de fogo"}, {"smile", "Sorriso"}, {"teeth", "Dentes"}, {"calm", "Calmo"}};

const std::vector<Look>& looks() {
  static const std::vector<Look> all = {
      {[](Canvas& c) { stone(c, kFurnace, 4); }, kFire,
       {{0xA6A8AC, 0x8D8F93}, kFurnace, {0x4B4C50, 0x3A3B3F, 0x5D5E63}, 0xFF8A2A}},
      {[](Canvas& c) { soil(c, kGrass, kDirt, 11, 3); }, kFire, {kGrass, kDirt, kStone, 0xFF8A2A}},
      {[](Canvas& c) { grain(c, kDirt, 7); }, kFire,
       {{0xA5764F, 0x8A5F3E}, kDirt, {0x5E3D27, 0x4B301E, 0x704A2F}, 0xE8B98A}},
      {[](Canvas& c) { soil(c, {0xFFFFFF, 0xDBE7EF}, kFrozen, 5, 4); }, {0x6FD0F2, 0x2F9CC9, 0xEAFAFF},
       {{0xFFFFFF, 0xDBE7EF}, kFrozen, {0x8796A3, 0x6D7C8A, 0xA4B2BD}, 0x6FD0F2}},
      {[](Canvas& c) { grain(c, {0xECD79A, 0xDCC27E, 0xF7E8B8}, 13); }, kFire,
       {{0xF7E8B8, 0xECD79A}, {0xECD79A, 0xDCC27E, 0xF7E8B8}, {0xC99A57, 0xB38446, 0xDCB272}, 0xE8623A}},
      {cactus, kFire, {{0x6AAE52, 0x569642}, {0x569642, 0x3F7A35, 0x6AAE52}, {0xECD79A, 0xDCC27E, 0xF7E8B8}, 0xE8623A}},
      {planks, kFire, {{0xCDA268, 0xB98F55}, {0xB98F55, 0xA57C45, 0xCDA268}, {0x7D5A30, 0x6A4A26, 0x8F6A3B}, 0xFFE07A}},
      {bark, kFire, {{0x5F9F3D, 0x477F2C}, {0x614A2E, 0x4A3823, 0x7A6040}, {0x4A3823, 0x3A2B1A, 0x614A2E}, 0xE8B04A}},
      {leaves, kFire, {{0x86C763, 0x5FA546}, {0x4A8A38, 0x2C5C24, 0x5FA546}, {0x614A2E, 0x4A3823, 0x7A6040}, 0xE5402F}},
      {mossy_cobble, kFire,
       {{0x6F9F4A, 0x5F8F3E}, {0x8D8F93, 0x5F8F3E, 0x9FA1A5}, {0x7B7D82, 0x55575B, 0x8D8F93}, 0xB9D98A}},
      {bricks, kFire, {{0xB9604A, 0xA64D39}, {0xA64D39, 0x93402F, 0xB9604A}, {0x7A3325, 0x66281C, 0x93402F}, 0xD3C3B2}},
      {ore, {0x63D8EE, 0x2FA3BD, 0xE9FBFF},
       {{0x848A94, 0x6B7079}, {0x6B7079, 0x565A63, 0x848A94}, {0x565A63, 0x454951, 0x6B7079}, 0x63D8EE}},
      {[](Canvas& c) { metal(c, {0x5FD9D3, 0x35AEB0, 0xB6F7F1}); }, {0xFFFFFF, 0xA5ECE8, 0xFFF6C2},
       {{0xB6F7F1, 0x5FD9D3}, {0x5FD9D3, 0x35AEB0, 0x8DEBE5}, {0x35AEB0, 0x23868C, 0x5FD9D3}, 0xFFFFFF}},
      {[](Canvas& c) { metal(c, {0xF5C93B, 0xD39A1C, 0xFFF0A0}); }, kFire,
       {{0xFFF0A0, 0xF5C93B}, {0xF5C93B, 0xD39A1C, 0xFFE173}, {0xD39A1C, 0xAB760F, 0xF5C93B}, 0xFFFFFF}},
      {[](Canvas& c) { grain(c, {0x7C2F2F, 0x5D2122, 0xA04541}, 19); }, kFire,
       {{0xC23B2C, 0x962820}, {0x7C2F2F, 0x5D2122, 0xA04541}, {0x4A3A44, 0x382B34, 0x5F4C58}, 0xFFB03A}},
      {obsidian, {0xB35CFF, 0x7A2FD0, 0xF3D9FF},
       {{0x5B3F8A, 0x2F2148}, {0x1B132B, 0x0F0A1A, 0x2F2148}, {0x2F2148, 0x1B132B, 0x5B3F8A}, 0xB35CFF}},
      {pumpkin, kFire, {{0x5F8F3E, 0x4B7631}, {0xDD8022, 0xB8620F, 0xF0983A}, {0xB8620F, 0x96500C, 0xDD8022}, 0xFFE07A}},
      {mushroom, kFire, {{0xCF2F2C, 0xB32422}, {0xCF2F2C, 0xFFF3EA, 0xDE4540}, {0xE2D2BD, 0xCDBBA4, 0xF1E5D5}, 0xCF2F2C}},
  };
  return all;
}

constexpr Colour kDark = 0x17110F, kTooth = 0xFFF8E8;

void draw_face(Canvas& c, int face, Three fire) {
  if (face == 3) {  // calm: eyes closed
    c.rect(3, 5, 3, 1, kDark);
    c.rect(10, 5, 3, 1, kDark);
    c.rect(5, 10, 6, 1, kDark);
    c.put(4, 9, kDark);
    c.put(11, 9, kDark);
    return;
  }
  for (const int x : {3, 10}) {
    c.rect(x, 3, 3, 3, kDark);
    c.put(x + 1, 4, fire[2]);
  }
  if (face == 0) {
    c.rect(3, 7, 10, 1, kDark);
    c.rect(2, 8, 12, 6, kDark);
    constexpr int kFlames[] = {2, 3, 2, 4, 3, 4, 5, 3, 2, 2}, kCores[] = {1, 1, 2, 2, 3, 3, 1, 1};
    int x = 3;
    for (const int h : kFlames) c.rect(x++, 14 - h, 1, h, fire[0]);
    x = 4;
    for (const int h : kCores) c.rect(x++, 14 - h, 1, h, fire[2]);
    c.put(3, 13, fire[1]);
    c.put(12, 13, fire[1]);
  } else if (face == 1) {
    c.rect(2, 8, 12, 2, kDark);
    c.rect(3, 10, 10, 2, kDark);
    c.rect(5, 12, 6, 1, kDark);
    c.rect(5, 11, 6, 1, fire[0]);
    c.rect(6, 12, 4, 1, fire[0]);
    c.rect(6, 11, 2, 1, fire[2]);
  } else {
    c.rect(2, 8, 12, 5, kDark);
    for (const int x : {3, 6, 8, 11}) c.rect(x, 8, 2, 2, kTooth);
    for (const int x : {5, 9}) c.rect(x, 11, 2, 2, kTooth);
  }
}

// 5x7, one string of 0/1 a row.
const std::map<char, std::array<const char*, 7>>& letters() {
  static const std::map<char, std::array<const char*, 7>> all = {
      {'L', {"10000", "10000", "10000", "10000", "10000", "10000", "11111"}},
      {'E', {"11111", "10000", "10000", "11110", "10000", "10000", "11111"}},
      {'G', {"01110", "10001", "10000", "10111", "10001", "10001", "01110"}},
      {'A', {"01110", "10001", "10001", "11111", "10001", "10001", "10001"}},
      {'C', {"01110", "10001", "10000", "10000", "10000", "10001", "01110"}},
      {'Y', {"10001", "10001", "01010", "00100", "00100", "00100", "00100"}},
      {'R', {"11110", "10001", "10001", "11110", "10100", "10010", "10001"}},
      {'O', {"01110", "10001", "10001", "10001", "10001", "10001", "01110"}},
      {'M', {"10001", "11011", "10101", "10101", "10001", "10001", "10001"}},
      {'P', {"11110", "10001", "10001", "11110", "10000", "10000", "10000"}},
  };
  return all;
}

Choice valid(Choice c) {
  const auto inside = [](int i, size_t n) { return i >= 0 && static_cast<size_t>(i) < n; };
  return inside(c.block, std::size(kBlocks)) && inside(c.face, std::size(kFaces)) ? c : Choice{};
}

template <class Table>
int index_of(const Table& table, std::string_view id) {
  for (size_t i = 0; i < std::size(table); ++i)
    if (id == table[i].id) return static_cast<int>(i);
  return -1;
}

fs::path base_dir(const char* xdg, const char* home, const char* fallback) {
  if (xdg != nullptr && *xdg != 0) return xdg;
  return fs::path(home != nullptr && *home != 0 ? home : ".") / fallback;
}

Result<void> write_text(const fs::path& path, std::string_view text) {
  return atomic_write(path, std::as_bytes(std::span(text.data(), text.size())));
}

constexpr std::string_view kIconPrefix = "legacyrecomp-";
fs::path icons_dir(const fs::path& data_home) { return data_home / "icons/hicolor/256x256/apps"; }
fs::path desktop_file(const fs::path& data_home) { return data_home / "applications" / (std::string(kAppId) + ".desktop"); }

}  // namespace

std::span<const Block> blocks() { return kBlocks; }
std::span<const Face> faces() { return kFaces; }

Palette palette(int block) {
  const auto i = static_cast<size_t>(valid({block, 0}).block);
  const Colour material = looks()[i].word.middle[0], accent = kAccents[i];
  // Neutral greys, each pulled a little towards the material: enough to belong, not to compete with the text.
  const auto tinted = [&](Colour grey) { return mix(grey, material, .07); };
  return {tinted(0x0E0F11), tinted(0x16181B), tinted(0x1F2226), tinted(0x282B30), tinted(0x30343A), tinted(0x2B2E33),
          tinted(0x3E4249), accent, mix(accent, 0, .14), mix(accent, 0, .28), mix(accent, 0, .87)};
}

double contrast(uint32_t a, uint32_t b) {
  const auto luminance = [](Colour c) {
    double sum = 0;
    for (const auto& [shift, weight] : {std::pair{16, .2126}, {8, .7152}, {0, .0722}}) {
      const double v = ((c >> shift) & 0xFF) / 255.0;
      sum += weight * (v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4));
    }
    return sum;
  };
  const double x = luminance(a) + .05, y = luminance(b) + .05;
  return std::max(x, y) / std::min(x, y);
}

Image block_image(Choice choice) {
  choice = valid(choice);
  const Look& look = looks()[static_cast<size_t>(choice.block)];
  Canvas c(kBlockSize, kBlockSize);
  look.texture(c);
  // Light from the top left.
  constexpr int kLast = kBlockSize - 1;
  for (int i = 0; i < kBlockSize; ++i) {
    c.put(i, 0, mix(c.get(i, 0), 0xFFFFFF, .2));
    c.put(0, i, mix(c.get(0, i), 0xFFFFFF, .12));
    c.put(i, kLast, mix(c.get(i, kLast), 0, .24));
    c.put(kLast, i, mix(c.get(kLast, i), 0, .18));
  }
  draw_face(c, choice.face, look.fire);
  return std::move(c.image);
}

Image wordmark_image(int block, bool on_dark) {
  const Word& w = looks()[static_cast<size_t>(valid({block, 0}).block)].word;
  Canvas c(kWordmarkWidth, kWordmarkHeight);
  constexpr std::string_view kName = "LEGACYRECOMP";
  constexpr int kAdvance = 14;
  const auto pixel = [&](int x, int y) {
    const double n = noise(x, y, 21);
    const int middle = 3 + (noise(x, 1, 5) > .5), bottom = 9 + (noise(x >> 1, 2, 6) > .5);
    c.put(x, y, y < middle   ? w.top[n > .68]
                : y < bottom ? w.middle[n < .2 ? 1 : n > .85 ? 2 : 0]
                : n > .93    ? w.speck
                             : w.bottom[n < .25 ? 1 : n > .78 ? 2 : 0]);
  };
  for (size_t i = 0; i < kName.size(); ++i) {
    const auto& glyph = letters().at(kName[i]);
    for (int y = 0; y < 7; ++y)
      for (int x = 0; x < 5; ++x)
        if (glyph[static_cast<size_t>(y)][x] == '1')
          for (int d = 0; d < 9; ++d) pixel(static_cast<int>(i) * kAdvance + x * 2 + d % 3, y * 2 + d / 3);  // 3x3, overlapping
  }
  if (on_dark) {
    const Palette p = palette(block);
    constexpr double kEnough = 2.4;
    for (int y = 0; y < kWordmarkHeight; ++y)
      for (int x = 0; x < kWordmarkWidth; ++x) {
        if (c.image.rgba[c.at(x, y) + 3] == 0) continue;
        Colour colour = c.get(x, y);
        while (contrast(colour, p.background) < kEnough) colour = mix(colour, p.accent, .12);
        c.put(x, y, colour);
      }
  }
  return std::move(c.image);
}

Image enlarged(const Image& image, int factor) {
  Image out{image.width * factor, image.height * factor, {}};
  out.rgba.reserve(image.rgba.size() * static_cast<size_t>(factor) * static_cast<size_t>(factor));
  for (int y = 0; y < out.height; ++y)
    for (int x = 0; x < out.width; ++x) {
      const auto* p = image.rgba.data() + (static_cast<size_t>(y / factor) * static_cast<size_t>(image.width) + static_cast<size_t>(x / factor)) * 4;
      out.rgba.insert(out.rgba.end(), p, p + 4);
    }
  return out;
}

std::string svg_paths(const Image& image, double x0, double y0, double scale) {
  std::map<Colour, std::string> paths;
  char buf[96];
  for (int y = 0; y < image.height; ++y)
    for (int x = 0; x < image.width;) {
      const auto pixel = [&](int i) {
        const uint8_t* p = image.rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(image.width) + static_cast<size_t>(i)) * 4;
        return std::pair{p[3] != 0, Colour{p[0]} << 16 | Colour{p[1]} << 8 | p[2]};
      };
      const auto first = pixel(x);
      int end = x + 1;
      while (end < image.width && pixel(end) == first) ++end;
      if (first.first) {
        std::snprintf(buf, sizeof buf, "M%g %gh%gv%gh%gz", x0 + x * scale, y0 + y * scale, (end - x) * scale, scale,
                      -(end - x) * scale);
        paths[first.second] += buf;
      }
      x = end;
    }
  std::string out;
  for (const auto& [colour, d] : paths) {
    std::snprintf(buf, sizeof buf, "<path fill=\"#%06x\" d=\"", colour);
    out += buf + d + "\"/>\n";
  }
  return out;
}

std::string choice_id(Choice choice) {
  choice = valid(choice);
  return std::string(kBlocks[choice.block].id) + "-" + kFaces[choice.face].id;
}

fs::path settings_file(const char* xdg_config_home, const char* home) {
  return base_dir(xdg_config_home, home, ".config") / "legacyrecomp/launcher.toml";
}

Choice load_choice(const fs::path& file) {
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return {};
  Choice c;
  try {
    const toml::table t = toml::parse_file(file.string());
    c.block = index_of(kBlocks, t["logo"]["block"].value_or(std::string_view("")));
    c.face = index_of(kFaces, t["logo"]["face"].value_or(std::string_view("")));
  } catch (const toml::parse_error&) {
    return {};
  }
  return valid(c);
}

Result<void> save_choice(const fs::path& file, Choice choice) {
  choice = valid(choice);
  return write_text(file, std::string("# LegacyRecomp launcher\n[logo]\nblock = \"") + kBlocks[choice.block].id +
                              "\"\nface = \"" + kFaces[choice.face].id + "\"\n");
}

fs::path data_home(const char* xdg_data_home, const char* home) { return base_dir(xdg_data_home, home, ".local/share"); }

bool shortcut_installed(const fs::path& data_home) {
  std::error_code ec;
  return fs::is_regular_file(desktop_file(data_home), ec);
}

Result<void> install_shortcut(const fs::path& data_home, const fs::path& executable, Choice choice) {
  // A new name for every look: desktops cache icons by name.
  const std::string icon = std::string(kIconPrefix) + choice_id(choice);
  if (auto r = write_png(icons_dir(data_home) / (icon + ".png"), enlarged(block_image(choice), 256 / kBlockSize)); !r)
    return r.error();
  // Exec: quoted, with the characters the Desktop Entry Specification reserves inside quotes escaped.
  std::string exec = "\"";
  for (const char ch : executable.string()) {
    if (ch == '"' || ch == '`' || ch == '$') exec += "\\\\";
    if (ch == '\\') exec += "\\\\\\";
    if (ch == '%') exec += '%';
    exec += ch;
  }
  exec += '"';
  auto r = write_text(desktop_file(data_home),
                      "[Desktop Entry]\nType=Application\nName=LegacyRecomp\nComment=Minecraft: Xbox 360 Edition, nativo no "
                      "Linux\nExec=" + exec + "\nIcon=" + icon + "\nTerminal=false\nCategories=Game;\nStartupWMClass=" +
                      kAppId + "\n");
  if (!r) return r;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(icons_dir(data_home), ec)) {
    const std::string name = e.path().filename().string();
    if (name.starts_with(kIconPrefix) && name.ends_with(".png") && name != icon + ".png") {
      std::error_code ignored;
      fs::remove(e.path(), ignored);
    }
  }
  return {};
}

}  // namespace lr::gui::brand
