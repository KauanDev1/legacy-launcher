// SPDX-License-Identifier: MIT
#include "launcher/gui/widgets.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "imgui_internal.h"
#include "launcher/gui/theme.h"

namespace lr::gui::widgets {
namespace {

using theme::px;
using theme::rgb;

constexpr float kPi = 3.14159265358979f;

// Rendered size of `font` (fonts are rasterised at framebuffer resolution and scaled back by FontGlobalScale).
float font_size(ImFont* font) { return font->FontSize * ImGui::GetIO().FontGlobalScale; }

ImVec2 measure(ImFont* font, std::string_view s) {
  return font->CalcTextSizeA(font_size(font), FLT_MAX, 0.0f, s.data(), s.data() + s.size());
}

void draw_text(ImDrawList* dl, ImFont* font, ImVec2 pos, ImU32 col, std::string_view s) {
  dl->AddText(font, font_size(font), ImVec2(std::round(pos.x), std::round(pos.y)), col, s.data(), s.data() + s.size());
}

std::string_view visible_label(const char* label) {
  const char* end = std::strstr(label, "##");
  return end ? std::string_view(label, static_cast<size_t>(end - label)) : std::string_view(label);
}

ImVec2 operator+(ImVec2 a, ImVec2 b) { return ImVec2(a.x + b.x, a.y + b.y); }

// Opaque mix of two palette colours (t = 0 -> a, 1 -> b).
ImU32 mix(uint32_t a, uint32_t b, float t) {
  auto ch = [&](int shift) {
    const float x = static_cast<float>((a >> shift) & 0xFF), y = static_cast<float>((b >> shift) & 0xFF);
    return static_cast<uint32_t>(std::lround(x + (y - x) * t)) << shift;
  };
  return rgb(ch(16) | ch(8) | ch(0));
}

float play_icon_width(ImFont* font) { return font_size(font) * 0.62f; }

void draw_play_icon(ImDrawList* dl, ImVec2 left_center, float h, ImU32 col) {
  const float w = h * 0.86f;
  const ImVec2 a(left_center.x, left_center.y - h * 0.5f), b(left_center.x + w, left_center.y),
      c(left_center.x, left_center.y + h * 0.5f);
  dl->AddTriangleFilled(a, b, c, col);
}

void draw_check(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float thickness) {
  const ImVec2 pts[3] = {ImVec2(c.x - r * 0.42f, c.y + r * 0.02f), ImVec2(c.x - r * 0.12f, c.y + r * 0.32f),
                         ImVec2(c.x + r * 0.44f, c.y - r * 0.30f)};
  dl->AddPolyline(pts, 3, col, ImDrawFlags_None, thickness);
}

void draw_cross(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float thickness) {
  const float d = r * 0.36f;
  dl->AddLine(ImVec2(c.x - d, c.y - d), ImVec2(c.x + d, c.y + d), col, thickness);
  dl->AddLine(ImVec2(c.x + d, c.y - d), ImVec2(c.x - d, c.y + d), col, thickness);
}

void stage_glyph(ImDrawList* dl, ImVec2 c, float r, StageState state) {
  const float t = static_cast<float>(ImGui::GetTime());
  switch (state) {
    case StageState::Pending:
      dl->AddCircle(c, r - px(0.75f), rgb(theme::colors().border_hover), 32, px(1.5f));
      break;
    case StageState::Running: {
      dl->AddCircle(c, r - px(1.0f), rgb(theme::colors().accent, 50), 32, px(2.0f));
      const float a0 = t * 2.0f * kPi * 0.9f;
      dl->PathArcTo(c, r - px(1.0f), a0, a0 + kPi * 0.6f, 16);
      dl->PathStroke(rgb(theme::colors().accent), ImDrawFlags_None, px(2.5f));
      dl->AddCircleFilled(c, px(3.0f), rgb(theme::colors().accent));
      break;
    }
    case StageState::Done:
      dl->AddCircleFilled(c, r, rgb(theme::colors().accent), 32);
      draw_check(dl, c, r, rgb(theme::colors().on_accent), px(2.0f));
      break;
    case StageState::Cached:
      dl->AddCircleFilled(c, r, rgb(theme::colors().accent, 46), 32);
      draw_check(dl, c, r, rgb(theme::colors().accent, 210), px(2.0f));
      break;
    case StageState::Error:
      dl->AddCircleFilled(c, r, rgb(theme::kError), 32);
      draw_cross(dl, c, r, rgb(0x2A0E0E), px(2.2f));
      break;
  }
}

// Thin rounded progress bar (track + accent fill).
void draw_progress_bar(ImDrawList* dl, ImVec2 pos, ImVec2 size, float fraction) {
  const float r = size.y * 0.5f;
  dl->AddRectFilled(pos, pos + size, rgb(theme::colors().raised), r);
  const float f = std::clamp(fraction, 0.0f, 1.0f);
  if (f > 0.0f)
    dl->AddRectFilled(pos, ImVec2(pos.x + std::max(size.y, size.x * f), pos.y + size.y), rgb(theme::colors().accent), r);
}

// Erases the last UTF-8 code point of `s` (before position `end`), returning the new end.
size_t prev_char(std::string_view s, size_t end) {
  if (end == 0) return 0;
  --end;
  while (end > 0 && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80) --end;
  return end;
}
size_t next_char(std::string_view s, size_t pos) {
  if (pos >= s.size()) return s.size();
  ++pos;
  while (pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) ++pos;
  return pos;
}

}  // namespace

std::string fit_text(ImFont* font, std::string_view s, float max_width, bool middle) {
  if (measure(font, s).x <= max_width) return std::string(s);
  static constexpr std::string_view kEllipsis = "…";
  if (!middle) {
    size_t end = s.size();
    while (end > 0) {
      end = prev_char(s, end);
      std::string out = std::string(s.substr(0, end)) + std::string(kEllipsis);
      if (measure(font, out).x <= max_width) return out;
    }
    return std::string(kEllipsis);
  }
  size_t head = s.size() / 2, tail = s.size() / 2;
  while (head > 0 && (static_cast<unsigned char>(s[head]) & 0xC0) == 0x80) --head;
  tail = head;
  bool cut_head = false;
  while (head > 0 || tail < s.size()) {
    if ((cut_head && head > 0) || tail >= s.size()) head = prev_char(s, head);
    else tail = next_char(s, tail);
    cut_head = !cut_head;
    std::string out = std::string(s.substr(0, head)) + std::string(kEllipsis) + std::string(s.substr(tail));
    if (measure(font, out).x <= max_width) return out;
  }
  return std::string(kEllipsis);
}

void text(ImFont* font, ImU32 color, std::string_view s) {
  ImGui::PushFont(font);
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextUnformatted(s.data(), s.data() + s.size());
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

void text_wrapped(ImFont* font, ImU32 color, std::string_view s) {
  ImGui::PushTextWrapPos(0.0f);
  text(font, color, s);
  ImGui::PopTextWrapPos();
}

namespace {

void draw_gear(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
  constexpr int kTeeth = 8;
  dl->AddCircle(c, r * 0.56f, col, 32, r * 0.36f);
  for (int i = 0; i < kTeeth; ++i) {
    const float a = static_cast<float>(i) * 6.2831853f / kTeeth, x = std::cos(a), y = std::sin(a);
    dl->AddLine(ImVec2(c.x + x * r * 0.66f, c.y + y * r * 0.66f), ImVec2(c.x + x * r, c.y + y * r), col, r * 0.34f);
  }
}

// An arrow that goes round, back to where it started.
void draw_reset(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
  const float start = -2.2f, end = 3.0f, ring = r * 0.78f;
  dl->PathArcTo(c, ring, start, end, 24);
  dl->PathStroke(col, ImDrawFlags_None, r * 0.24f);
  const ImVec2 tip(c.x + ring * std::cos(start), c.y + ring * std::sin(start));
  const float h = r * 0.52f;
  dl->AddTriangleFilled(ImVec2(tip.x - h * 1.1f, tip.y + h * 0.75f), ImVec2(tip.x - h * 0.45f, tip.y - h * 1.0f),
                        ImVec2(tip.x + h * 0.75f, tip.y + h * 0.5f), col);
}

// A T-shirt: sleeves out, a round neck.
void draw_shirt(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
  // In units of r from the centre, clockwise from the left of the neck.
  constexpr ImVec2 kOutline[] = {{-0.38f, -0.86f}, {-0.22f, -0.60f}, {0.0f, -0.52f},  {0.22f, -0.60f},  {0.38f, -0.86f},
                                 {0.70f, -0.74f},  {1.15f, -0.24f},  {0.80f, 0.12f},  {0.58f, -0.08f},  {0.58f, 0.88f},
                                 {-0.58f, 0.88f},  {-0.58f, -0.08f}, {-0.80f, 0.12f}, {-1.15f, -0.24f}, {-0.70f, -0.74f}};
  ImVec2 points[IM_ARRAYSIZE(kOutline)];
  for (int i = 0; i < IM_ARRAYSIZE(kOutline); ++i) points[i] = ImVec2(c.x + kOutline[i].x * r, c.y + kOutline[i].y * r);
  dl->AddConcavePolyFilled(points, IM_ARRAYSIZE(kOutline), col);
}

// A globe: a ring, the equator and a meridian.
void draw_globe(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
  const float line = r * 0.18f, ring = r * 0.88f;
  dl->AddCircle(c, ring, col, 32, line);
  dl->AddLine(ImVec2(c.x - ring, c.y), ImVec2(c.x + ring, c.y), col, line);
  dl->AddEllipse(c, ImVec2(r * 0.42f, ring), col, 0.0f, 32, line);
}

void draw_folder(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
  constexpr ImVec2 kOutline[] = {{-0.95f, -0.72f}, {-0.25f, -0.72f}, {0.0f, -0.42f}, {0.95f, -0.42f}, {0.95f, 0.74f}, {-0.95f, 0.74f}};
  ImVec2 points[IM_ARRAYSIZE(kOutline)];
  for (int i = 0; i < IM_ARRAYSIZE(kOutline); ++i) points[i] = ImVec2(c.x + kOutline[i].x * r, c.y + kOutline[i].y * r);
  dl->AddConcavePolyFilled(points, IM_ARRAYSIZE(kOutline), col);
}

// Head and shoulders.
void draw_person(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
  dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.46f), r * 0.44f, col, 24);
  dl->PathArcTo(ImVec2(c.x, c.y + r * 0.88f), r * 0.82f, -IM_PI, 0.0f, 24);
  dl->PathFillConvex(col);
}

}  // namespace

ImVec2 button_size(const char* label, ImFont* font, ButtonIcon icon) {
  font = font ? font : theme::fonts().strong;
  float w = measure(font, visible_label(label)).x + px(18) * 2.0f;
  if (icon == ButtonIcon::Play) w += play_icon_width(font) + px(10);
  if (icon == ButtonIcon::Person) w += font_size(font) + px(8);
  return ImVec2(std::round(w), std::round(font_size(font) + px(10) * 2.0f));
}

namespace {
bool g_moving = false;

ImU32 lerp_color(ImU32 a, ImU32 b, float t) {
  return ImGui::ColorConvertFloat4ToU32(ImLerp(ImGui::ColorConvertU32ToFloat4(a), ImGui::ColorConvertU32ToFloat4(b), t));
}
}  // namespace

void begin_frame() { g_moving = false; }
bool moving() { return g_moving; }

bool button(const char* label, ImVec2 size, ButtonKind kind, bool enabled, ButtonIcon icon, ImFont* font) {
  font = font ? font : theme::fonts().strong;
  const ImVec2 natural = button_size(label, font, icon);
  ImVec2 sz = size;
  if (sz.x == -1.0f) sz.x = ImGui::GetContentRegionAvail().x;
  else if (sz.x <= 0.0f) sz.x = natural.x;
  if (sz.y <= 0.0f) sz.y = natural.y;

  const ImVec2 pos = ImGui::GetCursorScreenPos();
  ImGui::PushID(label);
  ImGui::BeginDisabled(!enabled);
  const bool clicked = ImGui::InvisibleButton("##button", sz);
  ImGui::EndDisabled();
  ImGui::PopID();
  const bool hovered = enabled && ImGui::IsItemHovered();
  const bool held = enabled && ImGui::IsItemActive();
  if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

  // The hover fades in and out; a press is immediate.
  float& fade = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID(), 0.0f);
  const float step = std::min(ImGui::GetIO().DeltaTime, 1.0f / 30.0f) / 0.12f;
  fade = hovered ? std::min(1.0f, fade + step) : std::max(0.0f, fade - step);
  g_moving = g_moving || fade != (hovered ? 1.0f : 0.0f);

  const auto& c = theme::colors();
  ImU32 bg = 0, border = 0, fg = rgb(theme::kText);
  if (!enabled) {
    bg = kind == ButtonKind::Ghost ? 0 : rgb(c.raised, 140);
    fg = rgb(theme::kMuted, kind == ButtonKind::Ghost ? 110 : 170);
  } else if (kind == ButtonKind::Primary) {
    bg = held ? rgb(c.accent_pressed) : lerp_color(rgb(c.accent), rgb(c.accent_hover), fade);
    fg = rgb(c.on_accent);
  } else if (kind == ButtonKind::Secondary) {
    bg = held ? rgb(c.raised_pressed) : lerp_color(rgb(c.raised), rgb(c.raised_hover), fade);
    border = lerp_color(rgb(c.border), rgb(c.border_hover), fade);
  } else {
    bg = held ? rgb(c.raised_pressed) : lerp_color(rgb(c.raised, 0), rgb(c.raised), fade);
    fg = lerp_color(rgb(theme::kMuted), rgb(theme::kText), fade);
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 end = pos + sz;
  const float rounding = px(8);
  if (bg) dl->AddRectFilled(pos, end, bg, rounding);
  if (border && icon != ButtonIcon::Gear && icon != ButtonIcon::Person && icon != ButtonIcon::Shirt &&
      icon != ButtonIcon::Globe && icon != ButtonIcon::Folder)
    dl->AddRect(pos, end, border, rounding, ImDrawFlags_None, px(1));

  const std::string_view text_label = visible_label(label);
  const ImVec2 ts = measure(font, text_label);
  float content_w = ts.x;
  if (icon == ButtonIcon::Play) content_w += play_icon_width(font) + px(10);
  const float person_w = font_size(font) + (text_label.empty() ? 0.0f : px(8));
  if (icon == ButtonIcon::Person) content_w += person_w;
  float x = pos.x + (sz.x - content_w) * 0.5f;
  const float cy = pos.y + sz.y * 0.5f;
  if (icon == ButtonIcon::Play) {
    draw_play_icon(dl, ImVec2(x, cy), font_size(font) * 0.66f, fg);
    x += play_icon_width(font) + px(10);
  }
  if (icon == ButtonIcon::Person) {
    draw_person(dl, ImVec2(x + font_size(font) * 0.5f, cy), font_size(font) * 0.54f, fg);
    x += person_w;
  }
  const ImVec2 center(pos.x + sz.x * 0.5f, cy);
  if (icon == ButtonIcon::Gear) draw_gear(dl, center, font_size(font) * 0.56f, fg);
  if (icon == ButtonIcon::Reset) draw_reset(dl, center, font_size(font) * 0.46f, fg);
  if (icon == ButtonIcon::Shirt) draw_shirt(dl, center, font_size(font) * 0.56f, fg);
  if (icon == ButtonIcon::Globe) draw_globe(dl, center, font_size(font) * 0.56f, fg);
  if (icon == ButtonIcon::Folder) draw_folder(dl, center, font_size(font) * 0.52f, fg);
  draw_text(dl, font, ImVec2(x, cy - ts.y * 0.5f), fg, text_label);
  return clicked && enabled;
}

bool dropdown(const char* id, const char* chosen, float width) {
  const std::string label = std::string("##") + id;
  const bool clicked = button(label.c_str(), ImVec2(width, button_size("X", nullptr).y), ButtonKind::Secondary);
  const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* font = theme::fonts().strong;
  draw_text(dl, font, ImVec2(a.x + px(14), (a.y + b.y - font_size(font)) * 0.5f), rgb(theme::kText), chosen);
  chevron(dl, ImVec2(b.x - px(18), (a.y + b.y) * 0.5f), px(9), 1.0f, rgb(theme::kMuted));
  if (clicked) ImGui::OpenPopup(id);
  return clicked;
}

bool tab(const char* name, float width, bool shown) {
  ImFont* f = theme::fonts().strong;
  const ImVec2 pos = ImGui::GetCursorScreenPos(), size(width, px(40));
  const bool clicked = ImGui::InvisibleButton(name, size);
  const bool hovered = ImGui::IsItemHovered();
  if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  const auto& c = theme::colors();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = font_size(f), w = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, name).x;
  if (hovered && !shown) dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y - px(5)), rgb(c.raised), px(7));
  draw_text(dl, f, ImVec2(std::round(pos.x + (size.x - w) * 0.5f), std::round(pos.y + (size.y - px(5) - fs) * 0.5f)),
            shown ? rgb(c.accent) : rgb(hovered ? theme::kText : theme::kMuted), name);
  if (shown) dl->AddRectFilled(ImVec2(pos.x, pos.y + size.y - px(3)), ImVec2(pos.x + size.x, pos.y + size.y), rgb(c.accent), px(2));
  return clicked;
}

bool begin_menu(const char* id, ImVec2 a, ImVec2 b, float width, bool align_right) {
  float& shown = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID((std::string(id) + "##shown").c_str()), 0.0f);
  if (!ImGui::IsPopupOpen(id)) {
    shown = 0.0f;
    return false;
  }
  shown = std::min(1.0f, shown + std::min(ImGui::GetIO().DeltaTime, 1.0f / 30.0f) / 0.14f);
  g_moving = g_moving || shown < 1.0f;
  const float slide = (1.0f - shown) * (1.0f - shown);
  ImGui::SetNextWindowPos(ImVec2(align_right ? b.x - width : a.x, b.y + px(6) - px(8) * slide));
  ImGui::SetNextWindowSize(ImVec2(width, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(6), px(6)));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, px(2)));
  ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, px(10));
  ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, px(1));
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * std::max(1.0f - slide, 0.05f));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(theme::colors().border_hover));
  if (ImGui::BeginPopup(id, ImGuiWindowFlags_NoMove)) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    return true;
  }
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(5);
  return false;
}

bool menu_item(const char* name, const char* description, bool chosen) {
  const auto& f = theme::fonts();
  const float width = ImGui::GetContentRegionAvail().x, pad = px(8);
  const float name_h = font_size(f.strong), height = name_h + font_size(f.small) + px(3) + 2 * pad;
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton(name, ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  const auto& c = theme::colors();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (hovered) dl->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), rgb(c.raised_hover), px(7));
  if (chosen) dl->AddRectFilled(ImVec2(pos.x, pos.y + pad), ImVec2(pos.x + px(3), pos.y + height - pad), rgb(c.accent), px(2));
  draw_text(dl, f.strong, ImVec2(pos.x + px(12), pos.y + pad), chosen ? rgb(c.accent) : rgb(theme::kText), name);
  draw_text(dl, f.small, ImVec2(pos.x + px(12), pos.y + pad + name_h + px(3)), rgb(theme::kMuted), description);
  if (clicked) ImGui::CloseCurrentPopup();
  return clicked;
}

void end_menu() {
  ImGui::EndPopup();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(5);
}

bool check(const char* label, bool& value) {
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(px(4), px(4)));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, px(5));
  const bool changed = ImGui::Checkbox(label, &value);
  ImGui::PopStyleVar(2);
  if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  return changed;
}

void tooltip_for_last_item(const char* text_) {
  if (!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) return;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(12), px(8)));
  ImGui::PushStyleColor(ImGuiCol_Border, rgb(theme::colors().border));
  if (ImGui::BeginTooltip()) {
    ImGui::PushTextWrapPos(px(320));
    text(theme::fonts().small, rgb(theme::kText), text_);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

void begin_card(const char* id, ImVec2 size, bool auto_height, ImVec2 padding) {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(padding.x), px(padding.y)));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, px(12));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, rgb(theme::colors().surface));
  ImGuiChildFlags flags = ImGuiChildFlags_AlwaysUseWindowPadding;
  if (auto_height) flags |= ImGuiChildFlags_AutoResizeY;
  ImGui::BeginChild(id, size, flags);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
}

void end_card() { ImGui::EndChild(); }

void card_title(const char* title, const char* right_note) {
  const auto& f = theme::fonts();
  const float y = ImGui::GetCursorPosY();
  text(f.heading, rgb(theme::kText), title);
  if (!right_note) return;
  const ImVec2 ns = measure(f.small, right_note);
  ImGui::SameLine(0.0f, 0.0f);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ns.x);
  ImGui::SetCursorPosY(y + (font_size(f.heading) - font_size(f.small)) * 0.7f);
  text(f.small, rgb(theme::kMuted), right_note);
}

ImVec2 status_pill_size(StatusPill pill) {
  const ImVec2 ts = measure(theme::fonts().label, status_label(pill));
  return ImVec2(std::round(px(12) + px(8) + px(8) + ts.x + px(14)), std::round(px(30)));
}

void status_pill(StatusPill pill, ImVec2 top_left) {
  uint32_t col = theme::kMuted;
  switch (pill) {
    case StatusPill::Ready: col = theme::colors().accent; break;
    case StatusPill::Installing: col = theme::kInfo; break;
    case StatusPill::Error: col = theme::kError; break;
    case StatusPill::NotInstalled: col = theme::kMuted; break;
  }
  const ImVec2 sz = status_pill_size(pill);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 end = top_left + sz;
  dl->AddRectFilled(top_left, end, rgb(col, 26), sz.y * 0.5f);
  const ImVec2 dot(top_left.x + px(12) + px(4), top_left.y + sz.y * 0.5f);
  float dot_alpha = 1.0f;
  if (pill == StatusPill::Installing)
    dot_alpha = 0.55f + 0.45f * std::sin(static_cast<float>(ImGui::GetTime()) * 4.0f);
  dl->AddCircleFilled(dot, px(4), rgb(col, static_cast<uint8_t>(255.0f * dot_alpha)), 16);
  const std::string_view label = status_label(pill);
  const ImVec2 ts = measure(theme::fonts().label, label);
  draw_text(dl, theme::fonts().label, ImVec2(top_left.x + px(12) + px(8) + px(8), dot.y - ts.y * 0.5f), rgb(col),
            label);
}

bool drop_zone(const char* id, ImVec2 size, std::string_view primary, std::string_view secondary, bool has_file,
               bool clickable, ImU32 secondary_color) {
  const auto& f = theme::fonts();
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  ImGui::BeginDisabled(!clickable);
  const bool clicked = ImGui::InvisibleButton(id, size);
  ImGui::EndDisabled();
  const bool hovered = clickable && ImGui::IsItemHovered();
  if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 end = pos + size;
  const float rounding = px(10);
  dl->AddRectFilled(pos, end, hovered ? rgb(theme::colors().accent, 12) : rgb(theme::colors().background, 110), rounding);
  dashed_rect(dl, ImVec2(pos.x + 0.5f, pos.y + 0.5f), ImVec2(end.x - 0.5f, end.y - 0.5f),
              hovered ? rgb(theme::colors().accent, 170) : has_file ? rgb(theme::colors().accent, 90) : rgb(theme::colors().border_hover), rounding,
              px(1.25f), px(6), px(4));

  ImFont* pf = has_file ? f.heading : f.strong;
  const float inner_w = size.x - px(24) * 2.0f;
  const std::string p1 = fit_text(pf, primary, inner_w, !has_file ? false : true);
  const std::string p2 = fit_text(f.small, secondary, inner_w, true);
  const ImVec2 s1 = measure(pf, p1), s2 = measure(f.small, p2);
  const float gap = p2.empty() ? 0.0f : px(6);
  const float block_h = s1.y + (p2.empty() ? 0.0f : gap + s2.y);
  const float y = pos.y + (size.y - block_h) * 0.5f;
  draw_text(dl, pf, ImVec2(pos.x + (size.x - s1.x) * 0.5f, y), rgb(has_file ? theme::kText : theme::kSoftText), p1);
  if (!p2.empty()) draw_text(dl, f.small, ImVec2(pos.x + (size.x - s2.x) * 0.5f, y + s1.y + gap), secondary_color, p2);
  return clicked && clickable;
}

void gradient_rect(ImVec2 a, ImVec2 b, float rounding, uint32_t tint, float strength) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int vtx0 = dl->VtxBuffer.Size;
  dl->AddRectFilled(a, b, rgb(theme::colors().surface), rounding);
  ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, vtx0, dl->VtxBuffer.Size, a,
                                                ImVec2(a.x + (b.x - a.x) * 0.8f, a.y + (b.y - a.y) * 0.8f),
                                                mix(theme::colors().surface, tint, strength), rgb(theme::colors().surface));
}

void pad_glyph(ImDrawList* dl, ImVec2 c, float size, controls::PadInput input, controls::PadStyle style) {
  using controls::PadInput;
  using controls::PadStyle;
  const float r = size * 0.5f, h = size * 0.2f, line = std::max(1.0f, size * 0.075f);
  const std::string label = controls::pad_label(input, style);
  const bool face = input == PadInput::A || input == PadInput::B || input == PadInput::X || input == PadInput::Y;
  ImU32 sign = rgb(theme::kText);
  if (face && style == PadStyle::Xbox) {
    constexpr uint32_t kColors[] = {0x8FD14F, 0xFF6B5E, 0x5FA8FF, 0xFFC83D};
    sign = rgb(kColors[static_cast<size_t>(input)]);
  } else if (face && style == PadStyle::PlayStation) {
    constexpr uint32_t kColors[] = {0x8FB4FF, 0xFF8A80, 0xF2A6D8, 0x6FE0B8};
    sign = rgb(kColors[static_cast<size_t>(input)]);
  }
  if (label.size() < 2) dl->AddCircleFilled(c, r, rgb(theme::colors().background));
  else dl->AddRectFilled(ImVec2(c.x - r, c.y - r * 0.72f), ImVec2(c.x + r, c.y + r * 0.72f), rgb(theme::colors().background), r * 0.4f);
  if (!label.empty()) {
    ImFont* font = theme::fonts().label;
    const float fs = size * (label.size() < 2 ? 0.62f : 0.46f);
    const ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, label.c_str());
    dl->AddText(font, fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), sign, label.c_str());
  } else if (input >= PadInput::Up && input <= PadInput::Right) {
    // A d-pad with one arm lit.
    const float w = size * 0.13f, l = size * 0.33f;
    dl->AddRectFilled(ImVec2(c.x - w, c.y - l), ImVec2(c.x + w, c.y + l), rgb(theme::colors().border_hover), w * 0.4f);
    dl->AddRectFilled(ImVec2(c.x - l, c.y - w), ImVec2(c.x + l, c.y + w), rgb(theme::colors().border_hover), w * 0.4f);
    const float dx = input == PadInput::Left ? -1.0f : input == PadInput::Right ? 1.0f : 0.0f;
    const float dy = input == PadInput::Up ? -1.0f : input == PadInput::Down ? 1.0f : 0.0f;
    const ImVec2 m(c.x + dx * (l + w) * 0.5f, c.y + dy * (l + w) * 0.5f);
    const float ax = dx != 0.0f ? (l - w) * 0.5f : w, ay = dy != 0.0f ? (l - w) * 0.5f : w;
    dl->AddRectFilled(ImVec2(m.x - ax, m.y - ay), ImVec2(m.x + ax, m.y + ay), rgb(theme::colors().accent), w * 0.4f);
  } else if (style == PadStyle::PlayStation) {
    if (input == PadInput::A) {
      dl->AddLine(ImVec2(c.x - h, c.y - h), ImVec2(c.x + h, c.y + h), sign, line);
      dl->AddLine(ImVec2(c.x + h, c.y - h), ImVec2(c.x - h, c.y + h), sign, line);
    } else if (input == PadInput::B) {
      dl->AddCircle(c, h * 1.15f, sign, 0, line);
    } else if (input == PadInput::X) {
      dl->AddRect(ImVec2(c.x - h, c.y - h), ImVec2(c.x + h, c.y + h), sign, 0.0f, ImDrawFlags_None, line);
    } else {
      dl->AddTriangle(ImVec2(c.x, c.y - h * 1.2f), ImVec2(c.x + h * 1.15f, c.y + h * 0.8f), ImVec2(c.x - h * 1.15f, c.y + h * 0.8f), sign, line);
    }
  } else {
    // The four buttons by position, this one lit.
    constexpr PadInput kAround[] = {PadInput::A, PadInput::B, PadInput::X, PadInput::Y};
    constexpr float kAt[][2] = {{0, 1}, {1, 0}, {-1, 0}, {0, -1}};
    for (int i = 0; i < 4; ++i)
      dl->AddCircleFilled(ImVec2(c.x + kAt[i][0] * h * 1.2f, c.y + kAt[i][1] * h * 1.2f), size * 0.11f,
                          rgb(kAround[i] == input ? theme::colors().accent : theme::colors().border_hover));
  }
}

void chevron(ImDrawList* dl, ImVec2 c, float size, float open, ImU32 col) {
  const float h = size * 0.5f, angle = open * 1.5707963f, cs = std::cos(angle), sn = std::sin(angle);
  ImVec2 pts[3] = {ImVec2(-h * 0.5f, -h), ImVec2(h * 0.5f, 0), ImVec2(-h * 0.5f, h)};
  for (ImVec2& p : pts) p = ImVec2(c.x + p.x * cs - p.y * sn, c.y + p.x * sn + p.y * cs);
  dl->AddPolyline(pts, 3, col, ImDrawFlags_None, px(1.75f));
}

void dashed_rect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float rounding, float thickness, float dash,
                 float gap) {
  dl->PathRect(a, b, rounding);
  std::vector<ImVec2> pts(dl->_Path.begin(), dl->_Path.end());
  dl->PathClear();
  if (pts.size() < 2) return;
  pts.push_back(pts.front());
  bool drawing = true;
  float left = dash;  // length left in the current dash or gap
  for (size_t i = 0; i + 1 < pts.size(); ++i) {
    ImVec2 p = pts[i];
    const ImVec2 q = pts[i + 1];
    float seg = std::hypot(q.x - p.x, q.y - p.y);
    if (seg <= 0.0f) continue;
    const ImVec2 dir((q.x - p.x) / seg, (q.y - p.y) / seg);
    while (seg > 0.0f) {
      const float step = std::min(left, seg);
      const ImVec2 n(p.x + dir.x * step, p.y + dir.y * step);
      if (drawing) dl->AddLine(p, n, col, thickness);
      p = n;
      seg -= step;
      left -= step;
      if (left <= 0.0f) {
        drawing = !drawing;
        left = drawing ? dash : gap;
      }
    }
  }
}

void Stepper::row(const StepView& s) {
  const auto& f = theme::fonts();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const float r = px(11);
  const float text_x = start.x + r * 2.0f + px(14);
  const float text_w = start.x + width - text_x;
  const ImVec2 center(start.x + r, start.y + r);

  if (has_prev_) {
    const bool done = prev_state_ == StageState::Done || prev_state_ == StageState::Cached;
    dl->AddLine(ImVec2(prev_center_.x, prev_center_.y + r + px(5)), ImVec2(center.x, center.y - r - px(5)),
                done ? rgb(theme::colors().accent, 110) : rgb(theme::colors().border), px(2));
  }
  stage_glyph(dl, center, r, s.state);

  // Title line, vertically centred on the glyph, with the state label right-aligned.
  const bool pending = s.state == StageState::Pending;
  const float title_h = font_size(f.strong);
  const float title_y = center.y - title_h * 0.5f - px(1);
  std::string_view state_label;
  ImU32 state_col = rgb(theme::kMuted);
  std::string pct;
  switch (s.state) {
    case StageState::Pending: state_label = s.cancelled ? "Cancelada" : "Pendente"; break;
    case StageState::Running:
      pct = std::to_string(static_cast<int>(std::floor(s.fraction * 100.0f))) + "%";
      state_label = pct;
      state_col = rgb(theme::colors().accent);
      break;
    case StageState::Done: state_label = "Concluída"; state_col = rgb(theme::colors().accent); break;
    case StageState::Cached: state_label = "Em cache"; state_col = rgb(theme::colors().accent, 170); break;
    case StageState::Error: state_label = "Falhou"; state_col = rgb(theme::kError); break;
  }
  const ImVec2 ls = measure(f.label, state_label);
  draw_text(dl, f.label, ImVec2(start.x + width - ls.x, title_y + (title_h - ls.y) * 0.5f + px(1)), state_col,
            state_label);
  const float title_room = text_w - ls.x - px(12);
  draw_text(dl, f.strong, ImVec2(text_x, title_y), rgb(pending ? theme::kSoftText : theme::kText),
            fit_text(f.strong, s.title, title_room, false));

  float y = title_y + title_h + px(3);
  draw_text(dl, f.small, ImVec2(text_x, y), rgb(theme::kMuted), fit_text(f.small, s.description, text_w, false));
  y += font_size(f.small);

  if (s.state == StageState::Running) {
    y += px(10);
    const float bar_h = px(6);
    draw_progress_bar(dl, ImVec2(text_x, y), ImVec2(text_w, bar_h), s.fraction);
    y += bar_h + px(8);
    if (!s.message.empty()) {
      draw_text(dl, f.small, ImVec2(text_x, y), rgb(theme::kSoftText), fit_text(f.small, s.message, text_w, false));
      y += font_size(f.small);
    }
  }

  ImGui::SetCursorScreenPos(start);
  ImGui::Dummy(ImVec2(width, std::max(y, center.y + r) - start.y + px(12)));
  has_prev_ = true;
  prev_center_ = center;
  prev_state_ = s.state;
}

void error_alert(const char* id, const char* title, const std::string& message, const std::string& hint) {
  const auto& f = theme::fonts();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(16), px(12)));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, px(10));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(8), px(6)));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, mix(theme::colors().surface, theme::kError, 0.08f));
  ImGui::PushStyleColor(ImGuiCol_Border, rgb(theme::kError, 150));
  ImGui::BeginChild(id, ImVec2(-FLT_MIN, 0.0f),
                    ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleColor(2);
  text(f.strong, rgb(theme::kError), title);
  text_wrapped(f.small, rgb(theme::kText), message);
  if (!hint.empty()) text_wrapped(f.small, rgb(theme::kMuted), "Dica: " + hint);
  ImGui::EndChild();
  ImGui::PopStyleVar(4);
}

}  // namespace lr::gui::widgets
