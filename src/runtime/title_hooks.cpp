// SPDX-License-Identifier: MIT
// What the runtime knows about this one title (Minecraft: Xbox 360 Edition, title update 1; the pipeline checks the
// image's hash). Compiled only into the game: XenonRecomp emits every guest function as a weak alias, `sub_X`, of
// `__imp__sub_X`, so defining `sub_X` here puts our code in front of it. Addresses were found by watching the running
// game (docs/reverse-engineering/title-hooks.md); nothing here comes from the game's code.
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

thread_local uint32_t t_menu = 0;  // the menu object whose frame routine runs

float load_f32(const uint8_t* base, uint32_t addr) { return *reinterpret_cast<const be<float>*>(base + addr); }

}  // namespace

// The recompiled functions themselves (extern "C", unlike the aliases).
PPC_FUNC_IMPL(__imp__sub_82380380);
PPC_FUNC_IMPL(__imp__sub_8257C788);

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

// Called by main.cpp when it is linked in, once the image is loaded.
extern "C" void lr_install_title_hooks(uint8_t* base) {
  lr::kernel::kernel().input().set_menu_probe([base] {
    return __atomic_load_n(reinterpret_cast<const uint32_t*>(base + kMenuOpen), __ATOMIC_RELAXED) != 0;
  });
}
