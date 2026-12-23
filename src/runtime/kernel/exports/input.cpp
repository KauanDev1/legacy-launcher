// SPDX-License-Identifier: MIT
// XamInput*: the controller of user 0 (runtime/kernel/input.h). Argument orders and answers follow Xenia's
// xam_input.cc (semantic reference only, no code copied).
#include <cstdint>
#include <cstring>

#include "runtime/kernel/kernel.h"
#include "runtime/kernel/marshal.h"
#include "runtime/kernel/registry.h"
#include "runtime/kernel/status.h"
#include "runtime/kernel/xam.h"

namespace lr::kernel {
namespace {

constexpr uint32_t kFlagGamepad = 1;             // XINPUT_FLAG_GAMEPAD; other low bits ask for other device types
constexpr uint32_t kFlagAnyUser = 1u << 30;      // XINPUT_FLAG_ANY_USER
constexpr uint16_t kKeystrokeDown = 1, kKeystrokeUp = 2;

// Whether (user, flags) names our controller.
bool has_controller(uint32_t user_index, uint32_t flags) {
  if ((flags & 0xFF) != 0 && (flags & kFlagGamepad) == 0) return false;
  if ((user_index & 0xFF) != 0xFF && (flags & kFlagAnyUser) == 0 && user_index != 0) return false;
  return kernel().input().connected();
}

}  // namespace

namespace exports {

// XamInputGetCapabilities(user, flags, X_INPUT_CAPABILITIES*): a standard gamepad that reports every control.
uint32_t XamInputGetCapabilities(GuestCall& c, uint32_t user_index, uint32_t flags, GuestPtr<X_INPUT_CAPABILITIES> out) {
  if (!has_controller(user_index, flags)) return ERROR_DEVICE_NOT_CONNECTED;
  if (!out.valid_range(sizeof(X_INPUT_CAPABILITIES))) return ERROR_INVALID_PARAMETER;
  X_INPUT_CAPABILITIES& caps = *out.get(c.base);
  std::memset(&caps, 0, sizeof caps);
  caps.type = 1;
  caps.sub_type = 1;
  caps.gamepad.buttons = 0xF3FF;
  caps.gamepad.left_trigger = caps.gamepad.right_trigger = 0xFF;
  caps.gamepad.thumb_lx = caps.gamepad.thumb_ly = caps.gamepad.thumb_rx = caps.gamepad.thumb_ry = int16_t{-1};
  caps.left_motor_speed = caps.right_motor_speed = 0xFFFF;
  return ERROR_SUCCESS;
}

// XamInputGetState(user, flags, X_INPUT_STATE*): a null pointer only asks whether the controller is there.
uint32_t XamInputGetState(GuestCall& c, uint32_t user_index, uint32_t flags, GuestPtr<X_INPUT_STATE> out) {
  if (!has_controller(user_index, flags)) return ERROR_DEVICE_NOT_CONNECTED;
  if (!out) return ERROR_SUCCESS;
  if (!out.valid_range(sizeof(X_INPUT_STATE))) return ERROR_INVALID_PARAMETER;
  const PadState s = kernel().input().state();
  X_INPUT_STATE& o = *out.get(c.base);
  o.packet_number = s.packet;
  o.gamepad.buttons = s.buttons;
  o.gamepad.left_trigger = s.left_trigger;
  o.gamepad.right_trigger = s.right_trigger;
  o.gamepad.thumb_lx = s.lx;
  o.gamepad.thumb_ly = s.ly;
  o.gamepad.thumb_rx = s.rx;
  o.gamepad.thumb_ry = s.ry;
  return ERROR_SUCCESS;
}

// XamInputSetState(user, flags, X_INPUT_VIBRATION* {left, right motor speed}): the gamepad's motors, when there is one.
uint32_t XamInputSetState(GuestCall& c, uint32_t user_index, uint32_t flags, GuestPtr<be<uint16_t>> vibration) {
  if (!has_controller(user_index, flags)) return ERROR_DEVICE_NOT_CONNECTED;
  if (vibration.valid_range(4)) kernel().input().rumble(vibration.get(c.base)[0], vibration.get(c.base)[1]);
  return ERROR_SUCCESS;
}

// XamInputGetKeystrokeEx(user*, flags, X_INPUT_KEYSTROKE*): the next press or release; *user (0xFF = any) becomes the
// user it came from. No auto-repeat.
uint32_t XamInputGetKeystrokeEx(GuestCall& c, GuestPtr<be<uint32_t>> user, uint32_t flags,
                                GuestPtr<X_INPUT_KEYSTROKE> out) {
  if (!user.valid_range(4) || !out.valid_range(sizeof(X_INPUT_KEYSTROKE))) return ERROR_INVALID_PARAMETER;
  if (!has_controller(*user.get(c.base), flags)) return ERROR_DEVICE_NOT_CONNECTED;
  const auto k = kernel().input().next_keystroke();
  if (!k) return ERROR_EMPTY;
  X_INPUT_KEYSTROKE& o = *out.get(c.base);
  std::memset(&o, 0, sizeof o);
  o.virtual_key = k->virtual_key;
  o.flags = k->down ? kKeystrokeDown : kKeystrokeUp;
  *user.get(c.base) = 0;
  return ERROR_SUCCESS;
}

}  // namespace exports

LR_KERNEL(XamInputGetCapabilities);
LR_KERNEL(XamInputGetState);
LR_KERNEL(XamInputSetState);
LR_KERNEL(XamInputGetKeystrokeEx);

}  // namespace lr::kernel
