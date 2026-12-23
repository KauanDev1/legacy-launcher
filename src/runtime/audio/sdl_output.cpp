// SPDX-License-Identifier: MIT
#include "runtime/audio/sdl_output.h"

#include <SDL.h>

#include <string>

#include "runtime/audio/mix.h"

namespace lr::audio {

namespace {

constexpr Uint16 kDeviceSamples = 512;  // about 11 ms per device period

class SdlOutput final : public Output {
 public:
  explicit SdlOutput(SDL_AudioDeviceID device) : device_(device) {}
  ~SdlOutput() override { SDL_CloseAudioDevice(device_); }
  void write(std::span<const float> interleaved) override {
    (void)SDL_QueueAudio(device_, interleaved.data(), static_cast<Uint32>(interleaved.size_bytes()));
  }
  size_t queued() const override { return SDL_GetQueuedAudioSize(device_) / (2 * sizeof(float)); }

 private:
  SDL_AudioDeviceID device_;
};

Error sdl_error(const char* what) {
  return Error{ErrorCode::NotFound, std::string(what) + ": " + SDL_GetError(), ""};
}

}  // namespace

Result<std::unique_ptr<Output>> make_sdl_output() {
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");  // the exit signals belong to main.cpp's watcher
  if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return sdl_error("SDL audio cannot start");
  SDL_AudioSpec want{}, have{};
  want.freq = static_cast<int>(kSampleRate);
  want.format = AUDIO_F32SYS;
  want.channels = 2;
  want.samples = kDeviceSamples;
  // No allowed changes: SDL converts to whatever the device takes.
  const SDL_AudioDeviceID device = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
  if (device == 0) return sdl_error("cannot open an audio device");
  SDL_PauseAudioDevice(device, 0);
  return std::unique_ptr<Output>(std::make_unique<SdlOutput>(device));
}

}  // namespace lr::audio
