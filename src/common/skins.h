// SPDX-License-Identifier: MIT
// The player's own skins: what a PNG has to be, what the game gets from it, where they are kept and the skin pack the
// game reads them from (docs/reverse-engineering/skin-packs.md). The launcher adds and removes them; the game reads them
// when it starts (runtime/kernel/skin_package.h).
//
//   <user dir>/skins/<id, 8 digits>.png    64x32, as the game gets it
//                    <id, 8 digits>.name   its name, UTF-8
//                    next-id               ids are never used twice: the game remembers a skin by its id
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/result.h"

namespace lr::skins {

inline constexpr int kWidth = 64, kHeight = 32;  // the game's skin
inline constexpr size_t kMaxFileBytes = 1u << 20;
inline constexpr size_t kMaxNameChars = 32;  // characters, not bytes
inline constexpr uint32_t kFirstId = 900001;  // away from the ids of the packs that were sold

struct Image {
  int width = 0, height = 0;
  std::vector<uint8_t> rgba;  // width * height * 4, rows top to bottom; straight alpha
  bool operator==(const Image&) const = default;
};

// Any PNG of up to 1024x1024.
Result<Image> decode_png(std::span<const uint8_t> file);
// A 64x32 or 64x64 PNG as the game takes it. The message of an error is for the player, in Portuguese.
Result<Image> from_png(std::span<const uint8_t> file);
// The 64x32 the game draws from a 64x32 (unchanged) or a 64x64 skin: the second layer the old layout has no place for
// is painted over the first, the left limbs are dropped (the game mirrors the right ones) and the 3-pixel arms of a
// "slim" skin are widened to 4. Other sizes: InvalidFormat.
Result<Image> to_classic(const Image& image);
// The player seen from the front, 16x32, from a 64x32 skin.
Image front_view(const Image& skin);
std::vector<uint8_t> to_png(const Image& image);

struct Skin {
  uint32_t id = 0;
  std::string name;
  std::filesystem::path png;
};
std::filesystem::path library_dir(const std::filesystem::path& user_dir);
// In the order they were added. Files that are not ours are ignored.
std::vector<Skin> list(const std::filesystem::path& dir);
// Imports `source`, named `name` or, when that is empty, after the file.
Result<Skin> add(const std::filesystem::path& dir, const std::filesystem::path& source, std::string_view name = {});
Result<void> remove(const std::filesystem::path& dir, uint32_t id);  // NotFound when there is none
Result<void> remove_all(const std::filesystem::path& dir);  // the ones list() shows; stops at the first it cannot remove

// The skin pack, in the PCK layout of the game's downloadable packs: every skin of `dir` that can still be read.
// Empty when there is none.
std::vector<uint8_t> pack(const std::filesystem::path& dir);

}  // namespace lr::skins
