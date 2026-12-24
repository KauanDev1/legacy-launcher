// SPDX-License-Identifier: MIT
// Game entry point. NOT part of a prebuilt library: the game template compiles this file together with the
// generated ppc_config.h / ppc_recomp_*.cpp / ppc_func_mapping.cpp and the generated import thunks, and links
// lr_runtime_core with --whole-archive so its LR_KERNEL / LR_KERNEL_STUB registrations are kept, then lr_vulkan
// (the Vulkan backend, runtime/gpu/vk/vk_backend.h).
//
// Usage: <game> --image <xex> [--data <dir>] [--user <dir>] [--headless] [--gpu vulkan|null] [--coverage]
//        [--strict-memory] [--trace-imports] [--trace-file <path>] [--trace-gpu] [--gpu-trace-file <path>]
//        [--exit-after-swaps <n>] [--screenshot-after <n> <png>] [--shader-cache-dir <dir>] [--dump-shaders]
//        [--watch-guest <addr>:<len>[:rw]]... [--press <swap>:<button>]...
//        [--answer <n>] [--remote <fifo>] [--audio sdl|null|off] [--audio-wav <wav>] [--volume <0-100>]
// --trace-imports logs every import call (runtime/kernel/trace.h) to --trace-file, or stderr without one; the
// launcher always passes --trace-file, which alone does nothing. --trace-gpu logs the GPU's PM4 packets, draws,
// swaps and per-second counters (runtime/gpu/gpu_system.h) to --gpu-trace-file, or stderr without one (capped at
// 64 MiB); the launcher always passes --gpu-trace-file, which alone does nothing too. Headless runs pace the vblank
// by swaps, window runs at 60 Hz of wall time, or the rate the player chose.
// Window runs take the picture settings and the performance display from graphics.toml (common/graphics.h, edited in the
// launcher; LEGACYRECOMP_GRAPHICS names another file); F3 shows or hides the display and F11 fills the screen, unless the
// player gave those keys something else to do. LR_DEADLOCK_SECONDS (default 10, 0 = off) sets the
// deadlock detector threshold (runtime/kernel/deadlock.h). --exit-after-swaps <n> (n > 0) ends the run with exit code
// 0 once the GPU has processed n swaps (KernelConfig::exit_after_swaps; the M3 integration test).
// --gpu picks the backend: vulkan (default; runtime/gpu/vk/vk_backend.h: an SDL window with SDL_WINDOW_VULKAN, or
// offscreen with --headless) or null (gpu/null_backend.h: renders nothing, needs no Vulkan; the unit tests use it).
// Without a usable Vulkan device the vulkan backend fails at start with exit 2 and a message naming the missing
// piece. LR_VULKAN_VALIDATION=1 enables VK_LAYER_KHRONOS_validation (when installed); its messages go to stderr.
// --screenshot-after <n> <png> (vulkan only) writes the frame of swap n to <png> (runtime/gpu/screenshot.h), prints
// "[gpu] screenshot after n swaps: <png>" and exits 0 (2 when the file cannot be written). Counts (--exit-after-swaps,
// --screenshot-after) are plain decimal digits: a sign, spaces or 0 are usage errors (exit 2).
// --shader-cache-dir <dir> keeps the translated shaders on disk (runtime/gpu/shader/disk_cache.h; the launcher passes
// <root>/work/shaders/runtime); without it they stay in memory. --dump-shaders (needs --shader-cache-dir) also writes
// the microcode disassembly next to each cache file (<name>.txt). Once the guest started the GPU, every exit path but
// the fault handler prints "[gpu] shaders: keys=N vs=N ps=N translated=N disk=N failed=N new_last_100_swaps=N" on
// stderr (lr::gpu::format_shader_summary, through lr::kernel::set_exit_report_hook).
// --watch-guest <addr>:<len>[:rw] (repeatable, up to 16; a diagnostic) logs "[watch] ..." lines on stderr naming the
// guest functions that write (with :rw, also read) guest [addr, addr + len) (runtime/write_watch.h); the accesses
// still happen, and the exit report adds a summary per range.
// In a window the keyboard is a controller for user 0 (runtime/kernel/input.h has the keys; a line on stderr lists
// them); losing the focus releases every key. --press <swap>:<button> (repeatable; a diagnostic) connects the same
// controller, headless too, and holds a button for 10 swaps from that swap on. --answer <n> (n >= 1; a diagnostic)
// presses the n-th button of every message box instead of showing it. --remote <fifo> (a diagnostic) connects the
// controller and obeys the lines written to a named pipe: "press <button> [swaps]", "mouse <dx> <dy>", "key <SDL scancode or
// mouse button> [ms]", "shot <png>" (the frame), "screen <png>" (what the window shows of it), "overlay" (F3),
// "frame <file> [n]" (the next n frames' draws and their state), "swaps" (count and time, for a frame rate), "quit".
// SIGTERM, SIGINT and SIGHUP (and closing the window) end the run in order with exit code 0: the GPU thread stops
// (any frame in flight finishes or, after 100 ms slices, is abandoned), the Vulkan backend waits for the device to be
// idle and destroys everything ("[gpu] vulkan: shut down"), then the process exits. The signals are blocked in every
// thread and taken by one watcher thread (sigwait). The orderly exit is bounded: a second signal, or 5 s, ends the
// process at once ("[game] shutdown timed out"). --gpu test-stall (tests only) hangs the GPU thread in its first swap.
// --audio picks the sound output: sdl (the default with a window; runtime/audio/sdl_output.h), null (the default
// with --headless: no device, the guest still mixes at real time) or off (the guest's sound callback never runs, so
// nothing is mixed or decoded). Without a usable audio device the game runs
// silent after one warning. --audio-wav <wav> (a diagnostic) also writes the final mix, 48 kHz 16-bit stereo, to a
// file; --volume <0-100> scales the mix (default 100). The exit report adds "[audio] ..." lines.
// --lan connects to the local network without a window (runtime/lan_play.h); with one the game always does.
// Exit codes: 0 ok (also: window closed by the user, SIGTERM/SIGINT/SIGHUP), 2 usage/load error (also: no usable
// Vulkan device), 3 unimplemented import, 4 fault, 5 guest fatal (lr::kernel::guest_fatal), 6 deadlock.

#include <SDL.h>
#include <pthread.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "ppc_config.h"
#include "ppc_context.h"
#include "common/graphics.h"
#include "runtime/audio/ffmpeg_decoder.h"
#include "runtime/audio/sdl_output.h"
#include "runtime/audio/xma_decoder.h"
#include "runtime/fault.h"
#include "runtime/func_table.h"
#include "runtime/gpu/gpu_system.h"
#include "runtime/gpu/vk/vk_backend.h"
#include "runtime/guest_memory.h"
#include "runtime/guest_menu.h"
#include "runtime/guest_thread.h"
#include "runtime/kernel/audio_driver.h"
#include "runtime/kernel/glue.h"
#include "runtime/kernel/input.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/online.h"
#include "runtime/kernel/registry.h"
#include "runtime/kernel/threads.h"
#include "runtime/kernel/trace.h"
#include "runtime/kernel/variables.h"
#include "runtime/host_stats.h"
#include "runtime/key_glyphs.h"
#include "runtime/loader.h"
#include "runtime/dialog.h"
#include "runtime/lan_play.h"
#include "runtime/overlay.h"
#include "runtime/text_dialog.h"
#include "runtime/text_entry.h"
#include "runtime/write_watch.h"
#include "runtime/xex_imports.h"

// Emitted by lr::pipeline::render_import_thunks.
extern const char* const lr_import_names[];
extern const size_t lr_import_count;

// title_hooks.cpp, linked into the game only: null in the test build.
extern "C" [[gnu::weak]] void lr_install_title_hooks(uint8_t* base);

namespace {

using namespace lr::runtime;

struct Options {
  std::string image;
  std::string data;  // --data: the extracted game (read-only mount); default: the image directory
  std::string user;  // --user: writable data (saves, cache)
  bool headless = false;
  bool lan = false;  // the local network without a window too
  bool coverage = false;
  bool strict_memory = false;  // uncommitted heap pages PROT_NONE (lr::kernel::KernelConfig::strict_memory)
  bool trace_imports = false;
  std::string trace_file;  // empty: stderr
  bool trace_gpu = false;
  std::string gpu_trace_file;  // empty: stderr
  uint64_t exit_after_swaps = 0;  // 0: run until the game ends
  std::string shader_cache_dir;    // empty: translated shaders in memory only
  bool dump_shaders = false;
  bool null_gpu = false;           // --gpu null: NullBackend instead of the Vulkan backend
  bool stall_gpu = false;          // --gpu test-stall (tests only): StallBackend
  uint64_t screenshot_after = 0;   // 0: no screenshot
  std::string screenshot_path;
  std::vector<WatchRange> watches;  // --watch-guest
  std::vector<lr::kernel::ScriptedPress> presses;  // --press
  std::string remote;   // --remote: empty: off
  uint64_t answer = 0;  // --answer: 1-based button of every message box; 0: ask the player (headless: the focus)
  std::string audio;        // --audio: "sdl", "null" or empty (sdl with a window, null headless)
  std::string audio_wav;    // --audio-wav: empty: off
  uint32_t volume = 100;    // --volume, percent
  int resolution = 0;  // --resolution-scale, as lines (common/graphics.h); 0: the player's setting (headless: 720)
};

int usage(const char* msg) {
  if (msg) std::fprintf(stderr, "error: %s\n", msg);
  std::fprintf(stderr,
               "usage: game --image <xex> [--data <dir>] [--user <dir>] [--headless] [--gpu vulkan|null] [--coverage] "
               "[--strict-memory] [--trace-imports] [--trace-file <path>] [--trace-gpu] [--gpu-trace-file <path>] "
               "[--exit-after-swaps <n>] [--screenshot-after <n> <png>] [--shader-cache-dir <dir>] "
               "[--dump-shaders] [--watch-guest <addr>:<len>[:rw]]... [--press <swap>:<button>]... [--answer <n>] [--remote <fifo>] "
               "[--audio sdl|null|off] [--audio-wav <wav>] [--volume <0-100>] [--resolution-scale 1|1.5|2|3] [--lan]\n");
  return kExitUsage;
}

// A positive count written as plain decimal digits only: no sign, no spaces, no 0x, no overflow, not 0.
std::optional<uint64_t> parse_count(const char* v) {
  if (v == nullptr || *v == 0) return std::nullopt;
  uint64_t n = 0;
  for (const char* p = v; *p != 0; ++p) {
    if (*p < '0' || *p > '9') return std::nullopt;
    const uint64_t digit = static_cast<uint64_t>(*p - '0');
    if (n > (UINT64_MAX - digit) / 10) return std::nullopt;
    n = n * 10 + digit;
  }
  if (n == 0) return std::nullopt;
  return n;
}

std::vector<char> read_file(const std::string& path, bool& ok) {
  std::ifstream f(path, std::ios::binary);
  ok = static_cast<bool>(f);
  if (!ok) return {};
  return std::vector<char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

bool is_xex2(const std::vector<char>& b) { return b.size() >= 4 && std::memcmp(b.data(), "XEX2", 4) == 0; }

// Ends the process now: flushes stdio and the import trace and skips static destructors. Every exit once a kernel
// thread may run (resolve_variable_imports starts the kernel worker for KeTimeStampBundle; guest threads later)
// goes through here, so no destructor tears the kernel down under a running thread.
[[noreturn]] void exit_now(int rc) {
  lr::kernel::flush_at_exit();  // the shader summary, stdio, the traces
  _exit(rc);
}

// The Vulkan backend, owned by the GpuSystem; shutdown_and_exit tears it down after the GPU thread stopped.
lr::gpu::vk::VkBackend* g_vk_backend = nullptr;
std::atomic<bool> g_stopping{false};  // shutdown_and_exit began
bool g_kernel_ready = false;  // init_kernel succeeded (set on the main thread before any watcher can run)

// SIGTERM, SIGINT and SIGHUP: blocked in every thread (block_exit_signals runs before the first thread starts) and
// taken by one watcher thread, which ends the run in order with exit code 0.
sigset_t exit_signals() {
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGTERM);
  sigaddset(&set, SIGINT);
  sigaddset(&set, SIGHUP);
  return set;
}

constexpr int kShutdownTimeoutSeconds = 5;

// The orderly exit's bound: another exit signal, or kShutdownTimeoutSeconds without the exit, ends the process at
// once with "[game] shutdown timed out" (a GPU thread stuck in the backend, a driver that never answers).
void start_shutdown_watchdog(int rc) {
  std::thread([rc] {
    const sigset_t set = exit_signals();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(kShutdownTimeoutSeconds);
    for (;;) {
      const auto left = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - std::chrono::steady_clock::now());
      if (left.count() <= 0) break;
      timespec ts{};
      ts.tv_sec = static_cast<time_t>(left.count() / 1'000'000'000);
      ts.tv_nsec = static_cast<long>(left.count() % 1'000'000'000);
      siginfo_t info{};
      if (sigtimedwait(&set, &info, &ts) > 0) break;  // a second exit signal
      if (errno != EINTR) break;                     // EAGAIN: the time is up
    }
    std::fprintf(stderr, "[game] shutdown timed out\n");
    exit_now(rc);
  }).detach();
}

// Orderly end (a signal, the window closed, the main guest thread returned): stops the GPU thread (a frame in
// flight finishes, or is abandoned: VkBackend::request_stop), waits for the Vulkan device to be idle and destroys
// every Vulkan object, then exit_now. Bounded by start_shutdown_watchdog. Never called on the GPU thread (it joins
// it). A second caller, while the first is tearing down, just waits for the exit.
[[noreturn]] void shutdown_and_exit(int rc) {
  static std::atomic<bool> started{false};
  if (started.exchange(true)) {
    for (;;) pause();
  }
  start_shutdown_watchdog(rc);
  g_stopping.store(true, std::memory_order_release);
  if (g_kernel_ready && lr::kernel::kernel().online().on()) lr::kernel::kernel().online().lan().leave();
  if (g_vk_backend != nullptr) g_vk_backend->request_stop();
  if (g_kernel_ready) lr::kernel::kernel().gpu().stop();
  if (g_vk_backend != nullptr) g_vk_backend->shutdown();
  exit_now(rc);
}

// --gpu test-stall (tests only): a backend whose first swap() never returns, so the GPU thread hangs mid-frame and the
// shutdown watchdog has to end the run. Prints "[gpu] test-stall: swap blocked" when it starts blocking.
class StallBackend final : public lr::gpu::Backend {
 public:
  void load_shader(lr::gpu::ShaderStage, uint32_t, uint32_t) override {}
  void draw(const lr::gpu::RegisterFile&, const lr::gpu::DrawInfo&, const lr::gpu::ActiveShaders&) override {}
  void resolve(const lr::gpu::RegisterFile&) override {}
  void swap(const lr::gpu::RegisterFile&, uint32_t, uint32_t, uint32_t) override {
    std::fprintf(stderr, "[gpu] test-stall: swap blocked\n");
    std::fflush(stderr);
    for (;;) std::this_thread::sleep_for(std::chrono::hours(1));
  }
  void wait_idle() override {}
};

void block_exit_signals() {
  const sigset_t set = exit_signals();
  pthread_sigmask(SIG_BLOCK, &set, nullptr);
}

void start_signal_watcher() {
  std::thread([] {
    const sigset_t set = exit_signals();
    int sig = 0;
    while (sigwait(&set, &sig) != 0) {
    }
    std::fprintf(stderr, "[game] signal %d: exiting\n", sig);
    shutdown_and_exit(kExitOk);
  }).detach();
}

// The performance display (runtime/overlay.h): measures twice a second and hands the renderer the drawing.
class PerformanceDisplay {
 public:
  void start(const lr::graphics::Overlay& overlay) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      overlay_ = overlay;
    }
    std::thread([this] { run(); }).detach();
  }
  void toggle() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      overlay_.show = !overlay_.show;
      changed_ = true;
    }
    wake_.notify_all();
  }

 private:
  void run() {
    HostStats host;
    bool drawn = false;
    for (;;) {
      lr::graphics::Overlay overlay;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait_for(lock, std::chrono::milliseconds(500), [&] { return changed_; });
        // Hidden: nothing to measure, and nothing to wake up for.
        while (!overlay_.show && !drawn) wake_.wait(lock);
        changed_ = false;
        overlay = overlay_;
      }
      if (g_stopping.load(std::memory_order_acquire)) return;
      if (!overlay.show) {
        g_vk_backend->set_overlay({});
        drawn = false;
        continue;
      }
      Stats stats = host.sample(lr::kernel::kernel().gpu().swaps());
      if (!drawn) {  // it has been a while: a first half second to measure
        drawn = true;
        continue;
      }
      const auto screen = g_vk_backend->screen_info();
      stats.gpu_name = g_vk_backend->device_name();
      stats.vram_bytes = screen.video_memory;
      stats.width = screen.frame_width;
      stats.height = screen.frame_height;
      OverlayImage image = render_overlay(overlay_lines(overlay, stats), overlay_scale(screen.window_height));
      g_vk_backend->set_overlay({image.width, image.height, std::move(image.rgba)});
    }
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  lr::graphics::Overlay overlay_;
  bool changed_ = false;
};
PerformanceDisplay g_display;
bool g_display_on = false;  // started

// What --remote types, for the main thread: SDL's own queue does not take text on every version.
struct TypedEvents {
  std::mutex mutex;
  std::deque<SDL_Event> events;
  std::optional<SDL_Event> next() {
    std::lock_guard<std::mutex> lock(mutex);
    if (events.empty()) return std::nullopt;
    const SDL_Event ev = events.front();
    events.pop_front();
    return ev;
  }
};
TypedEvents g_typed;

// --remote: obeys the lines of the named pipe `path` until the process ends. A writer closing the pipe ends nothing:
// it is opened again for the next one.
void start_remote(const std::string& path) {
  lr::kernel::kernel().input().connect();
  std::thread([path] {
    for (;;) {
      std::ifstream in(path);
      if (!in) {
        std::fprintf(stderr, "error: --remote cannot open %s\n", path.c_str());
        return;
      }
      for (std::string line; std::getline(in, line);) {
        std::istringstream words(line);
        std::string verb, arg;
        words >> verb >> arg;
        if (verb == "press") {
          uint64_t swaps = lr::kernel::kPressSwaps;
          words >> swaps;
          if (const auto e = lr::kernel::pad_element_by_name(arg)) {
            lr::kernel::kernel().input().press_next(*e, words.fail() ? lr::kernel::kPressSwaps : swaps);
            continue;
          }
        } else if (verb == "shot" && !arg.empty() && g_vk_backend != nullptr) {
          g_vk_backend->request_shot(arg);
          continue;
        } else if (verb == "screen" && !arg.empty() && g_vk_backend != nullptr) {
          g_vk_backend->request_screen_shot(arg);
          continue;
        } else if (verb == "overlay" && g_display_on) {
          g_display.toggle();
          continue;
        } else if (verb == "mouse") {
          int dy = 0;
          words >> dy;
          lr::kernel::kernel().input().mouse_move(std::atoi(arg.c_str()), dy);
          continue;
        } else if (verb == "point" || verb == "button") {  // as the window gets them: point <x> <y>, button <0|1>
          static std::atomic<int> x{0}, y{0};
          SDL_Event ev{};
          if (verb == "point") {
            int to = 0;
            words >> to;
            x = std::atoi(arg.c_str());
            y = to;
            ev.type = SDL_MOUSEMOTION;
            ev.motion.x = x;
            ev.motion.y = y;
          } else {
            const bool down = arg == "1";
            ev.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
            ev.button.button = SDL_BUTTON_LEFT;
            ev.button.x = x;
            ev.button.y = y;
          }
          SDL_PushEvent(&ev);
          continue;
        } else if (verb == "pad") {  // pad <x> <y>: a gamepad with its left stick there and nothing pressed
          int y = 0;
          words >> y;
          lr::kernel::PadState pad;
          pad.lx = static_cast<int16_t>(std::atoi(arg.c_str()));
          pad.ly = static_cast<int16_t>(y);
          lr::kernel::kernel().input().gamepad(pad);
          continue;
        } else if (verb == "key" && !arg.empty()) {
          const auto k = static_cast<uint32_t>(std::strtoul(arg.c_str(), nullptr, 0));
          int ms = 80;
          if (int given = 0; words >> given) ms = given;
          lr::kernel::kernel().input().key(k, true);
          std::this_thread::sleep_for(std::chrono::milliseconds(ms));
          lr::kernel::kernel().input().key(k, false);
          continue;
        } else if (verb == "text" || verb == "type") {  // as the window gets them: text <characters>, type <scancode>
          SDL_Event ev{};
          if (verb == "text") {
            ev.type = SDL_TEXTINPUT;
            std::snprintf(ev.text.text, sizeof ev.text.text, "%s", line.substr(std::min(line.size(), size_t{5})).c_str());
          } else {
            ev.type = SDL_KEYDOWN;
            ev.key.keysym.scancode = static_cast<SDL_Scancode>(std::atoi(arg.c_str()));
          }
          std::lock_guard<std::mutex> lock(g_typed.mutex);
          g_typed.events.push_back(ev);
          continue;
        } else if (verb == "frame" && !arg.empty()) {
          uint32_t frames = 1;
          if (uint32_t given = 0; words >> given) frames = given;
          lr::kernel::kernel().gpu().request_frame_log(arg, frames);
          continue;
        } else if (verb == "swaps") {
          const auto now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
          std::fprintf(stderr, "[game] remote: swaps %llu at %.3f\n",
                       static_cast<unsigned long long>(lr::kernel::kernel().gpu().swaps()), now);
          continue;
        } else if (verb == "quit") {
          shutdown_and_exit(kExitOk);
        }
        std::fprintf(stderr, "[game] remote: cannot do \"%s\"\n", line.c_str());
      }
    }
  }).detach();
}

// LR_VULKAN_VALIDATION=1: the Khronos validation layer (when installed).
bool vulkan_validation() {
  const char* v = std::getenv("LR_VULKAN_VALIDATION");
  return v != nullptr && std::strcmp(v, "1") == 0;
}

// The exit report (lr::kernel::set_exit_report_hook): the shader summary, once the guest started the GPU.
void print_shader_summary() {
  lr::gpu::GpuSystem& gpu = lr::kernel::kernel().gpu();
  if (!gpu.started()) return;
  std::fprintf(stderr, "%s\n", lr::gpu::format_shader_summary(gpu.shader_stats()).c_str());
  std::fflush(stderr);
}

// Completes the --audio-wav file and prints the render driver's and the XMA decoder's summaries.
void print_audio_summary() {
  const std::string line = lr::kernel::kernel().audio().finish();
  if (!line.empty()) std::fprintf(stderr, "%s\n", line.c_str());
  const lr::audio::XmaStats x = lr::kernel::kernel().xma().stats();
  if (x.kicks != 0)
    std::fprintf(stderr,
                 "[audio] xma: peak_contexts=%llu kicks=%llu frames=%llu failed=%llu corrupt=%llu loops=%llu "
                 "unsupported_writes=%llu busy_ms=%.1f\n",
                 static_cast<unsigned long long>(x.peak_contexts), static_cast<unsigned long long>(x.kicks),
                 static_cast<unsigned long long>(x.frames), static_cast<unsigned long long>(x.failed),
                 static_cast<unsigned long long>(x.corrupt), static_cast<unsigned long long>(x.loops),
                 static_cast<unsigned long long>(x.unsupported_writes), static_cast<double>(x.busy_us) / 1000.0);
  std::fflush(stderr);
}

// The exit report: the shader and audio summaries and the --watch-guest summary (runtime/write_watch.h).
void print_exit_reports() {
  print_shader_summary();
  print_audio_summary();
  write_watch_report();
}

// LR_DEADLOCK_SECONDS: the detector threshold (tests use 1). Unset or not a number: 10; 0 disables the detector.
uint32_t deadlock_seconds() {
  const char* v = std::getenv("LR_DEADLOCK_SECONDS");
  if (v == nullptr) return 10;
  char* end = nullptr;
  const unsigned long n = std::strtoul(v, &end, 10);
  return (end == v || *end != 0 || n > 86400) ? 10 : static_cast<uint32_t>(n);
}

// Function rows come from the generated thunks; with --image <xex>, the XEX's variable imports (type-0 records
// without a thunk) are added as `variable` rows: implemented when a kernel variable is registered for them.
int print_coverage(const std::string& image) {
  using lr::kernel::ImportState;
  std::vector<lr::runtime::ImportRecord> variables;
  if (!image.empty()) {
    bool ok = false;
    const std::vector<char> bytes = read_file(image, ok);
    if (!ok) {
      std::fprintf(stderr, "error: cannot read %s\n", image.c_str());
      return kExitUsage;
    }
    if (is_xex2(bytes)) {  // other images (the test ELF) have no import records
      auto list = list_imports(std::as_bytes(std::span(bytes)));
      if (!list) {
        std::fprintf(stderr, "error: cannot list the imports of %s: %s\n", image.c_str(), list.error().message.c_str());
        return kExitUsage;
      }
      for (auto& r : list.value())
        if (r.thunk == 0) variables.push_back(std::move(r));
    }
  }
  // Spec section 5.3: functions and variables are counted separately ("N funções + M variáveis").
  struct Counts {
    size_t implemented = 0, stub = 0, missing = 0;
    const char* add(ImportState s) {
      switch (s) {
        case ImportState::Implemented:
          ++implemented;
          return "implemented";
        case ImportState::Stub:
          ++stub;
          return "stub";
        case ImportState::Missing:
          break;
      }
      ++missing;
      return "missing";
    }
  } functions, vars;
  std::printf("| Import | Kind | Status |\n|---|---|---|\n");
  for (size_t i = 0; i < lr_import_count; ++i) {
    const char* status = functions.add(lr::kernel::find_import(lr_import_names[i]).state);
    // Only function imports get thunks (XenonRecomp creates no symbol for variable imports).
    std::printf("| %s | function | %s |\n", lr_import_names[i], status);
  }
  for (const auto& v : variables) {
    char ordinal[8];
    std::snprintf(ordinal, sizeof ordinal, "0x%04X", static_cast<unsigned>(v.ordinal));
    const std::string name = v.name.empty() ? v.library + "@" + ordinal : v.name;
    const char* status = vars.add(v.name.empty() ? ImportState::Missing : lr::kernel::variable_state(v.name));
    std::printf("| %s | variable | %s |\n", name.c_str(), status);
  }
  std::printf("\nFunctions: implemented %zu, stub %zu, missing %zu / %zu\n", functions.implemented, functions.stub,
              functions.missing, lr_import_count);
  std::printf("Variables: implemented %zu, stub %zu, missing %zu / %zu\n", vars.implemented, vars.stub, vars.missing,
              variables.size());
  return 0;
}

// --- Guest-call glue (lr::kernel::call_guest): the prebuilt kernel cannot build a PPCContext, this TU can. ---
// The PPCContext is built here, in the TU compiled with the game's real generated ppc_config.h, so its layout
// always matches the recompiled code. Every guest thread (the main one included) starts through this glue too
// (lr::kernel::call_guest_on_frame with its own stack top and KPCR).
uint8_t* g_guest_base = nullptr;  // set in main() before set_guest_glue

// Restores the host FP control word on scope exit (also when the callee unwinds), so the caller's cached
// ctx.fpscr.csr still matches the hardware after a callback changed rounding or flush mode.
struct HostFpGuard {
  PPCFPSCRRegister fp{};
  uint32_t saved = fp.getcsr();
  ~HostFpGuard() { fp.setcsr(saved); }
};

uint64_t glue_call(uint8_t* base, uint32_t fn, const uint64_t* args, int nargs, uint32_t r1, uint32_t r13) {
  const HostFpGuard fp_guard;
  PPCContext ctx{};
  ctx.r1.u64 = r1;
  ctx.r13.u64 = r13;
  // fpscr caches the host MXCSR: start from the real one (all SSE exceptions masked). A zeroed cache would make the
  // first enableFlushMode() write MXCSR = FTZ|DAZ with every exception unmasked, and the next inexact result
  // would raise SIGFPE.
  ctx.fpscr.loadFromHost();
  PPCRegister* const gpr[8] = {&ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8, &ctx.r9, &ctx.r10};
  for (int i = 0; i < nargs && i < 8; ++i) gpr[i]->u64 = args[i];
  PPCFunc* const target = PPC_LOOKUP_FUNC(base, fn);
  target(ctx, base);
  return ctx.r3.u64;
}

// Range and alignment first: the function table is only read for addresses inside the code range.
bool glue_has_function(uint32_t fn) {
  if (fn < PPC_CODE_BASE || fn >= PPC_CODE_BASE + PPC_CODE_SIZE || fn % 4 != 0) return false;
  PPCFunc* const target = PPC_LOOKUP_FUNC(g_guest_base, fn);
  return target != nullptr;
}

// The game window (SDL_WINDOW_VULKAN for the Vulkan backend), or nullptr after printing why. SDL's own signal
// handlers stay off: the exit signals belong to the watcher thread.
SDL_Window* create_window(bool vulkan, bool fullscreen) {
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
  // The launcher's application id, whose menu entry gives the window its icon on Wayland.
  for (const char* name : {"SDL_APP_ID", "SDL_VIDEO_WAYLAND_WMCLASS", "SDL_VIDEO_X11_WMCLASS"})
    setenv(name, "legacyrecomp", 0);
  if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    std::fprintf(stderr, "error: SDL_Init failed: %s (use --headless to run without a window)\n", SDL_GetError());
    return nullptr;
  }
  const Uint32 flags = SDL_WINDOW_RESIZABLE | (vulkan ? SDL_WINDOW_VULKAN : 0) |
                       (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
  SDL_Window* win = SDL_CreateWindow("LegacyRecomp", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720, flags);
  if (!win) {
    std::fprintf(stderr, "error: SDL_CreateWindow failed: %s (use --headless to run without a window)\n", SDL_GetError());
    SDL_Quit();
    return nullptr;
  }
  // The icon chosen in the launcher (a BMP it wrote).
  if (const char* icon = std::getenv("LEGACYRECOMP_ICON"); icon && *icon)
    if (SDL_Surface* s = SDL_LoadBMP(icon)) {
      SDL_SetWindowIcon(win, s);
      SDL_FreeSurface(s);
    }
  return win;
}

// Message boxes and lines of text: a guest thread asks and waits; the main thread shows the box (runtime/dialog.h) or the
// keyboard (runtime/text_entry.h) over the game's picture and goes on attending the window. What the picture cannot show
// (another script, no Vulkan, a guest that stopped drawing) is a window of its own.
class MessageBoxes {
  // Whichever is open.
  template <typename F>
  auto shown(F f) { return entry_ ? f(*entry_) : f(*dialog_); }

 public:
  // On a guest thread.
  std::optional<uint32_t> ask(const lr::kernel::MessageBox& box) {
    std::lock_guard<std::mutex> one_at_a_time(asking_);
    std::unique_lock<std::mutex> lock(mutex_);
    box_ = &box;
    answered_.wait(lock, [&] { return box_ == nullptr; });
    return answer_;
  }
  std::optional<std::string> ask(const lr::kernel::TextPrompt& prompt) {
    std::lock_guard<std::mutex> one_at_a_time(asking_);
    std::unique_lock<std::mutex> lock(mutex_);
    prompt_ = &prompt;
    answered_.wait(lock, [&] { return prompt_ == nullptr; });
    return typed_;
  }

  // The rest on the main thread. True while a box is open: the mouse is for it.
  bool open() const { return dialog_ || entry_; }
  // The real keyboard writes the line of text. True when the event was for it.
  bool keyboard(const SDL_Event& ev) {
    if (!entry_) return false;
    if (ev.type == SDL_TEXTINPUT) {
      entry_->type(ev.text.text);
      return true;
    }
    if (ev.type != SDL_KEYDOWN) return false;  // a key let go is the controller's too
    using lr::controls::PadElement;
    switch (ev.key.keysym.scancode) {
      case SDL_SCANCODE_BACKSPACE: entry_->erase(); break;
      case SDL_SCANCODE_UP: entry_->press(PadElement::DpadUp); break;
      case SDL_SCANCODE_DOWN: entry_->press(PadElement::DpadDown); break;
      case SDL_SCANCODE_LEFT: entry_->press(PadElement::DpadLeft); break;
      case SDL_SCANCODE_RIGHT: entry_->press(PadElement::DpadRight); break;
      // Not repeated: the one that opened this may still be held.
      case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER:
        if (ev.key.repeat == 0 && entry_->accept()) finish();
        break;
      case SDL_SCANCODE_ESCAPE:
        if (ev.key.repeat == 0 && entry_->cancel()) finish();
        break;
      case SDL_SCANCODE_F3: case SDL_SCANCODE_F11: return false;  // the window's
      default: break;
    }
    return true;
  }
  void mouse(SDL_Window* window, const SDL_Event& ev) {
    if (!open()) return;
    const bool click = ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT;
    if (!click && ev.type != SDL_MOUSEMOTION) return;
    int w = 0, h = 0;  // where the mouse is counted, and the picture's pixels: not the same on a scaled desktop
    SDL_GetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0) return;
    const int x = ev.type == SDL_MOUSEMOTION ? ev.motion.x : ev.button.x, y = ev.type == SDL_MOUSEMOTION ? ev.motion.y : ev.button.y;
    if (shown([&](auto& d) {
          return d.mouse(view_, width_, height_, static_cast<int>(int64_t{x} * width_ / w), static_cast<int>(int64_t{y} * height_ / h), click);
        }))
      finish();
  }
  // Once per event loop turn. True when a box has just opened.
  bool update(SDL_Window* window) {
    bool opened = false;
    if (!open()) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        asked_ = box_;  // stays until it is answered
        asked_text_ = prompt_;
      }
      if (asked_ == nullptr && asked_text_ == nullptr) return false;
      opened = true;
      if (g_vk_backend != nullptr) {
        if (asked_ != nullptr) dialog_ = Dialog::open(*asked_);
        else entry_ = TextEntry::open(*asked_text_);
      }
      if (!open()) {
        if (asked_ != nullptr && asked_->ours) {  // the game did not ask: it is not worth a window over it
          answer(std::optional<uint32_t>());
          return false;
        }
        answer_in_window(window);
        return true;
      }
      if (entry_) SDL_StartTextInput();
      drawn_ = false;
      swaps_ = gpu_swaps();
      opened_ = since_ = std::chrono::steady_clock::now();
      input().divert(true);
    }
    while (const auto e = input().next_diverted())
      if (shown([&](auto& d) { return d.press(*e); })) {
        finish();
        return opened;
      }
    // Nobody sees a dialog on a picture that does not change.
    if (const uint64_t now = gpu_swaps(); now != swaps_) {
      swaps_ = now;
      since_ = std::chrono::steady_clock::now();
    } else if ((asked_ == nullptr || !asked_->ours) && std::chrono::steady_clock::now() - since_ > std::chrono::seconds(3)) {
      close();
      answer_in_window(window);
      return opened;
    }
    if (asked_ != nullptr && asked_->seconds != 0 && std::chrono::steady_clock::now() - opened_ > std::chrono::seconds(asked_->seconds)) {
      close();
      answer(std::optional<uint32_t>());
      return opened;
    }
    const auto screen = g_vk_backend->screen_info();
    const uint32_t revision = shown([](auto& d) { return d.revision(); });
    if (!drawn_ || revision_ != revision || width_ != screen.window_width || height_ != screen.window_height) {
      drawn_ = true;
      revision_ = revision;
      width_ = screen.window_width;
      height_ = screen.window_height;
      view_ = shown([&](auto& d) { return d.render(width_, height_); });
      g_vk_backend->set_dialog({view_.image.width, view_.image.height, view_.image.rgba, true});
    }
    return opened;
  }

 private:
  static lr::kernel::Input& input() { return lr::kernel::kernel().input(); }
  static uint64_t gpu_swaps() { return lr::kernel::kernel().gpu().swaps(); }
  void answer(std::optional<uint32_t> a) {
    std::lock_guard<std::mutex> lock(mutex_);
    answer_ = a;
    box_ = nullptr;
    answered_.notify_all();
  }
  void answer(std::optional<std::string> typed) {
    std::lock_guard<std::mutex> lock(mutex_);
    typed_ = std::move(typed);
    prompt_ = nullptr;
    answered_.notify_all();
  }
  void close() {
    g_vk_backend->set_dialog({});
    dialog_.reset();
    entry_.reset();
    input().divert(false);
  }
  void finish() {
    if (entry_) {
      auto typed = entry_->answer();
      close();
      answer(std::move(typed));
    } else {
      const std::optional<uint32_t> button = dialog_->answer();
      close();
      answer(button);
    }
  }
  void answer_in_window(SDL_Window* window) {
    if (asked_ != nullptr) return answer(show_window(window, *asked_));
    const lr::kernel::TextPrompt& p = *asked_text_;
    auto typed = lr::runtime::ask_text(p.title.empty() ? "LegacyRecomp" : p.title, p.description, p.text);
    if (typed) return answer(std::move(typed.value()));
    std::fprintf(stderr, "warning: %s: \"%s\" kept\n", typed.error().message.c_str(), p.text.c_str());
    answer(std::optional<std::string>(p.text));
  }
  static std::optional<uint32_t> show_window(SDL_Window* window, const lr::kernel::MessageBox& box) {
    std::vector<SDL_MessageBoxButtonData> buttons;
    for (size_t i = 0; i < box.buttons.size(); ++i)
      buttons.push_back({i == box.focus ? Uint32{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT} : Uint32{0},
                         static_cast<int>(i), box.buttons[i].c_str()});
    if (buttons.empty()) buttons.push_back({SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "OK"});
    const SDL_MessageBoxData data{SDL_MESSAGEBOX_INFORMATION, window, box.title.c_str(), box.text.c_str(),
                                  static_cast<int>(buttons.size()), buttons.data(), nullptr};
    int pressed = -1;
    if (SDL_ShowMessageBox(&data, &pressed) != 0) {
      std::fprintf(stderr, "warning: cannot show the message box (%s): button %u pressed\n", SDL_GetError(), box.focus);
      return box.focus;
    }
    if (pressed < 0) return std::nullopt;
    return static_cast<uint32_t>(pressed);
  }

  std::mutex asking_, mutex_;
  std::condition_variable answered_;
  const lr::kernel::MessageBox* box_ = nullptr;
  std::optional<uint32_t> answer_;
  const lr::kernel::TextPrompt* prompt_ = nullptr;
  std::optional<std::string> typed_;
  // The main thread's.
  std::optional<Dialog> dialog_;
  std::optional<lr::runtime::TextEntry> entry_;
  const lr::kernel::MessageBox* asked_ = nullptr;
  const lr::kernel::TextPrompt* asked_text_ = nullptr;
  Dialog::View view_;
  bool drawn_ = false;
  uint32_t revision_ = 0, width_ = 0, height_ = 0;  // of view_
  uint64_t swaps_ = 0;
  std::chrono::steady_clock::time_point since_;  // the picture last changed
  std::chrono::steady_clock::time_point opened_;
};

// What the gamepad in use has printed on it, for the hints.
std::atomic<lr::controls::PadStyle> g_pad_style{lr::controls::PadStyle::Xbox};

lr::controls::PadStyle pad_style(SDL_GameController* pad) {
  switch (SDL_GameControllerGetType(pad)) {
    case SDL_CONTROLLER_TYPE_XBOX360:
    case SDL_CONTROLLER_TYPE_XBOXONE:
    case SDL_CONTROLLER_TYPE_VIRTUAL: return lr::controls::PadStyle::Xbox;
    case SDL_CONTROLLER_TYPE_PS3:
    case SDL_CONTROLLER_TYPE_PS4:
    case SDL_CONTROLLER_TYPE_PS5: return lr::controls::PadStyle::PlayStation;
    default: return lr::controls::PadStyle::Generic;
  }
}

// The letter or sign the keyboard's layout has on a key, when it is one we can draw.
std::string key_on_layout(uint32_t key) {
  if (key > 56) return {};
  const std::string name = SDL_GetKeyName(SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(key)));
  return name.size() == 1 && name[0] > ' ' && name[0] < 127 ? name : std::string();
}

// The host's keyboard, mouse and gamepads, turned into the guest's controller (runtime/kernel/input.h). Main thread.
class HostInput {
 public:
  explicit HostInput(SDL_Window* window) : window_(window), controls_(input().controls()) {
    // Gamepads SDL does not know, as set up in the launcher.
    for (const auto& [guid, mapping] : controls_.mappings) SDL_GameControllerAddMapping(mapping.c_str());
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
      std::fprintf(stderr, "warning: no gamepad support: %s\n", SDL_GetError());
    input().set_rumble_handler([this](uint16_t left, uint16_t right) {
      rumble_ = uint32_t{left} << 16 | right;
      rumble_changed_ = true;
    });
  }

  // `dialog`: one of our own is open, and the mouse is for it.
  void event(const SDL_Event& ev, bool dialog) {
    switch (ev.type) {
      case SDL_KEYDOWN:
      case SDL_KEYUP:
        if (own_key(ev.key)) break;
        input().key(static_cast<uint32_t>(ev.key.keysym.scancode), ev.type == SDL_KEYDOWN);
        break;
      case SDL_MOUSEBUTTONDOWN:
        away_ = false;
        if (!captured_) point(ev.button.x, ev.button.y, dialog);
        // The click that takes the mouse is not one in the game.
        if (!dialog && (captured_ || !wants_mouse())) input().key(mouse_key(ev.button.button), true);
        break;
      case SDL_MOUSEBUTTONUP:
        input().key(mouse_key(ev.button.button), false);
        break;
      case SDL_MOUSEMOTION:
        if (captured_) input().mouse_move(ev.motion.xrel, ev.motion.yrel);
        else point(ev.motion.x, ev.motion.y, dialog);
        break;
      case SDL_MOUSEWHEEL:
        if (!dialog && ev.wheel.y != 0 && (captured_ || !wants_mouse())) input().wheel(ev.wheel.y > 0);
        break;
      case SDL_WINDOWEVENT:
        if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
          away_ = true;
          capture(false);
          input().release_all();
        } else if (ev.window.event == SDL_WINDOWEVENT_LEAVE) {
          inside_ = false;
        } else if (ev.window.event == SDL_WINDOWEVENT_ENTER) {
          inside_ = true;
        }
        break;
      case SDL_CONTROLLERDEVICEADDED:
        if (pad_ == nullptr && (pad_ = SDL_GameControllerOpen(ev.cdevice.which)) != nullptr)
        {
          g_pad_style = pad_style(pad_);
          std::fprintf(stderr, "[game] gamepad: %s\n", SDL_GameControllerName(pad_));
        }
        break;
      case SDL_CONTROLLERDEVICEREMOVED:
        if (pad_ != nullptr && ev.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad_))) {
          SDL_GameControllerClose(pad_);
          pad_ = nullptr;
          input().gamepad({});
        }
        break;
      default:
        break;
    }
  }

  // Once per event loop turn: whose the mouse is, the pointer, the gamepad's sticks and buttons as they are now, and its motors.
  void update(bool dialog) {
    update_mouse(dialog);
    if (pad_ == nullptr) return;
    auto button = [&](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(pad_, b) != 0; };
    auto axis = [&](SDL_GameControllerAxis a) { return SDL_GameControllerGetAxis(pad_, a); };
    auto up = [&](SDL_GameControllerAxis a) { return static_cast<int16_t>(-1 - axis(a)); };  // SDL's y grows downwards
    lr::kernel::PhysicalPad p;
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b)
      if (button(static_cast<SDL_GameControllerButton>(b))) p.buttons |= 1u << b;
    p.left_trigger = static_cast<uint8_t>(axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) >> 7);
    p.right_trigger = static_cast<uint8_t>(axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) >> 7);
    p.lx = axis(SDL_CONTROLLER_AXIS_LEFTX);
    p.ly = up(SDL_CONTROLLER_AXIS_LEFTY);
    p.rx = axis(SDL_CONTROLLER_AXIS_RIGHTX);
    p.ry = up(SDL_CONTROLLER_AXIS_RIGHTY);
    input().gamepad(lr::kernel::map_gamepad(p, controls_));
    if (rumble_changed_.exchange(false)) {
      const uint32_t r = rumble_;
      constexpr Uint32 kUntilChanged = 10'000;  // milliseconds; the guest sets 0 to stop
      SDL_GameControllerRumble(pad_, static_cast<Uint16>(r >> 16), static_cast<Uint16>(r), kUntilChanged);
    }
  }

  void release_mouse() { capture(false); }

 private:
  // The game has it while the player walks around, and in the menus that have a pointer of their own.
  bool wants_mouse() const { return input().in_world() || input().screen() == lr::kernel::PadScreen::Pointer; }

  void update_mouse(bool dialog) {
    // A menu that opens is not known at once for one with a pointer: a moment decides, or the mouse would come and go.
    constexpr auto kSettled = std::chrono::milliseconds(100);
    const auto now = std::chrono::steady_clock::now();
    const bool want = !dialog && !away_ && wants_mouse();
    if (want == captured_) changed_ = now;
    else if (dialog || now - changed_ > kSettled) capture(want);

    // Ours is drawn on the picture, so it is there once there is one; the system's is for the time before.
    lr::gpu::vk::PointerAt at;
    if (g_vk_backend != nullptr) {
      const auto screen = g_vk_backend->screen_info();
      int w = 0, h = 0;
      SDL_GetWindowSize(window_, &w, &h);
      if (!placed_ && w > 0 && h > 0) {  // before it first moves
        placed_ = true;
        x_ = w / 2;
        y_ = h / 2;
      }
      if (screen.frame_width != 0 && w > 0 && h > 0) {
        at.shown = !captured_ && !want && inside_ && input().keyboard_active();
        at.x = static_cast<int32_t>(int64_t{x_} * screen.window_width / w);
        at.y = static_cast<int32_t>(int64_t{y_} * screen.window_height / h);
        if (std::exchange(system_cursor_, false)) SDL_ShowCursor(SDL_DISABLE);
      }
      if (at != shown_) g_vk_backend->set_pointer(at);
      shown_ = at;
    }
  }

  // The mouse is at this place of the window.
  void point(int x, int y, bool dialog) {
    x_ = x;
    y_ = y;
    placed_ = inside_ = true;
    if (dialog || g_vk_backend == nullptr) return;
    int w = 0, h = 0;
    SDL_GetWindowSize(window_, &w, &h);
    const auto s = g_vk_backend->screen_info();
    if (w <= 0 || h <= 0 || s.frame_width == 0) return;
    const lr::gpu::vk::Fitted p = lr::gpu::vk::fit_picture(s.frame_width, s.frame_height, s.window_width, s.window_height);
    const float px = static_cast<float>(x) * static_cast<float>(s.window_width) / static_cast<float>(w) - static_cast<float>(p.x);
    const float py = static_cast<float>(y) * static_cast<float>(s.window_height) / static_cast<float>(h) - static_cast<float>(p.y);
    input().menu_point(px * static_cast<float>(lr::runtime::kMenuWidth) / static_cast<float>(p.width),
                       py * static_cast<float>(lr::runtime::kMenuHeight) / static_cast<float>(p.height));
  }

  void capture(bool on) {
    if (on == captured_ || (on && SDL_SetRelativeMouseMode(SDL_TRUE) != 0)) return;
    if (!on) {
      SDL_SetRelativeMouseMode(SDL_FALSE);
      for (uint32_t b = lr::controls::kMouseLeft; b <= lr::controls::kMouseForward; ++b) input().key(b, false);
    }
    captured_ = on;
  }

  // The keys that are ours unless the player uses them in the game.
  bool own_key(const SDL_KeyboardEvent& key) {
    const SDL_Scancode code = key.keysym.scancode;
    if ((code != SDL_SCANCODE_F2 && code != SDL_SCANCODE_F3 && code != SDL_SCANCODE_F11) || controls_.action_of(static_cast<uint32_t>(code))) return false;
    if (key.type != SDL_KEYDOWN || key.repeat != 0) return true;
    if (code == SDL_SCANCODE_F2) {
      if (const auto& players = lr::kernel::kernel().players_handler()) players();
    } else if (code == SDL_SCANCODE_F3) {
      if (g_display_on) g_display.toggle();
    } else {
      const bool full = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP;
      SDL_SetWindowFullscreen(window_, full ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
    }
    return true;
  }
  static lr::kernel::Input& input() { return lr::kernel::kernel().input(); }
  static uint32_t mouse_key(uint8_t button) {
    switch (button) {
      case SDL_BUTTON_LEFT: return lr::controls::kMouseLeft;
      case SDL_BUTTON_RIGHT: return lr::controls::kMouseRight;
      case SDL_BUTTON_X1: return lr::controls::kMouseBack;
      case SDL_BUTTON_X2: return lr::controls::kMouseForward;
      default: return lr::controls::kMouseMiddle;
    }
  }
  static_assert(static_cast<int>(lr::controls::PadInput::Touchpad) == SDL_CONTROLLER_BUTTON_TOUCHPAD);

  SDL_Window* window_;
  const lr::controls::Controls controls_;  // as the game started
  SDL_GameController* pad_ = nullptr;
  bool captured_ = false;
  bool away_ = false;      // the window lost the focus: the game gets the mouse back with a click
  bool inside_ = true, placed_ = false, system_cursor_ = true;
  int x_ = 0, y_ = 0;  // where the mouse is while it is free, in the window's coordinates
  lr::gpu::vk::PointerAt shown_;
  std::chrono::steady_clock::time_point changed_ = std::chrono::steady_clock::now();  // since when the mouse should change hands
  std::atomic<uint32_t> rumble_{0};
  std::atomic<bool> rumble_changed_{false};
};

// Runs the main guest thread (waited for on a helper thread) and keeps the SDL window alive on the main thread.
int run_with_window(SDL_Window* window, MessageBoxes& boxes, uint32_t entry, uint32_t stack_size) {
  std::atomic<bool> done{false};
  std::atomic<int> rc{0};
  std::thread runner([&] {
    rc = lr::kernel::run_main_thread(entry, stack_size);
    done = true;
  });
  bool closed = false;
  HostInput host(window);
  while (!done && !closed) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      // Alt+F4 here too: a desktop only acts on it while the window lets it have the keys.
      const bool alt_f4 = ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_F4 && (ev.key.keysym.mod & KMOD_ALT) != 0;
      closed = closed || ev.type == SDL_QUIT || alt_f4;
      const bool of_mouse = ev.type == SDL_MOUSEMOTION || ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP;
      if (!boxes.keyboard(ev)) host.event(ev, boxes.open());
      if (of_mouse && boxes.open()) boxes.mouse(window, ev);
    }
    while (const auto typed = g_typed.next()) boxes.keyboard(*typed);
    host.update(boxes.open());
    if (boxes.update(window)) host.release_mouse();
    SDL_WaitEventTimeout(nullptr, 5);  // until input: the mouse's motion must reach the next frame
  }
  if (closed && !done) {
    std::fprintf(stderr, "[game] the window was closed\n");
    // The user closed the window while the guest is still running: report success and take the guest down with us.
    shutdown_and_exit(kExitOk);
  }
  runner.join();
  return rc;  // main ends the process (shutdown_and_exit); the window goes with it
}

}  // namespace

int main(int argc, char** argv) {
  // A closed pipe (the sound server's, the terminal's) is an error to its writer, not the end of the game.
  std::signal(SIGPIPE, SIG_IGN);
  Options opt;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--headless") opt.headless = true;
    else if (a == "--coverage") opt.coverage = true;
    else if (a == "--strict-memory") opt.strict_memory = true;
    else if (a == "--lan") opt.lan = true;
    else if (a == "--trace-imports") opt.trace_imports = true;
    else if (a == "--trace-gpu") opt.trace_gpu = true;
    else if (a == "--dump-shaders") opt.dump_shaders = true;
    else if (a == "--exit-after-swaps") {
      if (i + 1 >= argc) return usage("missing value for --exit-after-swaps");
      const std::optional<uint64_t> n = parse_count(argv[++i]);
      if (!n) return usage("--exit-after-swaps needs a positive integer (decimal digits only)");
      opt.exit_after_swaps = *n;
    } else if (a == "--screenshot-after") {
      if (i + 2 >= argc) return usage("--screenshot-after needs a swap count and a PNG path");
      const std::optional<uint64_t> n = parse_count(argv[++i]);
      if (!n) return usage("--screenshot-after needs a positive integer (decimal digits only)");
      opt.screenshot_after = *n;
      opt.screenshot_path = argv[++i];
      if (opt.screenshot_path.empty()) return usage("--screenshot-after needs a PNG path");
    } else if (a == "--watch-guest") {
      if (i + 1 >= argc) return usage("missing value for --watch-guest");
      auto w = parse_watch_spec(argv[++i]);
      if (!w) return usage(w.error().message.c_str());
      if (opt.watches.size() >= 16) return usage("--watch-guest takes at most 16 ranges");
      opt.watches.push_back(w.value());
    } else if (a == "--press") {
      if (i + 1 >= argc) return usage("missing value for --press");
      auto p = lr::kernel::parse_press(argv[++i]);
      if (!p) return usage(p.error().message.c_str());
      opt.presses.push_back(p.value());
    } else if (a == "--answer") {
      if (i + 1 >= argc) return usage("missing value for --answer");
      const std::optional<uint64_t> n = parse_count(argv[++i]);
      if (!n) return usage("--answer needs a positive integer (decimal digits only)");
      opt.answer = *n;
    } else if (a == "--audio") {
      if (i + 1 >= argc) return usage("missing value for --audio");
      opt.audio = argv[++i];
      if (opt.audio != "sdl" && opt.audio != "null" && opt.audio != "off") return usage("--audio must be sdl, null or off");
    } else if (a == "--volume") {
      if (i + 1 >= argc) return usage("missing value for --volume");
      const std::string v = argv[++i];
      const std::optional<uint64_t> n = v == "0" ? std::optional<uint64_t>(0) : parse_count(v.c_str());
      if (!n || *n > 100) return usage("--volume needs an integer from 0 to 100");
      opt.volume = static_cast<uint32_t>(*n);
    } else if (a == "--resolution-scale") {
      if (i + 1 >= argc) return usage("missing value for --resolution-scale");
      const std::string v = argv[++i];
      opt.resolution = v == "1" ? 720 : v == "1.5" ? 1080 : v == "2" ? 1440 : v == "3" ? 2160 : 0;
      if (opt.resolution == 0) return usage("--resolution-scale needs 1, 1.5, 2 or 3");
    } else if (a == "--gpu") {
      if (i + 1 >= argc) return usage("missing value for --gpu");
      const std::string v = argv[++i];
      if (v != "vulkan" && v != "null" && v != "test-stall") return usage("--gpu must be vulkan or null");
      opt.null_gpu = v == "null" || v == "test-stall";
      opt.stall_gpu = v == "test-stall";
    } else if (a == "--image" || a == "--data" || a == "--user" || a == "--trace-file" || a == "--gpu-trace-file" ||
               a == "--shader-cache-dir" || a == "--remote" || a == "--audio-wav") {
      if (i + 1 >= argc) return usage(("missing value for " + a).c_str());
      (a == "--image"            ? opt.image
       : a == "--data"           ? opt.data
       : a == "--user"           ? opt.user
       : a == "--trace-file"     ? opt.trace_file
       : a == "--gpu-trace-file" ? opt.gpu_trace_file
       : a == "--remote"         ? opt.remote
       : a == "--audio-wav"      ? opt.audio_wav
                                 : opt.shader_cache_dir) = argv[++i];
    } else {
      return usage(("unknown argument " + a).c_str());
    }
  }
  if (opt.coverage) return print_coverage(opt.image);
  if (opt.image.empty()) return usage("--image is required");
  if (opt.dump_shaders && opt.shader_cache_dir.empty()) return usage("--dump-shaders needs --shader-cache-dir");
  if (opt.screenshot_after != 0 && opt.null_gpu) return usage("--screenshot-after needs the Vulkan backend (not --gpu null)");

  bool read_ok = false;
  const std::vector<char> bytes = read_file(opt.image, read_ok);
  if (!read_ok) {
    std::fprintf(stderr, "error: cannot read %s\n", opt.image.c_str());
    return kExitUsage;
  }

  auto mem = GuestMemory::reserve(0x1'0000'0000ull + PPC_CODE_SIZE * 2);
  if (!mem) {
    std::fprintf(stderr, "error: %s\n", mem.error().message.c_str());
    return kExitUsage;
  }

  // Kernel first: load_image maps the XEX header and the LDR entry into the kernel data area.
  lr::kernel::KernelConfig cfg;
  cfg.game_dir = opt.data.empty() ? std::filesystem::path(opt.image).parent_path() : std::filesystem::path(opt.data);
  if (!opt.user.empty()) cfg.user_dir = opt.user;
  cfg.strict_memory = opt.strict_memory;
  // Console language comes from the host locale (LC_ALL wins over LANG); XGetLanguage maps it (docs/architecture.md).
  for (const char* var : {"LC_ALL", "LANG"}) {
    if (const char* v = std::getenv(var); v != nullptr && *v != 0) {
      cfg.language = v;
      break;
    }
  }
  cfg.trace_imports = opt.trace_imports;
  if (!opt.trace_file.empty()) cfg.trace_file = opt.trace_file;
  cfg.trace_gpu = opt.trace_gpu;
  if (!opt.gpu_trace_file.empty()) cfg.gpu_trace_file = opt.gpu_trace_file;
  cfg.vblank_paced_by_swap = opt.headless;  // spec section 11: a slow headless renderer must not starve waits
  cfg.exit_after_swaps = opt.exit_after_swaps;
  cfg.deadlock_seconds = deadlock_seconds();
  // Before the first thread (the kernel's start in init_kernel): every thread inherits the blocked exit signals.
  block_exit_signals();
  if (auto r = lr::kernel::init_kernel(mem.value(), std::move(cfg)); !r) {
    std::fprintf(stderr, "error: %s\n", r.error().message.c_str());
    return kExitUsage;
  }
  g_kernel_ready = true;
  // The player's bindings, edited in the launcher. LEGACYRECOMP_CONTROLS names another file.
  const std::filesystem::path controls_file = lr::controls::file_path(
      std::getenv("LEGACYRECOMP_CONTROLS"), std::getenv("XDG_CONFIG_HOME"), std::getenv("HOME"));
  lr::kernel::kernel().input().set_controls(lr::controls::load(controls_file));
  // The picture, edited in the launcher too. Headless runs are for tests: always the console's.
  lr::graphics::Graphics picture;
  if (!opt.headless)
    picture = lr::graphics::load(lr::graphics::file_path(std::getenv("LEGACYRECOMP_GRAPHICS"), std::getenv("XDG_CONFIG_HOME"),
                                                         std::getenv("HOME")));
  if (opt.resolution != 0) picture.resolution = opt.resolution;
  lr::kernel::kernel().gpu().set_vblank_rate(static_cast<uint32_t>(picture.fps));
  // Before the guest runs (the GPU thread starts at VdInitializeRingBuffer).
  if (!opt.shader_cache_dir.empty()) lr::kernel::kernel().gpu().set_shader_cache_dir(opt.shader_cache_dir);
  lr::kernel::kernel().gpu().set_dump_shaders(opt.dump_shaders);
  lr::kernel::set_exit_report_hook(&print_exit_reports);
  if (!opt.presses.empty()) lr::kernel::kernel().input().set_script(opt.presses);
  if (!opt.headless) {
    lr::kernel::kernel().input().connect();
    std::fprintf(stderr, "[game] controls: %s; click the window to give it the mouse, Esc gives it back\n",
                 std::filesystem::exists(controls_file) ? controls_file.c_str() : "defaults");
  }

  const auto image_bytes = std::as_bytes(std::span(bytes));
  auto img = load_image(mem.value(), image_bytes);
  if (!img) {
    std::fprintf(stderr, "error: cannot load %s: %s\n", opt.image.c_str(), img.error().message.c_str());
    exit_now(kExitUsage);
  }
  if (img.value().base != PPC_IMAGE_BASE) {
    std::fprintf(stderr, "error: image base 0x%08X does not match the recompiled build (0x%08llX)\n", img.value().base,
                 static_cast<unsigned long long>(PPC_IMAGE_BASE));
    exit_now(kExitUsage);
  }
  // Every guest thread gets a copy of the XEX TLS template; ExCreateThread with stack size 0 uses the image's.
  // Before resolve_variable_imports: importing KeTimeStampBundle starts the kernel worker, whose TLS block copies the
  // template too.
  if (auto r = lr::kernel::kernel().threads().set_image(img.value().tls, img.value().stack_size, img.value().base,
                                                        img.value().size);
      !r) {
    std::fprintf(stderr, "error: cannot load %s: %s\n", opt.image.c_str(), r.error().message.c_str());
    exit_now(kExitUsage);
  }
  if (is_xex2(bytes)) {  // the test ELF images have no import records
    auto header = lr::formats::parse_xex2(image_bytes);
    lr::Result<void> r = header ? lr::kernel::resolve_variable_imports(mem.value(), img.value(), header.value())
                                : lr::Result<void>(header.error());
    if (!r) {
      std::fprintf(stderr, "error: cannot resolve the imports of %s: %s\n", opt.image.c_str(), r.error().message.c_str());
      exit_now(kExitUsage);
    }
  }

  std::vector<FuncMapping> maps;
  PPCFunc* entry_fn = nullptr;
  for (const PPCFuncMapping* m = PPCFuncMappings; m->host != nullptr; ++m) {
    maps.push_back({static_cast<uint32_t>(m->guest), reinterpret_cast<void*>(m->host)});
    if (m->guest == img.value().entry) entry_fn = m->host;
  }
  if (auto r = install_function_table(mem.value(), PPC_IMAGE_BASE + PPC_IMAGE_SIZE, PPC_CODE_BASE, PPC_CODE_SIZE, maps); !r) {
    std::fprintf(stderr, "error: %s\n", r.error().message.c_str());
    exit_now(kExitUsage);
  } else if (!r.value().empty()) {
    // A pipeline bug (runtime/func_table.h): the first mapping of each address was kept.
    std::fprintf(stderr, "[runtime] warning: %zu duplicate function mappings dropped (first kept):", r.value().size());
    for (size_t k = 0; k < r.value().size() && k < 16; ++k) std::fprintf(stderr, " 0x%08X", r.value()[k]);
    std::fprintf(stderr, "%s\n", r.value().size() > 16 ? " ..." : "");
  }
  if (!entry_fn) {
    std::fprintf(stderr, "error: no recompiled function at entry point 0x%08X\n", img.value().entry);
    exit_now(kExitUsage);
  }
  // The window (SDL_WINDOW_VULKAN with the Vulkan backend) and the GPU backend: after the image checked out (a bad
  // image never touches the GPU), before the fault handlers and the guest.
  SDL_Window* window = nullptr;
  if (!opt.headless) {
    window = create_window(!opt.null_gpu, picture.fullscreen);
    if (window == nullptr) exit_now(kExitUsage);
  }
  if (!opt.null_gpu) {
    lr::gpu::vk::VkBackendOptions vk;
    vk.mem = lr::kernel::kernel().gpu_memory_access();
    vk.sdl_window = window;
    vk.validation = vulkan_validation();
    vk.resolution_scale = lr::gpu::vk::Scale::from_halves(static_cast<uint32_t>(picture.resolution / 360));
    vk.fog = picture.fog;
    vk.pacing = lr::gpu::vk::pacing_for(picture.vsync, picture.fps);
    const auto share = [](int percent) { return static_cast<float>(percent) / 100.0f; };
    vk.picture = {picture.sharp_pixels,      picture.antialias,       share(picture.sharpen),
                  share(picture.brightness), share(picture.contrast), share(picture.saturation)};
    vk.screenshot_after = opt.screenshot_after;
    vk.screenshot_path = opt.screenshot_path;
    vk.on_screenshot = [path = opt.screenshot_path](uint64_t swap, const lr::Result<void>& written) {
      // On the GPU thread: exit right here, like --exit-after-swaps (no teardown needed, nothing is destroyed).
      if (!written) {
        std::fprintf(stderr, "error: %s\n", written.error().message.c_str());
        exit_now(kExitUsage);
      }
      std::fprintf(stderr, "[gpu] screenshot after %llu swaps: %s\n", static_cast<unsigned long long>(swap),
                   path.c_str());
      exit_now(kExitOk);
    };
    auto backend = lr::gpu::vk::VkBackend::create(std::move(vk));
    if (!backend) {
      std::fprintf(stderr, "error: %s\n", backend.error().message.c_str());
      if (!backend.error().hint.empty()) std::fprintf(stderr, "hint: %s\n", backend.error().hint.c_str());
      std::fprintf(stderr, "(--gpu null runs without rendering)\n");
      exit_now(kExitUsage);
    }
    g_vk_backend = backend.value().get();
    if (!opt.headless) {
      std::fprintf(stderr, "[game] picture: %s, %dx%d, %d fps%s%s; F3 shows how the game is running, F11 fills the screen\n",
                   lr::graphics::name(picture.preset()), picture.resolution / 9 * 16, picture.resolution, picture.fps,
                   picture.vsync ? ", vsync" : "", (std::string(picture.antialias ? ", antialias" : "") + (picture.fog ? "" : ", no fog")).c_str());
      g_display.start(picture.overlay);
      g_display_on = true;
    }
    // The hints on the screen name what the player has to press: keys, or the buttons of the gamepad in use.
    auto hints = std::make_shared<Hints>();
    hints->controls = lr::kernel::kernel().input().controls();
    hints->layout = key_on_layout;
    const auto variant = [] {
      const lr::kernel::Input& in = lr::kernel::kernel().input();
      return in.keyboard_active() ? static_cast<uint32_t>(in.screen()) : 0x100u + static_cast<uint32_t>(g_pad_style.load());
    };
    g_vk_backend->set_texture_override({variant, [hints, variant](uint64_t content, uint32_t w, uint32_t h, std::span<uint8_t> rgba) {
                                          const uint32_t v = variant();
                                          hints->keyboard = v < 0x100;
                                          if (hints->keyboard) hints->screen = static_cast<lr::kernel::PadScreen>(v);
                                          else hints->style = static_cast<lr::controls::PadStyle>(v - 0x100);
                                          return replace_button_image(content, *hints, w, h, rgba);
                                        }});
    lr::kernel::kernel().gpu().set_backend(std::move(backend.value()));
  } else if (opt.stall_gpu) {
    lr::kernel::kernel().gpu().set_backend(std::make_unique<StallBackend>());
  }
  // Sound: before the guest registers its render driver. A missing device or decoder is not fatal.
  if (auto decoder = lr::audio::make_ffmpeg_decoder_backend()) {
    lr::kernel::kernel().xma().set_backend(std::move(decoder.value()));
  } else {
    std::fprintf(stderr, "warning: the game's compressed (XMA) sounds are silent: %s\n", decoder.error().message.c_str());
  }
  lr::kernel::AudioDriver& audio = lr::kernel::kernel().audio();
  audio.set_volume(static_cast<float>(opt.volume) / 100.0f);
  audio.set_enabled(opt.audio != "off");
  if (!opt.audio_wav.empty()) {
    if (auto r = audio.open_wav(opt.audio_wav); !r) {
      std::fprintf(stderr, "error: %s\n", r.error().message.c_str());
      exit_now(kExitUsage);
    }
  }
  if (opt.audio == "sdl" || (opt.audio.empty() && !opt.headless)) {
    auto output = lr::audio::make_sdl_output();
    if (output) audio.set_output(std::move(output.value()));
    else std::fprintf(stderr, "warning: no sound: %s\n", output.error().message.c_str());
  }
  start_signal_watcher();
  if (!opt.remote.empty()) start_remote(opt.remote);

  if (auto r = install_fault_handlers(mem.value()); !r) {
    std::fprintf(stderr, "error: %s\n", r.error().message.c_str());
    exit_now(kExitUsage);
  }
  if (!opt.watches.empty()) {
    std::vector<HostCodeEntry> code;
    code.reserve(maps.size());
    for (const FuncMapping& m : maps) code.push_back({reinterpret_cast<uintptr_t>(m.host), m.guest});
    if (auto r = install_write_watch(mem.value(), opt.watches, HostCodeMap(std::move(code))); !r) {
      std::fprintf(stderr, "error: %s\n", r.error().message.c_str());
      exit_now(kExitUsage);
    }
  }

  g_guest_base = mem.value().base();
  if (lr_install_title_hooks != nullptr) lr_install_title_hooks(mem.value().base());
  lr::kernel::set_guest_glue({glue_call, glue_has_function});

  const uint32_t entry = img.value().entry, stack_size = img.value().stack_size;
  MessageBoxes boxes;
  if (opt.answer != 0)
    lr::kernel::kernel().set_message_box_handler([n = opt.answer](const lr::kernel::MessageBox& b) {
      return std::optional<uint32_t>(n <= b.buttons.size() ? static_cast<uint32_t>(n - 1) : b.focus);
    });
  else if (!opt.headless)
    lr::kernel::kernel().set_message_box_handler([&boxes](const lr::kernel::MessageBox& b) { return boxes.ask(b); });
  if (!opt.headless) {
    lr::kernel::kernel().set_text_prompt_handler([&boxes](const lr::kernel::TextPrompt& p) { return boxes.ask(p); });
  }
  // The other games on the network. Alone, or without one, the game goes on as it always did.
  std::unique_ptr<lr::runtime::LanPlay> lan_play;
  if (!opt.headless || opt.lan) {
    lr::kernel::Kernel& k = lr::kernel::kernel();
    lan_play = std::make_unique<lr::runtime::LanPlay>(k.online(), [](const lr::kernel::MessageBox& b) {
      const auto& handler = lr::kernel::kernel().message_box_handler();
      return handler ? handler(b) : std::optional<uint32_t>(b.focus);
    });
    lr::kernel::Online::Handlers h;
    h.invitation = [p = lan_play.get()](const lr::net::Invitation& v) { p->invited(v); };
    h.answer = [p = lan_play.get()](const lr::net::Peer& who, bool yes) { p->answered(who, yes); };
    if (auto r = k.online().connect({.nick = k.user_name()}, std::move(h)); r) {
      k.set_players_handler([p = lan_play.get()] { p->show_players(); });
      std::fprintf(stderr, "[lan] %s\n", k.user_name().c_str());
    } else {
      std::fprintf(stderr, "warning: %s: no play over the local network\n", r.error().message.c_str());
    }
  }
  lr::kernel::kernel().set_title_exit_handler([](const std::string& image) {
    std::fprintf(stderr, "[game] the game closed itself%s%s\n", image.empty() ? "" : ", to start ", image.c_str());
    shutdown_and_exit(kExitOk);
  });
  const int rc = opt.headless ? lr::kernel::run_main_thread(entry, stack_size)
                              : run_with_window(window, boxes, entry, stack_size);
  // The main guest thread has returned: end the process now (GPU stopped, Vulkan torn down), taking any other guest
  // threads down with it, without running static destructors under their feet.
  shutdown_and_exit(rc);
}
