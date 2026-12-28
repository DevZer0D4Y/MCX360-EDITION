// mc360 - developer debug channel (only when MCX360_DEBUG=1 is set).
//
// A background thread watches <data>/debug/cmd.txt. Each line is a command;
// results are appended to <data>/debug/out.txt and the command file is
// removed. Used to reverse engineer game state (hotbar slot, inventory cursor,
// "screen open" flag) from outside the game:
//
//   shot NAME                 save the guest frame as debug/NAME.bmp
//   scan u32|u16|u8 VALUE     new candidate list: every aligned value equal
//   scanf LO HI               new candidate list: f32 values within [LO, HI]
//   eq VALUE | range LO HI    keep candidates whose value now matches
//   changed | unchanged | inc | dec
//   list [N]                  print up to N candidates with current values
//   read ADDR LEN             hex dump (ADDR hex)
//   w32|w16|w8 ADDR VALUE     write (big-endian, like the guest)
//   wf ADDR FLOAT             write a float
//   readf ADDR N              N floats from ADDR
//   key NAME down|up          press/release a bound key (focus-free)
//   tap NAME [MS]             press, hold MS (default 120), release
//   wait MS                   pause between commands
//
// Guest memory is big-endian; all values are shown as the guest sees them.

#pragma once

#include <rex/ui/keybinds.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>
#include <imgui.h>
#include <rex/ui/ui_event.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <rex/rex_app.h>
#include <rex/input/input_system.h>
#include <rex/input/mnk/mnk_input_driver.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>
#include <rex/ui/presenter.h>

#include <rex/cvar.h>
#include <rex/input/apppad/app_pad_input_driver.h>

#include "mc360_panel.h"

class Mc360Debug {
  std::unique_ptr<mc360::panel::Bridge> panel_;  // "panel" command

 public:
  Mc360Debug(rex::ui::WindowedAppContext& ctx, std::function<rex::Runtime*()> runtime,
             std::filesystem::path dir)
      : ctx_(ctx), runtime_(std::move(runtime)), dir_(std::move(dir)) {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    thread_ = std::thread([this] { Loop(); });
  }
  ~Mc360Debug() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
  }

 private:
  enum class Kind { kU8, kU16, kU32, kF32 };
  struct Cand {
    uint32_t addr;
    uint32_t raw;      // last value, host order
    float ratio = 0;   // dmatch: change ratio to the reference (0 = unset)
  };

  rex::memory::Memory* mem() const {
    auto* rt = runtime_();
    return rt ? rt->memory() : nullptr;
  }

  // Calls fn(guest_base, host_ptr, size) for every committed readable region.
  template <typename F>
  void ForEachRegion(F&& fn) {
    auto* m = mem();
    if (!m) return;
    static const uint64_t kRanges[][2] = {
        {0x00010000ull, 0x40000000ull}, {0x40000000ull, 0x80000000ull},
        {0x80000000ull, 0x90000000ull}, {0x90000000ull, 0xA0000000ull},
        {0xA0000000ull, 0xC0000000ull}};
    for (const auto& r : kRanges) {
      uint64_t addr = r[0];
      while (addr < r[1]) {
        auto* heap = m->LookupHeap(uint32_t(addr));
        if (!heap) {
          addr += 0x10000;
          continue;
        }
        rex::memory::HeapAllocationInfo info{};
        if (!heap->QueryRegionInfo(uint32_t(addr), &info) || info.region_size == 0) {
          addr += 0x1000;
          continue;
        }
        const uint64_t end = uint64_t(info.base_address) + info.region_size;
        if ((info.state & rex::memory::kMemoryAllocationCommit) &&
            (info.protect & rex::memory::kMemoryProtectRead)) {
          uint8_t* host = m->TranslateVirtual<uint8_t*>(info.base_address);
          if (host) fn(info.base_address, host, info.region_size);
        }
        addr = end > addr ? end : addr + 0x1000;
      }
    }
  }

  bool Readable(uint32_t addr) {
    auto* m = mem();
    if (!m) return false;
    auto* heap = m->LookupHeap(addr);
    if (!heap) return false;
    uint32_t protect = 0;
    return heap->QueryProtect(addr, &protect) && (protect & rex::memory::kMemoryProtectRead);
  }

  bool ReadRaw(uint32_t addr, uint32_t& out) {
    const uint32_t page = addr & ~0xFFFu;
    if (page != cached_page_) {
      cached_page_ = page;
      cached_ok_ = Readable(page);
    }
    if (!cached_ok_) return false;
    const uint8_t* p = mem()->TranslateVirtual<const uint8_t*>(addr);
    switch (kind_) {
      case Kind::kU8:
        out = p[0];
        break;
      case Kind::kU16:
        out = uint32_t(p[0]) << 8 | p[1];
        break;
      default:
        out = uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
        break;
    }
    return true;
  }

  bool ReadF(uint32_t addr, float& out) {
    if (!Readable(addr)) return false;
    const uint8_t* p = mem()->TranslateVirtual<const uint8_t*>(addr);
    const uint32_t raw = uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    out = AsFloat(raw);
    return true;
  }

  static float AsFloat(uint32_t raw) {
    float f;
    std::memcpy(&f, &raw, 4);
    return f;
  }

  std::string Show(uint32_t raw) const {
    char buf[64];
    if (kind_ == Kind::kF32) {
      std::snprintf(buf, sizeof(buf), "%g", AsFloat(raw));
    } else {
      std::snprintf(buf, sizeof(buf), "%u (0x%X)", raw, raw);
    }
    return buf;
  }

  void Scan(Kind kind, uint32_t value, float lo, float hi) {
    kind_ = kind;
    cands_.clear();
    const uint32_t step = kind == Kind::kU8 ? 1 : kind == Kind::kU16 ? 2 : 4;
    ForEachRegion([&](uint32_t base, uint8_t* host, uint32_t size) {
      for (uint32_t off = 0; off + step <= size; off += step) {
        const uint8_t* p = host + off;
        uint32_t raw;
        if (step == 1) {
          raw = p[0];
        } else if (step == 2) {
          raw = uint32_t(p[0]) << 8 | p[1];
        } else {
          raw = uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
        }
        bool keep;
        if (kind == Kind::kF32) {
          const float f = AsFloat(raw);
          keep = f == f && f >= lo && f <= hi && (f > 1e-4f || f < -1e-4f);
        } else {
          keep = raw == value;
        }
        if (keep && cands_.size() < 50000000) cands_.push_back({base + off, raw, 0.0f});
      }
    });
  }

  template <typename Pred>
  void Filter(Pred&& pred) {
    cached_page_ = 0xFFFFFFFF;
    std::vector<Cand> kept;
    kept.reserve(cands_.size() / 4 + 16);
    for (const auto& c : cands_) {
      uint32_t now;
      if (!ReadRaw(c.addr, now)) continue;
      if (pred(c.raw, now)) kept.push_back({c.addr, now, c.ratio});
    }
    cands_.swap(kept);
  }

  bool Less(uint32_t a, uint32_t b) const {
    if (kind_ == Kind::kF32) return AsFloat(a) < AsFloat(b);
    return a < b;
  }

  void Shot(const std::string& name, std::ostream& out) {
    auto* rt = runtime_();
    auto* gs = rt ? rt->graphics_system() : nullptr;
    auto* presenter = gs ? gs->presenter() : nullptr;
    if (!presenter) {
      out << "shot: no presenter\n";
      return;
    }
    rex::ui::RawImage image;
    bool ok = false;
    ctx_.CallInUIThreadSynchronous(
        [&] { ok = presenter->CaptureGuestOutput(image); });
    if (!ok || !image.width) {
      out << "shot: capture failed\n";
      return;
    }
    // 24-bit BMP, bottom-up.
    const uint32_t w = image.width, h = image.height;
    const uint32_t row = (w * 3 + 3) & ~3u;
    const uint32_t size = 54 + row * h;
    std::vector<uint8_t> bmp(size, 0);
    auto put32 = [&](size_t o, uint32_t v) { std::memcpy(&bmp[o], &v, 4); };
    bmp[0] = 'B';
    bmp[1] = 'M';
    put32(2, size);
    put32(10, 54);
    put32(14, 40);
    put32(18, w);
    put32(22, h);
    bmp[26] = 1;
    bmp[28] = 24;
    put32(34, row * h);
    for (uint32_t y = 0; y < h; ++y) {
      const uint8_t* src = image.data.data() + size_t(y) * image.stride;
      uint8_t* dst = &bmp[54 + size_t(h - 1 - y) * row];
      for (uint32_t x = 0; x < w; ++x) {
        dst[x * 3 + 0] = src[x * 4 + 2];
        dst[x * 3 + 1] = src[x * 4 + 1];
        dst[x * 3 + 2] = src[x * 4 + 0];
      }
    }
    std::ofstream f(dir_ / (name + ".bmp"), std::ios::binary);
    f.write(reinterpret_cast<const char*>(bmp.data()), bmp.size());
    out << "shot: " << name << ".bmp " << w << "x" << h << "\n";
  }

  static float F(uint32_t r) {
    float f;
    std::memcpy(&f, &r, 4);
    return f;
  }
  void DumpXui(const mc360::GuestMemory& gm, uint32_t e, int depth, float px, float py,
               std::ostream& out) {
    if (depth > 24) return;
    uint32_t nameptr = 0, w = 0, h = 0, x = 0, y = 0, vt = 0;
    gm.Read32(e, vt);
    gm.Read32(e + mc360::kXuiName, nameptr);
    gm.Read32(e + mc360::kXuiWidth, w);
    gm.Read32(e + mc360::kXuiHeight, h);
    gm.Read32(e + mc360::kXuiX, x);
    gm.Read32(e + mc360::kXuiY, y);
    std::string name;
    for (int i = 0; nameptr && i < 64; i += 2) {
      uint32_t word;
      if (!gm.Read32(nameptr + i * 2, word)) break;
      char16_t a = char16_t(word >> 16), b = char16_t(word & 0xFFFF);
      if (!a) break;
      name += a < 128 ? char(a) : '?';
      if (!b) break;
      name += b < 128 ? char(b) : '?';
    }
    const float ax = px + F(x), ay = py + F(y);
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%*s%08X vt=%08X '%s' at %.0f,%.0f (abs %.0f,%.0f) size %.0fx%.0f\n",
                  depth * 2, "", e, vt, name.c_str(), F(x), F(y), ax, ay, F(w), F(h));
    out << buf;
    uint32_t child = 0;
    gm.Read32(e + mc360::kXuiFirstChild, child);
    for (int i = 0; child && i < 256; ++i) {
      DumpXui(gm, child, depth + 1, ax, ay, out);
      if (!gm.Read32(child + mc360::kXuiNext, child)) break;
    }
  }

  void Run(const std::string& line, std::ostream& out) {
    std::istringstream in(line);
    std::string cmd;
    in >> cmd;
    if (cmd.empty() || cmd[0] == '#') return;
    out << "> " << line << "\n";
    if (cmd == "key" || cmd == "tap") {
      // key NAME down|up  /  tap NAME [MS]  (focus-free, via the MnK driver)
      std::string name, arg;
      in >> name >> arg;
      if (cmd == "key") {
        const bool ok = rex::input::mnk::DebugInjectKey(name, arg != "up");
        out << (ok ? "ok\n" : "unknown key\n");
      } else {
        const int ms = arg.empty() ? 120 : std::stoi(arg);
        const bool ok = rex::input::mnk::DebugInjectKey(name, true);
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        rex::input::mnk::DebugInjectKey(name, false);
        out << (ok ? "ok\n" : "unknown key\n");
      }
      return;
    }
    if (cmd == "pad") {
      // pad [USER]: what the guest would read from XInputGetState right now.
      uint32_t user = 0;
      in >> user;
      auto* rt = runtime_();
      auto* is = rt ? static_cast<rex::input::InputSystem*>(rt->input_system()) : nullptr;
      if (!is) {
        out << "no input system\n";
        return;
      }
      rex::input::X_INPUT_STATE st{};
      const auto r = is->GetState(user, &st);
      char buf[160];
      std::snprintf(buf, sizeof(buf), "result=%X pkt=%u buttons=%04X lt=%u rt=%u lx=%d ly=%d rx=%d ry=%d\n",
                    unsigned(r), unsigned(st.packet_number), unsigned(st.gamepad.buttons),
                    unsigned(st.gamepad.left_trigger), unsigned(st.gamepad.right_trigger),
                    int(st.gamepad.thumb_lx), int(st.gamepad.thumb_ly), int(st.gamepad.thumb_rx),
                    int(st.gamepad.thumb_ry));
      out << buf;
      return;
    }
    if (cmd == "mouse") {
      // mouse X Y [W H]: fake mouse position (window pixels; default 1280x720)
      int32_t x = 0, y = 0;
      uint32_t w = 1280, h = 720;
      in >> x >> y;
      in >> w >> h;
      if (!w || !h) {
        w = 1280;
        h = 720;
      }
      rex::input::mnk::DebugSetMousePosition(x, y, w, h);
      out << "ok\n";
      return;
    }
    if (cmd == "touch") {
      // touch down|move|up|cancel X Y [ID]: fake finger (window px, 1280x720)
      std::string act;
      float x = 0, y = 0;
      uint32_t id = 1;
      in >> act >> x >> y >> id;
      const int a = act == "down" ? 0 : act == "move" ? 1 : act == "up" ? 2 : 3;
      auto* keys = mc360::JavaKeys::Instance().load();
      if (!keys) {
        out << "no touch handler\n";
        return;
      }
      out << (keys->OnTouch(a, id, x, y, 1280, 720) ? "used\n" : "ignored\n");
      return;
    }
    if (cmd == "inmenu") {
      auto* keys = mc360::JavaKeys::Instance().load();
      out << (keys && keys->InMenu() ? "menu\n" : "no menu\n");
      return;
    }
    if (cmd == "crash") {
      // crash: deliberate host null write, to test the crash report.
      // crash cxx: an uncaught C++ exception. crash dialog: a UI dialog
      // that throws while drawing (must close itself, not end the app).
      std::string kind;
      in >> kind;
      out.flush();
      if (kind == "cxx") {
        // On the UI thread, like a real UI failure (this runner catches).
        auto* rt = runtime_();
        if (rt && rt->display_window()) {
          rt->display_window()->app_context().CallInUIThread(
              []() { throw std::runtime_error("mc360 debug: test exception"); });
        }
        return;
      }
      if (kind == "dialog") {
        auto* rt = runtime_();
        auto* drawer = rt ? rt->imgui_drawer() : nullptr;
        if (!drawer) {
          out << "no imgui drawer\n";
          return;
        }
        struct ThrowingDialog : rex::ui::ImGuiDialog {
          explicit ThrowingDialog(rex::ui::ImGuiDrawer* d) : rex::ui::ImGuiDialog(d) {}
          void OnDraw(ImGuiIO&) override {
            ImGui::Begin("throwing test dialog");
            throw std::runtime_error("mc360 debug: dialog test exception");
          }
        };
        rt->display_window()->app_context().CallInUIThread(
            [drawer]() { new ThrowingDialog(drawer); });
        out << "dialog opened\n";
        return;
      }
      *static_cast<volatile int*>(nullptr) = 1;
      return;
    }
    if (cmd == "stick") {
      // stick RX RY | stick off: hold the right stick at an exact value.
      std::string a, b;
      in >> a >> b;
      if (a == "off" || a.empty()) {
        rex::input::mnk::DebugSetRightStick(false, 0, 0);
      } else {
        rex::input::mnk::DebugSetRightStick(true, std::stoi(a), b.empty() ? 0 : std::stoi(b));
      }
      out << "ok\n";
      return;
    }
    if (cmd == "tree") {
      // tree ADDR [DEPTH]: visible XUI elements under ADDR, with names.
      std::string as;
      int max_depth = 4;
      in >> as >> max_depth;
      mc360::GuestMemory gm(runtime_);
      auto name_of = [&](uint32_t e) {
        std::string n;
        uint32_t str;
        if (!gm.Read32(e + mc360::kXuiName, str) || !str) return n;
        for (int i = 0; i < 64; i += 2) {
          uint32_t w;
          if (!gm.Read32(str + i * 2, w)) break;
          char16_t a = char16_t(w >> 16), b = char16_t(w & 0xFFFF);
          if (!a) break;
          n += char(a < 128 ? a : '?');
          if (!b) break;
          n += char(b < 128 ? b : '?');
        }
        return n;
      };
      int count = 0;
      std::function<void(uint32_t, int)> walk = [&](uint32_t e, int depth) {
        uint32_t child;
        if (depth > max_depth || !gm.Read32(e + mc360::kXuiFirstChild, child)) return;
        for (int i = 0; child && i < 128 && count < 400; ++i) {
          uint32_t v = 0;
          gm.Read32(child + 0xF0, v);
          if (v & 1) {
            out << std::string(depth * 2, ' ') << name_of(child) << " @" << std::hex << child
                << std::dec << "\n";
            ++count;
            walk(child, depth + 1);
          }
          if (!gm.Read32(child + mc360::kXuiNext, child)) break;
        }
      };
      walk(uint32_t(std::stoul(as, nullptr, 16)), 0);
      return;
    }
    if (cmd == "fkey") {
      // fkey NAME: a window key press through the app's key binds (F4, F10).
      std::string name;
      in >> name;
      bool handled = false;
      ctx_.CallInUIThreadSynchronous([&] {
        rex::ui::KeyEvent e(nullptr, rex::ui::ParseVirtualKey(name), 1, false, false, false,
                            false, false);
        handled = rex::ui::ProcessKeyEvent(e);
      });
      out << (handled ? "handled\n" : "no bind\n");
      return;
    }
    if (cmd == "dialogs") {
      auto* rt = runtime_();
      auto* d = rt ? rt->imgui_drawer() : nullptr;
      out << "dialogs=" << (d && d->HasDialogs()) << "\n";
      return;
    }
    if (cmd == "look") {
      // look DX DY: a raw mouse movement (pixels), as if the mouse had moved.
      float dx = 0, dy = 0;
      in >> dx >> dy;
      out << (rex::input::mnk::DebugInjectMouseDelta(dx, dy) ? "ok\n" : "no mnk driver\n");
      return;
    }
    if (cmd == "polls") {
      out << rex::input::mnk::DebugStatePolls() << "\n";
      return;
    }
    if (cmd == "stats") {
      out << rex::input::mnk::DebugStats() << "\n";
      return;
    }
    if (cmd == "wait") {
      int ms = 500;
      in >> ms;
      std::this_thread::sleep_for(std::chrono::milliseconds(ms));
      return;
    }
    if (cmd == "xui") {
      // xui [ADDR]: dump the XUI tree that holds the menu pointer (or ADDR's).
      std::string as;
      in >> as;
      mc360::GuestMemory gm(runtime_);
      mc360::MenuPointer mp(gm);
      uint32_t node = as.empty() ? mp.Find() : uint32_t(std::stoul(as, nullptr, 16));
      if (!node) {
        out << "no pointer\n";
        return;
      }
      out << "pointer/start " << std::hex << node << std::dec << "\n";
      for (int i = 0; i < 32; ++i) {
        uint32_t parent = 0;
        if (!gm.Read32(node + mc360::kXuiParent, parent) || !parent) break;
        node = parent;
      }
      DumpXui(gm, node, 0, 0.0f, 0.0f, out);
      return;
    }
    if (cmd == "set") {
      // set NAME VALUE: a setting, while running.
      std::string name, value;
      in >> name >> value;
      out << (rex::cvar::SetFlagByName(name, value) ? "ok\n" : "no such setting\n");
      return;
    }
    if (cmd == "toggle") {
      // toggle N: a panel button; prints the open screen after it settled.
      int n = 0;
      in >> n;
      if (!panel_) panel_ = std::make_unique<mc360::panel::Bridge>(runtime_);
#if defined(__ANDROID__)
      panel_->Toggle(n, [](uint16_t b) { rex::input::apppad::Pulse(b, 120); });
#else
      // No app pad on desktop: the keys bound to the same buttons.
      panel_->Toggle(n, [](uint16_t b) {
        const char* key = b == 0x8000 ? "E" : b == 0x4000 ? "C" : "Escape";
        rex::input::mnk::DebugInjectKey(key, true);
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        rex::input::mnk::DebugInjectKey(key, false);
      });
#endif
      std::this_thread::sleep_for(std::chrono::milliseconds(3500));
      out << "open screen " << panel_->OpenScreen() << "\n";
      return;
    }
    if (cmd == "panel") {
      // What the second-screen panel would show; the map goes to map.raw.
      if (!panel_) panel_ = std::make_unique<mc360::panel::Bridge>(runtime_);
      float v[mc360::panel::Bridge::kSnapshotSize];
      panel_->Snapshot(v);
      for (float x : v) out << x << " ";
      out << "\nmap version " << mc360::map::g_state.version.load() << " origin "
          << mc360::map::g_state.origin_x.load() << " " << mc360::map::g_state.origin_z.load()
          << " font bytes " << panel_->ReadGameFile("res\\1_2_2\\font\\default.png").size() << "\n";
      std::ofstream raw(dir_ / "map.raw", std::ios::binary);
      for (const auto& p : mc360::map::g_state.argb) {
        const uint32_t c = p.load();
        raw.write(reinterpret_cast<const char*>(&c), 4);
      }
      return;
    }
    if (cmd == "shot") {
      std::string name = "shot";
      in >> name;
      Shot(name, out);
      return;
    }
    if (!mem()) {
      out << "no memory yet\n";
      return;
    }
    if (cmd == "scan") {
      std::string t, vs;
      in >> t >> vs;
      const uint64_t v = std::stoull(vs, nullptr, 0);
      Scan(t == "u8" ? Kind::kU8 : t == "u16" ? Kind::kU16 : Kind::kU32, uint32_t(v), 0, 0);
      out << cands_.size() << " candidates\n";
    } else if (cmd == "scanf") {
      float lo = 0, hi = 0;
      in >> lo >> hi;
      Scan(Kind::kF32, 0, lo, hi);
      out << cands_.size() << " candidates\n";
    } else if (cmd == "eq") {
      std::string v;
      in >> v;
      if (kind_ == Kind::kF32) {
        const float fv = std::stof(v);
        Filter([&](uint32_t, uint32_t now) { return std::abs(AsFloat(now) - fv) < 0.001f; });
      } else {
        const uint32_t iv = uint32_t(std::stoul(v, nullptr, 0));
        Filter([&](uint32_t, uint32_t now) { return now == iv; });
      }
      out << cands_.size() << " candidates\n";
    } else if (cmd == "range") {
      float lo = 0, hi = 0;
      in >> lo >> hi;
      Filter([&](uint32_t, uint32_t now) {
        const float x = kind_ == Kind::kF32 ? AsFloat(now) : float(now);
        return x >= lo && x <= hi;
      });
      out << cands_.size() << " candidates\n";
    } else if (cmd == "ref") {
      // ref ADDR: float whose movement dmatch compares against.
      std::string a;
      in >> a;
      ref_addr_ = uint32_t(std::stoul(a, nullptr, 16));
      ReadF(ref_addr_, ref_last_);
      out << "ref " << ref_last_ << "\n";
    } else if (cmd == "dmatch") {
      // Keep float candidates whose change since the last filter is a constant
      // multiple of the reference's change (same quantity, other units).
      float ref_now = 0;
      ReadF(ref_addr_, ref_now);
      const float dr = ref_now - ref_last_;
      ref_last_ = ref_now;
      if (dr > -1e-3f && dr < 1e-3f) {
        out << "reference did not move\n";
        return;
      }
      cached_page_ = 0xFFFFFFFF;
      std::vector<Cand> kept;
      for (auto c : cands_) {
        uint32_t now;
        if (!ReadRaw(c.addr, now)) continue;
        const float d = AsFloat(now) - AsFloat(c.raw);
        if (d > -1e-6f && d < 1e-6f) continue;
        const float r = d / dr;
        if (c.ratio != 0.0f) {
          const float tol = std::max(1e-3f, std::abs(c.ratio) * 0.02f);
          if (std::abs(r - c.ratio) > tol) continue;
        }
        c.ratio = r;
        c.raw = now;
        kept.push_back(c);
      }
      cands_.swap(kept);
      out << cands_.size() << " candidates (ref moved " << dr << ")\n";
    } else if (cmd == "listr") {
      size_t n = 40;
      in >> n;
      cached_page_ = 0xFFFFFFFF;
      for (size_t i = 0; i < cands_.size() && i < n; ++i) {
        uint32_t now = 0;
        ReadRaw(cands_[i].addr, now);
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%08X %g ratio %g\n", cands_[i].addr, AsFloat(now),
                      cands_[i].ratio);
        out << buf;
      }
      out << "(" << cands_.size() << " total)\n";
    } else if (cmd == "changed") {
      Filter([](uint32_t was, uint32_t now) { return was != now; });
      out << cands_.size() << " candidates\n";
    } else if (cmd == "unchanged") {
      Filter([](uint32_t was, uint32_t now) { return was == now; });
      out << cands_.size() << " candidates\n";
    } else if (cmd == "inc") {
      Filter([this](uint32_t was, uint32_t now) { return Less(was, now); });
      out << cands_.size() << " candidates\n";
    } else if (cmd == "dec") {
      Filter([this](uint32_t was, uint32_t now) { return Less(now, was); });
      out << cands_.size() << " candidates\n";
    } else if (cmd == "list") {
      size_t n = 40;
      in >> n;
      cached_page_ = 0xFFFFFFFF;
      for (size_t i = 0; i < cands_.size() && i < n; ++i) {
        uint32_t now = 0;
        ReadRaw(cands_[i].addr, now);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%08X ", cands_[i].addr);
        out << buf << Show(now) << "\n";
      }
      out << "(" << cands_.size() << " total)\n";
    } else if (cmd == "read" || cmd == "readf") {
      std::string a;
      uint32_t n = 64;
      in >> a >> n;
      const uint32_t addr = uint32_t(std::stoul(a, nullptr, 16));
      if (!Readable(addr)) {
        out << "unreadable\n";
        return;
      }
      const uint8_t* p = mem()->TranslateVirtual<const uint8_t*>(addr);
      char buf[64];
      if (cmd == "readf") {
        for (uint32_t i = 0; i < n; ++i) {
          const uint8_t* q = p + i * 4;
          uint32_t raw = uint32_t(q[0]) << 24 | uint32_t(q[1]) << 16 | uint32_t(q[2]) << 8 | q[3];
          std::snprintf(buf, sizeof(buf), "%08X %g\n", addr + i * 4, AsFloat(raw));
          out << buf;
        }
        return;
      }
      for (uint32_t i = 0; i < n; i += 16) {
        std::snprintf(buf, sizeof(buf), "%08X ", addr + i);
        out << buf;
        for (uint32_t j = 0; j < 16 && i + j < n; ++j) {
          std::snprintf(buf, sizeof(buf), "%02X ", p[i + j]);
          out << buf;
        }
        out << "\n";
      }
    } else if (cmd == "w32" || cmd == "w16" || cmd == "w8" || cmd == "wf") {
      std::string a, v;
      in >> a >> v;
      const uint32_t addr = uint32_t(std::stoul(a, nullptr, 16));
      if (!Readable(addr)) {
        out << "unwritable\n";
        return;
      }
      uint8_t* p = mem()->TranslateVirtual<uint8_t*>(addr);
      uint32_t raw;
      if (cmd == "wf") {
        const float f = std::stof(v);
        std::memcpy(&raw, &f, 4);
      } else {
        raw = uint32_t(std::stoul(v, nullptr, 0));
      }
      if (cmd == "w8") {
        p[0] = uint8_t(raw);
      } else if (cmd == "w16") {
        p[0] = uint8_t(raw >> 8);
        p[1] = uint8_t(raw);
      } else {
        p[0] = uint8_t(raw >> 24);
        p[1] = uint8_t(raw >> 16);
        p[2] = uint8_t(raw >> 8);
        p[3] = uint8_t(raw);
      }
      out << "ok\n";
    } else {
      out << "unknown command\n";
    }
  }

  void Loop() {
    const auto cmd_path = dir_ / "cmd.txt";
    while (!stop_) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      std::error_code ec;
      if (!std::filesystem::exists(cmd_path, ec)) continue;
      // Written by `mv` from a temp file, so it is complete when it appears.
      std::vector<std::string> lines;
      {
        std::ifstream f(cmd_path);
        std::string l;
        while (std::getline(f, l)) lines.push_back(l);
      }
      std::filesystem::remove(cmd_path, ec);
      std::ofstream out(dir_ / "out.txt", std::ios::app);
      for (const auto& l : lines) {
        try {
          Run(l, out);
        } catch (const std::exception& e) {
          out << "error: " << e.what() << "\n";
        }
      }
      out << "== done\n";
      out.flush();
    }
  }

  rex::ui::WindowedAppContext& ctx_;
  std::function<rex::Runtime*()> runtime_;
  std::filesystem::path dir_;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::vector<Cand> cands_;
  Kind kind_ = Kind::kU32;
  uint32_t cached_page_ = 0xFFFFFFFF;
  uint32_t ref_addr_ = 0;
  float ref_last_ = 0;
  bool cached_ok_ = false;
};
