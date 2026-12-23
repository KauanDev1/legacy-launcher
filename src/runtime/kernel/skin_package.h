// SPDX-License-Identifier: MIT
// The player's skins (common/skins.h) as the game knows skins that are not on its disc: a downloadable content package
// holding one skin pack, in the content folder of runtime/kernel/content.h.
#pragma once

#include <filesystem>

#include "common/result.h"

namespace lr::kernel {

// Writes <user_dir>/content/00000002/LegacyRecompSkins from the library in <user_dir>/skins, or removes it when the
// library is empty. Nothing for an empty `user_dir`.
Result<void> publish_skin_package(const std::filesystem::path& user_dir);

}  // namespace lr::kernel
