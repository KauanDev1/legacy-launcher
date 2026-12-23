// SPDX-License-Identifier: MIT
// The emulated GPU behind the kernel's Vd* imports (spec section 5.2): a host "GPU" thread consumes the guest's
// ring buffer through the PM4 CommandProcessor and writes the read pointer back, and a vblank pacer raises the
// graphics interrupts the game's callback expects. Semantics per Xenia graphics_system.cc / command_processor.cc
// (reference only; no code taken from them). Pure GPU core: no Vulkan types, no kernel includes (the kernel wires
// it through GpuHooks).
//
// Ring buffer. VdInitializeRingBuffer(phys, size_log2) gives a ring of 2^(size_log2 + 3) bytes (2^size_log2
// quadwords) at physical `phys`. The game writes packets and then the write pointer, a dword index, to CP_RB_WPTR in
// the MMIO window (runtime/gpu/mmio.h); the GPU thread polls it, executes [RPTR, WPTR), and after each step writes
// RPTR (dword index, big-endian) to the write-back address (VdEnableRingBufferRPtrWriteBack, physical) and to
// CP_RB_RPTR in the MMIO window.
//
// Wrap and linearisation. CommandProcessor::execute takes one contiguous span, so the reader passes [RPTR, WPTR) or,
// when the ring wraps, [RPTR, ring end). A packet that straddles the end is linearised: the tail [RPTR, end) and the
// head [0, WPTR) are copied, in order, into a scratch area of the ring's size that lives in guest memory (allocated
// through GpuHooks::alloc_guest when the ring is initialised), and the copy is executed there. Guest addresses the
// processor derives from the packet (IM_LOAD_IMMEDIATE's microcode) therefore stay valid guest addresses for the
// duration of the call; packets after the straddling one in the copied head run from the copy too, and RPTR moves
// past everything the copy consumed.
//
// Malformed rings. A step that consumes nothing although every dword up to WPTR was handed to the processor (no wrap
// cut, or the linearised copy) can never make progress: GpuHooks::fatal("... RPTR ... WPTR ..."), which the kernel
// turns into guest_fatal (exit 5). So do execute() errors (unknown opcode, malformed packet) and a WPTR outside the
// ring. A step cut short by the wrap only waits for the linearisation; nothing ever spins silently.
//
// Interrupts. The game's callback(source, user_data) (VdSetGraphicsInterruptCallback) gets source 0 for a vblank
// and source 1 for a command-processor interrupt (PM4 INTERRUPT), Xenia's convention (graphics_system.cc /
// command_processor.cc). Each interrupt also targets a guest CPU, as in Xenia: a vblank CPU 2 (kVblankCpu), a PM4
// INTERRUPT each CPU of its mask. Delivery goes through GpuHooks::queue_interrupt (the kernel worker, call_guest, with
// the worker's KPCR current processor set to that CPU for the call: D3D's callback clears its own CPU's bit from the
// mask the GPU then waits on), one interrupt in flight at a time and in raise order; without a callback an interrupt
// is dropped, as Xenia does.
//
// Vblank pacing (spec section 11). Realtime60Hz (window): a vblank every 1/60 s of wall time (set_vblank_rate); one already waiting
// for delivery absorbs the next (a missed vblank, as on hardware). PacedBySwap (headless default): one vblank per
// processed swap, none dropped, plus a fallback vblank once paced_interval (16 ms) of wall time has passed since the
// last vblank and since the backend last worked (coalesced like the realtime ones, so a slow callback cannot
// make the queue grow). A slow backend (software rendering) therefore gets about one vblank
// per frame instead of a stream of them, and a game waiting for vblanks before its first swap still gets them.
//
// --trace-gpu (enable_trace): one line per PM4 packet ("pm4 type3 DRAW_INDX_2 dwords=3"), per draw
// ("draw prim=4 count=3"), per resolve and per swap ("swap 1 fb=0x... 1280x720"), per shader microcode the first
// time it is loaded ("shader load vs|ps 0x<XXH3-64> dwords=N at=0x<guest address>"), per shader key the first time
// a draw uses it ("shader vs|ps 0x<hash> dwords=N mod=0x<modifiers> translated|disk|failed: <reason>"), and once per second
// "stats draws=N resolves=N textures=N swaps=N" (counts of that second). Written by the GPU thread, flushed after
// every step before RPTR is written back (so a guest that saw RPTR advance also sees the lines on disk), on stop and on
// the kernel's exit paths (flush_trace through kernel/trace.h's flush hook);
// capped at 64 MiB (a final "gpu trace capped at 64 MiB" line).
//
// Shaders (plan B, ADR 0005 M8). Every IM_LOAD / IM_LOAD_IMMEDIATE is copied, hashed (XXH3-64 of the big-endian
// microcode) and decoded by the ShaderCache (runtime/gpu/shader_cache.h) during the packet, then reaches the
// backend; the last microcode loaded per stage is the active one (Xenia's model). At each draw the backend proxy
// builds both ShaderKeys (shader/shader_key.h: hash, size, and the modifiers from the registers and the draw),
// translates a key it has not seen (memory, then the disk cache, then the translator; on the GPU thread, whatever
// the backend, so a NullBackend run measures translation too), records it in shader_stats() with the swap count of
// its first draw, traces it, and hands the results to Backend::draw (ActiveShaders). A key that cannot be
// translated is GpuHooks::fatal("shader microcode 0x... (<stage>, N dwords) cannot be translated: <reason>") only
// when the backend binds_shaders(); otherwise it is reported once on stderr and the draw goes on with a null shader.
// A backend reports a guest error it cannot draw past (Backend::set_fatal_handler, which set_backend installs) the
// same way: GpuHooks::fatal once, then the GPU thread stops.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <set>
#include <thread>
#include <utility>
#include <vector>

#include "common/result.h"
#include "runtime/gpu/backend.h"
#include "runtime/gpu/pm4.h"
#include "runtime/gpu/registers.h"
#include "runtime/gpu/shader/shader_key.h"

namespace lr::gpu {

class ShaderCache;  // runtime/gpu/shader_cache.h

enum class VblankMode { Realtime60Hz, PacedBySwap };

inline constexpr uint32_t kInterruptSourceVblank = 0;
inline constexpr uint32_t kInterruptSourceCommand = 1;
inline constexpr uint32_t kVblankCpu = 2;  // the CPU a vblank interrupt runs on (Xenia)

inline constexpr uint64_t kGpuTraceCapBytes = 64ull << 20;

// What the IM_LOAD / IM_LOAD_IMMEDIATE packets loaded and what the draws translated.
struct ShaderLoadStats {
  enum class Status { Translated, Disk, Failed };
  struct Key {
    shader::ShaderKey key;
    Status status = Status::Translated;
    std::string reason;       // Failed: why
    uint64_t first_swap = 0;  // swaps processed when a draw first used the key
  };
  uint64_t loads = 0;                    // load_shader calls
  std::vector<Key> keys;                 // one per distinct ShaderKey, in first-draw order
  uint64_t new_keys_last_100_swaps = 0;  // keys first drawn within the last 100 swaps (all of them before swap 100)
};

// The exit summary line, without a newline:
// "[gpu] shaders: keys=N vs=N ps=N translated=N disk=N failed=N new_last_100_swaps=N".
std::string format_shader_summary(const ShaderLoadStats& stats);

// What GpuSystem needs from its host (the kernel; tests supply their own).
struct GpuHooks {
  // Runs guest `callback(source, user_data)` asynchronously (kernel: on the kernel worker through call_guest) and
  // then `done`, on the same thread, once the callback returned.
  // `cpu` is the guest CPU the interrupt targets: the callback must see it as its current processor (KPCR).
  std::function<void(uint32_t callback, uint32_t source, uint32_t user_data, uint32_t cpu, std::function<void()> done)>
      queue_interrupt;
  // `bytes` of committed read/write guest memory (the linearisation scratch); 0 on failure. Called from the thread
  // that initialises the ring (a guest thread in VdInitializeRingBuffer).
  std::function<uint32_t(uint32_t bytes)> alloc_guest;
  // An unrecoverable guest error (kernel: guest_fatal, exit 5; never returns there). If it returns (tests), the GPU
  // thread stops.
  std::function<void(const std::string& what)> fatal;
  // Optional: called on the GPU thread after each processed swap with the running count (kernel: --exit-after-swaps).
  std::function<void(uint64_t swaps)> on_swap;
};

class GpuSystem {
 public:
  GpuSystem(MemoryAccess mem, GpuHooks hooks);
  ~GpuSystem();  // stop()
  GpuSystem(const GpuSystem&) = delete;
  GpuSystem& operator=(const GpuSystem&) = delete;

  // VdInitializeRingBuffer: ring at physical `phys`, 2^(size_log2 + 3) bytes; RPTR restarts at 0. A ring that maps
  // to no guest memory, or a size_log2 above 20 (8 MiB), is fatal (GpuHooks::fatal).
  void initialize_ring_buffer(uint32_t phys, uint32_t size_log2);
  // VdEnableRingBufferRPtrWriteBack: RPTR is stored at physical `phys` after every step. block_log2 (the
  // write-back granularity) is accepted and ignored: we write back after every step, which is more often.
  void enable_rptr_writeback(uint32_t phys, uint32_t block_log2);
  // VdSetGraphicsInterruptCallback. fn 0 disables delivery.
  void set_interrupt_callback(uint32_t fn, uint32_t user_data);
  // The backend the command processor drives (default: NullBackend). Call it before start().
  void set_backend(std::unique_ptr<Backend> backend);
  // Starts the GPU thread and the vblank pacer. Idempotent; a no-op after stop().
  void start();
  // Stops both threads (a spinning WAIT_REG_MEM is cancelled) and flushes the trace. Idempotent.
  void stop();
  void set_vblank_mode(VblankMode mode);
  // PacedBySwap fallback interval (default 16 ms). Tests raise it to see only the per-swap vblanks.
  void set_paced_interval(std::chrono::nanoseconds interval);
  // Realtime60Hz with another rate (default 60): the most frames a second the title draws, as it waits for vblanks.
  void set_vblank_rate(uint32_t hz);
  // --trace-gpu: to `file` (truncated, parent directories created) or stderr with nullopt. Before start().
  Result<void> enable_trace(const std::optional<std::filesystem::path>& file);
  // Writes the buffered trace lines (no-op without a trace). Any thread; the kernel calls it on its exit paths.
  void flush_trace();
  // Any thread: the next whole frame's draws, resolves and swap go to `path`, one line each with the state that decides
  // where they land (surface, targets, copy, viewport, shaders). A diagnostic (--remote "frame <file>").
  void request_frame_log(std::string path, uint32_t frames = 1);
  // A copy of the shader statistics (new_keys_last_100_swaps computed now). Any thread.
  ShaderLoadStats shader_stats() const;
  // --shader-cache-dir: the disk cache of translated shaders (ShaderCache::set_disk_dir; nullopt: memory only), and
  // --dump-shaders. Before start().
  void set_shader_cache_dir(const std::optional<std::filesystem::path>& dir);
  void set_dump_shaders(bool dump);
  // start() ran (the guest initialised the GPU). Any thread.
  bool started() const { return started_flag_.load(std::memory_order_acquire); }

  // Swaps the backend processed (LR_SWAP packets executed).
  uint64_t swaps() const { return swaps_.load(std::memory_order_acquire); }
  // Interrupts whose guest callback returned, per source (0 vblank, 1 command processor).
  uint64_t interrupts_delivered(uint32_t source) const;
  // The current read pointer (dword index).
  uint32_t read_pointer() const { return rptr_.load(std::memory_order_acquire); }

 private:
  class BackendProxy;
  class Trace;
  using Clock = std::chrono::steady_clock;

  void gpu_main();
  void vblank_main();
  // One step over [rptr, wptr): false when the thread must stop (fatal or stop request).
  // `generation` is ring_generation_ at the snapshot: a re-initialised ring drops this step's RPTR.
  bool step(uint32_t generation, uint32_t ring_guest, uint32_t ring_dwords, uint32_t scratch, uint32_t wptr);
  // RPTR to CP_RB_RPTR in the MMIO window and to physical `phys` (0: no write-back).
  void write_back(uint32_t rptr, uint32_t phys);
  void fail(const std::string& what);
  void raise_interrupt(uint32_t source, uint32_t cpu, bool coalesce);
  void on_interrupt_done(uint32_t source);
  void on_swap(uint64_t swaps);
  uint32_t read_wptr() const;
  // Copies, hashes and decodes a loaded shader, makes it its stage's active one, records and traces its first
  // sighting.
  void on_shader_load(ShaderStage stage, uint32_t guest_addr, uint32_t dwords);
  // The active shaders of a draw, translated if new (see "Shaders" above). Sets shader_fatal_ if it raised a fatal.
  ActiveShaders prepare_draw(const RegisterFile& regs, const DrawInfo& info);

  MemoryAccess mem_;
  GpuHooks hooks_;
  RegisterFile regs_;
  std::unique_ptr<BackendProxy> proxy_;
  std::unique_ptr<Trace> trace_;
  CommandProcessor cp_;

  // Shaders. The cache and the active microcode are GPU-thread only (set_shader_cache_dir before start()); the
  // statistics are behind shader_mutex_, which is never held across a hook call.
  std::unique_ptr<ShaderCache> shader_cache_;
  struct Active {
    bool loaded = false;
    uint64_t hash = 0;
    uint32_t dwords = 0;
    uint32_t inputs = 0;  // ShaderCache::referenced_interpolators, looked up once per load
  };
  Active active_[2];  // by ShaderStage
  mutable std::mutex shader_mutex_;
  ShaderLoadStats shader_stats_;
  std::set<std::pair<uint64_t, ShaderStage>> shaders_seen_;
  // A shader fatal, or one the backend raised (Backend::set_fatal_handler), was raised: the GPU thread stops and the
  // backend gets no more draws, resolves or swaps (tests: the hook returns).
  std::mutex frame_log_mutex_;
  std::string frame_log_path_;     // requested, not started yet
  uint32_t frame_log_frames_ = 0;  // how many frames the request, or the log being written, still has
  std::FILE* frame_log_ = nullptr;  // GPU thread only: the frame being logged
  void next_frame_log();            // at every swap
  std::atomic<bool> shader_fatal_{false};
  std::atomic<bool> started_flag_{false};

  // Ring state, set by guest threads and read by the GPU thread.
  std::mutex ring_mutex_;
  uint32_t ring_phys_ = 0, ring_guest_ = 0, ring_dwords_ = 0, scratch_ = 0, scratch_bytes_ = 0;
  uint32_t ring_generation_ = 0;  // bumped by initialize_ring_buffer: the GPU thread restarts at RPTR 0
  uint32_t writeback_phys_ = 0;
  std::atomic<uint32_t> rptr_{0};

  // Threads.
  std::mutex thread_mutex_;
  std::condition_variable gpu_cv_;
  std::condition_variable vblank_cv_;
  bool started_ = false;
  std::atomic<bool> stop_{false};  // written under thread_mutex_ (no lost wake-ups), read anywhere
  std::thread gpu_thread_;
  std::thread vblank_thread_;

  // Interrupts (interrupt_mutex_).
  std::mutex interrupt_mutex_;
  uint32_t callback_ = 0, callback_data_ = 0;
  std::deque<std::pair<uint32_t, uint32_t>> pending_;  // (source, cpu)
  bool in_flight_ = false;
  std::atomic<uint64_t> delivered_[2]{};

  // Vblank pacing (thread_mutex_ for mode/interval/owed; the atomics are written by the GPU thread).
  VblankMode mode_ = VblankMode::Realtime60Hz;
  std::chrono::nanoseconds realtime_period_{16'666'667};
  std::chrono::nanoseconds paced_interval_ = std::chrono::milliseconds(16);
  uint64_t swap_vblanks_owed_ = 0;
  std::atomic<bool> backend_busy_{false};
  std::atomic<int64_t> backend_idle_since_ns_{0};  // Clock time of the last backend call's end

  std::atomic<uint64_t> swaps_{0};
};

}  // namespace lr::gpu
