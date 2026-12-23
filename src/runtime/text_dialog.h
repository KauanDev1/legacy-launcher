// SPDX-License-Identifier: MIT
// A one-line text dialog of the desktop (SDL has none): zenity or kdialog, whichever is installed.
#pragma once

#include <optional>
#include <string>

#include "common/result.h"

namespace lr::runtime {

// Shows the dialog and waits. The line typed, nullopt when the player closed or cancelled it; ToolMissing when neither
// program is in PATH, ToolFailed when it cannot run. The programs are started directly, never through a shell.
Result<std::optional<std::string>> ask_text(const std::string& title, const std::string& label, const std::string& text);

}  // namespace lr::runtime
