// SPDX-License-Identifier: MIT
#pragma once

#include <memory>

#include "common/result.h"
#include "runtime/audio/frame_decoder.h"

// XMA decoding with the system's FFmpeg (libavcodec, LGPL), loaded at run time; nothing of it is linked or shipped
// (ADR 0006). Not part of lr_runtime_core: the game template compiles ffmpeg_decoder.cpp on the user's machine,
// against that machine's FFmpeg headers when it has them.
namespace lr::audio {

// NotFound, with what is missing, when the game was built without FFmpeg headers or the matching libavcodec cannot
// be loaded or has no WMA Pro decoder.
Result<std::unique_ptr<DecoderBackend>> make_ffmpeg_decoder_backend();

}  // namespace lr::audio
