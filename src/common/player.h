// SPDX-License-Identifier: MIT
// The player's name in the game (XamUserGetName): chosen in the launcher, kept in <user dir>/nick.txt, read when the game
// starts. The saves know the player by another number, which never changes.
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

#include "common/result.h"

namespace lr::player {

inline constexpr size_t kMaxNick = 15;  // a gamertag's
inline constexpr char kDefaultNick[] = "Player";

// What the game can show of `text`: ASCII letters, digits, '_', '-' and single inner spaces, up to kMaxNick.
std::string clean_nick(std::string_view text);
std::string load_nick(const std::filesystem::path& user_dir);  // kDefaultNick when there is none
// Keeps clean_nick(text); with nothing left of it, the default is back.
Result<void> save_nick(const std::filesystem::path& user_dir, std::string_view text);

}  // namespace lr::player
