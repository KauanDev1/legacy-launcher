// SPDX-License-Identifier: MIT
// The game's hints show the controller's buttons ("(X) Craft"). The runtime shows what the player has to press instead: a
// key, a mouse button, or another gamepad's button. The button images are recognised by their contents when the renderer
// uploads them and are drawn over with ours. Nothing on the disc changes, and the drawings are made here, not taken from
// anywhere.
#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>

#include "common/controls.h"
#include "runtime/kernel/input.h"

namespace lr::runtime {

// A hint is a key (common/controls.h) or one of these.
inline constexpr uint32_t kHintNone = 0;           // nothing: fully transparent
inline constexpr uint32_t kHintMove = 0x20001;     // the four keys that walk
inline constexpr uint32_t kHintMouse = 0x20002;    // the mouse, no button pressed

struct Hints {
  bool keyboard = true;  // else the gamepad is in use
  kernel::PadScreen screen = kernel::PadScreen::World;
  controls::PadStyle style = controls::PadStyle::Xbox;
  controls::Controls controls = controls::defaults();
  // What the keyboard's layout prints on a key ("Q" on the key of a US "A"...); empty: key_label's own.
  std::function<std::string(uint32_t key)> layout;
};

// The key that presses `button` in the hints' screen: one that pad_element_for_key maps to it there. kHintNone: none does.
uint32_t key_hint(kernel::PadElement button, const Hints& hints);
// The same for a button named inside a text: the help pages talk about the world from a menu.
uint32_t text_hint(kernel::PadElement button, const Hints& hints);
// The gamepad input that presses `button`.
controls::PadInput pad_hint(kernel::PadElement button, const controls::Controls& controls);

// Up to three capital letters, digits or signs; empty for the keys drawn as a symbol.
std::string key_label(uint32_t key);

// Draws a hint over a width x height RGBA8 image (4 bytes a texel, tightly packed), at half opacity when `dim` and at three
// quarters of the size when `small` (keys only).
void draw_key(uint32_t hint, const Hints& hints, uint32_t width, uint32_t height, bool dim, std::span<uint8_t> rgba,
              bool small = false);
void draw_pad_input(controls::PadInput input, controls::PadStyle style, uint32_t width, uint32_t height, bool dim,
                    std::span<uint8_t> rgba);

bool is_button_image(uint64_t content);
// If the image whose bytes hash to `content` (XXH3-64) is one of the game's button images, returns true, and draws over it
// unless it already shows what to press.
bool replace_button_image(uint64_t content, const Hints& hints, uint32_t width, uint32_t height, std::span<uint8_t> rgba);

}  // namespace lr::runtime
