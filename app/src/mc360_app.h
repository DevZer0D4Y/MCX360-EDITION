// mc360 - ReXGlue Recompiled Project
//
// Customize your app by overriding virtual hooks from rex::ReXApp.

#pragma once

#include <rex/rex_app.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <rex/cvar.h>
#include <rex/cvar_defaults.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <memory>
#include <rex/kernel/xam/module.h>
#include <rex/system/flags.h>
#include "mc360_input.h"
#include <rex/input/input_system.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/keybinds.h>
#include "mc360_debug.h"
#include "mc360_crash_win.h"
#if !defined(__ANDROID__) && !(defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
#include "mc360_controls.h"
#endif

#if defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE
#define MC360_IOS 1
#else
#define MC360_IOS 0
#endif

#if defined(__ANDROID__)
#define MC360_ANDROID 1
#include <SDL3/SDL_system.h>
#include "mc360_thor.h"
#include "mc360_touch.h"
#else
#define MC360_ANDROID 0
#endif

#define MC360_DESKTOP (!MC360_IOS && !MC360_ANDROID)

// Phones and Android handhelds fill the whole panel with the 16:9 picture,
// whatever its shape (20:9 phones, 4:3 handhelds); desktop windows keep the
// aspect.
#if MC360_IOS || MC360_ANDROID
#define MC360_LETTERBOX_DEFAULT "false"
#else
#define MC360_LETTERBOX_DEFAULT "true"
#endif

// Where the user puts the game and where saves/config live. Inside it:
//   game/  extracted disc folder, or the .iso dump itself
//   tu/    extracted Title Update 9 folder, or the TU package file
// iOS:     <container>/Documents, shown in the Files app.
// Android: Internal storage/MCX360 once "All files access" is granted, else
//          /storage/emulated/0/Android/data/com.devz.mc360/files.
// macOS:   ~/Documents/MCX360
// Windows: the folder the .exe is in (portable).
// Linux:   ~/MCX360
inline std::filesystem::path Mc360DataDir() {
#if MC360_ANDROID
  // Scratch files (guest memory falls back to one where ashmem is missing).
  if (const char* cache = SDL_GetAndroidCachePath(); cache && cache[0]) {
    setenv("REX_SCRATCH_DIR", cache, 1);
  }
#endif
  // Test runs point this elsewhere so they never touch the player's saves.
  // On Android the activity sets it to Internal storage/MCX360 once the app
  // may read shared storage (MC360Activity.java).
  if (const char* override_dir = std::getenv("MCX360_DATA_DIR")) {
    if (override_dir[0]) return std::filesystem::path(override_dir);
  }
#if MC360_ANDROID
  const char* ext = SDL_GetAndroidExternalStoragePath();
  if (ext && ext[0]) {
    return std::filesystem::path(ext);
  }
  const char* internal = SDL_GetAndroidInternalStoragePath();
  return std::filesystem::path(internal ? internal : ".");
#elif MC360_IOS
  const char* home = std::getenv("HOME");
  return std::filesystem::path(home && home[0] ? home : ".") / "Documents";
#elif defined(_WIN32)
  return rex::filesystem::GetExecutableFolder();
#elif defined(__APPLE__)
  const char* home = std::getenv("HOME");
  return std::filesystem::path(home && home[0] ? home : ".") / "Documents" / "MCX360";
#else
  const char* home = std::getenv("HOME");
  return std::filesystem::path(home && home[0] ? home : ".") / "MCX360";
#endif
}

#if MC360_ANDROID
// Touches the on-screen gamepad leaves alone (it lets them through while a
// menu is open) go to the menu code: tap a slot or a button directly.
class Mc360TouchMenu : public rex::ui::WindowInputListener {
 public:
  explicit Mc360TouchMenu(mc360::JavaKeys* keys) : keys_(keys) {}
  void OnTouchEvent(rex::ui::TouchEvent& e) override {
    rex::ui::Window* w = e.target();
    if (!w) return;
    int action = 1;
    switch (e.action()) {
      case rex::ui::TouchEvent::Action::kDown: action = 0; break;
      case rex::ui::TouchEvent::Action::kMove: action = 1; break;
      case rex::ui::TouchEvent::Action::kUp: action = 2; break;
      case rex::ui::TouchEvent::Action::kCancel: action = 3; break;
    }
    if (action != 0 && !keys_->TouchActive()) return;
    // A dialog drawn over the game takes the tap: without this it also pressed
    // whatever menu item happened to be behind the dialog's button.
    if (action == 0 && rex::kernel::xam::xeXamIsUIActive()) return;
    if (keys_->OnTouch(action, e.pointer_id(), e.x(), e.y(), w->GetActualPhysicalWidth(),
                       w->GetActualPhysicalHeight())) {
      e.set_handled(true);
    }
  }

 private:
  mc360::JavaKeys* keys_;
};
#endif

#if MC360_DESKTOP
// Window hotkeys, as in neoLegacy: F11 toggles fullscreen.
class Mc360Hotkeys : public rex::ui::WindowInputListener {
 public:
  void OnKeyDown(rex::ui::KeyEvent& e) override {
    if (e.virtual_key() != rex::ui::VirtualKey::kF11 || e.prev_state()) return;
    if (rex::ui::Window* w = e.target()) {
      w->SetFullscreen(!w->IsFullscreen());
      e.set_handled(true);
    }
  }
};
#endif

class Mc360App : public rex::ReXApp {
  std::unique_ptr<Mc360Debug> debug_;
  std::unique_ptr<mc360::JavaKeys> java_keys_;
#if MC360_ANDROID
  std::unique_ptr<Mc360TouchMenu> touch_menu_;
#endif
#if MC360_DESKTOP
  std::unique_ptr<Mc360Hotkeys> hotkeys_;
  mc360::ControlsDialog* controls_ = nullptr;  // deletes itself when closed
#endif

 public:
  using rex::ReXApp::ReXApp;

  // Developer debug channel (see mc360_debug.h), only with MCX360_DEBUG=1.
  void OnPostLaunchModule(rex::system::XThread* thread) override {
    (void)thread;
    // The game caches "is this the full version" in a byte that starts as 0 and
    // is only filled in by a licence check it makes once a profile is ready. On
    // Android the title menu is built before that check, so it came up as the
    // trial ("Unlock Full Game"). Start with the answer the check would give.
    if (REXCVAR_GET(license_mask) & 1) {
      constexpr uint32_t kIsFullVersion = 0x82BC98F8;  // TU9; see sub_8264B288
      *runtime()->memory()->TranslateVirtual<uint8_t*>(kIsFullVersion) = 1;
    }
#if MC360_DESKTOP
    // Java-style keyboard extras (number keys for the hotbar, ...).
    // MCX360_TOUCH_TEST=1: also take the touch path (driven by the debug
    // channel's "touch" command) to test Android's menu taps here.
    const char* touch_test = std::getenv("MCX360_TOUCH_TEST");
    java_keys_ = std::make_unique<mc360::JavaKeys>(
        [this] { return runtime(); }, touch_test && touch_test[0] == '1');
    // The same name as on iOS (the SDK titles the window "mc360 <build>").
    app_context().CallInUIThread([this] {
      if (window()) window()->SetTitle("MCX360 Edition");
    });
#endif
#if MC360_ANDROID
    // Game state and buttons for the second-screen panel (BottomScreen.java).
    mc360::thor::Install([this] { return runtime(); });
    // Menus take taps: the same code the desktop mouse uses, fed from touch.
    java_keys_ = std::make_unique<mc360::JavaKeys>([this] { return runtime(); }, true);
    rex::input::touch::SetTouchMenuActiveCallback([keys = java_keys_.get()] {
      return keys->InMenu() || keys->TouchActive();
    });
    touch_menu_ = std::make_unique<Mc360TouchMenu>(java_keys_.get());
    app_context().CallInUIThread([this] {
      if (window() && touch_menu_) window()->AddInputListener(touch_menu_.get(), 0);
    });
#endif
#if MC360_DESKTOP
    // While a screen like Controls has the mouse, the game gets no input (and
    // mouse look lets go of the pointer so it can be clicked).
    if (auto* input = static_cast<rex::input::InputSystem*>(runtime()->input_system())) {
      input->SetActiveCallback([this] {
        rex::ui::ImGuiDrawer* d = imgui_drawer();
        if (!d || !d->HasDialogs()) return true;
        return !d->GetIO().WantCaptureMouse;
      });
    }
    hotkeys_ = std::make_unique<Mc360Hotkeys>();
    app_context().CallInUIThread([this] {
      if (window() && hotkeys_) window()->AddInputListener(hotkeys_.get(), 0);
    });
#endif
    const char* dbg = std::getenv("MCX360_DEBUG");
    bool debug_on = dbg && dbg[0] && dbg[0] != '0';
#if MC360_ANDROID
    // No environment to set there: a file named debug/on enables it.
    std::error_code debug_ec;
    debug_on = debug_on || std::filesystem::exists(Mc360DataDir() / "debug" / "on", debug_ec);
#endif
    if (debug_on) {
      debug_ = std::make_unique<Mc360Debug>(
          app_context(), [this] { return runtime(); }, Mc360DataDir() / "debug");
      REXLOG_INFO("MCX360 debug channel active");
    }
  }
#if MC360_DESKTOP
  // F4 opens the Controls screen (Minecraft names, saved at once); the full
  // settings overlay moves to F10.
  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {
    rex::cvar::SetFlagByName("bind_settings", "F10");
    // No developer console: its key (Backtick) is "\\" on many layouts.
    rex::ui::UnregisterBind("bind_console");
    rex::ui::RegisterBind("bind_controls", "F4", "Controls (keyboard and mouse)", [this, drawer] {
      if (controls_) {
        controls_->Dismiss();
      } else {
        controls_ = new mc360::ControlsDialog(drawer, Mc360DataDir() / "mc360.toml",
                                              [this] { controls_ = nullptr; });
      }
    });
  }
#endif

  void OnShutdown() override {
#if MC360_DESKTOP
    if (window() && hotkeys_) window()->RemoveInputListener(hotkeys_.get());
    hotkeys_.reset();
#endif
#if MC360_ANDROID
    rex::input::touch::SetTouchMenuActiveCallback(nullptr);
    if (window() && touch_menu_) window()->RemoveInputListener(touch_menu_.get());
    touch_menu_.reset();
    mc360::thor::Uninstall();
#endif
    debug_.reset();
    java_keys_.reset();
  }

  static std::unique_ptr<rex::ui::WindowedApp> Create(
      rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<Mc360App>(new Mc360App(ctx, "mc360",
        PPCImageConfig));
  }

  // iOS launches an app with no argv, so --game_data_root/--gpu_plugin can never
  // arrive on a command line the way they do on desktop. Resolve them from the
  // app container instead: <container>/Documents is the directory the Files app
  // exposes (UIFileSharingEnabled + LSSupportsOpeningDocumentsInPlace in
  // Info.plist), so that is where the extracted game is dropped.
  // Runs after the config file has been loaded, unlike OnConfigurePaths.
  void OnPostInitLogging() override {
#if MC360_ANDROID
    // Always the full game, even if an old settings file on the device says
    // otherwise (a file value outranks the default set in OnConfigurePaths).
    rex::cvar::SetFlagByName("license_mask", "1");
#endif
#if defined(_WIN32)
    {
      // Same folder as the log: "logs" next to the exe (see ReXApp).
      wchar_t exe[MAX_PATH] = {};
      GetModuleFileNameW(nullptr, exe, MAX_PATH);
      mc360::InstallCrashReport(std::filesystem::path(exe).parent_path() / "logs");
    }
#endif
#if TARGET_OS_IPHONE
    if (const char* dump_env = std::getenv("REX_DUMP_SHADERS")) {
      if (dump_env[0] && dump_env[0] != '0') {
        std::filesystem::path resolved =
            std::filesystem::path(std::getenv("HOME") ? std::getenv("HOME") : ".") / "Documents" /
            "shaders";
        std::error_code ec;
        std::filesystem::create_directories(resolved, ec);
        rex::cvar::SetDefaultByName("dump_shaders", resolved.string());
        REXLOG_INFO("Shader dump path: {}", resolved.string());
      }
    }
#endif
  }

  void OnConfigurePaths(rex::PathConfig& paths) override {
    const std::filesystem::path documents = Mc360DataDir();

    std::error_code ec;
    std::filesystem::create_directories(documents, ec);

#if TARGET_OS_IPHONE
    // MoltenVK reads its configuration from the environment the first time a
    // Vulkan entry point is used, which is after this runs. Point its shader
    // dump at a container directory so the Metal source it generates from our
    // SPIR-V can be pulled off the device and inspected - the SPIR-V itself is
    // known good, so the MSL is the last untranslated step.
    if (const char* msl_env = std::getenv("REX_DUMP_MSL")) {
      if (msl_env[0] && msl_env[0] != '0') {
        const std::filesystem::path msl_dir = documents / "msl";
        std::filesystem::create_directories(msl_dir, ec);
        setenv("MVK_CONFIG_SHADER_DUMP_DIR", msl_dir.string().c_str(), 1);
      }
    }
#endif

    if (paths.game_data_root.empty()) {
      paths.game_data_root = documents / "game";
      std::filesystem::create_directories(paths.game_data_root, ec);
    }
    // Always override: ReXApp has already defaulted this to GetUserFolder()/mc360,
    // i.e. $HOME/.local/share/mc360, which is inside the container but invisible
    // to the Files app -- and on device it failed to open for writing at all.
    paths.user_data_root = documents / "userdata";
    std::filesystem::create_directories(paths.user_data_root, ec);

    // Same reason: ReXApp derives cache_root from the pre-override user dir, so
    // it still pointed at $HOME/.local/share/mc360/cache, which the sandbox
    // refuses to create. Everything writable has to live under Documents.
    paths.cache_root = documents / "cache";
    std::filesystem::create_directories(paths.cache_root, ec);
    // The title update ships its own replacement assets (terrain, items, fonts,
    // audio). Without it mounted as update:\ the game fails to open
    // UPDATE:\res\... and falls back to degraded content.
    if (paths.update_data_root.empty()) {
      const std::filesystem::path tu = documents / "tu";
      if (std::filesystem::exists(tu)) {
        paths.update_data_root = tu;
      }
    }

    // Keep the editable config next to the game data rather than inside the
    // (read-only, signed) bundle, so settings can be changed without a rebuild.
    paths.config_path = documents / "mc360.toml";

#if MC360_ANDROID
    // Earlier versions wrote "present_letterbox = true" into the settings file,
    // which leaves bars. Switch that line over once; a later edit is kept.
    {
      const std::string marker = "# (fill-screen default applied)";
      std::string text;
      if (std::ifstream in(paths.config_path, std::ios::binary); in) {
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
      }
      if (!text.empty() && text.find(marker) == std::string::npos) {
        const std::string old_line = "\npresent_letterbox = true";
        if (const size_t at = text.find(old_line); at != std::string::npos) {
          text.replace(at, old_line.size(), "\n" + marker + "\npresent_letterbox = false");
          std::ofstream(paths.config_path, std::ios::binary | std::ios::trunc) << text;
        }
      }
    }
#endif
    if (!std::filesystem::exists(paths.config_path)) {
      std::ofstream out(paths.config_path);
      if (out) {
        out << "# mc360 settings. Edit with a file manager or over USB; takes effect on relaunch.\n"
               "# Game: put the extracted disc folder or your .iso in game/, and the\n"
               "# Title Update 9 folder or package file in tu/.\n"
               "# Keyboard/mouse binds (keybind_*, mnk_sensitivity) can be changed in-game\n"
               "# with F4 > Input, or added here, e.g. keybind_y = \"E,I\".\n"
               "# The Xenos GPU emulation renders through Vulkan (MoltenVK on iOS);\n"
               "# leaving this empty disables graphics entirely.\n"
               "gpu_plugin = \"xenos\"\n"
               "\n"
               "# Bit 0 = title is purchased rather than a trial.\n"
               "license_mask = 1\n"
               "\n"
               "# The guest output is 16:9 and the panel is ~19.5:9.\n"
               "#   present_letterbox = false -> stretch to fill (no bars, slight distortion)\n"
               "#   present_letterbox = true  -> keep aspect, pillars down the sides\n"
               "# To fill without distorting, keep letterbox on and crop instead:\n"
               "#   present_allow_overscan_cutoff = true\n"
#if MC360_ANDROID
               "# (fill-screen default applied)\n"
#endif
               "present_letterbox = " MC360_LETTERBOX_DEFAULT "\n"
               "\n"
               "# Render target path: \"fbo\" uses host render targets (hardware MSAA\n"
               "# coverage and blending). \"fsi\" emulates the EDRAM in the pixel shader -\n"
               "# more accurate on paper, but much slower here, and MoltenVK does not\n"
               "# report sample 0 coverage, which corrupts every other pixel.\n"
               "render_target_path_vulkan = \"fbo\"\n"
               "\n"
               "# Frame rate cap. 60 keeps frames evenly paced; 0 removes the cap (frames\n"
               "# then follow the screen, and pacing gets uneven when the game cannot\n"
               "# keep up with a 120 Hz iPad).\n"
               "framerate_limit = 60\n"
               "\n"
               "# On-screen gamepad: \"auto\" shows it while no controller is connected,\n"
               "# \"on\" always, \"off\" never. touch_controls_opacity (0.1 to 1.0) dims it.\n"
               "touch_controls = \"auto\"\n";
      }
    }

    // This app's defaults, in place of the SDK's. SetDefaultByName ranks below
    // the config file, so mc360.toml can still change every one of them, and
    // it reaches settings owned by the GPU plugin, which only loads after this
    // hook - SetFlagByName rejects those, which silently dropped the
    // performance defaults below whenever mc360.toml did not repeat them.
    //
    // The Xenos GPU emulation; empty would disable graphics entirely.
    rex::cvar::SetDefaultByName("gpu_plugin", "xenos");
    // XamContentGetLicenseMask returns this to the title. Bit 0 means "purchased";
    // left at 0 an XBLA title such as this one runs as a trial.
    rex::cvar::SetDefaultByName("license_mask", "1");
    // The guest renders 16:9; an iPhone panel is ~19.5:9, so the default
    // letterbox leaves pillars down both sides. Fill the panel instead.
    rex::cvar::SetDefaultByName("present_letterbox", MC360_LETTERBOX_DEFAULT);
#if !MC360_IOS
    // Fill the screen whatever its shape: the picture is enlarged until it
    // covers the display, trimming at most the outer 10% (the Xbox title-safe
    // margin the game keeps its HUD inside). A 16:10 Mac loses ~5% per side
    // and has no bars; only very wide or tall screens keep thin bars.
    rex::cvar::SetDefaultByName("present_allow_overscan_cutoff", "true");
#endif
    // Metal has no fragment-input coverage mask, so MoltenVK's gl_SampleMaskIn
    // never reports sample 0 on this device. The game renders 640x360 with 4x
    // MSAA and resolves the sample grid as the 1280x720 image, so a dropped
    // sample 0 leaves every even pixel of every even row holding the previous
    // frame. Derive coverage from gl_SampleID instead.
#if defined(__APPLE__)
    // Metal (MoltenVK) on Macs has the same missing coverage mask as iOS.
    rex::cvar::SetDefaultByName("fsi_sample_mask_from_sample_id", "true");
#endif
    // The fragment shader interlock path emulates the EDRAM inside the pixel
    // shader, which is both slow here and subject to the sample-coverage
    // problem above. Host render targets let the hardware do coverage and ROP.
    rex::cvar::SetDefaultByName("render_target_path_vulkan", "fbo");
    // Performance.
    //
    // clear_memory_page_state marks every uploaded page stale at the end of each
    // frame, so all loaded terrain was re-copied to the GPU every frame
    // (~250 MB/s against ~15 MB/s of real guest writes), and the CPU spent half
    // its time waiting for those copies. Upstream Xenia defaults it off; it only
    // matters for titles that depend on GPU-written memory.
    rex::cvar::SetDefaultByName("clear_memory_page_state", "false");
    // Ending the submission at every PM4 primary buffer end cost a vkQueueSubmit
    // plus fence per buffer; once per frame is enough here.
    rex::cvar::SetDefaultByName("vulkan_submit_on_primary_buffer_end", "false");
    // FIFO only: vsync-locked, evenly paced frames capped at the panel refresh.
    // Immediate/mailbox present as soon as a frame is ready, which reads as
    // uneven frame pacing.
    rex::cvar::SetDefaultByName("vulkan_allow_present_mode_immediate", "false");
    rex::cvar::SetDefaultByName("vulkan_allow_present_mode_mailbox", "false");
    rex::cvar::SetDefaultByName("vulkan_allow_present_mode_fifo_relaxed", "false");
    // A steady 60. iPhones already present at up to 60 Hz, but iPads with
    // ProMotion allow 120, and letting frames through as fast as the game makes
    // them (anywhere between 30 and 120) paces them unevenly - tested worse
    // than a 60 cap.
    rex::cvar::SetDefaultByName("framerate_limit", "60");
    // Save thumbnails: the game renders the picture on the GPU and encodes the
    // 64x64 result on the CPU, which never saw it. Small resolves like that are
    // copied back to memory right away; the per-frame 1280x720 one isn't.
    rex::cvar::SetDefaultByName("readback_resolve_small_kb", "256");
    // Background shader compiling skips any draw whose pipeline isn't ready.
    // Normal frames hide that, but the thumbnail passes run once per save, so
    // they were always skipped and the picture came out as one flat colour.
    rex::cvar::SetDefaultByName("async_shader_compilation", "false");
    // Work out how far a screen-space draw (the game's clear rectangles, drawn
    // with Direct3D's unbounded 8192x8192 scissor) really reaches by running its
    // vertex shader on the CPU, as Xenia does by default. Without it the
    // depth-only clears were assumed to cover the whole EDRAM, wrapping over the
    // color image: every frame paid for moving the image out and back, and a
    // save's thumbnail, grabbed right after such a clear, came out black.
    rex::cvar::SetDefaultByName("execute_unclipped_draw_vs_on_cpu", "true");
    // 16 queued audio frames (~85 ms) ride out scheduling hiccups on a busy or
    // warm phone; 8 ran dry, heard as choppy sound.
    rex::cvar::SetDefaultByName("audio_maxqframes", "16");

#if MC360_ANDROID
    // On-screen gamepad labelled for Minecraft (set before it attaches).
    rex::input::touch::GetTouchRuntimeModel().SetLayout(mc360::MinecraftTouchLayout());
    // The menu code presses buttons through the keyboard/mouse pad; touch
    // never drives its mouse look.
    rex::cvar::SetDefaultByName("mnk_mode", "true");
    rex::cvar::SetDefaultByName("mnk_mouse", "false");
#endif
#if MC360_DESKTOP
    // Keyboard and mouse, laid out like neoLegacy (LCE on PC), itself Java-like. Every bind is a
    // setting: change them in-game (F4 > Input/Keybinds) or in mc360.toml.
    // A bind is a comma-separated list of keys; mouse buttons are LMB, RMB,
    // MMB, Mouse4, Mouse5 and the wheel WheelUp / WheelDown.
    rex::cvar::SetDefaultByName("mnk_mode", "true");
    rex::cvar::SetDefaultByName("mnk_mouse", "true");
    rex::cvar::SetDefaultByName("mnk_exact_modifiers", "false");
    rex::cvar::SetDefaultByName("keybind_lstick_up", "W");
    rex::cvar::SetDefaultByName("keybind_lstick_down", "S");
    rex::cvar::SetDefaultByName("keybind_lstick_left", "A");
    rex::cvar::SetDefaultByName("keybind_lstick_right", "D");
    rex::cvar::SetDefaultByName("keybind_rstick_up", "");
    rex::cvar::SetDefaultByName("keybind_rstick_down", "");
    rex::cvar::SetDefaultByName("keybind_rstick_left", "");
    rex::cvar::SetDefaultByName("keybind_rstick_right", "");
    rex::cvar::SetDefaultByName("keybind_a", "Space,Return");        // jump / confirm (Enter)
    rex::cvar::SetDefaultByName("keybind_b", "Q");                    // drop (Esc goes back in menus)
    rex::cvar::SetDefaultByName("keybind_x", "C,R");                  // crafting (C or R)
    rex::cvar::SetDefaultByName("keybind_y", "E");                    // inventory
    rex::cvar::SetDefaultByName("keybind_right_trigger", "LMB");      // mine / attack
    rex::cvar::SetDefaultByName("keybind_left_trigger", "RMB");       // place / use
    rex::cvar::SetDefaultByName("keybind_left_shoulder", "WheelUp");       // previous slot
    rex::cvar::SetDefaultByName("keybind_right_shoulder", "WheelDown");    // next slot
    rex::cvar::SetDefaultByName("keybind_rstick_press", "Shift");     // sneak (either Shift)
    rex::cvar::SetDefaultByName("keybind_lstick_press", "F5");      // camera view
    // Sprint (Ctrl) is keybind_sprint: held with forward it double-taps it.
    rex::cvar::SetDefaultByName("keybind_dpad_up", "Up");
    rex::cvar::SetDefaultByName("keybind_dpad_down", "Down");
    rex::cvar::SetDefaultByName("keybind_dpad_left", "Left");
    rex::cvar::SetDefaultByName("keybind_dpad_right", "Right");
    rex::cvar::SetDefaultByName("keybind_back", "Tab");               // host settings / players
    rex::cvar::SetDefaultByName("keybind_start", "Escape");           // pause
#endif

    REXLOG_INFO("Paths: game={} update={} config={}", paths.game_data_root.string(),
                paths.update_data_root.string(), paths.config_path.string());
  }
};
