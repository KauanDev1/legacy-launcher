// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

// Where the console's XMA decoder registers sit. Included by the recompiled code (runtime/mmio_store.h): keep it
// free of anything else.
namespace lr::audio {

inline constexpr uint32_t kXmaRegisterBase = 0x7FEA0000;
inline constexpr uint32_t kXmaRegisterSize = 0x10000;

constexpr bool is_xma_register(uint32_t address) { return address - kXmaRegisterBase < kXmaRegisterSize; }

}  // namespace lr::audio

namespace lr::kernel {

// A guest 32-bit store into the XMA registers: `value` is what PPC_STORE_U32 received, already written to guest
// memory (exports/audio.cpp).
void xma_register_write(uint32_t address, uint32_t value);

}  // namespace lr::kernel
