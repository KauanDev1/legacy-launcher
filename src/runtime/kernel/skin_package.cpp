// SPDX-License-Identifier: MIT
#include "runtime/kernel/skin_package.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <span>
#include <system_error>
#include <vector>

#include "common/fs_util.h"
#include "common/skins.h"
#include "runtime/kernel/content.h"

namespace lr::kernel {
namespace fs = std::filesystem;
namespace {

constexpr char kPackageName[] = "LegacyRecompSkins";  // also its folder
constexpr char16_t kDisplayName[] = u"Minhas Skins";  // the pack's tab in the game's menu

XCONTENT_DATA header() {
  XCONTENT_DATA d{};
  d.device_id = kContentDeviceId;
  d.content_type = kContentMarketplace;
  for (size_t i = 0; kDisplayName[i] != 0; ++i) d.display_name[i] = static_cast<uint16_t>(kDisplayName[i]);
  std::memcpy(d.file_name, kPackageName, sizeof kPackageName);
  return d;
}

}  // namespace

Result<void> publish_skin_package(const fs::path& user_dir) {
  if (user_dir.empty()) return {};
  char type[9];
  std::snprintf(type, sizeof type, "%08X", kContentMarketplace);
  const fs::path package = user_dir / "content" / type / kPackageName;
  const std::vector<uint8_t> pack = skins::pack(skins::library_dir(user_dir));
  std::error_code ec;
  if (pack.empty()) {
    fs::remove_all(package, ec);
    if (ec) return Error{ErrorCode::IoError, "cannot delete " + package.string() + ": " + ec.message(), ""};
    return {};
  }
  // data.old and data.work are left by a run that ended with the pack open: they are of an older library.
  fs::remove_all(package / "data.old", ec);
  fs::remove_all(package / "data.work", ec);
  LR_TRY(atomic_write(package / "data" / "Skins.pck", std::as_bytes(std::span(pack))));
  const XCONTENT_DATA d = header();
  return atomic_write(package / "content.bin", std::as_bytes(std::span(&d, 1)));
}

}  // namespace lr::kernel
