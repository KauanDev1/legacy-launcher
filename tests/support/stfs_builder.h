// SPDX-License-Identifier: MIT
// Test helper: builds an in-memory STFS package with consecutive files, whose hash-table blocks are left
// zeroed (the reader never looks at them), or as a console writes a saved game (scattered()). Block placement uses its own level-0/1 formula so it is
// independent of StfsPackage::block_to_offset.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace lr::testing {

class StfsBuilder {
 public:
  StfsBuilder& magic(const char* m) { std::memcpy(magic_, m, 4); return *this; }
  StfsBuilder& read_only(bool v) { read_only_ = v; return *this; }
  // Writable; every file's blocks in reverse order, tied by the hash tables; of the two copies of a table the second is the
  // current one, except for every other group of blocks. The first copies lead nowhere.
  StfsBuilder& scattered() { scattered_ = true; read_only_ = false; return *this; }
  StfsBuilder& thumbnail(std::vector<std::byte> v) { thumbnail_ = std::move(v); return *this; }
  StfsBuilder& content_type(uint32_t v) { content_type_ = v; return *this; }
  StfsBuilder& title_id(uint32_t v) { title_id_ = v; return *this; }
  StfsBuilder& display_name(const std::u16string& v) { name_ = v; return *this; }
  StfsBuilder& add_dir(const std::string& name, int parent = -1) {
    entries_.push_back({name, true, parent, {}});
    return *this;
  }
  // Returns the entry index (usable as parent).
  int add_file(const std::string& name, std::vector<std::byte> data, int parent = -1) {
    entries_.push_back({name, false, parent, std::move(data)});
    return static_cast<int>(entries_.size()) - 1;
  }
  // Test hook: overwrite the parent index of the last entry written (raw, may be invalid).
  StfsBuilder& raw_parent_of(size_t index, int16_t parent) {
    entries_.at(index).parent = parent;
    return *this;
  }

  std::vector<std::byte> build() const {
    constexpr uint32_t kHeaderSize = 0x971A;
    const uint64_t base = 0xA000;  // round_up(kHeaderSize, 0x1000)
    const uint64_t mult = read_only_ ? 1 : 2;
    auto offset_of = [&](uint64_t b) {
      uint64_t blk = b + ((b + 170) / 170) * mult;       // level 0 hash tables
      if (b >= 170) blk += ((b + 28900) / 28900) * mult;  // level 1 hash tables
      return base + blk * 0x1000;
    };
    const uint32_t table_blocks = static_cast<uint32_t>((entries_.size() * 0x40 + 0xFFF) / 0x1000);
    const uint32_t table_count = table_blocks == 0 ? 1 : table_blocks;
    std::vector<uint32_t> starts;
    uint32_t next = table_count;
    for (auto& e : entries_) {
      starts.push_back(e.is_dir ? 0 : next);
      if (!e.is_dir) next += static_cast<uint32_t>((e.data.size() + 0xFFF) / 0x1000);
    }
    std::vector<std::byte> out(offset_of(next) + 0x1000, std::byte{0});
    auto put = [&](size_t at, const void* p, size_t n) { std::memcpy(&out[at], p, n); };
    auto be32 = [&](size_t at, uint32_t v) {
      for (int i = 0; i < 4; ++i) out[at + i] = std::byte(v >> (24 - 8 * i));
    };
    put(0, magic_, 4);
    be32(0x340, kHeaderSize);
    be32(0x344, content_type_);
    be32(0x360, title_id_);
    out[0x379] = std::byte{0x24};
    out[0x37A] = std::byte{3};
    out[0x37B] = std::byte(read_only_ ? 1 : scattered_ ? 2 : 0);
    be32(0x395, next);
    be32(0x1712, static_cast<uint32_t>(thumbnail_.size()));
    if (!thumbnail_.empty()) put(0x171A, thumbnail_.data(), thumbnail_.size());
    auto second = [](uint64_t group) { return group % 2 == 0; };
    // What the tables say comes after a block.
    auto link = [&](uint32_t block, uint32_t after) {
      const uint64_t group = block / 170, table = offset_of(group * 170) - 2 * 0x1000;
      const bool current = next <= 170 || second(group);
      for (int copy = 0; copy < 2; ++copy)
        be32(table + copy * 0x1000 + (block % 170) * 0x18 + 0x14, 0x80000000u | ((copy == 1) == current ? after : 0xFFFFFFu));
    };
    if (scattered_ && next > 170)
      for (uint64_t g = 0; g * 170 < next; ++g) be32(offset_of(170) - 4 * 0x1000 + 0x1000 + g * 0x18 + 0x14, second(g) ? 0x40000000u : 0);
    out[0x37C] = std::byte(table_count & 0xFF);
    out[0x37D] = std::byte(table_count >> 8);
    for (int i = 0; i < 3; ++i) out[0x37E + i] = std::byte{0};  // file table at block 0
    for (size_t i = 0; i < name_.size() && i < 64; ++i) {
      out[0x411 + 2 * i] = std::byte(name_[i] >> 8);
      out[0x411 + 2 * i + 1] = std::byte(name_[i] & 0xFF);
    }
    for (size_t i = 0; i < entries_.size(); ++i) {
      const auto& e = entries_[i];
      size_t block = i / 64, within = i % 64;
      size_t at = offset_of(block) + within * 0x40;
      put(at, e.name.data(), e.name.size());
      uint8_t flags = static_cast<uint8_t>(e.name.size()) | (scattered_ ? 0 : 0x40) | (e.is_dir ? 0x80 : 0);
      out[at + 0x28] = std::byte(flags);
      uint32_t nblocks = e.is_dir ? 0 : static_cast<uint32_t>((e.data.size() + 0xFFF) / 0x1000);
      for (int k = 0; k < 3; ++k) {
        out[at + 0x29 + k] = std::byte(nblocks >> (8 * k));
        out[at + 0x2F + k] = std::byte((scattered_ && nblocks != 0 ? starts[i] + nblocks - 1 : starts[i]) >> (8 * k));
      }
      uint16_t p = static_cast<uint16_t>(static_cast<int16_t>(e.parent));
      out[at + 0x32] = std::byte(p >> 8);
      out[at + 0x33] = std::byte(p & 0xFF);
      be32(at + 0x34, e.is_dir ? 0 : static_cast<uint32_t>(e.data.size()));
      if (!e.is_dir) {
        for (size_t k = 0; k < e.data.size(); k += 0x1000) {
          size_t n = std::min<size_t>(0x1000, e.data.size() - k);
          const uint32_t index = static_cast<uint32_t>(k / 0x1000), block = starts[i] + (scattered_ ? nblocks - 1 - index : index);
          std::memcpy(&out[offset_of(block)], &e.data[k], n);
          if (scattered_) link(block, index + 1 == nblocks ? 0xFFFFFF : block - 1);
        }
      }
    }
    return out;
  }

 private:
  struct Entry {
    std::string name;
    bool is_dir;
    int parent;
    std::vector<std::byte> data;
  };
  char magic_[4] = {'L', 'I', 'V', 'E'};
  bool read_only_ = true, scattered_ = false;
  std::vector<std::byte> thumbnail_;
  uint32_t content_type_ = 0x000D0000;
  uint32_t title_id_ = 0x584111F7;
  std::u16string name_ = u"Minecraft";
  std::vector<Entry> entries_;
};

}  // namespace lr::testing
