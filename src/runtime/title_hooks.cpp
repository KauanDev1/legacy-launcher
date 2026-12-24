// SPDX-License-Identifier: MIT
// What the runtime knows about this one title (Minecraft: Xbox 360 Edition, title update 1; the pipeline checks the
// image's hash). Compiled only into the game: XenonRecomp emits every guest function as a weak alias, `sub_X`, of
// `__imp__sub_X`, so defining `sub_X` here puts our code in front of it. Addresses were found by watching the running
// game (docs/reverse-engineering/title-hooks.md); nothing here comes from the game's code.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <thread>
#include <utility>

#include "ppc_config.h"
#include "ppc_context.h"
#include "runtime/be.h"
#include "runtime/guest_menu.h"
#include "runtime/kernel/input.h"
#include "runtime/kernel/kernel.h"
#include "runtime/kernel/online.h"

namespace {

using lr::kernel::MenuPointer;
using lr::runtime::be;

constexpr uint32_t kMenuOpen = 0x82C659A8;     // u32: 1 while player 0 has a menu open (inventory, crafting, pause)
constexpr uint32_t kPointerMoved = 0x82381E1C;  // where the menus' frame routine returns to after moving the pointer
// In the menu object: the pointer's limits, floats, in the coordinates of its panel.
constexpr uint32_t kMinX = 0x64, kMaxX = 0x68, kMinY = 0x6C, kMaxY = 0x70;
constexpr uint32_t kCreativeMenu = 0x8215CF28;  // the first word of the creative inventory's

// The player, as the turn routine gets it: the angles in degrees, now and as of the last tick. The game draws in between.
constexpr uint32_t kYaw = 0x88, kPitch = 0x8C, kLastYaw = 0x90, kLastPitch = 0x94;
constexpr uint32_t kInput = 0x0C, kSneaking = 0x2E;  // in the player: its input; in that: a byte the sneak button toggles
constexpr uint32_t kFood = 0x350;                    // u32, 0 to 20
constexpr uint32_t kWhole = 0x138;                   // the turn routine gets a part of the player's object, this far in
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
thread_local lr::runtime::PointerTarget t_clicked;  // in it, by the mouse
thread_local uint32_t t_container = 0;  // what the page being filled shows

uint32_t load_u32(const uint8_t* base, uint32_t addr) { return *reinterpret_cast<const be<uint32_t>*>(base + addr); }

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
PPC_FUNC_IMPL(__imp__sub_823981D0);
PPC_FUNC_IMPL(__imp__sub_82398600);
PPC_FUNC_IMPL(__imp__sub_82654CF8);
PPC_FUNC_IMPL(__imp__sub_822A2DC8);
PPC_FUNC_IMPL(__imp__sub_824308D8);
PPC_FUNC_IMPL(__imp__sub_825FECB0);
PPC_FUNC_IMPL(__imp__sub_82267F58);
PPC_FUNC_IMPL(__imp__sub_826A4638);
PPC_FUNC(__imp__RtlEnterCriticalSection);
PPC_FUNC(__imp__RtlLeaveCriticalSection);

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
      uint64_t wait = 0;
      auto press = [&](std::optional<lr::controls::PadElement> button) {
        if (!button) return;
        input.press_next(*button, kPressSwaps, wait);
        wait += 2 * kPressSwaps;
      };
      press(todo.before);
      for (int i = 0; i < todo.times; ++i) press(todo.press);
      press(todo.after);
    }
  }
  __imp__sub_82372008(ctx, base);
}

// The frame routine of every menu with a pointer: (menu, ...). It reads the pointer's position, adds the left stick,
// finds the slot under it and writes the position back.
PPC_FUNC(sub_82380380) {
  const uint32_t outer = t_menu;
  const uint32_t menu = t_menu = ctx.r3.u32;
  t_clicked = {};
  __imp__sub_82380380(ctx, base);
  t_menu = outer;
  const lr::runtime::PointerTarget clicked = std::exchange(t_clicked, {});
  if (clicked.tab && load_u32(base, menu) == kCreativeMenu) {  // (menu, tab): shows it, as LB and RB do
    PPCContext call = ctx;
    call.r3.u64 = menu;
    call.r4.u64 = *clicked.tab;
    __imp__sub_823981D0(call, base);
  }
  // A is what the pointer does where it is: over its hint that is nothing.
  if (clicked.press && *clicked.press != lr::controls::PadElement::A)
    lr::kernel::kernel().input().press_next(*clicked.press, kPressSwaps);
}

// Fills the creative inventory's grid with a page of a tab: (tab, menu, page, ...).
PPC_FUNC(sub_82398600) {
  t_container = 0;
  __imp__sub_82398600(ctx, base);
  if (const uint32_t container = std::exchange(t_container, 0)) lr::runtime::fill_from_first_slot(base, container);
}

// Puts an item in a slot: (slot, ...).
PPC_FUNC(sub_82654CF8) {
  constexpr uint32_t kContainer = 8;
  t_container = load_u32(base, ctx.r3.u32 + kContainer);
  __imp__sub_82654CF8(ctx, base);
}

// Moves an interface element: (handle, float[3]*). When it is the pointer, the mouse decides.
PPC_FUNC(sub_8257C788) {
  if (static_cast<uint32_t>(ctx.lr) == kPointerMoved && t_menu != 0) {
    static MenuPointer pointer;  // one thread runs the interface
    auto* v = reinterpret_cast<be<float>*>(base + ctx.r4.u32);
    auto& input = lr::kernel::kernel().input();
    const auto area = lr::runtime::pointer_area(base, ctx.r3.u32)
                          .value_or(lr::runtime::PointerArea{load_f32(base, t_menu + kMinX), load_f32(base, t_menu + kMinY),
                                                             load_f32(base, t_menu + kMaxX), load_f32(base, t_menu + kMaxY)});
    const lr::kernel::Input::PointerMotion motion = input.take_pointer_motion();
    const MenuPointer::Point at =
        pointer.move(ctx.r3.u32, {v[0], v[1]}, {area.min_x, area.min_y}, {area.max_x, area.max_y}, motion);
    v[0] = at.x;
    v[1] = at.y;
    const lr::runtime::PointerTarget target = lr::runtime::pointer_target(base, ctx.r3.u32, at.x, at.y);
    input.set_pointer_target(static_cast<bool>(target));
    if (motion.clicked) t_clicked = target;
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
    const lr::kernel::Input::Stance stance = lr::kernel::kernel().input().take_stance();
    if (stance.sneak) base[load_u32(base, g_player + kInput) + kSneaking] = *stance.sneak ? 1 : 0;
    constexpr uint32_t kTooHungry = 6;
    if (stance.sprint && load_u32(base, g_player + kFood) > kTooHungry) {  // (player, on): what a double push of the stick does
      PPCContext call = ctx;
      call.r3.u64 = g_player - kWhole;
      call.r4.u64 = 1;
      __imp__sub_822A2DC8(call, base);
    }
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

// XPartyGetUserList, which looks for its function in the console's system. Without one it says "not implemented", which the game
// does not expect: it read a list nobody had written. There are no parties here: XPARTY_E_NOT_IN_PARTY.
PPC_FUNC(sub_8280F5A0) {
  (void)base;
  ctx.r3.u64 = 0x807D0003;
}

// One turn of the wait for the GPU, with the thread that draws: on the console it only burns cycles, here a whole core, most of
// each frame. The first turns stay as they are (a short wait ends in them); then the thread sleeps between looks.
PPC_FUNC(sub_824308D8) {
  constexpr uint32_t kTurnsAwake = 20;
  constexpr auto kNap = std::chrono::microseconds(50);  // about 0.1 ms with the system's own slack
  static thread_local uint32_t wait = 0, turns = 0;
  if (const uint32_t since = load_u32(base, ctx.r3.u32 + 12); since != wait) {  // when this wait last saw the GPU move
    wait = since;
    turns = 0;
  }
  if (++turns > kTurnsAwake) std::this_thread::sleep_for(kNap);
  __imp__sub_824308D8(ctx, base);
}

// Whether this game holds the world (r3 = 0 or 1). When the holder is gone without a word, the console's network puts a visitor in
// its place, who has no world to hold: the automatic save waited for ever, or the light of the chunks was read from address 0xC.
PPC_FUNC(sub_825FECB0) {
  if (lr::kernel::kernel().online().in_anothers_world()) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_825FECB0(ctx, base);
}

// One tick of a connection (r3). It gives up after 1200 of them without a word from the other side: for a minute the visitor
// walked in a world where nothing moved. When the host is known to be gone that minute has passed.
PPC_FUNC(sub_826A4638) {
  constexpr uint32_t kSilentTicks = 184, kMost = 1200;
  if (lr::kernel::kernel().online().host_gone() && PPC_LOAD_U32(ctx.r3.u32 + kSilentTicks) < kMost)
    PPC_STORE_U32(ctx.r3.u32 + kSilentTicks, kMost);
  __imp__sub_826A4638(ctx, base);
}

// Rebuilds one piece of the world that changed (r3 = 1), or finds none to rebuild (0). A thread of its own calls it without ever
// resting: on the console it had a core to itself. After a turn that found nothing it sleeps a moment, and lets go of the lock
// it holds over the whole turn, which the others wait for.
PPC_FUNC(sub_82267F58) {
  constexpr uint32_t kFirstCallInLoop = 0x8224C1B8, kTurnLock = 0x82C60960;
  constexpr auto kNap = std::chrono::milliseconds(1);  // up to 4 ms gained nothing more
  static thread_local bool turn_began = true, idle = false;
  if (static_cast<uint32_t>(ctx.lr) == kFirstCallInLoop && turn_began && idle) {
    PPCContext call = ctx;
    call.r3.u64 = kTurnLock;
    __imp__RtlLeaveCriticalSection(call, base);
    std::this_thread::sleep_for(kNap);
    call = ctx;
    call.r3.u64 = kTurnLock;
    __imp__RtlEnterCriticalSection(call, base);
  }
  const bool first = turn_began;
  __imp__sub_82267F58(ctx, base);
  const bool found = (ctx.r3.u32 & 0xFF) != 0;
  idle = first && !found;
  turn_began = !found;  // the loop calls again only while there is something, ten times at most
}
