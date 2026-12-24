// SPDX-License-Identifier: MIT
// A line of text the game asks for (XamShowKeyboardUI: a world's name), typed over its picture with a keyboard on the screen,
// for the gamepad and the mouse, or with the real one.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/controls.h"
#include "runtime/dialog.h"
#include "runtime/kernel/kernel.h"

namespace lr::runtime {

// One prompt while the player types. No drawing or input of its own, like Dialog.
class TextEntry {
 public:
  // Nullopt when the font cannot write what is asked.
  static std::optional<TextEntry> open(const lr::kernel::TextPrompt& prompt);

  Dialog::View render(uint32_t window_width, uint32_t window_height) const;  // a button for each key
  uint32_t revision() const { return revision_; }

  const std::string& text() const { return text_; }
  // The line; nullopt: given up. Meaningful once one of the calls below returned true, which is when that ended it.
  std::optional<std::string> answer() const { return answer_; }
  // The controller: the d-pad and the left stick move between the keys and A presses one; X erases, Y is a space, LB the
  // capitals, RB the other signs, Start accepts and B gives up.
  bool press(controls::PadElement element);
  bool mouse(const Dialog::View& view, uint32_t window_width, uint32_t window_height, int x, int y, bool click);
  // The real keyboard: what it types (characters the font lacks are dropped) and the keys that type nothing.
  void type(std::string_view utf8);
  void erase();  // the last character
  bool accept();
  bool cancel();

 private:
  enum class Kind : uint8_t { Letter, Capitals, Signs, Space, Erase, Cancel, Accept };
  struct Key {
    Kind kind = Kind::Letter;
    uint32_t row = 0, column = 0, span = 1;  // of kColumns
    std::string label;
  };
  static constexpr uint32_t kColumns = 10, kRows = 6;
  std::vector<Key> keys() const;
  uint32_t key_at(uint32_t row, uint32_t column) const;  // its index
  void move(int rows, int columns);
  bool press_key(const Key& key);

  lr::kernel::TextPrompt prompt_;
  std::string text_;
  std::optional<std::string> answer_;
  uint32_t row_ = 1, column_ = 0, revision_ = 0;
  bool capitals_ = false, signs_ = false;
  bool selected_ = false;  // the text it started with, untouched: what is written or erased replaces it all
};

}  // namespace lr::runtime
