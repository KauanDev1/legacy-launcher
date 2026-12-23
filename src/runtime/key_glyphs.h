// SPDX-License-Identifier: MIT
// The game's hints show the controller's buttons ("(X) Craft"). With a keyboard and mouse the runtime shows the key
// instead: the button images are recognised by their contents when the renderer uploads them and are drawn over with
// ours. Nothing on the disc changes, and the drawings are made here, not taken from anywhere.
#pragma once

#include <cstdint>
#include <span>

#include "runtime/kernel/input.h"

namespace lr::runtime {

enum class KeyGlyph : uint8_t {
  None,  // nothing: fully transparent
  C, E, O, Q, R, U, One, Two, Esc,
  Space, Enter,  // symbols
  MouseLeft, MouseRight,
  Wasd, Mouse,  // the sticks: four keys, and the mouse with no button pressed
};

// The key that presses `button` in `screen`: one that pad_element_for_key maps to it there.
KeyGlyph key_glyph(kernel::PadElement button, kernel::PadScreen screen);
// The same for a button named inside a text: the help pages talk about the world from a menu, so these keys work there
// as well.
KeyGlyph text_glyph(kernel::PadElement button, kernel::PadScreen screen);

// Draws `glyph` over a width x height RGBA8 image (4 bytes a texel, tightly packed), at half opacity when `dim`
// and at three quarters of the size when `small` (keys only).
void draw_key(KeyGlyph glyph, uint32_t width, uint32_t height, bool dim, std::span<uint8_t> rgba, bool small = false);

bool is_button_image(uint64_t content);
// If the image whose bytes hash to `content` (XXH3-64) is one of the game's button images, draws the key for `screen`
// over it and returns true.
bool replace_button_image(uint64_t content, kernel::PadScreen screen, uint32_t width, uint32_t height,
                          std::span<uint8_t> rgba);

}  // namespace lr::runtime
