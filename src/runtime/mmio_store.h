// SPDX-License-Identifier: MIT
#pragma once

// Force-included (-include runtime/mmio_store.h), like runtime/indirect_call.h, before the generated headers in
// every translation unit that holds recompiled code. XenonRecomp emits PPC_MM_STORE_* for a store followed by
// eieio, which is how the guest writes device registers, and does not emulate any device: this replaces
// PPC_MM_STORE_U32 with the same store plus, for the XMA decoder's registers, a call that acts on the write at
// once, on the storing thread, so no kick is lost. PPC_STORE_U32 comes from ppc_context.h (resolved where the macro
// expands), as does `base`.

#include <cstdint>

#include "runtime/audio/xma_registers.h"

#define PPC_MM_STORE_U32(x, y)                                                                     \
  do {                                                                                             \
    const uint32_t lr_mm_addr_ = (x);                                                              \
    const uint32_t lr_mm_value_ = (y);                                                             \
    PPC_STORE_U32(lr_mm_addr_, lr_mm_value_);                                                      \
    if (__builtin_expect(::lr::audio::is_xma_register(lr_mm_addr_), 0))                            \
      ::lr::kernel::xma_register_write(lr_mm_addr_, lr_mm_value_);                                 \
  } while (0)
