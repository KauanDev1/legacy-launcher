// SPDX-License-Identifier: MIT
#include "common/player.h"

#include <fstream>
#include <span>
#include <system_error>

#include "common/fs_util.h"

namespace lr::player {
namespace {
std::filesystem::path file(const std::filesystem::path& user_dir) { return user_dir / "nick.txt"; }
}  // namespace

std::string clean_nick(std::string_view text) {
  std::string out;
  for (const char c : text) {
    const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (out.size() < kMaxNick && (plain || (c == ' ' && !out.empty() && out.back() != ' '))) out += c;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

std::string load_nick(const std::filesystem::path& user_dir) {
  std::string line;
  if (std::ifstream in(file(user_dir)); in) std::getline(in, line);
  line = clean_nick(line);
  return line.empty() ? kDefaultNick : line;
}

Result<void> save_nick(const std::filesystem::path& user_dir, std::string_view text) {
  const std::string nick = clean_nick(text);
  if (!nick.empty()) return atomic_write(file(user_dir), std::as_bytes(std::span(nick)));
  std::error_code ec;
  std::filesystem::remove(file(user_dir), ec);
  if (ec) return Error{ErrorCode::IoError, "não foi possível apagar o nick: " + ec.message(), ""};
  return {};
}

}  // namespace lr::player
