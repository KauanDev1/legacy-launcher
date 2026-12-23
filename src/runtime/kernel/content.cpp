// SPDX-License-Identifier: MIT
#include "runtime/kernel/content.h"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <span>
#include <system_error>
#include <utility>

#include "common/fs_util.h"

namespace lr::kernel {
namespace fs = std::filesystem;
namespace {

std::string lower(std::string_view s) {
  std::string r(s);
  for (char& c : r)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return r;
}

// A folder name for a guest file name: letters, digits, '_', '-' and inner dots stay, the rest becomes %XX. No guest
// name can leave the content folder or clash with another.
std::string host_name(const std::string& guest) {
  std::string out;
  for (size_t i = 0; i < guest.size(); ++i) {
    const char c = guest[i];
    const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                       c == '-' || (c == '.' && i != 0);
    if (plain) {
      out.push_back(c);
    } else {
      char hex[4];
      std::snprintf(hex, sizeof hex, "%%%02X", static_cast<unsigned>(static_cast<unsigned char>(c)));
      out += hex;
    }
  }
  return out;
}

std::vector<uint8_t> read_all(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

Error io_error(const std::string& what, const std::error_code& ec) {
  return Error{ErrorCode::IoError, what + ": " + ec.message(), ""};
}

// The files' contents reach the disk before the renames that make them current.
void sync_tree(const fs::path& dir) {
  std::error_code ec;
  for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const int fd = ::open(it->path().c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) continue;
    ::fsync(fd);
    ::close(fd);
  }
}

}  // namespace

fs::path ContentStore::package_dir(const ContentId& id) const {
  char type[9];
  std::snprintf(type, sizeof type, "%08X", id.type);
  return dir_ / type / host_name(id.file_name);
}

uint64_t ContentStore::free_bytes() const {
  std::error_code ec;
  const fs::space_info s = fs::space(dir_.parent_path(), ec);
  return ec ? 0 : s.available;
}

void ContentStore::recover(const fs::path& package) const {
  std::error_code ec;
  if (!fs::exists(package / "data", ec) && fs::exists(package / "data.old", ec))
    fs::rename(package / "data.old", package / "data", ec);
  fs::remove_all(package / "data.old", ec);
}

bool ContentStore::exists(const ContentId& id) const {
  if (!available() || id.file_name.empty()) return false;
  std::lock_guard lock(mutex_);
  const fs::path p = package_dir(id);
  recover(p);
  std::error_code ec;
  return fs::exists(p / "content.bin", ec) && fs::is_directory(p / "data", ec);
}

std::vector<std::vector<uint8_t>> ContentStore::list(uint32_t type) const {
  std::vector<std::vector<uint8_t>> out;
  if (!available()) return out;
  std::lock_guard lock(mutex_);
  std::error_code ec;
  std::vector<fs::path> packages;
  for (fs::directory_iterator it(package_dir({type, "x"}).parent_path(), ec), end; !ec && it != end; it.increment(ec))
    packages.push_back(it->path());
  std::sort(packages.begin(), packages.end());
  for (const fs::path& p : packages) {
    recover(p);
    if (fs::exists(p / "content.bin", ec) && fs::is_directory(p / "data", ec)) out.push_back(read_all(p / "content.bin"));
  }
  return out;
}

Result<void> ContentStore::open(std::string_view root, const ContentId& id, bool create, bool truncate,
                                const std::vector<uint8_t>& header) {
  if (!available() || root.empty() || id.file_name.empty())
    return Error{ErrorCode::NotFound, "no storage device or no name", ""};
  std::lock_guard lock(mutex_);
  const std::string key = lower(root);
  if (open_.count(key) != 0) return Error{ErrorCode::Internal, "the root name is in use", ""};
  const fs::path p = package_dir(id);
  for (const auto& [name, o] : open_)
    if (o.package == p) return Error{ErrorCode::Internal, "the package is open already", ""};
  recover(p);
  std::error_code ec;
  const bool found = fs::exists(p / "content.bin", ec) && fs::is_directory(p / "data", ec);
  if (!found && !create) return Error{ErrorCode::NotFound, "no such package", ""};

  const fs::path work = p / "data.work";
  fs::remove_all(work, ec);
  fs::create_directories(work, ec);
  if (ec) return io_error("cannot create " + work.string(), ec);
  if (found && !truncate) {
    fs::copy(p / "data", work, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec) return io_error("cannot copy " + (p / "data").string(), ec);
  }
  if (!found) LR_TRY(atomic_write(p / "content.bin", std::as_bytes(std::span<const uint8_t>(header))));

  Open o{p, "\\Device\\Content\\" + std::to_string(next_device_++)};
  vfs_.mount(o.device, work, false);
  vfs_.delete_symlink(std::string(root) + ":");
  vfs_.create_symlink(std::string(root) + ":", o.device);
  open_.emplace(key, std::move(o));
  return {};
}

Result<void> ContentStore::commit(const fs::path& package) const {
  const fs::path data = package / "data", work = package / "data.work", old = package / "data.old";
  sync_tree(work);
  std::error_code ec;
  fs::remove_all(old, ec);
  if (fs::exists(data, ec)) {
    fs::rename(data, old, ec);
    if (ec) return io_error("cannot replace " + data.string(), ec);
  }
  fs::rename(work, data, ec);
  if (ec) {
    const Error e = io_error("cannot save " + data.string(), ec);
    fs::rename(old, data, ec);
    return e;
  }
  fs::remove_all(old, ec);
  return {};
}

Result<void> ContentStore::close(std::string_view root) {
  std::lock_guard lock(mutex_);
  const auto it = open_.find(lower(root));
  if (it == open_.end()) return Error{ErrorCode::NotFound, "nothing is open under this name", ""};
  const Open o = it->second;
  open_.erase(it);
  vfs_.delete_symlink(std::string(root) + ":");
  vfs_.unmount(o.device);
  return commit(o.package);
}

Result<void> ContentStore::flush(std::string_view root) {
  std::lock_guard lock(mutex_);
  const auto it = open_.find(lower(root));
  if (it == open_.end()) return Error{ErrorCode::NotFound, "nothing is open under this name", ""};
  // The guest goes on working in data.work, so what is committed is a copy of it.
  const fs::path p = it->second.package, work = p / "data.work", keep = p / "data.open";
  std::error_code ec;
  fs::remove_all(keep, ec);
  fs::rename(work, keep, ec);
  if (!ec) fs::copy(keep, work, fs::copy_options::recursive, ec);
  Result<void> r = ec ? Result<void>(io_error("cannot save " + p.string(), ec)) : commit(p);
  fs::remove_all(work, ec);
  fs::rename(keep, work, ec);  // open files stay the guest's own
  return r;
}

Result<void> ContentStore::remove(const ContentId& id) {
  if (!exists(id)) return Error{ErrorCode::NotFound, "no such package", ""};
  std::lock_guard lock(mutex_);
  const fs::path p = package_dir(id);
  for (const auto& [name, o] : open_)
    if (o.package == p) return Error{ErrorCode::Internal, "the package is open", ""};
  std::error_code ec;
  fs::remove_all(p, ec);
  if (ec) return io_error("cannot delete " + p.string(), ec);
  return {};
}

Result<void> ContentStore::set_thumbnail(const ContentId& id, const std::vector<uint8_t>& png) {
  if (!available() || id.file_name.empty()) return Error{ErrorCode::NotFound, "no storage device", ""};
  std::lock_guard lock(mutex_);
  const fs::path p = package_dir(id);
  std::error_code ec;
  if (!fs::exists(p / "content.bin", ec)) return Error{ErrorCode::NotFound, "no such package", ""};
  return atomic_write(p / "thumbnail.png", std::as_bytes(std::span<const uint8_t>(png)));
}

std::optional<std::vector<uint8_t>> ContentStore::thumbnail(const ContentId& id) const {
  if (!available() || id.file_name.empty()) return std::nullopt;
  std::lock_guard lock(mutex_);
  const fs::path p = package_dir(id) / "thumbnail.png";
  std::error_code ec;
  if (!fs::exists(p, ec)) return std::nullopt;
  return read_all(p);
}

}  // namespace lr::kernel
