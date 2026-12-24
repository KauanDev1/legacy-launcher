// SPDX-License-Identifier: MIT
// What the message calls of exports/msg.cpp hand over about sessions and Xbox LIVE.
#pragma once

#include <cstdint>

#include "runtime/kernel/abi.h"

namespace lr::kernel {

// A message to the XGI app (0xFB) about sessions, its arguments at guest `buffer`; and one to the LIVE app (0xFC), with its
// argument list. The answer is an HRESULT.
uint32_t session_message(const GuestCall& call, uint32_t message, uint32_t buffer);
uint32_t live_message(const GuestCall& call, uint32_t message, uint32_t buffer, uint32_t list);

}  // namespace lr::kernel
