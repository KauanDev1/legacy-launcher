// SPDX-License-Identifier: MIT
#pragma once

#include <memory>

#include "common/result.h"
#include "runtime/audio/output.h"

// The SDL2 output device. Not part of lr_runtime_core (which does not link SDL): the game template and the fake
// game compile sdl_output.cpp next to main.cpp.
namespace lr::audio {

// Opens the default playback device at 48 kHz stereo and starts it. NotFound (with SDL's reason) when there is
// no audio device or SDL cannot use it.
Result<std::unique_ptr<Output>> make_sdl_output();

}  // namespace lr::audio
