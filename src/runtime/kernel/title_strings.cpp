// SPDX-License-Identifier: MIT
#include "runtime/kernel/title_strings.h"

namespace lr::kernel {
namespace {

constexpr uint32_t kMagic = 0x58444246, kStringsMagic = 0x58535452;  // "XDBF", "XSTR"
constexpr size_t kHeader = 24, kEntry = 18, kFreeEntry = 8, kStringsHeader = 14;
constexpr uint16_t kStringsSection = 3;
constexpr uint32_t kEnglish = 1;

uint16_t be16(std::span<const uint8_t> d, size_t at) { return static_cast<uint16_t>(d[at] << 8 | d[at + 1]); }
uint32_t be32(std::span<const uint8_t> d, size_t at) { return static_cast<uint32_t>(be16(d, at)) << 16 | be16(d, at + 2); }

// The table of one language; empty: none.
std::span<const uint8_t> table_of(std::span<const uint8_t> d, uint32_t language) {
  if (d.size() < kHeader || be32(d, 0) != kMagic) return {};
  const uint64_t data = kHeader + uint64_t{be32(d, 8)} * kEntry + uint64_t{be32(d, 16)} * kFreeEntry;
  for (uint64_t i = 0, at = kHeader; i < be32(d, 12) && at + kEntry <= d.size(); ++i, at += kEntry) {
    if (be16(d, at) != kStringsSection || be32(d, at + 2) != 0 || be32(d, at + 6) != language) continue;
    const uint64_t begin = data + be32(d, at + 10), size = be32(d, at + 14);
    if (begin + size > d.size() || size < kStringsHeader || be32(d, begin) != kStringsMagic) return {};
    return d.subspan(begin, size);
  }
  return {};
}

std::u16string from_utf8(std::span<const uint8_t> s) {
  std::u16string out;
  for (size_t i = 0; i < s.size();) {
    const uint8_t c = s[i++];
    const int more = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
    uint32_t v = more <= 0 ? c : c & (0x3Fu >> more);
    int got = 0;
    while (got < more && i < s.size() && (s[i] & 0xC0) == 0x80) v = v << 6 | (s[i++] & 0x3F), ++got;
    if (got != more || v > 0x10FFFF) v = 0xFFFD;
    if (v >= 0x10000) {
      out += static_cast<char16_t>(0xD800 + ((v - 0x10000) >> 10));
      v = 0xDC00 + ((v - 0x10000) & 0x3FF);
    }
    out += static_cast<char16_t>(v);
  }
  return out;
}

std::optional<std::u16string> find(std::span<const uint8_t> table, uint16_t id) {
  if (table.empty()) return std::nullopt;
  const uint16_t count = be16(table, 12);
  for (size_t i = 0, at = kStringsHeader; i < count && at + 4 <= table.size(); ++i) {
    const size_t size = be16(table, at + 2);
    if (at + 4 + size > table.size()) break;
    if (be16(table, at) == id) return from_utf8(table.subspan(at + 4, size));
    at += 4 + size;
  }
  return std::nullopt;
}

}  // namespace

std::optional<std::u16string> title_string(std::span<const uint8_t> xdbf, uint32_t language, uint16_t id) {
  if (auto s = find(table_of(xdbf, language), id)) return s;
  return find(table_of(xdbf, kEnglish), id);
}

}  // namespace lr::kernel
