// SPDX-License-Identifier: MIT
// The texts a title registers with the console (names of its leaderboards, achievements...), in the resource of the executable
// named after its title id. The format (XDBF) is described in docs/formats/xdbf.md.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace lr::kernel {

// Text `id` in `language` (XGetLanguage's numbers), or in English when that language or the text is not there. nullopt: neither
// has it, or the data is damaged.
std::optional<std::u16string> title_string(std::span<const uint8_t> xdbf, uint32_t language, uint16_t id);

}  // namespace lr::kernel
