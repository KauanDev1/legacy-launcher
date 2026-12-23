// SPDX-License-Identifier: MIT
#include "runtime/text_font.h"

#include <algorithm>
#include <bit>

#include "runtime/pixel_font.h"

namespace lr::runtime {

namespace {

using Body = std::array<uint8_t, 9>;  // 7 rows on the line and 2 below it; bit 4 on the left

std::optional<Body> body_of(char32_t c) {
  switch (c) {
    case 'a': return Body{0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F};
    case 'b': return Body{0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x1E};
    case 'c': return Body{0x00, 0x00, 0x0E, 0x11, 0x10, 0x11, 0x0E};
    case 'd': return Body{0x01, 0x01, 0x0F, 0x11, 0x11, 0x11, 0x0F};
    case 'e': return Body{0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E};
    case 'f': return Body{0x06, 0x08, 0x1C, 0x08, 0x08, 0x08, 0x08};
    case 'g': return Body{0x00, 0x00, 0x0F, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x0E};
    case 'h': return Body{0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x11};
    case 'i': return Body{0x04, 0x00, 0x04, 0x04, 0x04, 0x04, 0x04};
    case 'j': return Body{0x02, 0x00, 0x02, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C};
    case 'k': return Body{0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12};
    case 'l': return Body{0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x04};
    case 'm': return Body{0x00, 0x00, 0x1A, 0x15, 0x15, 0x15, 0x15};
    case 'n': return Body{0x00, 0x00, 0x1E, 0x11, 0x11, 0x11, 0x11};
    case 'o': return Body{0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E};
    case 'p': return Body{0x00, 0x00, 0x1E, 0x11, 0x11, 0x11, 0x1E, 0x10, 0x10};
    case 'q': return Body{0x00, 0x00, 0x0F, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x01};
    case 'r': return Body{0x00, 0x00, 0x16, 0x18, 0x10, 0x10, 0x10};
    case 's': return Body{0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E};
    case 't': return Body{0x08, 0x08, 0x1C, 0x08, 0x08, 0x08, 0x06};
    case 'u': return Body{0x00, 0x00, 0x11, 0x11, 0x11, 0x11, 0x0F};
    case 'v': return Body{0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04};
    case 'w': return Body{0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A};
    case 'x': return Body{0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11};
    case 'y': return Body{0x00, 0x00, 0x11, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x0E};
    case 'z': return Body{0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F};
    case '!': return Body{0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04};
    case '?': return Body{0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04};
    case U'¡': return Body{0x00, 0x00, 0x04, 0x00, 0x04, 0x04, 0x04, 0x04, 0x04};
    case U'¿': return Body{0x00, 0x00, 0x04, 0x00, 0x04, 0x08, 0x10, 0x11, 0x0E};
    case '"': return Body{0x0A, 0x0A};
    case '#': return Body{0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A};
    case '$': return Body{0x04, 0x0F, 0x14, 0x0E, 0x05, 0x1E, 0x04};
    case '&': return Body{0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D};
    case '<': return Body{0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02};
    case '>': return Body{0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08};
    case '^': return Body{0x04, 0x0A, 0x11};
    case '_': return Body{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F};
    case '{': return Body{0x06, 0x08, 0x08, 0x10, 0x08, 0x08, 0x06};
    case '|': return Body{0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
    case '}': return Body{0x0C, 0x02, 0x02, 0x01, 0x02, 0x02, 0x0C};
    case '~': return Body{0x00, 0x00, 0x08, 0x15, 0x02};
    case U'«': return Body{0x00, 0x00, 0x05, 0x0A, 0x14, 0x0A, 0x05};
    case U'»': return Body{0x00, 0x00, 0x14, 0x0A, 0x05, 0x0A, 0x14};
    case U'º': case U'°': return Body{0x0E, 0x0A, 0x0E};
    case U'ª': return Body{0x06, 0x0A, 0x06};
    case U'€': return Body{0x07, 0x08, 0x1E, 0x08, 0x1E, 0x08, 0x07};
    case U'·': case U'•': return Body{0x00, 0x00, 0x00, 0x0C, 0x0C};
    case U'ß': return Body{0x0C, 0x12, 0x12, 0x14, 0x12, 0x11, 0x16};
    case U'æ': return Body{0x00, 0x00, 0x1A, 0x05, 0x0F, 0x14, 0x0B};
    case U'œ': return Body{0x00, 0x00, 0x0A, 0x15, 0x17, 0x14, 0x0B};
    case U'ø': return Body{0x00, 0x00, 0x0F, 0x13, 0x15, 0x19, 0x1E};
    case U'Æ': return Body{0x0F, 0x14, 0x14, 0x1F, 0x14, 0x14, 0x17};
    case U'Œ': return Body{0x0F, 0x14, 0x14, 0x17, 0x14, 0x14, 0x0F};
    case U'Ø': return Body{0x0F, 0x11, 0x13, 0x15, 0x19, 0x11, 0x1E};
    default: break;
  }
  if (c >= 128) return std::nullopt;
  const PixelGlyph g = pixel_glyph(static_cast<char>(c));
  if (g == PixelGlyph{}) return std::nullopt;
  Body b{};
  std::ranges::copy(g, b.begin());
  return b;
}

enum class Mark : uint8_t { Grave, Acute, Circumflex, Tilde, Diaeresis, Ring, Cedilla };
struct Accented {
  char32_t letter;
  char base;
  Mark mark;
};
constexpr Accented kAccented[] = {
    {U'à', 'a', Mark::Grave}, {U'á', 'a', Mark::Acute}, {U'â', 'a', Mark::Circumflex}, {U'ã', 'a', Mark::Tilde},
    {U'ä', 'a', Mark::Diaeresis}, {U'å', 'a', Mark::Ring}, {U'ç', 'c', Mark::Cedilla}, {U'è', 'e', Mark::Grave},
    {U'é', 'e', Mark::Acute}, {U'ê', 'e', Mark::Circumflex}, {U'ë', 'e', Mark::Diaeresis}, {U'ì', 'i', Mark::Grave},
    {U'í', 'i', Mark::Acute}, {U'î', 'i', Mark::Circumflex}, {U'ï', 'i', Mark::Diaeresis}, {U'ñ', 'n', Mark::Tilde},
    {U'ò', 'o', Mark::Grave}, {U'ó', 'o', Mark::Acute}, {U'ô', 'o', Mark::Circumflex}, {U'õ', 'o', Mark::Tilde},
    {U'ö', 'o', Mark::Diaeresis}, {U'ù', 'u', Mark::Grave}, {U'ú', 'u', Mark::Acute}, {U'û', 'u', Mark::Circumflex},
    {U'ü', 'u', Mark::Diaeresis}, {U'ý', 'y', Mark::Acute}, {U'ÿ', 'y', Mark::Diaeresis},
};
constexpr std::array<uint8_t, 3> kMarks[] = {
    {0x08, 0x04}, {0x02, 0x04}, {0x04, 0x0A}, {0x0D, 0x16}, {0x00, 0x0A}, {0x04, 0x0A, 0x04}, {0x04, 0x0C},
};

std::optional<TextGlyph> glyph_of(char32_t c) {
  TextGlyph out;
  if (c == '\n') {
    out.line_break = true;
    return out;
  }
  if (c == ' ' || c == U'\u00A0' || c == '\t') {
    out.space = true;
    out.width = 3;
    return out;
  }
  std::array<uint8_t, kTextHeight> rows{};
  // The capitals with an accent are 0x20 before the small ones; Ÿ is not among them.
  const bool capital = c >= 0xC0 && c <= 0xDD;
  const auto a = std::ranges::find(kAccented, capital ? c + 0x20 : c, &Accented::letter);
  const bool accented = a != std::end(kAccented);
  auto body = body_of(accented ? static_cast<char32_t>(capital ? a->base - 'a' + 'A' : a->base) : c);
  if (!body) return std::nullopt;
  if (accented) {
    const auto& mark = kMarks[static_cast<size_t>(a->mark)];
    if (a->base == 'i' && !capital) (*body)[0] = 0;  // the accent takes the dot's place
    const size_t top = a->mark == Mark::Cedilla ? kTextAscent + 7 : capital ? 0 : kTextAscent - 1;
    for (size_t i = 0; i < mark.size() && top + i < rows.size(); ++i) rows[top + i] = mark[i];
  }
  for (size_t i = 0; i < body->size(); ++i) rows[kTextAscent + i] |= (*body)[i];
  uint8_t used = 0;
  for (const uint8_t r : rows) used |= static_cast<uint8_t>(r << 3);
  const int left = std::countl_zero(used);
  for (size_t i = 0; i < rows.size(); ++i) out.rows[i] = static_cast<uint8_t>(rows[i] << 3 << left);
  out.width = static_cast<uint8_t>(8 - left - std::countr_zero(used));
  return out;
}

// What typesetters use and the font writes with plainer signs; empty for anything else.
std::u32string_view plainer(char32_t c) {
  switch (c) {
    case U'…': return U"...";
    case U'‘': case U'’': return U"'";
    case U'“': case U'”': case U'„': return U"\"";
    case U'–': case U'—': return U"-";
    case U'®': return U"(R)";
    case U'©': return U"(C)";
    case U'™': return U"(TM)";
    default: return {};
  }
}

}  // namespace

std::optional<std::vector<TextGlyph>> text_glyphs(std::string_view text) {
  std::vector<TextGlyph> out;
  for (size_t i = 0; i < text.size();) {
    const auto lead = static_cast<uint8_t>(text[i]);
    const size_t n = lead < 0x80 ? 1 : lead >= 0xC2 && lead < 0xE0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : 0;
    if (n == 0 || i + n > text.size()) return std::nullopt;
    char32_t c = n == 1 ? lead : lead & (0xFFu >> (n + 1));
    for (size_t k = 1; k < n; ++k) {
      const auto t = static_cast<uint8_t>(text[i + k]);
      if ((t & 0xC0) != 0x80) return std::nullopt;
      c = c << 6 | (t & 0x3Fu);
    }
    i += n;
    if (c == '\r') continue;
    const std::u32string_view plain = plainer(c);
    for (const char32_t p : plain.empty() ? std::u32string_view(&c, 1) : plain) {
      const auto g = glyph_of(p);
      if (!g) return std::nullopt;
      out.push_back(*g);
    }
  }
  return out;
}

}  // namespace lr::runtime
