// SPDX-License-Identifier: MIT
// What the runtime knows about this one title (Minecraft: Xbox 360 Edition, title update 1; the pipeline checks the
// image's hash). Compiled only into the game: XenonRecomp emits every guest function as a weak alias, `sub_X`, of
// `__imp__sub_X`, so defining `sub_X` here puts our code in front of it. Addresses were found by watching the running
// game (docs/reverse-engineering/title-hooks.md); nothing here comes from the game's code.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>

#include "ppc_config.h"
#include "ppc_context.h"
#include "runtime/be.h"
#include "runtime/guest_menu.h"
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

constexpr uint64_t kPressSwaps = 4;  // a click: what the game needs to see a button go down and up

std::atomic<bool> g_menu_scene{false};      // the focus is in a menu's screen, the title's included
std::atomic<int64_t> g_player_tick{0};      // when a tick last turned the player, in steady_clock's count
int64_t now_ticks() { return std::chrono::steady_clock::now().time_since_epoch().count(); }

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
PPC_FUNC_IMPL(__imp__sub_82372008);
PPC_FUNC_IMPL(__imp__sub_82581268);
PPC_FUNC_IMPL(__imp__sub_825AC558);
PPC_FUNC_IMPL(__imp__sub_8258E238);

// The interface's turn, once per frame: it hands the controller's presses to the focused control. The mouse goes first: what
// it points at gets the focus, and a click is A there.
PPC_FUNC(sub_82372008) {
  static lr::runtime::MenuMouse mouse;  // one thread runs the interface
  g_menu_scene.store(lr::runtime::menu_scene(base) != 0, std::memory_order_relaxed);
  auto& input = lr::kernel::kernel().input();
  if (input.screen() == lr::kernel::PadScreen::List) {
    const lr::kernel::Input::MenuPoint at = input.take_menu_point();
    if (at.moved || at.pressed || at.held) {
      const lr::runtime::GuestMenu menu = lr::runtime::read_menu(base);
      const lr::runtime::MenuMouse::Actions todo = mouse.step(menu, at);
      if (todo.focus) {  // (control, user)
        PPCContext call = ctx;
        call.r3.u64 = *todo.focus;
        call.r4.u64 = menu.user;
        __imp__sub_82581268(call, base);
      }
      if (todo.list != 0) {  // (control, message*): "select this row"
        constexpr uint32_t kSelect = 0x7D8, kFrame = 0x100, kMessage = 0x60, kIndex = 0x80;
        PPCContext call = ctx;
        call.r1.u64 = ctx.r1.u32 - kFrame;  // below the caller's frame, as a function of the game would keep it
        const uint32_t sp = call.r1.u32;
        auto put = [&](uint32_t at, uint32_t v) { *reinterpret_cast<be<uint32_t>*>(base + sp + at) = v; };
        put(0, ctx.r1.u32);
        const uint32_t message[] = {0x14, kSelect, 0, 4, sp + kIndex};  // its size, what, handled, the data's size and place
        for (uint32_t i = 0; i < 5; ++i) put(kMessage + 4 * i, message[i]);
        put(kIndex, todo.index);
        call.r3.u64 = todo.list;
        call.r4.u64 = sp + kMessage;
        __imp__sub_8258E238(call, base);
      }
      if (todo.slider != 0) {  // (slider, value, 0): tells the screen, as the d-pad does
        PPCContext call = ctx;
        call.r3.u64 = todo.slider;
        call.r4.s64 = todo.value;
        call.r5.u64 = 0;
        __imp__sub_825AC558(call, base);
      }
      if (todo.press) input.press_next(*todo.press, kPressSwaps);
    }
  }
  __imp__sub_82372008(ctx, base);
}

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
    g_player_tick.store(g_player_seen.time_since_epoch().count(), std::memory_order_relaxed);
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
  auto& input = lr::kernel::kernel().input();
  input.set_menu_probe([base] {
    return g_menu_scene.load(std::memory_order_relaxed) ||
           __atomic_load_n(reinterpret_cast<const uint32_t*>(base + kMenuOpen), __ATOMIC_RELAXED) != 0;
  });
  input.set_world_probe([] {
    constexpr std::chrono::steady_clock::duration kStalled = std::chrono::seconds(2);  // a slow moment is not leaving
    const int64_t tick = g_player_tick.load(std::memory_order_relaxed);
    return tick != 0 && now_ticks() - tick < kStalled.count();
  });
}
