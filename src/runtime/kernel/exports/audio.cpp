// SPDX-License-Identifier: MIT
// The XAudio render driver imports (runtime/kernel/audio_driver.h) and the XMA context imports. XMA contexts exist
// but are never decoded yet. Argument orders follow Xenia's xboxkrnl_audio.cc and xboxkrnl_audio_xma.cc (semantic
// reference only, no code copied).
#include <cstddef>
#include <cstdint>
#include <span>

#include "runtime/kernel/audio_driver.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/marshal.h"
#include "runtime/kernel/registry.h"
#include "runtime/kernel/status.h"
#include "runtime/memory/page_heap.h"

namespace lr::kernel {
namespace {
using U32Ptr = GuestPtr<be<uint32_t>>;
using F32Ptr = GuestPtr<be<float>>;
constexpr uint32_t kXmaContextSize = 64;        // one hardware XMA context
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

// XMACreateContext(context*): a hardware XMA decoder context is 64 bytes in physical memory that the game fills
// (input/output buffers, loop data) and the decoder updates. No decoder runs here (silent, M4): the context is a
// zeroed physical block of its own (one 4 KiB page) that nothing ever reads, freed by XMAReleaseContext. The kernel
// records each context it hands out (Kernel::add_xma_context).
uint32_t XMACreateContext(GuestCall& c, U32Ptr context_out) {
  if (!context_out.valid_range(4)) return STATUS_INVALID_PARAMETER;
  Kernel& k = kernel();
  auto r = k.physical().allocate(kXmaContextSize, runtime::kPageReadWrite, 0, 0xFFFFFFFFu, 0);
  if (!r) return STATUS_NO_MEMORY;
  if (!k.memory().zero(r.value(), kXmaContextSize)) {
    (void)k.physical().free(r.value());
    return STATUS_NO_MEMORY;
  }
  k.add_xma_context(r.value());
  *context_out.get(c.base) = r.value();
  return STATUS_SUCCESS;
}

// XMAReleaseContext(context): frees a context XMACreateContext returned and that is not released yet. Anything else
// (a second release, the base of some other physical allocation, a made-up value) is ignored: as on the console,
// the release only returns a context, it never frees general physical memory.
uint32_t XMAReleaseContext(uint32_t context) {
  Kernel& k = kernel();
  if (k.take_xma_context(context)) (void)k.physical().free(context);
  return 0;
}

}  // namespace exports

LR_KERNEL(XAudioRegisterRenderDriverClient);
LR_KERNEL(XAudioUnregisterRenderDriverClient);
LR_KERNEL(XAudioSubmitRenderDriverFrame);
LR_KERNEL_STUB_FN(XAudioGetVoiceCategoryVolume);        // constant 1.0f
LR_KERNEL_STUB_FN(XMACreateContext);                    // zeroed physical block, never decoded (silent, M4)
LR_KERNEL_STUB_FN(XMAReleaseContext);                   // frees that block, once; nothing else

}  // namespace lr::kernel
