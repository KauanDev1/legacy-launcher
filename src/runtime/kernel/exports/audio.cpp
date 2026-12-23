// SPDX-License-Identifier: MIT
// The XAudio render driver imports (runtime/kernel/audio_driver.h), the XMA context imports and the XMA registers
// (runtime/audio/xma_decoder.h). Argument orders follow Xenia's xboxkrnl_audio.cc and xboxkrnl_audio_xma.cc (semantic
// reference only, no code copied).
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>

#include "runtime/audio/xma_decoder.h"
#include "runtime/audio/xma_registers.h"
#include "runtime/kernel/audio_driver.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/marshal.h"
#include "runtime/kernel/registry.h"
#include "runtime/kernel/status.h"

namespace lr::kernel {
namespace {
using U32Ptr = GuestPtr<be<uint32_t>>;
using F32Ptr = GuestPtr<be<float>>;
}  // namespace

namespace exports {

// XAudioRegisterRenderDriverClient(callback*, driver*): *callback = {function, argument}; the function is then
// called once per 256 samples with a pointer to a word holding the argument. X_E_INVALIDARG for bad pointers or a
// null function, X_E_FAIL when every client is taken.
uint32_t XAudioRegisterRenderDriverClient(GuestCall& c, U32Ptr callback, U32Ptr driver_out) {
  if (!callback.valid_range(8) || !driver_out.valid_range(4)) return X_E_INVALIDARG;
  const uint32_t function = callback.get(c.base)[0], argument = callback.get(c.base)[1];
  if (function == 0) return X_E_INVALIDARG;
  const auto handle = kernel().audio().register_client(function, argument);
  if (!handle) return X_E_FAIL;
  *driver_out.get(c.base) = *handle;
  return 0;
}

// XAudioUnregisterRenderDriverClient(driver): the callback is not called again once this returns.
uint32_t XAudioUnregisterRenderDriverClient(uint32_t driver) {
  return kernel().audio().unregister_client(driver) ? 0 : X_E_INVALIDARG;
}

// XAudioSubmitRenderDriverFrame(driver, samples*): one mixed frame, 6 channels x 256 big-endian floats.
uint32_t XAudioSubmitRenderDriverFrame(GuestCall& c, uint32_t driver, F32Ptr samples) {
  if (!samples.valid_range(audio::kRenderFrameBytes)) return X_E_INVALIDARG;
  const std::span<const std::byte> frame(reinterpret_cast<const std::byte*>(samples.get(c.base)),
                                         audio::kRenderFrameBytes);
  return kernel().audio().submit(driver, frame) ? 0 : X_E_INVALIDARG;
}

// XAudioGetVoiceCategoryVolume(category, volume*): full volume for every category.
uint32_t XAudioGetVoiceCategoryVolume(GuestCall& c, uint32_t /*category*/, F32Ptr volume_out) {
  if (volume_out.valid_range(4)) *volume_out.get(c.base) = 1.0f;
  return 0;
}

// The ducker lowers a title's music while the console plays the user's own over it. Nothing does here: enabling it
// changes nothing and the level is full volume. The getters take no argument and return a float (f1); the title only
// compares and ramps with them, so the times just have to be positive (their unit is not known).
uint32_t XAudioEnableDucker(uint32_t /*enable*/) { return 0; }
float XAudioGetDuckerLevel() { return 1.0f; }
float XAudioGetDuckerThreshold() { return 1.0f; }
float XAudioGetDuckerAttackTime() { return 1.0f; }
float XAudioGetDuckerHoldTime() { return 1.0f; }
float XAudioGetDuckerReleaseTime() { return 1.0f; }

// XMACreateContext(context*): a context of the decoder's array, zeroed, for the title's XMA library to fill; it
// then drives it through the decoder's registers. STATUS_NO_MEMORY when all 320 are taken.
uint32_t XMACreateContext(GuestCall& c, U32Ptr context_out) {
  if (!context_out.valid_range(4)) return STATUS_INVALID_PARAMETER;
  const auto context = kernel().xma().allocate();
  if (!context) return STATUS_NO_MEMORY;
  *context_out.get(c.base) = *context;
  return STATUS_SUCCESS;
}

// XMAReleaseContext(context): returns a context XMACreateContext gave and that is not released yet; anything else
// is ignored.
uint32_t XMAReleaseContext(uint32_t context) {
  (void)kernel().xma().release(context);
  return 0;
}

}  // namespace exports

void xma_register_write(uint32_t address, uint32_t value) {
  const uint32_t offset = address - audio::kXmaRegisterBase;
  const uint32_t register_value = __builtin_bswap32(value);  // the registers are little-endian
  // LR_XMA_LOG: every register write (a diagnostic).
  static const bool trace = std::getenv("LR_XMA_LOG") != nullptr;
  if (trace) std::fprintf(stderr, "[xma] write 0x%04X value 0x%08X\n", offset, register_value);
  kernel().xma().write_register(offset, register_value);
}

LR_KERNEL(XAudioRegisterRenderDriverClient);
LR_KERNEL(XAudioUnregisterRenderDriverClient);
LR_KERNEL(XAudioSubmitRenderDriverFrame);
LR_KERNEL_STUB_FN(XAudioGetVoiceCategoryVolume);  // full volume: the title has its own settings
LR_KERNEL_STUB_FN(XAudioEnableDucker);          // no ducking: nothing else plays over the game
LR_KERNEL_STUB_FN(XAudioGetDuckerLevel);        // 1.0f, full volume
LR_KERNEL_STUB_FN(XAudioGetDuckerThreshold);    // 1.0f
LR_KERNEL_STUB_FN(XAudioGetDuckerAttackTime);   // 1.0f
LR_KERNEL_STUB_FN(XAudioGetDuckerHoldTime);     // 1.0f
LR_KERNEL_STUB_FN(XAudioGetDuckerReleaseTime);  // 1.0f
LR_KERNEL(XMACreateContext);
LR_KERNEL(XMAReleaseContext);

}  // namespace lr::kernel
