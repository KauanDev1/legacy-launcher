// SPDX-License-Identifier: MIT
// Each XMA frame is sent as one WMA Pro packet (runtime/audio/wmapro_packet.h) to libavcodec's "wmapro" decoder,
// which then returns that frame's 512 samples. Only public libavcodec API is used; the functions are resolved with
// dlsym, so the game has no link-time dependency on FFmpeg and runs without it.
#include "runtime/audio/ffmpeg_decoder.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "runtime/audio/wmapro_packet.h"

// LR_NO_FFMPEG builds without it even where the headers are installed.
#if !defined(LR_NO_FFMPEG) && __has_include(<libavcodec/avcodec.h>)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
#include <libavutil/mem.h>
}
#if LIBAVCODEC_VERSION_MAJOR >= 58
#define LR_HAVE_FFMPEG_HEADERS 1
#endif
#endif

#ifdef LR_HAVE_FFMPEG_HEADERS

#include <dlfcn.h>

// AVChannelLayout replaced the channel count and mask in libavutil 57.24 (FFmpeg 5.1).
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 24, 100)
#define LR_HAVE_CH_LAYOUT 1
#endif

namespace lr::audio {

namespace {

#define LR_AV_STRINGIZE2(x) #x
#define LR_AV_STRINGIZE(x) LR_AV_STRINGIZE2(x)
constexpr const char* kLibrary = "libavcodec.so." LR_AV_STRINGIZE(LIBAVCODEC_VERSION_MAJOR);

struct Api {
  decltype(&::avcodec_version) version;
  decltype(&::avcodec_find_decoder) find_decoder;
  decltype(&::avcodec_alloc_context3) alloc_context;
  decltype(&::avcodec_open2) open;
  decltype(&::avcodec_free_context) free_context;
  decltype(&::avcodec_send_packet) send_packet;
  decltype(&::avcodec_receive_frame) receive_frame;
  decltype(&::avcodec_flush_buffers) flush;
  decltype(&::av_packet_alloc) packet_alloc;
  decltype(&::av_packet_free) packet_free;
  decltype(&::av_new_packet) new_packet;
  decltype(&::av_packet_unref) packet_unref;
  decltype(&::av_frame_alloc) frame_alloc;
  decltype(&::av_frame_free) frame_free;
  decltype(&::av_frame_unref) frame_unref;
  decltype(&::av_mallocz) mallocz;
  decltype(&::av_log_set_level) log_set_level;
#ifdef LR_HAVE_CH_LAYOUT
  decltype(&::av_channel_layout_default) layout_default;
#endif
};

// Loaded once and kept for the life of the process.
Result<const Api*> load_api() {
  static Api api{};
  static const std::string error = []() -> std::string {
    void* lib = ::dlopen(kLibrary, RTLD_NOW | RTLD_LOCAL);
    if (lib == nullptr) return std::string("cannot load ") + kLibrary + " (install FFmpeg)";
    std::string missing;
    auto get = [&](auto& fn, const char* name) {
      fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(::dlsym(lib, name));
      if (fn == nullptr && missing.empty()) missing = name;
    };
    get(api.version, "avcodec_version");
    get(api.find_decoder, "avcodec_find_decoder");
    get(api.alloc_context, "avcodec_alloc_context3");
    get(api.open, "avcodec_open2");
    get(api.free_context, "avcodec_free_context");
    get(api.send_packet, "avcodec_send_packet");
    get(api.receive_frame, "avcodec_receive_frame");
    get(api.flush, "avcodec_flush_buffers");
    get(api.packet_alloc, "av_packet_alloc");
    get(api.packet_free, "av_packet_free");
    get(api.new_packet, "av_new_packet");
    get(api.packet_unref, "av_packet_unref");
    get(api.frame_alloc, "av_frame_alloc");
    get(api.frame_free, "av_frame_free");
    get(api.frame_unref, "av_frame_unref");
    get(api.mallocz, "av_mallocz");
    get(api.log_set_level, "av_log_set_level");
#ifdef LR_HAVE_CH_LAYOUT
    get(api.layout_default, "av_channel_layout_default");
#endif
    if (!missing.empty()) return std::string(kLibrary) + " lacks " + missing;
    if ((api.version() >> 16) != LIBAVCODEC_VERSION_MAJOR)
      return std::string(kLibrary) + " has another major version than the headers the game was built with";
    if (api.find_decoder(AV_CODEC_ID_WMAPRO) == nullptr)
      return std::string(kLibrary) + " was built without the wmapro decoder";
    api.log_set_level(AV_LOG_QUIET);  // a broken stream must not flood the terminal; failures are counted
    return {};
  }();
  if (!error.empty()) return Error{ErrorCode::NotFound, error, ""};
  return &api;
}

class FfmpegFrameDecoder final : public FrameDecoder {
 public:
  FfmpegFrameDecoder(const Api& api, uint32_t channels) : api_(api), channels_(channels) {}
  ~FfmpegFrameDecoder() override {
    api_.frame_free(&frame_);
    api_.packet_free(&packet_);
    api_.free_context(&context_);
  }

  bool open(uint32_t sample_rate) {
    const AVCodec* codec = api_.find_decoder(AV_CODEC_ID_WMAPRO);
    context_ = api_.alloc_context(codec);
    packet_ = api_.packet_alloc();
    frame_ = api_.frame_alloc();
    if (context_ == nullptr || packet_ == nullptr || frame_ == nullptr) return false;
    const std::vector<uint8_t> extra = wmapro_extradata(channels_);
    context_->extradata = static_cast<uint8_t*>(api_.mallocz(extra.size() + AV_INPUT_BUFFER_PADDING_SIZE));
    if (context_->extradata == nullptr) return false;
    std::memcpy(context_->extradata, extra.data(), extra.size());
    context_->extradata_size = static_cast<int>(extra.size());
    context_->sample_rate = static_cast<int>(sample_rate);
    context_->block_align = static_cast<int>(kWmaProBlockAlign);
#ifdef LR_HAVE_CH_LAYOUT
    api_.layout_default(&context_->ch_layout, static_cast<int>(channels_));
#else
    context_->channels = static_cast<int>(channels_);
#endif
    return api_.open(context_, codec, nullptr) >= 0;
  }

  bool decode(std::span<const uint8_t> frame, uint32_t bits, XmaPcm& out) override {
    out = XmaPcm{};
    const std::vector<uint8_t> data = wmapro_packet(frame, bits, sequence_);
    if (data.empty() || api_.new_packet(packet_, static_cast<int>(data.size())) < 0) return false;
    std::memcpy(packet_->data, data.data(), data.size());
    sequence_ = (sequence_ + 1) & 0xF;
    bool ok = api_.send_packet(context_, packet_) >= 0;
    api_.packet_unref(packet_);
    while (ok) {
      const int r = api_.receive_frame(context_, frame_);
      if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
      if (r < 0 || frame_->format != AV_SAMPLE_FMT_FLTP) {
        ok = false;
        break;
      }
      // A frame trimmed by its own header is shorter; the rest stays silent.
      const uint32_t n = std::min<uint32_t>(static_cast<uint32_t>(frame_->nb_samples), kXmaFrameSamples);
      for (uint32_t c = 0; c < channels_; ++c)
        std::memcpy(out.samples[c].data(), frame_->extended_data[c], n * sizeof(float));
      api_.frame_unref(frame_);
    }
    api_.frame_unref(frame_);
    if (!ok) api_.flush(context_);
    return ok;
  }

 private:
  const Api& api_;
  const uint32_t channels_;
  AVCodecContext* context_ = nullptr;
  AVPacket* packet_ = nullptr;
  AVFrame* frame_ = nullptr;
  uint32_t sequence_ = 0;
};

class FfmpegBackend final : public DecoderBackend {
 public:
  explicit FfmpegBackend(const Api& api) : api_(api) {}
  std::unique_ptr<FrameDecoder> create(uint32_t sample_rate, uint32_t channels) override {
    if (channels < 1 || channels > 2) return nullptr;
    auto decoder = std::make_unique<FfmpegFrameDecoder>(api_, channels);
    if (!decoder->open(sample_rate)) return nullptr;
    return decoder;
  }

 private:
  const Api& api_;
};

}  // namespace

Result<std::unique_ptr<DecoderBackend>> make_ffmpeg_decoder_backend() {
  LR_TRY_ASSIGN(api, load_api());
  return std::unique_ptr<DecoderBackend>(std::make_unique<FfmpegBackend>(*api));
}

}  // namespace lr::audio

#else  // LR_HAVE_FFMPEG_HEADERS

namespace lr::audio {

Result<std::unique_ptr<DecoderBackend>> make_ffmpeg_decoder_backend() {
  return Error{ErrorCode::NotFound,
               "the game was built without the FFmpeg headers (install FFmpeg's development files and rebuild with "
               "\"legacyrecomp install\")",
               ""};
}

}  // namespace lr::audio

#endif
