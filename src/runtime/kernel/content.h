// SPDX-License-Identifier: MIT
// Content packages (saved games) as host folders, behind XamContent* (exports/content.cpp):
//
//   <user_dir>/content/<type, 8 hex digits>/<file name>/
//     content.bin    the guest's XCONTENT_DATA (names, type), as it gave it
//     thumbnail.png  XamContentSetThumbnail
//     data/          the files
//     data.work/     while the package is open: the copy the guest works on
//
// A package changes as a whole. Opening one copies data/ to data.work/ and mounts the copy; close() and flush() put it
// in place of data/ with renames. A run that ends with a save half written leaves data/ as it was. An interrupted
// exchange (data/ missing, data.old/ present) is put right the next time the package is looked at.
//
// Thread-safe.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/result.h"
#include "runtime/be.h"
#include "runtime/kernel/vfs.h"

namespace lr::kernel {

// XCONTENT_DATA, as the guest and content.bin hold it.
struct XCONTENT_DATA {
  runtime::be<uint32_t> device_id;          // 0x000
  runtime::be<uint32_t> content_type;       // 0x004 (1 = saved game, 2 = downloadable content)
  runtime::be<uint16_t> display_name[128];  // 0x008
  char file_name[42];                       // 0x108
  uint8_t padding[2];                       // 0x132
};
static_assert(sizeof(XCONTENT_DATA) == 0x134);
static_assert(offsetof(XCONTENT_DATA, file_name) == 0x108);
inline constexpr uint32_t kContentDeviceId = 1;  // the only device
inline constexpr uint32_t kContentMarketplace = 2;

struct ContentId {
  uint32_t type = 0;
  std::string file_name;  // as the guest spells it, up to 42 bytes
};

class ContentStore {
 public:
  // `dir`: <user_dir>/content; empty: there is no storage device. Packages open as "<root>:" in `vfs`.
  ContentStore(Vfs& vfs, std::filesystem::path dir) : vfs_(vfs), dir_(std::move(dir)) {}
  bool available() const { return !dir_.empty(); }
  uint64_t free_bytes() const;

  bool exists(const ContentId& id) const;
  // The content.bin of every package of `type`.
  std::vector<std::vector<uint8_t>> list(uint32_t type) const;

  // Opens the package as "<root>:" (NotFound when it does not exist and `create` is false). `header`: the
  // XCONTENT_DATA kept for a new package. `truncate`: an existing one starts empty.
  Result<void> open(std::string_view root, const ContentId& id, bool create, bool truncate,
                    const std::vector<uint8_t>& header);
  // NotFound: nothing is open under `root`. An IoError leaves the last committed contents in place.
  Result<void> close(std::string_view root);
  Result<void> flush(std::string_view root);
  // NotFound when there is none. An open package cannot be removed (Internal).
  Result<void> remove(const ContentId& id);

  Result<void> set_thumbnail(const ContentId& id, const std::vector<uint8_t>& png);
  std::optional<std::vector<uint8_t>> thumbnail(const ContentId& id) const;

 private:
  struct Open {
    std::filesystem::path package;
    std::string device;
  };
  std::filesystem::path package_dir(const ContentId& id) const;
  void recover(const std::filesystem::path& package) const;
  Result<void> commit(const std::filesystem::path& package) const;

  Vfs& vfs_;
  std::filesystem::path dir_;
  mutable std::mutex mutex_;
  std::map<std::string, Open> open_;  // by lowercase root name
  uint32_t next_device_ = 0;
};

}  // namespace lr::kernel
