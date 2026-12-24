// SPDX-License-Identifier: MIT
// The game's message boxes (XamShowMessageBoxUI), drawn over its picture as the console does: a window of its own would leave
// the game's unattended, and hide behind it in full screen.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "common/controls.h"
#include "runtime/kernel/kernel.h"
#include "runtime/overlay.h"

namespace lr::runtime {

// One box while the player decides. No drawing or input of its own.
class Dialog {
 public:
  // Nullopt when the font cannot write it.
  static std::optional<Dialog> open(const lr::kernel::MessageBox& box);

  struct Button {
    uint32_t x = 0, y = 0, width = 0, height = 0;  // in the image
  };
  struct View {
    OverlayImage image;  // for the middle of the window; never larger than it
    std::vector<Button> buttons;
  };
  View render(uint32_t window_width, uint32_t window_height) const;

  uint32_t focus() const { return focus_; }
  uint32_t revision() const { return focus_; }  // render() gives something else when it changes
  // The button pressed; nullopt: closed without one. Meaningful once press() or mouse() returned true.
  std::optional<uint32_t> answer() const { return answer_; }
  // A button of the controller: the d-pad and the left stick move the focus, A presses it, B closes the box. True when that
  // ended it.
  bool press(controls::PadElement element);
  // The mouse, in window pixels: focuses the button under it; `click` presses it. `view`: what render() returned for this
  // window. True when that ended it.
  bool mouse(const View& view, uint32_t window_width, uint32_t window_height, int x, int y, bool click);

 private:
  lr::kernel::MessageBox box_;
  uint32_t focus_ = 0;
  std::optional<uint32_t> answer_;
};

// The button of a view under the mouse, in window pixels.
std::optional<uint32_t> button_at(const Dialog::View& view, uint32_t window_width, uint32_t window_height, int x, int y);

}  // namespace lr::runtime
