// SPDX-License-Identifier: MIT
#include "runtime/text_entry.h"

#include <algorithm>
#include <utility>

#include "runtime/dialog_drawing.h"
#include "runtime/text_font.h"

namespace lr::runtime {

namespace {

using namespace drawing;

// Four rows of ten.
constexpr std::string_view kLetters = "1234567890qwertyuiopasdfghjklçzxcvbnm-_'";
constexpr std::string_view kSigns = "áàâãäéèêëçíìîïóòôõöñúùûü!?.,:;()+=*/&#@\"";
constexpr uint32_t kLongest = 64;  // characters, when the game sets no limit

bool continues(char c) { return (static_cast<uint8_t>(c) & 0xC0) == 0x80; }

std::vector<std::string> characters(std::string_view utf8) {
  std::vector<std::string> out;
  for (const char c : utf8) {
    if (!continues(c) || out.empty()) out.emplace_back();
    out.back() += c;
  }
  return out;
}

// Of the characters above: a-z, and U+00E0 to U+00FE, which in UTF-8 are C3 A0 to C3 BE and 0x20 above their capitals.
std::string capital(std::string c) {
  if (c.size() == 1 && c[0] >= 'a' && c[0] <= 'z') c[0] = static_cast<char>(c[0] - 0x20);
  else if (c.size() == 2 && c[0] == '\xC3' && static_cast<uint8_t>(c[1]) >= 0xA0) c[1] = static_cast<char>(static_cast<uint8_t>(c[1]) - 0x20);
  return c;
}

// As on the controller.
constexpr Badge kShoulderLeft{"LB", 0x303030}, kShoulderRight{"RB", 0x303030}, kYellow{"Y", 0xB88600}, kBlue{"X", 0x1F5FC4},
    kRed{"B", 0xB82020}, kStart{"START", 0x303030};

}  // namespace

std::optional<TextEntry> TextEntry::open(const lr::kernel::TextPrompt& prompt) {
  if (!text_glyphs(prompt.title) || !text_glyphs(prompt.description)) return std::nullopt;
  TextEntry e;
  e.prompt_ = prompt;
  e.type(prompt.text);
  e.selected_ = !e.text_.empty();
  e.capitals_ = true;
  return e;
}

std::vector<TextEntry::Key> TextEntry::keys() const {
  std::vector<Key> out;
  const std::vector<std::string> letters = characters(signs_ ? kSigns : kLetters);
  for (uint32_t i = 0; i < letters.size(); ++i)
    out.push_back({Kind::Letter, i / kColumns, i % kColumns, 1, capitals_ ? capital(letters[i]) : letters[i]});
  out.push_back({Kind::Capitals, 4, 0, 2, capitals_ ? "abc" : "ABC"});
  out.push_back({Kind::Signs, 4, 2, 2, signs_ ? "123" : "áé#"});
  out.push_back({Kind::Space, 4, 4, 3, "Espaço"});
  out.push_back({Kind::Erase, 4, 7, 3, "Apagar"});
  out.push_back({Kind::Cancel, 5, 0, 5, "Cancelar"});
  out.push_back({Kind::Accept, 5, 5, 5, "OK"});
  return out;
}

uint32_t TextEntry::key_at(uint32_t row, uint32_t column) const {
  const std::vector<Key> all = keys();
  for (uint32_t i = 0; i < all.size(); ++i)
    if (all[i].row == row && column >= all[i].column && column < all[i].column + all[i].span) return i;
  return 0;
}

Dialog::View TextEntry::render(uint32_t window_width, uint32_t window_height) const {
  Dialog::View view;
  if (window_width == 0 || window_height == 0) return view;
  constexpr uint32_t kKeyWidth = 24, kKeyHeight = 16, kGap = 2, kField = 18;
  constexpr uint32_t kInner = kColumns * (kKeyWidth + kGap) - kGap, kWidth = kInner + 2 * (kBorder + kPadding);
  const std::vector<TextGlyph> title = glyphs(prompt_.title), description = glyphs(prompt_.description);
  const std::vector<Line> heading = wrap(title, kInner), body = wrap(description, kInner);
  const uint32_t field_top = kBorder + kPadding + static_cast<uint32_t>(heading.size() + body.size()) * kLineStep + (heading.empty() ? 0 : 4) + 2;
  const uint32_t keys_top = field_top + kField + 6;
  const uint32_t height = keys_top + kRows * (kKeyHeight + kGap) - kGap + 4 + kPadding + kBorder;
  uint32_t scale = overlay_scale(window_height);
  while (scale > 1 && (kWidth * scale > window_width || height * scale > window_height)) --scale;

  view.image.width = std::min(kWidth * scale, window_width);
  view.image.height = std::min(height * scale, window_height);
  view.image.rgba.assign(size_t{view.image.width} * view.image.height * 4, 0);
  Canvas canvas(view.image, scale);
  draw_panel(canvas, kWidth, height);
  uint32_t y = kBorder + kPadding;
  draw_heading(canvas, heading, kWidth, y);
  if (!heading.empty()) y += 4;
  for (const Line& l : body) {
    canvas.text(l.glyphs, kBorder + kPadding, y, 0x383838);
    y += kLineStep;
  }

  constexpr uint32_t kLeft = kBorder + kPadding, kCursor = 6;
  canvas.fill(kLeft, field_top, kInner, kField, 0xA0A0A0);
  canvas.fill(kLeft + 1, field_top + 1, kInner - 2, kField - 2, 0x000000);
  const std::vector<TextGlyph> typed = glyphs(text_);
  std::span<const TextGlyph> shown = typed;  // the end of a long one
  while (width_of(shown) + kCursor + 10 > kInner) shown = shown.subspan(1);
  if (selected_) canvas.fill(kLeft + 4, field_top + 3, width_of(shown) + 2, kTextHeight, 0x5A639C);
  canvas.text(shown, kLeft + 5, field_top + 3, 0xF0F0F0);
  const uint32_t cursor = kLeft + 5 + (shown.empty() ? 0 : width_of(shown) + kLetterGap);
  canvas.fill(cursor, field_top + 3 + kTextHeight - 2, kCursor, 1, 0xF0F0F0);

  const std::vector<Key> all = keys();
  const uint32_t focus = key_at(row_, column_);
  for (uint32_t i = 0; i < all.size(); ++i) {
    const Key& k = all[i];
    const uint32_t left = kLeft + k.column * (kKeyWidth + kGap), width = k.span * (kKeyWidth + kGap) - kGap;
    const uint32_t top = keys_top + k.row * (kKeyHeight + kGap) + (k.row == kRows - 1 ? 4 : 0);  // the last row apart
    Badge badge;
    switch (k.kind) {
      case Kind::Letter: break;
      case Kind::Capitals: badge = kShoulderLeft; break;
      case Kind::Signs: badge = kShoulderRight; break;
      case Kind::Space: badge = kYellow; break;
      case Kind::Erase: badge = kBlue; break;
      case Kind::Cancel: badge = kRed; break;
      case Kind::Accept: badge = kStart; break;
    }
    draw_button(canvas, left, top, width, kKeyHeight, k.label, i == focus, false, badge);
    view.buttons.push_back({left * scale, top * scale, width * scale, kKeyHeight * scale});
  }
  return view;
}

void TextEntry::move(int rows, int columns) {
  constexpr int kR = kRows, kC = kColumns;
  row_ = static_cast<uint32_t>((static_cast<int>(row_) + rows + kR) % kR);
  if (columns != 0) {  // past the whole key, round the end
    const Key k = keys()[key_at(row_, column_)];
    const int to = columns > 0 ? static_cast<int>(k.column + k.span) : static_cast<int>(k.column) - 1;
    column_ = static_cast<uint32_t>((to + kC) % kC);
  }
  ++revision_;
}

bool TextEntry::press_key(const Key& key) {
  ++revision_;
  switch (key.kind) {
    case Kind::Letter:
      type(key.label);
      if (!signs_) capitals_ = false;  // for one letter, as on a phone
      return false;
    case Kind::Capitals: capitals_ = !capitals_; return false;
    case Kind::Signs: signs_ = !signs_; return false;
    case Kind::Space: type(" "); return false;
    case Kind::Erase: erase(); return false;
    case Kind::Cancel: return cancel();
    case Kind::Accept: return accept();
  }
  return false;
}

bool TextEntry::press(controls::PadElement element) {
  using controls::PadElement;
  switch (element) {
    case PadElement::DpadUp: case PadElement::LeftUp: move(-1, 0); return false;
    case PadElement::DpadDown: case PadElement::LeftDown: move(1, 0); return false;
    case PadElement::DpadLeft: case PadElement::LeftLeft: move(0, -1); return false;
    case PadElement::DpadRight: case PadElement::LeftRight: move(0, 1); return false;
    case PadElement::A: return press_key(keys()[key_at(row_, column_)]);
    case PadElement::X: erase(); return false;
    case PadElement::Y: type(" "); return false;
    case PadElement::LeftBumper: return press_key({Kind::Capitals, 0, 0, 1, {}});
    case PadElement::RightBumper: return press_key({Kind::Signs, 0, 0, 1, {}});
    case PadElement::Start: return accept();
    case PadElement::B: return cancel();
    default: return false;
  }
}

bool TextEntry::mouse(const Dialog::View& view, uint32_t window_width, uint32_t window_height, int x, int y, bool click) {
  const auto button = button_at(view, window_width, window_height, x, y);
  if (!button) return false;
  const Key key = keys()[*button];
  if (key_at(row_, column_) != *button) {
    row_ = key.row;
    column_ = key.column;
    ++revision_;
  }
  return click && press_key(key);
}

void TextEntry::type(std::string_view utf8) {
  const size_t limit = prompt_.max_length == 0 ? kLongest : prompt_.max_length;
  size_t length = characters(text_).size();
  for (const std::string& c : characters(utf8)) {
    const auto glyph = text_glyphs(c);
    if (!glyph || glyph->empty() || glyph->front().line_break || static_cast<uint8_t>(c[0]) < 0x20) continue;
    if (std::exchange(selected_, false)) text_.clear(), length = 0;
    if (length >= limit) break;
    text_ += c;
    ++length;
  }
  ++revision_;
}

void TextEntry::erase() {
  if (std::exchange(selected_, false)) text_.clear();
  while (!text_.empty() && continues(text_.back())) text_.pop_back();
  if (!text_.empty()) text_.pop_back();
  ++revision_;
}

bool TextEntry::accept() {
  answer_ = text_;
  return true;
}

bool TextEntry::cancel() {
  answer_.reset();
  return true;
}

}  // namespace lr::runtime
