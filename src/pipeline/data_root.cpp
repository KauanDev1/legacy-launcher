// SPDX-License-Identifier: MIT
#include "pipeline/data_root.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string_view>
#include <system_error>

#include "common/fs_util.h"

namespace lr::pipeline {

namespace fs = std::filesystem;

Result<void> claim_data_root(const DataPaths& paths) {
  const fs::path marker = paths.root / ".legacyrecomp";
  std::error_code ec;
  if (fs::exists(marker, ec)) return {};
  const bool earlier_install = fs::exists(paths.state_file, ec) || fs::exists(paths.game / ".extracted", ec);
  if (!earlier_install) {
    for (const fs::path& dir : {paths.game, paths.generated, paths.build}) {
      const fs::file_status st = fs::status(dir, ec);
      if (st.type() == fs::file_type::not_found) continue;
      // Anything there but an empty folder (also one we cannot read) is not ours to delete.
      if (fs::is_directory(st) && fs::is_empty(dir, ec) && !ec) continue;
      return Error{ErrorCode::IoError, dir.string() + " already exists and was not created by LegacyRecomp",
                   "installing would delete it: choose another data folder with --root, or move it away"};
    }
  }
  static constexpr std::string_view kText =
      "LegacyRecomp data folder: the installer deletes and rewrites game/ and work/.\n";
  return atomic_write(marker, std::as_bytes(std::span<const char>(kText.data(), kText.size())));
}

}  // namespace lr::pipeline
