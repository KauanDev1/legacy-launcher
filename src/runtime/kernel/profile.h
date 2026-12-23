// SPDX-License-Identifier: MIT
// The local user's stored profile settings (XamUserWriteProfileSettings): game options and title-specific blobs, kept in
// <user_dir>/profile.bin so they survive the run.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

namespace lr::kernel {

class ProfileSettings {
 public:
  // `file`: empty keeps the settings in memory only. Read on first use; an unreadable file is a warning and an empty
  // profile (it is replaced by the next write).
  explicit ProfileSettings(std::filesystem::path file) : file_(std::move(file)) {}

  // A setting's bytes as the guest wrote them: the 4 or 8 big-endian value bytes, or the string/binary contents.
  std::optional<std::vector<uint8_t>> get(uint32_t id);
  // Stores every setting, then the file once. False when the file cannot be written (the values stay in memory).
  bool set(const std::map<uint32_t, std::vector<uint8_t>>& settings);

 private:
  void load();

  std::mutex mutex_;
  std::filesystem::path file_;
  bool loaded_ = false;
  std::map<uint32_t, std::vector<uint8_t>> settings_;
};

}  // namespace lr::kernel
