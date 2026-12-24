// SPDX-License-Identifier: MIT
#include "common/skins.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <system_error>

#include "common/fs_util.h"

// PNG in and out: stb (thirdparty/stb, ADR 0002); a system include, its warnings are not ours.
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

namespace lr::skins {
namespace fs = std::filesystem;
namespace {

Error bad(std::string message) { return Error{ErrorCode::InvalidFormat, std::move(message), ""}; }

uint8_t* pixel(Image& im, int x, int y) { return im.rgba.data() + static_cast<size_t>((y * im.width + x) * 4); }
const uint8_t* pixel(const Image& im, int x, int y) {
  return im.rgba.data() + static_cast<size_t>((y * im.width + x) * 4);
}

Image blank(int width, int height) {
  return Image{width, height, std::vector<uint8_t>(static_cast<size_t>(width * height * 4), 0)};
}

// `from` painted over `to`.
void over(uint8_t* to, const uint8_t* from) {
  const uint32_t sa = from[3], rest = to[3] * (255 - sa), alpha = sa * 255 + rest;
  if (alpha == 0) return;
  for (int c = 0; c < 3; ++c) to[c] = static_cast<uint8_t>((from[c] * sa * 255 + to[c] * rest + alpha / 2) / alpha);
  to[3] = static_cast<uint8_t>((alpha + 127) / 255);
}

// The w x h rectangle of `src` at (sx, sy) painted over `dst` at (dx, dy).
void paint(Image& dst, int dx, int dy, const Image& src, int sx, int sy, int w, int h, bool mirrored = false) {
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
      over(pixel(dst, dx + x, dy + y), pixel(src, sx + (mirrored ? w - 1 - x : x), sy + y));
}

// The right arm of a "slim" skin is 3 pixels wide: the columns nothing of it uses are empty.
bool slim_arms(const Image& im) {
  bool any = false;
  for (int y = 20; y < 32; ++y) {
    for (int x = 54; x < 56; ++x)
      if (pixel(im, x, y)[3] != 0) return false;
    for (int x = 44; x < 47; ++x) any = any || pixel(im, x, y)[3] != 0;
  }
  return any;
}

// Its six faces, spread over the places of a 4-pixel arm: a 3 wide face gets its middle column twice.
void widen_arm(Image& im) {
  const Image from = im;
  struct Face {
    int from_x, width, to_x, to_width, y, height;
  };
  constexpr Face kFaces[] = {{44, 3, 44, 4, 16, 4},  {47, 3, 48, 4, 16, 4},  {44, 3, 44, 4, 20, 12},
                             {47, 4, 48, 4, 20, 12}, {51, 3, 52, 4, 20, 12}};
  for (const Face& f : kFaces)
    for (int y = f.y; y < f.y + f.height; ++y)
      for (int x = 0; x < f.to_width; ++x) {
        const int column = f.width == f.to_width ? x : (x < 2 ? x : x - 1);
        std::copy_n(pixel(from, f.from_x + column, y), 4, pixel(im, f.to_x + x, y));
      }
}

std::optional<std::vector<uint8_t>> read_file(const fs::path& p, size_t limit) {
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return std::nullopt;
  std::ifstream f(p, std::ios::binary);
  if (!f) return std::nullopt;
  std::vector<uint8_t> out(limit + 1);
  f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
  if (f.bad()) return std::nullopt;
  out.resize(static_cast<size_t>(f.gcount()));
  return out;
}

// The next code point of `s` from `i`; bytes that are not UTF-8 are '?'.
char32_t next_char(std::string_view s, size_t& i) {
  const auto lead = static_cast<unsigned char>(s[i++]);
  if (lead < 0x80) return lead;
  const int more = lead >= 0xF0 && lead <= 0xF4 ? 3 : lead >= 0xE0 && lead < 0xF0 ? 2 : lead >= 0xC2 && lead < 0xE0 ? 1 : 0;
  if (more == 0) return U'?';
  char32_t c = lead & (0x3F >> more);
  for (int k = 0; k < more; ++k) {
    if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) return U'?';
    c = c << 6 | (static_cast<unsigned char>(s[i++]) & 0x3F);
  }
  const bool overlong = (more == 2 && c < 0x800) || (more == 3 && c < 0x10000);
  return overlong || (c >= 0xD800 && c < 0xE000) || c > 0x10FFFF ? U'?' : c;
}

void append_utf8(std::string& out, char32_t c) {
  if (c < 0x80) {
    out += static_cast<char>(c);
    return;
  }
  const int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
  out += static_cast<char>((0x00F0E0C0u >> ((more - 1) * 8) & 0xFF) | c >> (more * 6));
  for (int k = more - 1; k >= 0; --k) out += static_cast<char>(0x80 | (c >> (k * 6) & 0x3F));
}

// One line, no spaces around it, at most kMaxNameChars characters.
std::string clean_name(std::string_view raw) {
  std::string out;
  size_t count = 0;
  bool space = false;
  for (size_t i = 0; i < raw.size() && count < kMaxNameChars;) {
    const char32_t c = next_char(raw, i);
    if (c <= 0x20 || c == 0x7F) {
      space = !out.empty();
      continue;
    }
    if (space) {
      out += ' ';
      if (++count == kMaxNameChars) break;
      space = false;
    }
    append_utf8(out, c);
    ++count;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out.empty() ? "Skin" : out;
}

fs::path file_of(const fs::path& dir, uint32_t id, const char* extension) {
  char name[16];
  std::snprintf(name, sizeof name, "%08u", id);
  return dir / (std::string(name) + extension);
}

std::optional<uint32_t> number(std::string_view s) {
  uint32_t v = 0;
  const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  return r.ec == std::errc() && r.ptr == s.data() + s.size() ? std::optional(v) : std::nullopt;
}

// --- The pack ------------------------------------------------------------------------------------------------------

void put32(std::vector<uint8_t>& out, uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(v >> shift));
}

// Length in 16-bit units, the units (big-endian) and four zero bytes.
void put_string(std::vector<uint8_t>& out, std::string_view utf8) {
  std::u16string s;
  for (size_t i = 0; i < utf8.size();) {
    const char32_t c = next_char(utf8, i);
    if (c < 0x10000) {
      s += static_cast<char16_t>(c);
    } else {
      s += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10));
      s += static_cast<char16_t>(0xDC00 + ((c - 0x10000) & 0x3FF));
    }
  }
  put32(out, static_cast<uint32_t>(s.size()));
  for (const char16_t u : s) {
    out.push_back(static_cast<uint8_t>(u >> 8));
    out.push_back(static_cast<uint8_t>(u));
  }
  put32(out, 0);
}

}  // namespace

Image front_view(const Image& skin) {
  Image out = blank(16, 32);
  if (skin.width != kWidth || skin.height != kHeight) return out;
  paint(out, 4, 0, skin, 8, 8, 8, 8);              // face
  paint(out, 4, 0, skin, 40, 8, 8, 8);             // hat
  paint(out, 4, 8, skin, 20, 20, 8, 12);           // body
  paint(out, 0, 8, skin, 44, 20, 4, 12);           // right arm
  paint(out, 12, 8, skin, 44, 20, 4, 12, true);    // left arm
  paint(out, 4, 20, skin, 4, 20, 4, 12);           // right leg
  paint(out, 8, 20, skin, 4, 20, 4, 12, true);     // left leg
  return out;
}

Result<Image> to_classic(const Image& image) {
  if (image.width != kWidth || (image.height != kHeight && image.height != 64) ||
      image.rgba.size() != static_cast<size_t>(image.width * image.height * 4))
    return bad("A skin precisa ter 64x32 ou 64x64 pixels; esta imagem tem " + std::to_string(image.width) + "x" +
               std::to_string(image.height) + ".");
  if (image.height == kHeight) return image;
  Image out{kWidth, kHeight, {image.rgba.begin(), image.rgba.begin() + kWidth * kHeight * 4}};
  paint(out, 0, 16, image, 0, 32, 56, 16);  // trouser leg, jacket and sleeve of the right side
  if (slim_arms(out)) widen_arm(out);
  return out;
}

Result<Image> decode_png(std::span<const uint8_t> file) {
  constexpr int kLargest = 1024;
  const Error not_png = bad("Este arquivo não é uma imagem PNG que se possa ler.");
  if (file.empty() || file.size() > kMaxFileBytes) return not_png;
  const int length = static_cast<int>(file.size());
  int width = 0, height = 0, channels = 0;
  if (stbi_info_from_memory(file.data(), length, &width, &height, &channels) == 0 || width > kLargest || height > kLargest) return not_png;
  uint8_t* data = stbi_load_from_memory(file.data(), length, &width, &height, &channels, 4);
  if (data == nullptr) return not_png;
  Image image{width, height, {data, data + static_cast<size_t>(width) * static_cast<size_t>(height) * 4}};
  stbi_image_free(data);
  return image;
}

Result<Image> from_png(std::span<const uint8_t> file) {
  const Error not_png = bad("Este arquivo não é uma imagem PNG que se possa ler.");
  if (file.size() > kMaxFileBytes) return bad("Arquivo grande demais para ser uma skin (mais de 1 MB).");
  const int length = static_cast<int>(file.size());
  int width = 0, height = 0, channels = 0;
  // The size first: nothing is decoded of a picture that would be refused.
  if (stbi_info_from_memory(file.data(), length, &width, &height, &channels) == 0) return not_png;
  if (width != kWidth || (height != kHeight && height != 64)) return to_classic(Image{width, height, {}});
  uint8_t* data = stbi_load_from_memory(file.data(), length, &width, &height, &channels, 4);
  if (data == nullptr) return not_png;
  Image image{width, height, {data, data + static_cast<size_t>(width * height * 4)}};
  stbi_image_free(data);
  return to_classic(image);
}

std::vector<uint8_t> to_png(const Image& image) {
  std::vector<uint8_t> png;
  const auto append = [](void* out, void* data, int size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    static_cast<std::vector<uint8_t>*>(out)->insert(static_cast<std::vector<uint8_t>*>(out)->end(), bytes, bytes + size);
  };
  if (stbi_write_png_to_func(append, &png, image.width, image.height, 4, image.rgba.data(), image.width * 4) == 0)
    png.clear();
  return png;
}

fs::path library_dir(const fs::path& user_dir) { return user_dir / "skins"; }

std::vector<Skin> list(const fs::path& dir) {
  std::vector<Skin> out;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const fs::path& p = it->path();
    const std::string stem = p.stem().string();
    const auto id = number(stem);
    if (p.extension() != ".png" || stem.size() != 8 || !id) continue;
    const auto name = read_file(file_of(dir, *id, ".name"), 1024);
    out.push_back({*id, clean_name(name ? std::string(name->begin(), name->end()) : std::string()), p});
  }
  std::sort(out.begin(), out.end(), [](const Skin& a, const Skin& b) { return a.id < b.id; });
  return out;
}

Result<Skin> add(const fs::path& dir, const fs::path& source, std::string_view name) {
  const auto file = read_file(source, kMaxFileBytes);
  if (!file) return Error{ErrorCode::IoError, "Não foi possível ler o arquivo " + source.filename().string() + ".", ""};
  auto image = from_png(*file);
  if (!image) return image.error();

  uint32_t id = kFirstId;
  if (const auto next = read_file(dir / "next-id", 16))
    id = std::max(id, number(std::string_view(reinterpret_cast<const char*>(next->data()), next->size())).value_or(0));
  for (const Skin& s : list(dir)) id = std::max(id, s.id + 1);

  const std::string clean = clean_name(name.empty() ? std::string_view(source.stem().native()) : name);
  const std::string next = std::to_string(id + 1);
  const std::vector<uint8_t> png = to_png(image.value());
  LR_TRY(atomic_write(dir / "next-id", std::as_bytes(std::span(next.data(), next.size()))));
  LR_TRY(atomic_write(file_of(dir, id, ".name"), std::as_bytes(std::span(clean.data(), clean.size()))));
  LR_TRY(atomic_write(file_of(dir, id, ".png"), std::as_bytes(std::span(png))));
  return Skin{id, clean, file_of(dir, id, ".png")};
}

Result<void> remove(const fs::path& dir, uint32_t id) {
  std::error_code ec;
  const bool had = fs::remove(file_of(dir, id, ".png"), ec);
  if (ec) return Error{ErrorCode::IoError, "Não foi possível remover a skin: " + ec.message(), ""};
  if (!had) return Error{ErrorCode::NotFound, "Essa skin não existe mais.", ""};
  fs::remove(file_of(dir, id, ".name"), ec);
  return {};
}

Result<void> remove_all(const fs::path& dir) {
  for (const Skin& s : list(dir)) LR_TRY(remove(dir, s.id));
  return {};
}

std::vector<uint8_t> pack(const fs::path& dir) {
  struct Entry {
    uint32_t id;
    std::string name;
    std::vector<uint8_t> png;
  };
  std::vector<Entry> entries;
  for (const Skin& s : list(dir)) {
    const auto file = read_file(s.png, kMaxFileBytes);
    if (!file) continue;
    const auto image = from_png(*file);
    if (image) entries.push_back({s.id, s.name, to_png(image.value())});  // a damaged file would take the game down
  }
  std::vector<uint8_t> out;
  if (entries.empty()) return out;

  // Version; the property names; each file's size, type and name; each file's properties and bytes.
  constexpr uint32_t kVersion = 3, kSkinFile = 0, kDisplayName = 0, kFree = 1;
  constexpr std::string_view kProperties[] = {"DISPLAYNAME", "FREE"};
  put32(out, kVersion);
  put32(out, static_cast<uint32_t>(std::size(kProperties)));
  for (uint32_t i = 0; i < std::size(kProperties); ++i) {
    put32(out, i);
    put_string(out, kProperties[i]);
  }
  put32(out, static_cast<uint32_t>(entries.size()));
  for (const Entry& e : entries) {
    char name[32];
    std::snprintf(name, sizeof name, "dlcskin%08u.png", e.id);
    put32(out, static_cast<uint32_t>(e.png.size()));
    put32(out, kSkinFile);
    put_string(out, name);
  }
  for (const Entry& e : entries) {
    put32(out, 2);
    put32(out, kDisplayName);
    put_string(out, e.name);
    put32(out, kFree);
    put_string(out, "1");
    out.insert(out.end(), e.png.begin(), e.png.end());
  }
  return out;
}

}  // namespace lr::skins
