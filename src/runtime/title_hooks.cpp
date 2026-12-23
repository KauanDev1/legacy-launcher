// SPDX-License-Identifier: MIT
// What the runtime knows about this one title (Minecraft: Xbox 360 Edition, title update 1; the pipeline checks the
// image's hash). Compiled only into the game: XenonRecomp emits every guest function as a weak alias, `sub_X`, of
// `__imp__sub_X`, so defining `sub_X` here puts our code in front of it. Addresses were found by watching the running
// game (docs/reverse-engineering/title-hooks.md); nothing here comes from the game's code.
#include <algorithm>
#include <chrono>
#include <cstdint>

#include "ppc_config.h"
#include "ppc_context.h"
#include "runtime/be.h"
#include "runtime/kernel/input.h"
#include "runtime/kernel/kernel.h"

namespace {

using lr::kernel::MenuPointer;
using lr::runtime::be;

constexpr uint32_t kMenuOpen = 0x82C659A8;     // u32: 1 while player 0 has a menu open (inventory, crafting, pause)
constexpr uint32_t kPointerMoved = 0x82381E1C;  // where the menus' frame routine returns to after moving the pointer
// In the menu object: the pointer's limits, floats, in the coordinates of its panel.
constexpr uint32_t kMinX = 0x64, kMaxX = 0x68, kMinY = 0x6C, kMaxY = 0x70;

// The player, as the turn routine gets it: the angles in degrees, now and as of the last tick. The game draws in between.
constexpr uint32_t kYaw = 0x88, kPitch = 0x8C, kLastYaw = 0x90, kLastPitch = 0x94;
constexpr uint32_t kPlayerTurn = 0x82258A58;  // where the input's tick returns to after turning the player it controls

// Main guest thread only. The player's object can go away between ticks of a world being left, so it is only good for a
// short while after a tick showed it.
uint32_t g_player = 0;
std::chrono::steady_clock::time_point g_player_seen;

thread_local uint32_t t_menu = 0;  // the menu object whose frame routine runs

float load_f32(const uint8_t* base, uint32_t addr) { return *reinterpret_cast<const be<float>*>(base + addr); }
void add_f32(uint8_t* base, uint32_t addr, float by) {
  auto& v = *reinterpret_cast<be<float>*>(base + addr);
  v = v + by;
}

}  // namespace

// The recompiled functions themselves (extern "C", unlike the aliases).
PPC_FUNC_IMPL(__imp__sub_82380380);
PPC_FUNC_IMPL(__imp__sub_8257C788);
PPC_FUNC_IMPL(__imp__sub_82661170);
PPC_FUNC_IMPL(__imp__sub_8224BE58);

// The frame routine of every menu with a pointer: (menu, ...). It reads the pointer's position, adds the left stick,
// finds the slot under it and writes the position back.
PPC_FUNC(sub_82380380) {
  const uint32_t outer = t_menu;
  t_menu = ctx.r3.u32;
  __imp__sub_82380380(ctx, base);
  t_menu = outer;
}

// Moves an interface element: (handle, float[3]*). When it is the pointer, the mouse decides.
PPC_FUNC(sub_8257C788) {
  if (static_cast<uint32_t>(ctx.lr) == kPointerMoved && t_menu != 0) {
    static MenuPointer pointer;  // one thread runs the interface
    auto* v = reinterpret_cast<be<float>*>(base + ctx.r4.u32);
    const MenuPointer::Point at =
        pointer.move(ctx.r3.u32, {v[0], v[1]}, {load_f32(base, t_menu + kMinX), load_f32(base, t_menu + kMinY)},
                     {load_f32(base, t_menu + kMaxX), load_f32(base, t_menu + kMaxY)},
                     lr::kernel::kernel().input().take_pointer_motion());
    v[0] = at.x;
    v[1] = at.y;
  }
  __imp__sub_8257C788(ctx, base);
}

// Turns an entity: (entity, yaw f1, pitch f2). The player's comes from the stick, 20 times a second.
PPC_FUNC(sub_82661170) {
  if (static_cast<uint32_t>(ctx.lr) == kPlayerTurn) {
    g_player = ctx.r3.u32;
    g_player_seen = std::chrono::steady_clock::now();
    if (lr::kernel::kernel().input().mouse_turns_view()) ctx.f1.f64 = ctx.f2.f64 = 0;  // done already, frame by frame
  }
  __imp__sub_82661170(ctx, base);
}

// Draws a frame of the world. The mouse turns the view right before: both angles move, so the frame shows all of it.
PPC_FUNC(sub_8224BE58) {
  constexpr auto kFresh = std::chrono::milliseconds(120);
  constexpr double kDegreesPerPixel = 0.15;  // the computer version's, at 100% sensitivity
  const lr::kernel::Input::PointerMotion m = lr::kernel::kernel().input().take_view_motion();
  if (g_player != 0 && (m.dx != 0 || m.dy != 0) && std::chrono::steady_clock::now() - g_player_seen < kFresh) {
    const auto yaw = static_cast<float>(m.dx * kDegreesPerPixel);
    const float pitch = load_f32(base, g_player + kPitch);
    const float turned = std::clamp(pitch + static_cast<float>(m.dy * kDegreesPerPixel), -90.0f, 90.0f) - pitch;
    add_f32(base, g_player + kYaw, yaw);
    add_f32(base, g_player + kLastYaw, yaw);
    add_f32(base, g_player + kPitch, turned);
    add_f32(base, g_player + kLastPitch, turned);
  }
  __imp__sub_8224BE58(ctx, base);
}

// Called by main.cpp when it is linked in, once the image is loaded.
extern "C" void lr_install_title_hooks(uint8_t* base) {
  lr::kernel::kernel().input().set_menu_probe([base] {
    return __atomic_load_n(reinterpret_cast<const uint32_t*>(base + kMenuOpen), __ATOMIC_RELAXED) != 0;
  });
}
