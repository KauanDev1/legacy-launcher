// SPDX-License-Identifier: MIT
#include "pipeline/worlds.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <ctime>
#include <fstream>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

#include "common/fs_util.h"
#include "formats/reader.h"
#include "formats/stfs.h"

namespace lr::worlds {
namespace fs = std::filesystem;
namespace {

constexpr uint32_t kSavedGame = 1, kTitleId = 0x584111F7, kDevice = 1;
constexpr char kSaveFile[] = "savegame.dat";
// XCONTENT_DATA (runtime/kernel/content.h): device, type, the name in UTF-16BE and the package's name.
constexpr size_t kHeaderSize = 0x134, kNameAt = 8, kNameUnits = 128, kFileNameAt = 0x108, kFileNameSize = 42;
// save_copy(): the magic, two sizes (big endian), the name in UTF-8, the picture and the save.
constexpr std::string_view kMagic = "LRWORLD1";
constexpr size_t kMaxNameBytes = 512, kMaxThumbnail = 1u << 20;

using Bytes = std::vector<std::byte>;

uint32_t be32(std::span<const std::byte> b, size_t at) {
  uint32_t v = 0;
  for (size_t i = 0; i < 4; ++i) v = v << 8 | static_cast<uint32_t>(b[at + i]);
  return v;
}
void put32(std::span<std::byte> b, size_t at, uint32_t v) {
  for (size_t i = 0; i < 4; ++i) b[at + i] = static_cast<std::byte>(v >> (24 - 8 * i));
}
bool starts_with(std::span<const std::byte> b, std::string_view s) { return b.size() >= s.size() && std::memcmp(b.data(), s.data(), s.size()) == 0; }

std::string to_utf8(std::u16string_view s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    uint32_t c = s[i];
    if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00u);
    else if (c >= 0xD800 && c < 0xE000) continue;
    if (c < 0x80) {
      out += static_cast<char>(c);
      continue;
    }
    const int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    out += static_cast<char>((0xF00u >> (more + 1) & 0xFF) | c >> (6 * more));
    for (int k = more - 1; k >= 0; --k) out += static_cast<char>(0x80 | (c >> (6 * k) & 0x3F));
  }
  return out;
}

// What is not UTF-8 is dropped.
std::u16string to_utf16(std::string_view s) {
  std::u16string out;
  for (size_t i = 0; i < s.size();) {
    const auto lead = static_cast<uint8_t>(s[i++]);
    const int more = lead < 0x80 ? 0 : lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : -1;
    if (more < 0) continue;
    uint32_t c = more == 0 ? lead : lead & (0x3Fu >> more);
    int k = 0;
    for (; k < more && i < s.size() && (static_cast<uint8_t>(s[i]) & 0xC0) == 0x80; ++k) c = c << 6 | (static_cast<uint8_t>(s[i++]) & 0x3F);
    if (k < more || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) continue;
    if (c >= 0x10000) {
      out += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10));
      c = 0xDC00 + ((c - 0x10000) & 0x3FF);
    }
    out += static_cast<char16_t>(c);
  }
  return out;
}

Bytes read_file(const fs::path& path) {
  auto reader = formats::FileReader::open(path);
  if (!reader || reader.value()->size() > kMaxFileBytes) return {};
  auto all = formats::read_all(*reader.value());
  return all ? std::move(all.value()) : Bytes{};
}

Error unusable(std::string message) { return Error{ErrorCode::InvalidFormat, std::move(message), ""}; }

struct Contents {
  std::string name;
  Bytes thumbnail, save;
};

Result<Contents> from_package(formats::IReader& reader) {
  auto package = formats::StfsPackage::open(reader);
  if (!package) return unusable("O arquivo do mundo está corrompido ou incompleto.");
  const formats::StfsHeader& h = package.value().header();
  if (h.title_id != kTitleId) return unusable("Este arquivo é de outro jogo ou de outra edição do Minecraft.");
  if (h.content_type != kSavedGame) return unusable("Este arquivo do Xbox 360 não é um mundo salvo.");
  auto file = package.value().open_file(kSaveFile);
  if (!file) return unusable("Não há um mundo que dê para ler dentro deste arquivo.");
  if (file.value()->size() > kMaxFileBytes) return unusable("O mundo é grande demais.");
  auto save = formats::read_all(*file.value());
  if (!save) return unusable("O arquivo do mundo está corrompido ou incompleto.");
  return Contents{to_utf8(h.display_name), h.thumbnail, std::move(save.value())};
}

Result<Contents> from_copy(const Bytes& all) {
  constexpr size_t kSizes = kMagic.size(), kData = kSizes + 8;
  if (all.size() < kData) return unusable("O arquivo do mundo está incompleto.");
  const size_t name = be32(all, kSizes), thumbnail = be32(all, kSizes + 4);
  if (name > kMaxNameBytes || thumbnail > kMaxThumbnail || all.size() - kData <= name + thumbnail) return unusable("O arquivo do mundo está incompleto.");
  const auto at = [&](size_t n) { return all.begin() + static_cast<std::ptrdiff_t>(kData + n); };
  return Contents{std::string(reinterpret_cast<const char*>(all.data()) + kData, name), Bytes(at(name), at(name + thumbnail)), Bytes(at(name + thumbnail), all.end())};
}

// savegame.dat: the size of what is compressed, 0, and the size it had (64 bits); then the data, in whole sectors.
bool is_save(const Bytes& all) {
  constexpr size_t kPrefix = 12, kSlack = 4096;
  if (all.size() <= kPrefix) return false;
  const size_t packed = be32(all, 0);
  return packed != 0 && packed <= all.size() && all.size() - packed <= kSlack && be32(all, 4) == 0 && be32(all, 8) != 0;
}

Result<Contents> read_world(const fs::path& source) {
  auto reader = formats::FileReader::open(source);
  if (!reader) return Error{ErrorCode::IoError, "Não foi possível abrir o arquivo.", ""};
  if (reader.value()->size() > kMaxFileBytes) return unusable("O arquivo é grande demais para ser um mundo.");
  std::array<std::byte, 8> head{};
  if (reader.value()->size() < head.size() || !reader.value()->read(0, head)) return unusable("Este arquivo não é um mundo.");
  if (starts_with(head, "CON ") || starts_with(head, "LIVE") || starts_with(head, "PIRS")) return from_package(*reader.value());
  if (starts_with(head, "PK") || starts_with(head, "Rar!") || starts_with(head, "7z\xBC\xAF"))
    return unusable("Este arquivo está compactado. Extraia-o e escolha o mundo que está dentro.");
  auto all = formats::read_all(*reader.value());
  if (!all) return Error{ErrorCode::IoError, "Não foi possível ler o arquivo.", ""};
  if (starts_with(head, kMagic)) return from_copy(all.value());
  if (is_save(all.value())) return Contents{{}, {}, std::move(all.value())};
  return unusable("Este arquivo não é um mundo do Minecraft: Xbox 360 Edition.");
}

World describe(const fs::path& package) {
  World w;
  w.folder = package.filename().string();
  const Bytes header = read_file(package / "content.bin");
  std::u16string name;
  for (size_t i = 0; header.size() >= kHeaderSize && i < kNameUnits; ++i) {
    const auto c = static_cast<char16_t>(static_cast<unsigned>(header[kNameAt + 2 * i]) << 8 | static_cast<unsigned>(header[kNameAt + 2 * i + 1]));
    if (c == 0) break;
    name += c;
  }
  w.name = to_utf8(name);
  std::error_code ec;
  if (fs::exists(package / "thumbnail.png", ec)) w.thumbnail = package / "thumbnail.png";
  if (const auto n = fs::file_size(package / "data" / kSaveFile, ec); !ec) w.bytes = n;
  w.changed = fs::last_write_time(package / "data" / kSaveFile, ec);
  return w;
}

// "Save20261224001701.bin", as the game names its own: by the time, a second later while taken.
fs::path free_package(const fs::path& dir) {
  for (std::time_t t = std::time(nullptr);; ++t) {
    std::tm tm{};
    localtime_r(&t, &tm);
    char name[32];
    std::strftime(name, sizeof name, "Save%Y%m%d%H%M%S.bin", &tm);
    std::error_code ec;
    if (!fs::exists(dir / name, ec)) return dir / name;
  }
}

}  // namespace

fs::path library_dir(const fs::path& user_dir) { return user_dir / "content" / "00000001"; }

std::vector<World> list(const fs::path& dir) {
  std::vector<World> out;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code none;
    if (fs::is_regular_file(it->path() / "content.bin", none) && fs::is_regular_file(it->path() / "data" / kSaveFile, none))
      out.push_back(describe(it->path()));
  }
  std::sort(out.begin(), out.end(), [](const World& a, const World& b) { return a.changed != b.changed ? a.changed > b.changed : a.folder > b.folder; });
  return out;
}

Result<World> add(const fs::path& dir, const fs::path& source) {
  LR_TRY_ASSIGN(contents, read_world(source));
  std::u16string name = to_utf16(contents.name);
  std::erase_if(name, [](char16_t c) { return c < 0x20; });
  if (name.empty()) name = to_utf16(source.stem().string());
  if (name.empty()) name = u"Mundo importado";
  if (name.size() >= kNameUnits) name.resize(kNameUnits - 1);

  const fs::path package = free_package(dir);
  std::array<std::byte, kHeaderSize> header{};
  put32(header, 0, kDevice);
  put32(header, 4, kSavedGame);
  for (size_t i = 0; i < name.size(); ++i) {
    header[kNameAt + 2 * i] = static_cast<std::byte>(name[i] >> 8);
    header[kNameAt + 2 * i + 1] = static_cast<std::byte>(name[i] & 0xFF);
  }
  const std::string file_name = package.filename().string();
  std::memcpy(header.data() + kFileNameAt, file_name.data(), std::min(file_name.size(), kFileNameSize));

  // content.bin makes it a package: last.
  Result<void> r = atomic_write(package / "data" / kSaveFile, contents.save);
  if (r && !contents.thumbnail.empty()) r = atomic_write(package / "thumbnail.png", contents.thumbnail);
  if (r) r = atomic_write(package / "content.bin", header);
  if (!r) {
    std::error_code ec;
    fs::remove_all(package, ec);
    return Error{ErrorCode::IoError, "Não foi possível gravar o mundo: " + r.error().message, ""};
  }
  return describe(package);
}

Result<void> save_copy(const fs::path& dir, const std::string& folder, const fs::path& destination) {
  const fs::path package = dir / folder;
  const World w = describe(package);
  const Bytes save = read_file(package / "data" / kSaveFile);
  if (save.empty()) return Error{ErrorCode::IoError, "Não foi possível ler o mundo.", ""};
  Bytes thumbnail = read_file(package / "thumbnail.png");
  if (thumbnail.size() > kMaxThumbnail) thumbnail.clear();
  const std::string name = w.name.substr(0, kMaxNameBytes);
  Bytes all(kMagic.size() + 8);
  std::memcpy(all.data(), kMagic.data(), kMagic.size());
  put32(all, kMagic.size(), static_cast<uint32_t>(name.size()));
  put32(all, kMagic.size() + 4, static_cast<uint32_t>(thumbnail.size()));
  const auto text = std::as_bytes(std::span(name));
  all.insert(all.end(), text.begin(), text.end());
  all.insert(all.end(), thumbnail.begin(), thumbnail.end());
  all.insert(all.end(), save.begin(), save.end());
  if (const auto r = atomic_write(destination, all); !r) return Error{ErrorCode::IoError, "Não foi possível gravar a cópia: " + r.error().message, ""};
  return {};
}

std::string copy_name(const World& world) {
  std::string out;
  for (const char c : world.name)
    if (static_cast<uint8_t>(c) >= 0x20 && c != '/' && c != '\\' && c != 0x7F) out += c;
  while (!out.empty() && out.front() == '.') out.erase(out.begin());
  return (out.empty() ? "Mundo" : out) + kCopyExtension;
}

}  // namespace lr::worlds
