// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <span>
#include <vector>

// An XMA frame is a WMA Pro frame of 512 samples with the XMA decode flags, and WMA Pro decoders exist where XMA
// frame-by-frame ones do not (ADR 0006): each frame is handed over as a WMA Pro packet of its own.
namespace lr::audio {

// block_align of the packets: the largest that keeps the frame length field at XMA's 15 bits.
inline constexpr uint32_t kWmaProBlockAlign = 4095;
inline constexpr uint16_t kXmaDecodeFlags = 0x10D6;

// The 18 bytes of WMA Pro codec data for 16-bit output, 1 or 2 channels and XMA's decode flags.
std::vector<uint8_t> wmapro_extradata(uint32_t channels);

// A packet of kWmaProBlockAlign bytes: the header (4-bit `sequence`, 2 unused bits, 15 bits of the previous frame:
// none), then the frame, its "more frames follow" bit cleared. Empty when the frame does not fit.
std::vector<uint8_t> wmapro_packet(std::span<const uint8_t> frame, uint32_t bits, uint32_t sequence);

}  // namespace lr::audio
