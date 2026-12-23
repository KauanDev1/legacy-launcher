// SPDX-License-Identifier: MIT
// File format, all little-endian: "LRPF", version (u32), then id (u32), size (u32) and bytes per setting.
#include "runtime/kernel/profile.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <span>
#include <system_error>
#include <utility>

#include "common/fs_util.h"

namespace lr::kernel {
namespace {

constexpr char kMagic[4] = {'L', 'R', 'P', 'F'};
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxSetting = 0xFFF;  // the size field of a setting id

void put32(std::vector<uint8_t>& out, uint32_t v) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

}  // namespace

void ProfileSettings::load() {
  if (loaded_) return;
  loaded_ = true;
  std::error_code ec;
  if (file_.empty() || !std::filesystem::exists(file_, ec)) return;
  std::ifstream f(file_, std::ios::binary);
  const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  auto u32 = [&](size_t at) {
    return uint32_t{b[at]} | uint32_t{b[at + 1]} << 8 | uint32_t{b[at + 2]} << 16 | uint32_t{b[at + 3]} << 24;
  };
  std::map<uint32_t, std::vector<uint8_t>> read;
  bool ok = b.size() >= 8 && std::memcmp(b.data(), kMagic, 4) == 0 && u32(4) == kVersion;
  for (size_t at = 8; ok && at < b.size();) {
    ok = b.size() - at >= 8 && u32(at + 4) <= kMaxSetting && b.size() - at - 8 >= u32(at + 4);
    if (!ok) break;
    const auto data = b.begin() + static_cast<std::ptrdiff_t>(at + 8);
    read[u32(at)].assign(data, data + static_cast<std::ptrdiff_t>(u32(at + 4)));
    at += 8 + size_t{u32(at + 4)};
  }
  if (ok) settings_ = std::move(read);
  else std::fprintf(stderr, "warning: %s is damaged: the profile starts empty\n", file_.c_str());
}

std::optional<std::vector<uint8_t>> ProfileSettings::get(uint32_t id) {
  std::lock_guard lock(mutex_);
  load();
  const auto it = settings_.find(id);
  if (it == settings_.end()) return std::nullopt;
  return it->second;
}

bool ProfileSettings::set(const std::map<uint32_t, std::vector<uint8_t>>& settings) {
  std::lock_guard lock(mutex_);
  load();
  for (const auto& [id, bytes] : settings) settings_[id] = bytes;
  if (file_.empty()) return true;
  std::vector<uint8_t> out(kMagic, kMagic + 4);
  put32(out, kVersion);
  for (const auto& [id, bytes] : settings_) {
    put32(out, id);
    put32(out, static_cast<uint32_t>(bytes.size()));
    out.insert(out.end(), bytes.begin(), bytes.end());
  }
  if (auto r = atomic_write(file_, std::as_bytes(std::span<const uint8_t>(out))); !r) {
    std::fprintf(stderr, "warning: cannot save the profile: %s\n", r.error().message.c_str());
    return false;
  }
  return true;
}

}  // namespace lr::kernel
