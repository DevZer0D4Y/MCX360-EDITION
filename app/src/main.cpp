// mc360 - ReXGlue Recompiled Project

#include <chrono>
#include <thread>

#include "generated/default/mc360_init.h"

#include "mc360_app.h"
#include "mc360_map.h"
#include "mc360_perf.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
namespace {
// The window and taskbar icon: SDL takes it from the exe's icon resource 1
// when these are set. Through the environment, so every SDL copy sees it.
struct Mc360WindowIcon {
  Mc360WindowIcon() {
    SetEnvironmentVariableA("SDL_WINDOWS_INTRESOURCE_ICON", "1");
    SetEnvironmentVariableA("SDL_WINDOWS_INTRESOURCE_ICON_SMALL", "1");
  }
} g_mc360_window_icon;
}  // namespace
#endif


// Number keys pick a hotbar slot directly (mc360_input.h). Settings, so they
// can be rebound in-game (F4 > Input/Keybinds/Hotbar) or in mc360.toml.
REXCVAR_DEFINE_STRING(keybind_hotbar_1, "1", "Input/Keybinds/Hotbar", "Hotbar slot 1");
REXCVAR_DEFINE_STRING(keybind_hotbar_2, "2", "Input/Keybinds/Hotbar", "Hotbar slot 2");
REXCVAR_DEFINE_STRING(keybind_hotbar_3, "3", "Input/Keybinds/Hotbar", "Hotbar slot 3");
REXCVAR_DEFINE_STRING(keybind_hotbar_4, "4", "Input/Keybinds/Hotbar", "Hotbar slot 4");
REXCVAR_DEFINE_STRING(keybind_hotbar_5, "5", "Input/Keybinds/Hotbar", "Hotbar slot 5");
REXCVAR_DEFINE_STRING(keybind_hotbar_6, "6", "Input/Keybinds/Hotbar", "Hotbar slot 6");
REXCVAR_DEFINE_STRING(keybind_hotbar_7, "7", "Input/Keybinds/Hotbar", "Hotbar slot 7");
REXCVAR_DEFINE_STRING(keybind_hotbar_8, "8", "Input/Keybinds/Hotbar", "Hotbar slot 8");
REXCVAR_DEFINE_STRING(keybind_hotbar_9, "9", "Input/Keybinds/Hotbar", "Hotbar slot 9");
REXCVAR_DEFINE_STRING(keybind_sprint, "Control", "Input/Keybinds/Java",
                      "Sprint (held with forward; the game's double-tap forward)");

#if defined(__ANDROID__)
REXCVAR_DEFINE_BOOL(performance_hints, true, "GPU",
                    "Keep the game's main threads on fast cores and ask Android for the speed "
                    "60 frames a second needs");
#endif

// The game's step for one frame, from its main loop. The second screen's map is
// read first, while nothing else on this thread is under way (mc360_map.h).
extern "C" REX_FUNC(__imp__sub_82274C48);
extern "C" REX_FUNC(sub_82274C48) {
#if defined(__ANDROID__)
  static mc360::perf::FramePacer pacer;
  pacer.Frame();
#endif
  mc360::map::Poll(ctx, base);
  __imp__sub_82274C48(ctx, base);
}

// The Xbox 360 SDK's PIX named-event call is compiled into the retail game. It
// formats the event text on every call, then drops it unless a PIX capture has
// registered a callback, which never happens here. The chunk builder calls it
// constantly (~10% of that thread), so skip the formatting when nothing would
// receive it.
extern "C" REX_FUNC(sub_8240FF90) {
  const uint32_t pix_callbacks = REX_LOAD_U32(0x82000A04);
  if (!pix_callbacks || !REX_LOAD_U32(pix_callbacks)) {
    return;
  }
  __imp__sub_8240FF90(ctx, base);
}

// Constructor of a small object made while a world loads. It asks a global
// (0x82C65568 +4) for an object through vtable slot 12 and uses the answer
// without a check. With unlucky timing the loading thread gets here before
// that object exists: it then read address 0 for ever, and the loading screen
// never ended. Give the other thread the time to finish.
extern "C" REX_FUNC(__imp__sub_826A2178);
extern "C" REX_FUNC(sub_826A2178) {
  constexpr uint32_t kGlobal = 0x82C65568 + 4;
  for (int tries = 0; tries < 1000; ++tries) {
    const uint32_t owner = REX_LOAD_U32(kGlobal);
    if (owner) {
      PPCContext probe = ctx;
      probe.r1.u32 -= 512;  // below this function's frame
      probe.r3.u64 = owner;
      const uint32_t getter = REX_LOAD_U32(REX_LOAD_U32(owner) + 48);
      PPCContext& saved = ctx;
      {
        PPCContext& ctx = probe;
        REX_CALL_INDIRECT_FUNC(getter);
      }
      (void)saved;
      if (probe.r3.u32) {
        if (tries) REXLOG_INFO("world loading: waited {} ms for the game", tries * 10);
        break;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  __imp__sub_826A2178(ctx, base);
}

// Direct3D's spin-wait step, which every loop that waits for the GPU (fences,
// ring buffer space) calls between checks. On the console it paused the
// hardware thread with db16cyc delays, which do nothing when recompiled, so
// the main thread spun a performance core at full power for up to half of
// every frame - heat that made the phone throttle within minutes. Sleep
// briefly before each check instead; the GPU's progress is still noticed
// within a fraction of a millisecond.
extern "C" REX_FUNC(sub_824308D8) {
  std::this_thread::sleep_for(std::chrono::microseconds(50));
  __imp__sub_824308D8(ctx, base);
}

REX_DEFINE_APP(mc360, Mc360App::Create)
