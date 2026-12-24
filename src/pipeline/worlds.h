// SPDX-License-Identifier: MIT
// The player's worlds, as the launcher lists, imports and copies them. The game keeps each in a folder of its own
// (runtime/kernel/content.h) and finds the new ones by itself.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "common/result.h"

namespace lr::worlds {

inline constexpr uint64_t kMaxFileBytes = 512u << 20;

struct World {
  std::string folder;               // its name in the library
  std::string name;                 // UTF-8
  std::filesystem::path thumbnail;  // as the game wrote it: not always an image
  uint64_t bytes = 0;
  std::filesystem::file_time_type changed;
};
std::filesystem::path library_dir(const std::filesystem::path& user_dir);
std::vector<World> list(const std::filesystem::path& dir);  // the last played first

// Adds the world in `source`: a saved game copied from a console (an STFS package), a file of save_copy(), or a bare
// savegame.dat. Always a new one: nothing is replaced. The message of an error is for the player, in Portuguese.
Result<World> add(const std::filesystem::path& dir, const std::filesystem::path& source);
// Writes the world, its name and its picture into one file.
Result<void> save_copy(const std::filesystem::path& dir, const std::string& folder, const std::filesystem::path& destination);
inline constexpr char kCopyExtension[] = ".lrworld";
std::string copy_name(const World& world);  // a file name for it

}  // namespace lr::worlds
