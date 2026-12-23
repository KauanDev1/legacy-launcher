// SPDX-License-Identifier: MIT
#include "runtime/host_stats.h"

#include <unistd.h>

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <thread>

namespace lr::runtime {
namespace {

std::string read_text(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  return in ? std::string(std::istreambuf_iterator<char>(in), {}) : std::string();
}

std::string_view skip_space(std::string_view s) {
  const size_t first = s.find_first_not_of(" \t");
  return first == std::string_view::npos ? std::string_view() : s.substr(first);
}

// The number `s` starts with, or 0.
uint64_t number(std::string_view s) {
  s = skip_space(s);
  uint64_t n = 0;
  std::from_chars(s.data(), s.data() + s.size(), n);
  return n;
}

// The n-th field of a line separated by spaces, from 0.
std::string_view field(std::string_view s, int n) {
  for (s = skip_space(s); n > 0; --n) {
    const size_t space = s.find(' ');
    if (space == std::string_view::npos) return {};
    s = skip_space(s.substr(space));
  }
  return s;
}

template <class F>
void each_line(std::string_view text, F f) {
  while (!text.empty()) {
    const size_t end = text.find('\n');
    f(text.substr(0, end));
    text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
  }
}

}  // namespace

DrmUsage parse_drm_fdinfo(std::string_view text) {
  DrmUsage u;
  each_line(text, [&](std::string_view line) {
    const size_t colon = line.find(':');
    if (colon == std::string_view::npos) return;
    const std::string_view key = line.substr(0, colon), value = line.substr(colon + 1);
    if (key == "drm-client-id") u.client = number(value);
    else if (key.starts_with("drm-engine-") && value.ends_with(" ns")) u.busy_ns = std::max(u.busy_ns, number(value));
    else if (key.starts_with("drm-cycles-")) u.busy_cycles = std::max(u.busy_cycles, number(value));
    else if (key.starts_with("drm-total-cycles-")) u.total_cycles = std::max(u.total_cycles, number(value));
  });
  return u;
}

uint64_t parse_cpu_ticks(std::string_view stat) {
  const size_t name_end = stat.rfind(')');
  if (name_end == std::string_view::npos) return 0;
  const std::string_view rest = stat.substr(name_end + 1);  // from the third field on
  return number(field(rest, 11)) + number(field(rest, 12));
}

uint64_t parse_resident_pages(std::string_view statm) { return number(field(statm, 1)); }

std::string parse_cpu_name(std::string_view cpuinfo) {
  std::string name;
  each_line(cpuinfo, [&](std::string_view line) {
    const size_t colon = line.find(':');
    if (name.empty() && line.starts_with("model name") && colon != std::string_view::npos)
      name = skip_space(line.substr(colon + 1));
  });
  return name;
}

HostStats::HostStats() : cpu_name_(parse_cpu_name(read_text("/proc/cpuinfo"))) {}

Stats HostStats::sample(uint64_t frames) {
  Stats s;
  s.cpu_name = cpu_name_;
  const Clock::time_point now = Clock::now();
  const double seconds = std::max(1e-6, std::chrono::duration<double>(now - last_).count());
  last_ = now;

  const uint64_t drawn = frames > frames_ ? frames - frames_ : 0;
  frames_ = frames;
  s.fps = static_cast<double>(drawn) / seconds;
  s.frame_ms = drawn != 0 ? seconds * 1000 / static_cast<double>(drawn) : 0;

  const uint64_t ticks = parse_cpu_ticks(read_text("/proc/self/stat"));
  const double cpu_seconds = static_cast<double>(ticks - std::min(ticks, ticks_)) / static_cast<double>(sysconf(_SC_CLK_TCK));
  ticks_ = ticks;
  s.cpu_percent = std::min(100.0, 100 * cpu_seconds / seconds / std::max(1u, std::thread::hardware_concurrency()));
  s.ram_bytes = parse_resident_pages(read_text("/proc/self/statm")) * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));

  // Several descriptors may be the same client.
  std::map<uint64_t, DrmUsage> gpu;
  std::error_code ec;
  for (std::filesystem::directory_iterator it("/proc/self/fd", ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code gone;
    if (!std::filesystem::read_symlink(it->path(), gone).native().starts_with("/dev/dri/")) continue;
    const DrmUsage u = parse_drm_fdinfo(read_text("/proc/self/fdinfo" / it->path().filename()));
    if (u.client) gpu[*u.client] = u;
  }
  for (const auto& [client, u] : gpu) {
    if (u.busy_ns == 0 && u.total_cycles == 0) continue;
    const DrmUsage before = gpu_.contains(client) ? gpu_[client] : u;
    double share = static_cast<double>(u.busy_ns - std::min(u.busy_ns, before.busy_ns)) / (seconds * 1e9);
    if (u.total_cycles > before.total_cycles)
      share = static_cast<double>(u.busy_cycles - std::min(u.busy_cycles, before.busy_cycles)) /
              static_cast<double>(u.total_cycles - before.total_cycles);
    s.gpu_percent = std::min(100.0, s.gpu_percent.value_or(0) + share * 100);
  }
  gpu_ = std::move(gpu);
  return s;
}

}  // namespace lr::runtime
