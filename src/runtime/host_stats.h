// SPDX-License-Identifier: MIT
// What the game is using of the computer, for the performance display (runtime/overlay.h): read from /proc.
#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace lr::runtime {

struct Stats {
  double fps = 0, frame_ms = 0;
  double cpu_percent = 0;  // of the whole processor
  uint64_t ram_bytes = 0;
  std::optional<double> gpu_percent;   // nothing: the driver does not tell
  std::optional<uint64_t> vram_bytes;
  uint32_t width = 0, height = 0;  // what is drawn, before it is fitted to the window
  std::string cpu_name, gpu_name;
};

// A GPU client's counters, as its file descriptor tells them (/proc/<pid>/fdinfo, the kernel's drm-usage-stats).
struct DrmUsage {
  std::optional<uint64_t> client;  // nothing: not a GPU's descriptor
  uint64_t busy_ns = 0;            // of the busiest engine
  uint64_t busy_cycles = 0, total_cycles = 0;  // drivers that count cycles instead
};
DrmUsage parse_drm_fdinfo(std::string_view text);
uint64_t parse_cpu_ticks(std::string_view stat);        // /proc/<pid>/stat: user and system time
uint64_t parse_resident_pages(std::string_view statm);  // /proc/<pid>/statm
std::string parse_cpu_name(std::string_view cpuinfo);

class HostStats {
 public:
  HostStats();
  // This process since the last call; `frames` counts from its start. What only the renderer knows is left empty.
  Stats sample(uint64_t frames);

 private:
  using Clock = std::chrono::steady_clock;
  std::string cpu_name_;
  Clock::time_point last_ = Clock::now();
  uint64_t frames_ = 0, ticks_ = 0;
  std::map<uint64_t, DrmUsage> gpu_;  // by client
};

}  // namespace lr::runtime
