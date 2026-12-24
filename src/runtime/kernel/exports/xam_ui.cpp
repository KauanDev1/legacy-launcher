// SPDX-License-Identifier: MIT
// XAM UI that the game really reaches (M3): the message box goes to the player (or its focused button is pressed) and
// is reported on the terminal; a relaunch request ends the process. Argument orders follow Xenia's xam_ui.cc (semantic reference only,
// no code copied).
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "runtime/kernel/guest_printf.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/marshal.h"
#include "runtime/kernel/registry.h"
#include "runtime/kernel/status.h"
#include "runtime/kernel/threads.h"
#include "runtime/kernel/xam.h"

namespace lr::kernel {
namespace {

using U32Ptr = GuestPtr<be<uint32_t>>;
constexpr uint32_t kMaxButtons = 8;
constexpr uint32_t kMaxChars = 1024;

std::string to_utf8(std::u16string_view s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    uint32_t cp = s[i];
    if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000)
      cp = 0x10000 + ((cp - 0xD800) << 10) + (s[++i] - 0xDC00);
    if (cp < 0x80) {
      out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }
  return out;
}

// Malformed UTF-8 bytes are dropped.
std::u16string to_utf16(std::string_view s) {
  std::u16string out;
  for (size_t i = 0; i < s.size();) {
    const auto b = static_cast<unsigned char>(s[i]);
    const size_t n = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 0;
    uint32_t cp = n == 1 ? b : n == 0 ? 0 : b & (0x7Fu >> n);
    bool ok = n != 0 && i + n <= s.size();
    for (size_t k = 1; ok && k < n; ++k) {
      const auto t = static_cast<unsigned char>(s[i + k]);
      ok = (t & 0xC0) == 0x80;
      cp = cp << 6 | (t & 0x3Fu);
    }
    if (!ok) {
      ++i;
      continue;
    }
    i += n;
    if (cp >= 0x10000) {
      out.push_back(static_cast<char16_t>(0xD800 + ((cp - 0x10000) >> 10)));
      out.push_back(static_cast<char16_t>(0xDC00 + ((cp - 0x10000) & 0x3FF)));
    } else {
      out.push_back(static_cast<char16_t>(cp));
    }
  }
  return out;
}

std::string wide_at(const GuestCall& c, uint32_t addr) {
  return addr == 0 ? std::string() : to_utf8(read_guest_wstring(c.base, addr, kMaxChars));
}

using OverlappedPtr = GuestPtr<XAM_OVERLAPPED>;

// There is no Xbox LIVE here: of two buttons, the one that does not offer it. The brand is never translated.
std::optional<uint32_t> offline_button(const MessageBox& box) {
  if (box.buttons.size() != 2) return std::nullopt;
  const bool first = box.buttons[0].find("Xbox LIVE") != std::string::npos;
  const bool second = box.buttons[1].find("Xbox LIVE") != std::string::npos;
  if (first == second) return std::nullopt;
  return first ? 1u : 0u;
}

}  // namespace

namespace exports {

// XamShowMessageBoxUI(user, title*, text*, button_count, buttons*, focus, flags, result*, overlapped*): the box is
// printed and answered by offline_button (LIVE or offline), Kernel::message_box_handler, or without one by the focused button. A box closed without an
// answer is ERROR_CANCELLED. With an overlapped the call completes it and returns ERROR_IO_PENDING, as on the console.
uint32_t XamShowMessageBoxUI(GuestCall& c, uint32_t /*user*/, uint32_t title, uint32_t text, uint32_t button_count,
                             U32Ptr buttons, uint32_t focus, uint32_t /*flags*/, U32Ptr result_out,
                             uint32_t overlapped) {
  MessageBox box{wide_at(c, title), wide_at(c, text), {}, 0};
  const uint32_t n = button_count < kMaxButtons ? button_count : kMaxButtons;
  if (buttons && buttons.valid_range(n * 4))
    for (uint32_t i = 0; i < n; ++i) box.buttons.push_back(wide_at(c, buttons.get(c.base)[i]));
  if (focus < box.buttons.size()) box.focus = focus;
  std::string list;
  for (const std::string& b : box.buttons) list += (list.empty() ? "" : ", ") + b;
  std::fprintf(stderr, "[game] message box: %s \xE2\x80\x94 %s [%s]\n", box.title.c_str(), box.text.c_str(), list.c_str());

  // Pending before anyone can take their time to answer: another guest thread polls the overlapped meanwhile.
  if (OverlappedPtr ov{overlapped}; ov.valid_range(sizeof(XAM_OVERLAPPED))) ov.get(c.base)->result = ERROR_IO_PENDING;
  const MessageBoxHandler& handler = kernel().message_box_handler();
  std::optional<uint32_t> answer = offline_button(box);
  if (!answer) answer = handler ? handler(box) : box.focus;
  if (result_out.valid_range(4)) *result_out.get(c.base) = answer.value_or(0);
  const uint32_t result = answer ? ERROR_SUCCESS : ERROR_CANCELLED;
  if (overlapped == 0) return result;
  complete_overlapped(overlapped, result, 0);
  return ERROR_IO_PENDING;
}

// XamShowKeyboardUI(user, flags, default*, title*, description*, buffer*, length, overlapped*): the player types into
// Kernel::text_prompt_handler, or without one the default text is accepted. `length` counts UTF-16 units, the
// terminator included; what does not fit is cut. Giving up is ERROR_CANCELLED and leaves the buffer alone. With an
// overlapped the call returns at once and a thread of ours waits for the player: the game asks from the thread that draws
// its picture, which must go on.
uint32_t XamShowKeyboardUI(GuestCall& c, uint32_t /*user*/, uint32_t /*flags*/, uint32_t default_text, uint32_t title,
                           uint32_t description, GuestPtr<be<uint16_t>> buffer, uint32_t length, uint32_t overlapped) {
  if (length == 0 || length > kMaxChars || !buffer.valid_range(size_t{length} * 2)) return ERROR_INVALID_PARAMETER;
  if (OverlappedPtr ov{overlapped}; ov.valid_range(sizeof(XAM_OVERLAPPED))) ov.get(c.base)->result = ERROR_IO_PENDING;
  const TextPrompt prompt{wide_at(c, title), wide_at(c, description), wide_at(c, default_text), length - 1};
  const TextPromptHandler& handler = kernel().text_prompt_handler();
  auto finish = [out = buffer.get(c.base), length](const std::optional<std::string>& typed) -> uint32_t {
    if (!typed) return ERROR_CANCELLED;
    std::u16string text = to_utf16(*typed);
    if (text.size() >= length) text.resize(length - 1);
    if (!text.empty() && text.back() >= 0xD800 && text.back() < 0xDC00) text.pop_back();  // half a character
    for (size_t i = 0; i < length; ++i) out[i] = i < text.size() ? static_cast<uint16_t>(text[i]) : uint16_t{0};
    return ERROR_SUCCESS;
  };
  if (!handler) return finish_overlapped(overlapped, finish(prompt.text));
  if (overlapped == 0) return finish(handler(prompt));
  // Held by its handle, so that it is still there when the player is done.
  std::shared_ptr<KObject> caller;
  if (const GuestThread* t = current_thread()) caller = kernel().objects().get(t->handle());
  std::thread([handler, prompt, finish, overlapped, caller, t = caller ? current_thread() : nullptr] {
    const uint32_t result = finish(handler(prompt));
    complete_overlapped_for(t, overlapped, result, 0);
  }).detach();
  return ERROR_IO_PENDING;
}

// XamLoaderLaunchTitle(image*, flags): the title leaves, for another one or, without a name, for the dashboard.
void XamLoaderLaunchTitle(GuestCall& c, uint32_t image, uint32_t /*flags*/) {
  constexpr uint32_t kMaxPath = 260;
  if (const auto& handler = kernel().title_exit_handler())
    handler(image == 0 ? std::string() : read_guest_string(c.base, image, kMaxPath));
  guest_fatal("the game asked to relaunch itself (XamLoaderLaunchTitle)");
}

// XamShowGameInviteUI(user, ...), XamShowFriendsUI(user): the players on the local network; it is open when they return.
uint32_t XamShowGameInviteUI() {
  if (!kernel().players_handler()) return ERROR_FUNCTION_FAILED;
  kernel().players_handler()();
  return ERROR_SUCCESS;
}
uint32_t XamShowFriendsUI() { return XamShowGameInviteUI(); }

}  // namespace exports

LR_KERNEL(XamShowMessageBoxUI);
LR_KERNEL(XamShowKeyboardUI);
LR_KERNEL_STUB(XamShowSigninUI, ERROR_SUCCESS);  // the one local profile is always signed in; LIVE does not exist
LR_KERNEL(XamLoaderLaunchTitle);
// The console's own screens (achievements, friends, messages, store...) do not exist here: each fails to open, and the
// game stays where it was.
LR_KERNEL_STUB(XamShowAchievementsUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowCustomMessageComposeUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowCustomPlayerListUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowFriendRequestUI, ERROR_FUNCTION_FAILED);
LR_KERNEL(XamShowFriendsUI);
LR_KERNEL(XamShowGameInviteUI);
LR_KERNEL_STUB(XamShowGameVoiceChannelUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowGamerCardUIForXUID, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowGoldUpgradeUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowMarketplaceDownloadItemsUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowMarketplaceUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowMessageComposeUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowMessagesUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowPlayerReviewUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowPlayersUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowQuickChatUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowSigninUIp, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowVoiceMailUI, ERROR_FUNCTION_FAILED);
LR_KERNEL_STUB(XamShowWordRegisterUI, ERROR_FUNCTION_FAILED);

}  // namespace lr::kernel
