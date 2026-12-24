// SPDX-License-Identifier: MIT
// The launcher's worlds (pipeline/worlds.h). The saves here are made up.
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "pipeline/worlds.h"
#include "runtime/kernel/content.h"
#include "support/stfs_builder.h"
#include "support/temp_dir.h"

using namespace lr;
namespace fs = std::filesystem;
using Bytes = std::vector<std::byte>;

namespace {

Bytes save(size_t size, uint8_t seed) {
  Bytes b(size);
  for (size_t i = 0; i < size; ++i) b[i] = static_cast<std::byte>(i * 31 + seed);
  const uint32_t packed = static_cast<uint32_t>(size - 100);
  for (int i = 0; i < 4; ++i) b[static_cast<size_t>(i)] = static_cast<std::byte>(packed >> (24 - 8 * i));
  for (size_t i = 4; i < 8; ++i) b[i] = std::byte{0};
  return b;
}
void write(const fs::path& p, const Bytes& b) {
  std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}
Bytes read(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  const std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  Bytes b(s.size());
  std::memcpy(b.data(), s.data(), s.size());
  return b;
}
testing::StfsBuilder console_save(const Bytes& data) {
  testing::StfsBuilder sb;
  sb.magic("CON ").scattered().content_type(1).display_name(u"Ilha do João").thumbnail(Bytes(50, std::byte{7}));
  sb.add_file("savegame.dat", data);
  return sb;
}

}  // namespace

TEST_CASE("a world from a console becomes one of the game's", "[unit][worlds]") {
  testing::TempDir tmp;
  const fs::path dir = worlds::library_dir(tmp.path / "user");
  const Bytes data = save(900'000, 1);
  write(tmp.path / "Save1", console_save(data).build());
  const auto w = worlds::add(dir, tmp.path / "Save1");
  REQUIRE(w.ok());
  CHECK(w.value().name == "Ilha do João");
  CHECK(w.value().bytes == data.size());
  CHECK(read(w.value().thumbnail) == Bytes(50, std::byte{7}));
  CHECK(read(dir / w.value().folder / "data" / "savegame.dat") == data);

  // As the game asks for it.
  kernel::Vfs vfs;
  const kernel::ContentStore store(vfs, tmp.path / "user" / "content");
  const auto headers = store.list(1);
  REQUIRE(headers.size() == 1);
  kernel::XCONTENT_DATA d;
  REQUIRE(headers[0].size() == sizeof d);
  std::memcpy(&d, headers[0].data(), sizeof d);
  CHECK(d.device_id == kernel::kContentDeviceId);
  CHECK(d.content_type == 1u);
  CHECK(d.display_name[0] == u'I');
  CHECK(d.display_name[10] == u'ã');
  CHECK(std::string(d.file_name) == w.value().folder);
  CHECK(store.exists({1, d.file_name}));
}

TEST_CASE("a copy of a world brings it back, beside the first", "[unit][worlds]") {
  testing::TempDir tmp;
  const fs::path dir = tmp.path / "worlds", copy = tmp.path / "x.lrworld";
  const Bytes data = save(20'000, 5);
  write(tmp.path / "Save1", console_save(data).build());
  const auto first = worlds::add(dir, tmp.path / "Save1").value();
  REQUIRE(worlds::save_copy(dir, first.folder, copy).ok());
  const auto second = worlds::add(dir, copy);
  REQUIRE(second.ok());
  CHECK(second.value().folder != first.folder);
  CHECK(second.value().name == "Ilha do João");
  CHECK(read(dir / second.value().folder / "data" / "savegame.dat") == data);
  CHECK(read(second.value().thumbnail).size() == 50);
  CHECK(worlds::list(dir).size() == 2);
  CHECK(worlds::copy_name(first) == "Ilha do João.lrworld");
  CHECK(worlds::copy_name({"", "../a/b", {}, 0, {}}) == "ab.lrworld");
  CHECK_FALSE(worlds::save_copy(dir, "nada", copy).ok());

  Bytes cut = read(copy);
  cut.resize(30);
  write(copy, cut);
  CHECK_FALSE(worlds::add(dir, copy).ok());
}

TEST_CASE("a bare save is named after its file", "[unit][worlds]") {
  testing::TempDir tmp;
  write(tmp.path / "Castelo.dat", save(5000, 2));
  const auto w = worlds::add(tmp.path / "worlds", tmp.path / "Castelo.dat");
  REQUIRE(w.ok());
  CHECK(w.value().name == "Castelo");
  CHECK(w.value().thumbnail.empty());
}

TEST_CASE("what is not a world is refused and leaves nothing", "[unit][worlds]") {
  testing::TempDir tmp;
  const fs::path dir = tmp.path / "worlds", f = tmp.path / "f";
  const auto refused = [&](const Bytes& b) {
    write(f, b);
    const auto r = worlds::add(dir, f);
    return !r && worlds::list(dir).empty();
  };
  CHECK(refused({}));
  CHECK(refused(Bytes(5000, std::byte{0x41})));
  CHECK(refused(Bytes{std::byte{'P'}, std::byte{'K'}, std::byte{3}, std::byte{4}, std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0}}));
  const Bytes data = save(5000, 1);
  CHECK(refused(console_save(data).title_id(0x12345678).build()));
  CHECK(refused(console_save(data).content_type(2).build()));
  CHECK(refused(testing::StfsBuilder().content_type(1).add_dir("a").build()));
  Bytes cut = console_save(save(100'000, 1)).build();
  cut.resize(cut.size() / 2);
  CHECK(refused(cut));
  CHECK_FALSE(worlds::add(dir, tmp.path / "missing").ok());
}
