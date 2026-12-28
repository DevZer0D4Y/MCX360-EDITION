// mc360 - Java-style keyboard extras that need game state (TU9 only).
//
// Number keys pick a hotbar slot directly. The game itself only steps one
// slot at a time (LB/RB), so the selected slot is written straight into the
// local player's Inventory object:
//
//   Inventory (vtable 0x820874BC)
//     +0x08  items pointer      +0x0C  item count (36)
//     +0x10  armor pointer      +0x14  armor count (4)
//     +0x18  selected hotbar slot (0-8)
//     +0x1C  owning player
//   local (client) player vtable 0x8214ECAC; the built-in server keeps a
//   second Inventory for its copy of the player (vtable 0x82151AA4), which the
//   game syncs from the client one by itself.
//
// Addresses are for this build of the game (title 584111F7, TU9) only.

#pragma once

#include "mc360_safemem.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <vector>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include <rex/cvar.h>
#include <rex/input/mnk/mnk_input_driver.h>
#include <rex/kernel/xam/module.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/window.h>
#include <rex/ui/window_listener.h>

REXCVAR_DECLARE(bool, mnk_mode);
REXCVAR_DECLARE(bool, mnk_mouse);
REXCVAR_DECLARE(double, mnk_sensitivity);
REXCVAR_DECLARE(std::string, keybind_y);
REXCVAR_DECLARE(std::string, keybind_b);
REXCVAR_DECLARE(std::string, keybind_sprint);
REXCVAR_DECLARE(std::string, keybind_lstick_up);
REXCVAR_DECLARE(bool, present_letterbox);
REXCVAR_DECLARE(bool, present_allow_overscan_cutoff);
REXCVAR_DECLARE(int32_t, present_safe_area_x);
REXCVAR_DECLARE(int32_t, present_safe_area_y);
REXCVAR_DECLARE(std::string, keybind_hotbar_1);
REXCVAR_DECLARE(std::string, keybind_hotbar_2);
REXCVAR_DECLARE(std::string, keybind_hotbar_3);
REXCVAR_DECLARE(std::string, keybind_hotbar_4);
REXCVAR_DECLARE(std::string, keybind_hotbar_5);
REXCVAR_DECLARE(std::string, keybind_hotbar_6);
REXCVAR_DECLARE(std::string, keybind_hotbar_7);
REXCVAR_DECLARE(std::string, keybind_hotbar_8);
REXCVAR_DECLARE(std::string, keybind_hotbar_9);

namespace mc360 {

constexpr uint32_t kInventoryVtable = 0x820874BC;
constexpr uint32_t kLocalPlayerVtable = 0x8214ECAC;
constexpr uint32_t kInventoryItemCount = 36;
constexpr uint32_t kInventoryArmorCount = 4;
constexpr uint32_t kInventorySelectedOffset = 0x18;
constexpr uint32_t kInventoryPlayerOffset = 0x1C;

// Big-endian guest memory access with commit/readability checks.
class GuestMemory {
 public:
  explicit GuestMemory(std::function<rex::Runtime*()> runtime) : runtime_(std::move(runtime)) {}

  rex::memory::Memory* mem() const {
    auto* rt = runtime_();
    return rt ? rt->memory() : nullptr;
  }

  bool Readable(uint32_t addr) const {
    auto* m = mem();
    if (!m || addr < 0x10000) return false;
    auto* heap = m->LookupHeap(addr);
    if (!heap) return false;
    uint32_t protect = 0;
    return heap->QueryProtect(addr, &protect) && (protect & rex::memory::kMemoryProtectRead);
  }

  // The page can be freed between the check and the read: SafeCopy.
  bool Read32(uint32_t addr, uint32_t& out) const {
    if (!Readable(addr) || !Readable(addr + 3)) return false;
    uint8_t p[4];
    if (!SafeCopy(p, mem()->TranslateVirtual<const uint8_t*>(addr), 4)) return false;
    out = uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    return true;
  }

  bool Write32(uint32_t addr, uint32_t value) const {
    if (!Readable(addr)) return false;
    const uint8_t p[4] = {uint8_t(value >> 24), uint8_t(value >> 16), uint8_t(value >> 8),
                          uint8_t(value)};
    return SafeCopy(mem()->TranslateVirtual<uint8_t*>(addr), p, 4);
  }

  // Calls fn(guest_addr, host_ptr, size) for committed readable regions of
  // the guest heaps that hold game objects.
  template <typename F>
  void ForEachHeapRegion(F&& fn) const {
    auto* m = mem();
    if (!m) return;
    static const uint64_t kRanges[][2] = {{0x40000000ull, 0x80000000ull},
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
          if (uint8_t* host = m->TranslateVirtual<uint8_t*>(info.base_address)) {
            // Scan a copy, 64 KiB at a time (plus an overlap so a pattern at
            // a chunk edge is still whole): the game may free the region
            // while it is being scanned.
            constexpr uint32_t kChunk = 0x10000, kOverlap = 0x80;
            static thread_local std::vector<uint8_t> buf(kChunk + kOverlap);
            for (uint32_t off = 0; off < info.region_size; off += kChunk) {
              const uint32_t n = std::min<uint32_t>(kChunk + kOverlap, info.region_size - off);
              if (!SafeCopy(buf.data(), host + off, n)) break;
              fn(info.base_address + off, buf.data(), n);
            }
          }
        }
        addr = end > addr ? end : addr + 0x1000;
      }
    }
  }

 private:
  std::function<rex::Runtime*()> runtime_;
};

// Finds and caches the local player's Inventory.
class LocalInventory {
 public:
  explicit LocalInventory(const GuestMemory& memory) : memory_(memory) {}

  // 0 if there is no world loaded.
  uint32_t Get() {
    std::lock_guard lock(mutex_);
    if (cached_ && IsLocalInventory(cached_)) return cached_;
    cached_ = Find();
    return cached_;
  }

 private:
  bool IsLocalInventory(uint32_t base) const {
    uint32_t vtable, items, armor, player, player_vtable;
    return memory_.Read32(base, vtable) && vtable == kInventoryVtable &&
           memory_.Read32(base + 0x0C, items) && items == kInventoryItemCount &&
           memory_.Read32(base + 0x14, armor) && armor == kInventoryArmorCount &&
           memory_.Read32(base + kInventoryPlayerOffset, player) &&
           memory_.Read32(player, player_vtable) && player_vtable == kLocalPlayerVtable;
  }

  uint32_t Find() const {
    uint32_t found = 0;
    memory_.ForEachHeapRegion([&](uint32_t base, const uint8_t* host, uint32_t size) {
      if (found) return;
      for (uint32_t off = 0; off + 0x20 <= size; off += 8) {
        const uint8_t* p = host + off;
        // vtable 0x820874BC, big-endian
        if (p[0] != 0x82 || p[1] != 0x08 || p[2] != 0x74 || p[3] != 0xBC) continue;
        if (IsLocalInventory(base + off)) {
          found = base + off;
          return;
        }
      }
    });
    if (found) REXLOG_INFO("mc360: local inventory at {:08X}", found);
    return found;
  }

  const GuestMemory& memory_;
  std::mutex mutex_;
  uint32_t cached_ = 0;
};

// Items of an Inventory: +0x08 points at a length-prefixed array of 8-byte
// shared_ptr<ItemInstance> (object pointer first). ItemInstance +0x10 = count.
constexpr uint32_t kInventoryItemsOffset = 0x08, kItemCountOffset = 0x10;

// Count of the stack in hotbar/inventory slot `slot` (0 = empty or unknown).
inline uint32_t SlotCount(const GuestMemory& memory, uint32_t inv, uint32_t slot) {
  uint32_t items, item, count;
  if (!inv || !memory.Read32(inv + kInventoryItemsOffset, items) ||
      !memory.Read32(items + slot * 8, item) || !item ||
      !memory.Read32(item + kItemCountOffset, count) || count > 255) {
    return 0;
  }
  return count;
}


// ---------------------------------------------------------------------------
// Menu mouse: while a screen with the game's free pointer is open (inventory,
// chests, crafting, furnace...), the pointer follows the mouse and clicks act
// like Java's.
//
// TU9 builds its menus from XUI elements:
//   +0x04 name (UTF-16)   +0x0C width  +0x10 height
//   +0x18 first child     +0x1C last child
//   +0x20 next sibling    +0x24 previous sibling   +0x28 parent
//   +0x30 x  +0x34 y      (relative to the parent)
// The pointer is a 42x42 element named "Pointer"; its x/y are what the game
// moves with the stick, so writing them moves it.

constexpr uint32_t kXuiName = 0x04, kXuiWidth = 0x0C, kXuiHeight = 0x10, kXuiFirstChild = 0x18,
                   kXuiNext = 0x20, kXuiParent = 0x28, kXuiX = 0x30, kXuiY = 0x34;
constexpr uint32_t kFloat42 = 0x42280000, kFloat1 = 0x3F800000;
constexpr float kPointerHalf = 21.0f;
constexpr float kGuestWidth = 1280.0f, kGuestHeight = 720.0f;

class MenuPointer {
 public:
  explicit MenuPointer(const GuestMemory& memory) : memory_(memory) {}

  // True if `elem` is a live "Pointer" element: right name and size, and
  // linked into its parent's children all the way up to the root.
  bool IsLive(uint32_t elem) const {
    uint32_t w, h;
    if (!memory_.Read32(elem + kXuiWidth, w) || w != kFloat42) return false;
    if (!memory_.Read32(elem + kXuiHeight, h) || h != kFloat42) return false;
    if (!NameIs(elem, u"Pointer")) return false;
    uint32_t node = elem;
    for (int depth = 0; depth < 32; ++depth) {
      uint32_t parent;
      if (!memory_.Read32(node + kXuiParent, parent)) return false;
      if (!parent) return depth > 0;  // reached the root
      if (!IsChildOf(node, parent)) return false;
      node = parent;
    }
    return false;
  }

  uint32_t Find() const {
    uint32_t found = 0;
    memory_.ForEachHeapRegion([&](uint32_t base, const uint8_t* host, uint32_t size) {
      if (found || base >= 0x80000000u) return;
      for (uint32_t off = 0; off + 0x40 <= size; off += 16) {
        const uint8_t* p = host + off + kXuiWidth;
        if (p[0] != 0x42 || p[1] != 0x28 || p[2] || p[3]) continue;
        if (p[4] != 0x42 || p[5] != 0x28 || p[6] || p[7]) continue;
        if (p[8] != 0x3F || p[9] != 0x80 || p[10] || p[11]) continue;
        if (IsLive(base + off)) {
          found = base + off;
          return;
        }
      }
    });
    return found;
  }

  // Sum of the parents' positions: where the pointer's (0,0) is on screen.
  bool Origin(uint32_t elem, float& ox, float& oy) const {
    ox = oy = 0.0f;
    uint32_t node;
    if (!memory_.Read32(elem + kXuiParent, node)) return false;
    for (int depth = 0; node && depth < 32; ++depth) {
      uint32_t rx, ry, next;
      if (!memory_.Read32(node + kXuiX, rx) || !memory_.Read32(node + kXuiY, ry)) return false;
      ox += AsFloat(rx);
      oy += AsFloat(ry);
      if (!memory_.Read32(node + kXuiParent, next)) return false;
      node = next;
    }
    return true;
  }

  void SetPosition(uint32_t elem, float x, float y) const {
    // The cached element may have been freed and its memory reused by the
    // game (a menu closing, a world loading): only write to a live pointer.
    if (!IsLive(elem)) return;
    memory_.Write32(elem + kXuiX, AsRaw(x));
    memory_.Write32(elem + kXuiY, AsRaw(y));
  }

  // Screen position (guest pixels) of an element's top-left corner.
  bool Absolute(uint32_t elem, float& ax, float& ay) const {
    float ox, oy;
    uint32_t rx, ry;
    if (!Origin(elem, ox, oy) || !memory_.Read32(elem + kXuiX, rx) ||
        !memory_.Read32(elem + kXuiY, ry)) {
      return false;
    }
    ax = ox + AsFloat(rx);
    ay = oy + AsFloat(ry);
    return true;
  }

  bool Size(uint32_t elem, float& w, float& h) const {
    uint32_t rw, rh;
    if (!memory_.Read32(elem + kXuiWidth, rw) || !memory_.Read32(elem + kXuiHeight, rh)) return false;
    w = AsFloat(rw);
    h = AsFloat(rh);
    return true;
  }

  // Centre the pointer on a screen position (guest pixels).
  bool CenterAt(uint32_t elem, float x, float y) const {
    float ox, oy;
    if (!Origin(elem, ox, oy)) return false;
    SetPosition(elem, x - ox - kPointerHalf, y - oy - kPointerHalf);
    return true;
  }

  bool CenterOf(uint32_t elem, float& x, float& y) const {
    if (!Absolute(elem, x, y)) return false;
    x += kPointerHalf;
    y += kPointerHalf;
    return true;
  }

  uint32_t Parent(uint32_t elem) const {
    uint32_t p = 0;
    memory_.Read32(elem + kXuiParent, p);
    return p;
  }

  // Depth-first search below `root` for an element called `name`.
  uint32_t FindNamed(uint32_t root, const char16_t* name, int depth = 0) const {
    if (!root || depth > 8) return 0;
    uint32_t child = 0;
    memory_.Read32(root + kXuiFirstChild, child);
    for (int i = 0; child && i < 256; ++i) {
      if (NameIs(child, name)) return child;
      if (uint32_t hit = FindNamed(child, name, depth + 1)) return hit;
      if (!memory_.Read32(child + kXuiNext, child)) break;
    }
    return 0;
  }

  static float AsFloat(uint32_t raw) {
    float f;
    std::memcpy(&f, &raw, 4);
    return f;
  }
  static uint32_t AsRaw(float f) {
    uint32_t r;
    std::memcpy(&r, &f, 4);
    return r;
  }

 public:
  bool NameIs(uint32_t elem, const char16_t* name) const {
    uint32_t str;
    if (!memory_.Read32(elem + kXuiName, str) || !str) return false;
    for (int i = 0;; i += 2) {
      uint32_t word;
      if (!memory_.Read32(str + i * 2, word)) return false;
      const char16_t a = char16_t(word >> 16), b = char16_t(word & 0xFFFF);
      if (a != name[i]) return false;
      if (!a) return true;
      if (b != name[i + 1]) return false;
      if (!b) return true;
    }
  }

  bool IsChildOf(uint32_t child, uint32_t parent) const {
    uint32_t node;
    if (!memory_.Read32(parent + kXuiFirstChild, node)) return false;
    for (int i = 0; node && i < 512; ++i) {
      if (node == child) return true;
      if (!memory_.Read32(node + kXuiNext, node)) return false;
    }
    return false;
  }

  const GuestMemory& memory_;
};

// ---------------------------------------------------------------------------
// List menus (title screen, pause, Help & Options, ...) have no pointer: the
// game moves a focus highlight with the D-pad. Their buttons each hold an
// element named "highlight_graphic" that is visible only on the focused one.
// XUI element +0xF0 is its visible flag.

constexpr uint32_t kXuiVisible = 0xF0;
constexpr uint32_t kFloat1280 = 0x44A00000, kFloat720 = 0x44340000;

struct MenuButton {
  uint32_t elem;
  float x, y, w, h;  // guest pixels
  bool focused;
  uint32_t slider = 0;  // slider control holding the value, 0 if not a slider
  float track_x = 0, track_w = 0;
  uint32_t body = 0;    // "SliderBody": its first child is the thumb image
  bool Contains(float px, float py) const {
    return px >= x && px < x + w && py >= y && py < y + h;
  }
};

class MenuButtons {
 public:
  explicit MenuButtons(const GuestMemory& memory) : memory_(memory) {}

  // The XUI root (found by a heap scan once, then cached), or 0.
  uint32_t Root() {
    if (!root_ || !IsRoot(root_)) root_ = FindRoot();
    return root_;
  }

  // Visible buttons of the open list menu (empty if none is focused, i.e. no
  // list menu is up).
  // A game screen is open over the world for the local player: BasePlayer0
  // holds something besides the HUD pieces (the skin picker, for one, has
  // neither a pointer nor a list of buttons).
  bool PlayerSceneOpen() {
    if (!root_ || !IsRoot(root_)) {
      root_ = FindRoot();
      if (!root_) return false;
    }
    uint32_t base, player;
    if (!memory_.Read32(root_ + kXuiFirstChild, base) || !base) return false;
    if (!memory_.Read32(base + kXuiFirstChild, player)) return false;
    for (int i = 0; player && i < 64; ++i) {
      if (NameIs(player, u"BasePlayer0")) {
        uint32_t c;
        if (!memory_.Read32(player + kXuiFirstChild, c)) return false;
        for (int j = 0; c && j < 64; ++j) {
          if (Visible(c) && !NameIs(c, u"XuiBlankScene") && !NameIs(c, u"ChatScene") &&
              !NameIs(c, u"XuiSceneContainer") && !NameIs(c, u"Tooltips") &&
              !NameIs(c, u"XuiSceneTutorialContainer")) {
            return true;
          }
          if (!memory_.Read32(c + kXuiNext, c)) break;
        }
        return false;
      }
      if (!memory_.Read32(player + kXuiNext, player)) break;
    }
    return false;
  }

  enum class Screen { kNone, kInventory, kCrafting, kPause, kOther };

  // Which game screen is open for the local player. Tutorial hints don't count.
  Screen OpenScreen() {
    if (!PlayerSceneOpen()) return Screen::kNone;
    uint32_t base, player;
    if (!memory_.Read32(root_ + kXuiFirstChild, base) || !base ||
        !memory_.Read32(base + kXuiFirstChild, player)) {
      return Screen::kNone;
    }
    Screen found = Screen::kNone;
    for (int i = 0; player && i < 64; ++i) {
      if (NameIs(player, u"BasePlayer0")) {
        uint32_t c;
        if (!memory_.Read32(player + kXuiFirstChild, c)) return found;
        for (int j = 0; c && j < 64; ++j) {
          if (Visible(c)) {
            if (NameIs(c, u"XuiSceneInventory")) return Screen::kInventory;
            if (NameIs(c, u"XuiCraftingPanel")) return Screen::kCrafting;
            // The pause menu's background, also behind its submenus.
            if (NameIs(c, u"XuiDarkOverlay") || NameIs(c, u"ScenePause")) return Screen::kPause;
            if (!NameIs(c, u"XuiBlankScene") && !NameIs(c, u"ChatScene") &&
                !NameIs(c, u"XuiSceneContainer") && !NameIs(c, u"Tooltips") &&
                !NameIs(c, u"XuiSceneTutorialContainer") && !NameIs(c, u"TutorialPopup")) {
              found = Screen::kOther;
            }
          }
          if (!memory_.Read32(c + kXuiNext, c)) break;
        }
        return found;
      }
      if (!memory_.Read32(player + kXuiNext, player)) break;
    }
    return found;
  }

  std::vector<MenuButton> Collect() {
    std::vector<MenuButton> out;
    if (!root_ || !IsRoot(root_)) {
      root_ = FindRoot();
      if (!root_) return out;
      REXLOG_INFO("mc360: XUI root at {:08X}", root_);
    }
    visited_ = 0;
    Walk(root_, 0.0f, 0.0f, 0, out);
    bool any_focused = false;
    for (const auto& b : out) any_focused = any_focused || b.focused;
    if (!any_focused) out.clear();
    return out;
  }

 private:
  static float F(uint32_t raw) { return MenuPointer::AsFloat(raw); }

  bool Visible(uint32_t e) const {
    uint32_t v;
    return memory_.Read32(e + kXuiVisible, v) && (v & 1) && v < 0x10000;
  }

  bool NameIs(uint32_t elem, const char16_t* name) const {
    uint32_t str;
    if (!memory_.Read32(elem + kXuiName, str) || !str) return false;
    for (int i = 0;; i += 2) {
      uint32_t word;
      if (!memory_.Read32(str + i * 2, word)) return false;
      const char16_t a = char16_t(word >> 16), b = char16_t(word & 0xFFFF);
      if (a != name[i]) return false;
      if (!a) return true;
      if (b != name[i + 1]) return false;
      if (!b) return true;
    }
  }

  bool IsRoot(uint32_t e) const {
    uint32_t w, h, parent, child;
    return memory_.Read32(e + kXuiWidth, w) && w == kFloat1280 &&
           memory_.Read32(e + kXuiHeight, h) && h == kFloat720 &&
           memory_.Read32(e + kXuiParent, parent) && parent == 0 &&
           memory_.Read32(e + kXuiFirstChild, child) && child && NameIs(child, u"XuiBaseScene");
  }

  uint32_t FindRoot() const {
    uint32_t found = 0;
    memory_.ForEachHeapRegion([&](uint32_t base, const uint8_t* host, uint32_t size) {
      if (found || base >= 0x80000000u) return;
      for (uint32_t off = 0; off + 0x40 <= size; off += 16) {
        const uint8_t* p = host + off + kXuiWidth;
        if (p[0] != 0x44 || p[1] != 0xA0 || p[2] || p[3]) continue;
        if (p[4] != 0x44 || p[5] != 0x34 || p[6] || p[7]) continue;
        if (IsRoot(base + off)) {
          found = base + off;
          return;
        }
      }
    });
    return found;
  }

  // 0 = not a focus marker; 1 = button/checkbox highlight; 2 = slider tint.
  int MarkerKind(uint32_t elem) const {
    if (NameIs(elem, u"highlight_graphic") || NameIs(elem, u"TickBox_Over")) return 1;
    if (NameIs(elem, u"SliderTint")) return 2;
    return 0;
  }

  void Walk(uint32_t e, float px, float py, int depth, std::vector<MenuButton>& out) {
    if (depth > 24 || ++visited_ > 6000) return;
    uint32_t rx, ry, child;
    if (!memory_.Read32(e + kXuiX, rx) || !memory_.Read32(e + kXuiY, ry)) return;
    const float ax = px + F(rx), ay = py + F(ry);
    if (!memory_.Read32(e + kXuiFirstChild, child)) return;
    for (int i = 0; child && i < 256; ++i) {
      const bool visible = Visible(child);
      // Text fields (XuiEdit) show their "Caret" child only while focused.
      // (Its nested "Caret" under XuiCaret is not a marker.)
      const int kind =
          MarkerKind(child) ? MarkerKind(child)
                            : (NameIs(child, u"Caret") && NameIs(e, u"XuiEdit") ? 1 : 0);
      if (kind) {
        // `e` is a control; the marker shows only while it has the focus.
        AddButton(e, ax, ay, visible, kind == 2, out);
      } else if (visible) {
        Walk(child, ax, ay, depth + 1, out);
      }
      if (!memory_.Read32(child + kXuiNext, child)) break;
    }
  }

  void AddButton(uint32_t e, float ax, float ay, bool focused, bool slider,
                 std::vector<MenuButton>& out) {
    uint32_t w, h;
    if (!memory_.Read32(e + kXuiWidth, w) || !memory_.Read32(e + kXuiHeight, h)) return;
    MenuButton b{e, ax, ay, F(w), F(h), focused};
    if (slider) {
      // The value lives on the slider control (the parent); the track gives
      // the clickable range.
      uint32_t parent = 0, track = 0;
      memory_.Read32(e + kXuiParent, parent);
      memory_.Read32(e + kXuiFirstChild, track);
      for (int i = 0; track && i < 32 && !NameIs(track, u"Slider_Track"); ++i) {
        if (!memory_.Read32(track + kXuiNext, track)) track = 0;
      }
      for (uint32_t c = 0, i = 0; i < 32; ++i) {
        if (!(i ? memory_.Read32(c + kXuiNext, c) : memory_.Read32(e + kXuiFirstChild, c)) || !c)
          break;
        if (NameIs(c, u"SliderBody")) {
          b.body = c;
          break;
        }
      }
      uint32_t tx, tw;
      if (parent && track && memory_.Read32(track + kXuiX, tx) &&
          memory_.Read32(track + kXuiWidth, tw)) {
        b.slider = parent;
        b.track_x = ax + F(tx);
        b.track_w = F(tw);
      }
    }
    out.push_back(b);
  }

 public:
  // Slider control fields: +0x190 min, +0x194 max, +0x198 value, +0x19C step.
  bool SliderRange(uint32_t slider, int32_t& lo, int32_t& hi, int32_t& value,
                   int32_t& step) const {
    uint32_t a, b, c, d;
    if (!memory_.Read32(slider + 0x190, a) || !memory_.Read32(slider + 0x194, b) ||
        !memory_.Read32(slider + 0x198, c) || !memory_.Read32(slider + 0x19C, d)) {
      return false;
    }
    lo = int32_t(a), hi = int32_t(b), value = int32_t(c), step = int32_t(d);
    return hi > lo && hi - lo <= 100000 && step > 0 && value >= lo && value <= hi;
  }
  void SetSliderValue(uint32_t slider, int32_t value) const {
    // Still a slider (not freed and reused) and the value in its range.
    int32_t lo, hi, cur, step;
    if (!SliderRange(slider, lo, hi, cur, step) || value < lo || value > hi) return;
    memory_.Write32(slider + 0x198, uint32_t(value));
  }

 private:
  const GuestMemory& memory_;
  uint32_t root_ = 0;
  int visited_ = 0;
};

// Window pixels -> guest (1280x720) coordinates, mirroring the presenter's
// placement (Presenter::GetGuestOutputPaintFlow) for a 16:9 picture.
inline bool WindowToGuest(int32_t mx, int32_t my, uint32_t ww, uint32_t wh, float& gx,
                          float& gy) {
  if (!ww || !wh) return false;
  const double ax = 16.0, ay = 9.0;
  double out_w, out_h, out_x, out_y;
  const bool cutoff = REXCVAR_GET(present_allow_overscan_cutoff);
  if (double(ww) * ay > double(wh) * ax) {
    const int32_t sa = REXCVAR_GET(present_safe_area_y);
    const double safe = (cutoff && sa > 0 && sa < 100) ? sa : 100.0;
    out_h = double(ww) * ay / ax;
    bool letterbox = false;
    if (out_h * safe > double(wh) * 100.0) {
      out_h = double(wh) * 100.0 / safe;
      letterbox = true;
    }
    if (letterbox && REXCVAR_GET(present_letterbox)) {
      out_w = double(wh) * 100.0 * ax / (ay * safe);
      out_x = (double(ww) - out_w) / 2.0;
    } else {
      out_w = ww;
      out_x = 0.0;
    }
    out_y = (double(wh) - out_h) / 2.0;
  } else {
    const int32_t sa = REXCVAR_GET(present_safe_area_x);
    const double safe = (cutoff && sa > 0 && sa < 100) ? sa : 100.0;
    out_w = double(wh) * ax / ay;
    bool letterbox = false;
    if (out_w * safe > double(ww) * 100.0) {
      out_w = double(ww) * 100.0 / safe;
      letterbox = true;
    }
    if (letterbox && REXCVAR_GET(present_letterbox)) {
      out_h = double(ww) * 100.0 * ay / (ax * safe);
      out_y = (double(wh) - out_h) / 2.0;
    } else {
      out_h = wh;
      out_y = 0.0;
    }
    out_x = (double(ww) - out_w) / 2.0;
  }
  gx = float((double(mx) - out_x) * kGuestWidth / out_w);
  gy = float((double(my) - out_y) * kGuestHeight / out_h);
  return true;
}

// Keys of a comma-separated bind (modifier prefixes stripped).
inline std::vector<uint16_t> BindKeys(const std::string& bind) {
  std::vector<uint16_t> keys;
  size_t start = 0;
  while (start <= bind.size()) {
    const size_t comma = bind.find(',', start);
    std::string token =
        bind.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    const size_t plus = token.rfind('+');
    if (plus != std::string::npos && plus + 1 < token.size()) token = token.substr(plus + 1);
    while (!token.empty() && token.front() == ' ') token.erase(token.begin());
    while (!token.empty() && token.back() == ' ') token.pop_back();
    const rex::ui::VirtualKey vk = rex::ui::ParseVirtualKey(token);
    if (vk != rex::ui::VirtualKey::kNone) keys.push_back(static_cast<uint16_t>(vk));
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return keys;
}

// Java-style keyboard extras. Reads keys from the keyboard/mouse driver
// (real presses and test-harness injections alike) on its own thread, so key
// handling never waits on a memory scan.
class JavaKeys {
 public:
  // touch_mode: Android. Menus also take taps (see OnTouch), and screens are
  // looked for without waiting for a key press.
  explicit JavaKeys(std::function<rex::Runtime*()> runtime, bool touch_mode = false)
      : memory_(std::move(runtime)),
        inventory_(memory_),
        pointer_(memory_),
        buttons_(memory_),
        touch_mode_(touch_mode) {
    Instance().store(this);
    // Desktop: the mouse turns the camera directly (see MouseLook).
    if (!touch_mode_) rex::input::mnk::SetMouseLookHandler(&JavaKeys::MouseLookThunk, this);
    worker_ = std::thread([this] { WorkerLoop(); });
  }

  // The live instance, for the developer debug channel.
  static std::atomic<JavaKeys*>& Instance() {
    static std::atomic<JavaKeys*> instance{nullptr};
    return instance;
  }

  // A menu that takes taps is open (inventory-style or a list of buttons).
  bool InMenu() const { return in_menu_.load(std::memory_order_relaxed); }
  // A finger that started on a menu is still down.
  bool TouchActive() const { return touch_down_.load(std::memory_order_relaxed); }

  // Touch from the window (UI thread), in window pixels. action: 0 down,
  // 1 move, 2 up, 3 cancel. Returns true if the touch is used.
  bool OnTouch(int action, uint32_t id, float x, float y, uint32_t w, uint32_t h) {
    if (action == 0 && !InMenu()) return false;
    std::lock_guard lock(touch_mutex_);
    touch_events_.push_back({action, id, x, y, w, h});
    return true;
  }
  ~JavaKeys() {
    if (!touch_mode_) rex::input::mnk::SetMouseLookHandler(nullptr, nullptr);
    JavaKeys* self = this;
    Instance().compare_exchange_strong(self, nullptr);
    stop_ = true;
    if (worker_.joinable()) worker_.join();
  }

 private:
  // Any key of a comma-separated bind held (modifier prefixes ignored).
  static bool BindHeld(const std::string& bind) {
    size_t start = 0;
    while (start <= bind.size()) {
      const size_t comma = bind.find(',', start);
      std::string token =
          bind.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
      const size_t plus = token.rfind('+');
      if (plus != std::string::npos && plus + 1 < token.size()) token = token.substr(plus + 1);
      while (!token.empty() && token.front() == ' ') token.erase(token.begin());
      while (!token.empty() && token.back() == ' ') token.pop_back();
      if (!token.empty()) {
        const rex::ui::VirtualKey vk = rex::ui::ParseVirtualKey(token);
        if (vk != rex::ui::VirtualKey::kNone &&
            rex::input::mnk::IsKeyDown(static_cast<uint16_t>(vk))) {
          return true;
        }
      }
      if (comma == std::string::npos) break;
      start = comma + 1;
    }
    return false;
  }

  static double Now() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
  }

  static bool AnyInputHeld() {
    for (uint16_t vk = 1; vk < 256; ++vk) {
      if (rex::input::mnk::IsKeyDown(vk)) return true;
    }
    return false;
  }

  static bool Held(rex::ui::VirtualKey vk) {
    return rex::input::mnk::IsKeyDown(static_cast<uint16_t>(vk));
  }

  void SetMenuKeysSuppressed(bool on) {
    using rex::ui::VirtualKey;
    for (VirtualKey vk : {VirtualKey::kLButton, VirtualKey::kRButton, VirtualKey::kMButton,
                          VirtualKey::kEscape}) {
      rex::input::mnk::SetKeySuppressed(static_cast<uint16_t>(vk), on);
    }
    for (uint16_t vk : inventory_keys_) rex::input::mnk::SetKeySuppressed(vk, on);
    for (uint16_t vk : drop_keys_) rex::input::mnk::SetKeySuppressed(vk, on);
  }

  void EnterMenu() {
    REXLOG_INFO("mc360: menu mode on (pointer {:08X})", pointer_elem_);
    menu_active_ = true;
    inventory_keys_ = BindKeys(REXCVAR_GET(keybind_y));
    drop_keys_ = BindKeys(REXCVAR_GET(keybind_b));
    SetMenuKeysSuppressed(true);
    rex::input::mnk::SetMouseLookActive(false);
    rex::input::mnk::SetHostCursorHidden(true);
    // Only follow the mouse once it moves, so the pointer does not jump to
    // wherever the cursor was left.
    int32_t mx, my;
    uint32_t ww, wh;
    rex::input::mnk::GetMousePosition(mx, my, ww, wh);
    last_mx_ = mx;
    last_my_ = my;
    lmb_was_ = Held(rex::ui::VirtualKey::kLButton);
    rmb_was_ = Held(rex::ui::VirtualKey::kRButton);
    close_was_ = true;  // the key that opened the screen is probably still held
  }

  void LeaveMenu() {
    REXLOG_INFO("mc360: menu mode off");
    menu_active_ = false;
    pointer_elem_ = 0;
    rex::input::mnk::SetExtraButtons(0);
    SetMenuKeysSuppressed(false);
    rex::input::mnk::SetMouseLookActive(true);
    rex::input::mnk::SetHostCursorHidden(false);
  }

  void MenuTick(double now) {
    // Track the pointer element: validate the known one, look for a new one
    // shortly after any input (screens open on key or button presses).
    if (touch_mode_ || AnyInputHeld()) last_input_time_ = now;
    if (pointer_elem_ && now - last_validate_ > 0.05) {
      last_validate_ = now;
      if (!pointer_.IsLive(pointer_elem_)) {
        REXLOG_INFO("mc360: pointer {:08X} gone", pointer_elem_);
        pointer_elem_ = 0;
        lost_time_ = now;
      }
    }
    // Screens are rebuilt when their contents change (a quick move, ...): the
    // pointer element is replaced. Stay in menu mode briefly and search hard,
    // so keys never fall back to their gameplay meaning in between.
    const bool regaining = menu_active_ && !pointer_elem_ && now - lost_time_ < 0.4;
    const double scan_interval = regaining ? 0.02 : 0.25;
    if (!pointer_elem_ && (regaining || now - last_input_time_ < 2.0) &&
        now - last_scan_ > scan_interval) {
      last_scan_ = now;
      pointer_elem_ = pointer_.Find();
      ++scan_count_;
      scan_seconds_ += Now() - now;
      if (scan_count_ % 500 == 1) {
        REXLOG_INFO("mc360: pointer scans {} avg {:.1f} ms", scan_count_,
                    scan_seconds_ * 1000.0 / scan_count_);
      }
      last_validate_ = now;
      if (pointer_elem_) REXLOG_INFO("mc360: menu pointer at {:08X}", pointer_elem_);
    }
    if (pointer_elem_ && !menu_active_) {
      EnterMenu();
    } else if (pointer_elem_ && regaining) {
      REXLOG_INFO("mc360: pointer regained {:08X}", pointer_elem_);
      last_mx_ = last_my_ = -1;  // put the new pointer where the mouse is
    }
    if (!pointer_elem_ && menu_active_ && !regaining) LeaveMenu();
    if (!menu_active_) return;
    if (!pointer_elem_) {
      rex::input::mnk::SetExtraButtons(0);
      return;
    }

    // Follow the mouse.
    int32_t mx, my;
    uint32_t ww, wh;
    if (rex::input::mnk::GetMousePosition(mx, my, ww, wh) && (mx != last_mx_ || my != last_my_)) {
      last_mx_ = mx;
      last_my_ = my;
      float gx, gy, ox, oy;
      if (WindowToGuest(mx, my, ww, wh, gx, gy) && pointer_.Origin(pointer_elem_, ox, oy)) {
        pointer_.SetPosition(pointer_elem_, gx - ox - kPointerHalf, gy - oy - kPointerHalf);
      }
    }

    // Clicks, Java style.
    using rex::ui::VirtualKey;
    const bool lmb = Held(VirtualKey::kLButton);
    const bool rmb = Held(VirtualKey::kRButton);
    const bool shift = Held(VirtualKey::kShift);
    if (lmb && !lmb_was_) lmb_quick_move_ = shift;
    uint16_t buttons = 0;
    if (lmb) buttons |= lmb_quick_move_ ? rex::input::X_INPUT_GAMEPAD_Y : rex::input::X_INPUT_GAMEPAD_A;
    if (rmb) buttons |= rex::input::X_INPUT_GAMEPAD_X;
    bool close = Held(VirtualKey::kEscape);
    for (uint16_t vk : inventory_keys_) close = close || rex::input::mnk::IsKeyDown(vk);
    if (close && !close_was_) close_until_ = now + 0.12;
    if (now < close_until_) buttons |= rex::input::X_INPUT_GAMEPAD_B;
    close_was_ = close;
    lmb_was_ = lmb;
    rmb_was_ = rmb;
    rex::input::mnk::SetExtraButtons(buttons);
  }

  // --- Scripted pad sequences (Java combos the console does in several steps).
  // They run on this worker thread; mouse following pauses meanwhile.

  // The live pointer, re-acquiring it if the screen was rebuilt.
  uint32_t LivePointer(double timeout) {
    const double until = Now() + timeout;
    while (!stop_) {
      if (pointer_elem_ && pointer_.IsLive(pointer_elem_)) return pointer_elem_;
      pointer_elem_ = pointer_.Find();
      if (pointer_elem_) return pointer_elem_;
      if (Now() > until) return 0;
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    return 0;
  }

  // Sleeps in small steps, latching left-click presses so a short click
  // during a scripted press is not lost.
  void Sleep(int ms) {
    const double until = Now() + ms / 1000.0;
    while (Now() < until) {
      PollClicks();
      std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
  }

  void PollClicks() {
    const bool lmb = Held(rex::ui::VirtualKey::kLButton);
    if (lmb && !click_poll_was_) click_latched_ = true;
    click_poll_was_ = lmb;
  }

  // One press of `button`, long enough for the game to see both edges.
  void Press(uint16_t button) {
    rex::input::mnk::SetExtraButtons(button);
    Sleep(kHoldMs);
    rex::input::mnk::SetExtraButtons(0);
    Sleep(kHoldMs);
  }

  bool MoveTo(float x, float y) {
    const uint32_t p = LivePointer(0.5);
    if (!p || !pointer_.CenterAt(p, x, y)) return false;
    Sleep(kHoldMs);
    return true;
  }

  // Panel that holds the pointer (the inventory/chest window).
  bool PanelRect(float& x, float& y, float& w, float& h) {
    const uint32_t p = LivePointer(0.5);
    const uint32_t panel = p ? pointer_.Parent(p) : 0;
    return panel && pointer_.Absolute(panel, x, y) && pointer_.Size(panel, w, h);
  }

  // Centre of hotbar slot `slot` (0-8) on the open screen.
  bool HotbarSlotCenter(int slot, float& x, float& y) {
    const uint32_t p = LivePointer(0.5);
    if (!p) return false;
    uint32_t row = 0;
    for (uint32_t root = pointer_.Parent(p); root && !row; root = pointer_.Parent(root)) {
      row = pointer_.FindNamed(root, u"UseRow");
    }
    float rx, ry, rw, rh;
    if (!row || !pointer_.Absolute(row, rx, ry) || !pointer_.Size(row, rw, rh)) return false;
    const float step = rw / 9.0f;
    x = rx + step * (float(slot) + 0.5f);
    y = ry + kPointerHalf;
    return true;
  }

  // 1-9 over a slot: swap it with that hotbar slot (pick up, place, put back).
  void SwapWithHotbar(int slot) {
    float hx, hy, tx, ty;
    const uint32_t p = LivePointer(0.2);
    if (!p || !pointer_.CenterOf(p, hx, hy) || !HotbarSlotCenter(slot, tx, ty)) return;
    if (std::abs(hx - tx) < 18.0f && std::abs(hy - ty) < 18.0f) return;  // already there
    REXLOG_INFO("mc360: swap with hotbar {}", slot + 1);
    using namespace rex::input;
    Press(X_INPUT_GAMEPAD_A);
    if (!MoveTo(tx, ty)) return;
    Press(X_INPUT_GAMEPAD_A);
    if (!MoveTo(hx, hy)) return;
    Press(X_INPUT_GAMEPAD_A);
  }

  // Q over a slot drops one item, Ctrl+Q the whole stack: pick the stack up,
  // drop outside the window (X = one, A = all), put the rest back.
  void DropFromSlot(bool whole_stack) {
    float hx, hy, px, py, pw, ph;
    const uint32_t p = LivePointer(0.2);
    if (!p || !pointer_.CenterOf(p, hx, hy) || !PanelRect(px, py, pw, ph)) return;
    // Outside the window, on whichever side has room.
    const float ox = px > 120.0f ? px - 60.0f : px + pw + 60.0f;
    const float oy = py + ph / 2.0f;
    REXLOG_INFO("mc360: drop {} from slot", whole_stack ? "stack" : "one");
    using namespace rex::input;
    Press(X_INPUT_GAMEPAD_A);
    if (!MoveTo(ox, oy)) return;
    Press(whole_stack ? X_INPUT_GAMEPAD_A : X_INPUT_GAMEPAD_X);
    if (!MoveTo(hx, hy)) return;
    if (!whole_stack) Press(X_INPUT_GAMEPAD_A);
  }

  // Ctrl+Q in the world: keep dropping until the held stack is gone.
  void DropHeldStack() {
    const uint32_t inv = inventory_.Get();
    uint32_t sel = 0;
    if (!inv || !memory_.Read32(inv + kInventorySelectedOffset, sel) || sel > 8) return;
    for (uint16_t vk : drop_keys_) rex::input::mnk::SetKeySuppressed(vk, true);
    const double until = Now() + 6.0;
    uint32_t count = SlotCount(memory_, inv, sel);
    REXLOG_INFO("mc360: drop held stack ({})", count);
    while (count && !stop_ && Now() < until) {
      rex::input::mnk::SetExtraButtons(rex::input::X_INPUT_GAMEPAD_B);
      // Hold until the game drops one, then release for the next press.
      const double press_until = Now() + 0.25;
      uint32_t now_count = count;
      while (now_count == count && Now() < press_until) {
        Sleep(5);
        now_count = SlotCount(memory_, inv, sel);
      }
      rex::input::mnk::SetExtraButtons(0);
      Sleep(kHoldMs / 2);
      if (now_count == count) break;  // the game did not drop: give up
      count = now_count;
    }
    // Keep the drop key quiet until it is let go.
    while (!stop_ && std::any_of(drop_keys_.begin(), drop_keys_.end(),
                                 [](uint16_t vk) { return rex::input::mnk::IsKeyDown(vk); })) {
      Sleep(10);
    }
    for (uint16_t vk : drop_keys_) rex::input::mnk::SetKeySuppressed(vk, false);
  }

  // Runs a combo with mouse following paused, then snaps back to the mouse.
  template <typename F>
  void RunCombo(F&& fn) {
    in_combo_ = true;
    rex::input::mnk::SetExtraButtons(0);
    fn();
    rex::input::mnk::SetExtraButtons(0);
    in_combo_ = false;
    last_mx_ = last_my_ = -1;
    // Swallow clicks that were held through the combo.
    lmb_was_ = Held(rex::ui::VirtualKey::kLButton);
    rmb_was_ = Held(rex::ui::VirtualKey::kRButton);
  }

  static bool CtrlHeld() { return Held(rex::ui::VirtualKey::kControl); }

  // TU9 sprints on a double tap of forward: with the sprint key held, let
  // go of forward for a moment and press it again.
  // TU9 sprints on a double tap of forward. Forward is already held, so
  // release-press twice: two fresh taps inside the game's double-tap window
  // (one release alone counts as a single tap and never sprints).
  void Sprint() {
    const std::vector<uint16_t> forward = BindKeys(REXCVAR_GET(keybind_lstick_up));
    constexpr int kTapMs = 60;
    for (int tap = 0; tap < 2; ++tap) {
      for (uint16_t vk : forward) rex::input::mnk::SetKeySuppressed(vk, true);
      Sleep(kTapMs);
      for (uint16_t vk : forward) rex::input::mnk::SetKeySuppressed(vk, false);
      Sleep(kTapMs);
    }
    REXLOG_INFO("mc360: sprint");
  }

  static bool AnyHeld(const std::vector<uint16_t>& keys) {
    for (uint16_t vk : keys) {
      if (rex::input::mnk::IsKeyDown(vk)) return true;
    }
    return false;
  }

  // --- List menus: hover moves the focus there, click selects. -----------
  // Puts a slider where the mouse is: set the value one step short, then let
  // the game take the last step itself so it applies and saves the setting.
  void DragSlider(const MenuButton& b, float gx) {
    int32_t lo, hi, value, step;
    if (!buttons_.SliderRange(b.slider, lo, hi, value, step)) {
      SteerThumb(b, gx);
      return;
    }
    float f = (gx - b.track_x) / b.track_w;
    f = std::clamp(f, 0.0f, 1.0f);
    int32_t want = lo + int32_t(std::lround(f * float(hi - lo) / float(step))) * step;
    want = std::clamp(want, lo, hi);
    if (want == value) return;
    using namespace rex::input;
    if (want > lo) {
      buttons_.SetSliderValue(b.slider, want - step);
      Press(X_INPUT_GAMEPAD_DPAD_RIGHT);
    } else {
      buttons_.SetSliderValue(b.slider, want + step);
      Press(X_INPUT_GAMEPAD_DPAD_LEFT);
    }
  }

  // Thumb centre in guest x, or false if the slider has no readable thumb.
  bool ThumbCenter(const MenuButton& b, float& cx) const {
    uint32_t bx, thumb, ix, iw;
    if (!b.body || !memory_.Read32(b.body + kXuiX, bx) ||
        !memory_.Read32(b.body + kXuiFirstChild, thumb) || !thumb ||
        !memory_.Read32(thumb + kXuiX, ix) || !memory_.Read32(thumb + kXuiWidth, iw)) {
      return false;
    }
    cx = b.x + MenuPointer::AsFloat(bx) + MenuPointer::AsFloat(ix) + MenuPointer::AsFloat(iw) / 2;
    return std::isfinite(cx);
  }

  // Sliders whose value lives outside the XUI element (e.g. world Difficulty):
  // step with Left/Right until the thumb is as close to the pointer as it gets.
  void SteerThumb(const MenuButton& b, float gx) {
    using namespace rex::input;
    gx = std::clamp(gx, b.track_x, b.track_x + b.track_w);
    float cx;
    if (!ThumbCenter(b, cx)) return;
    for (int i = 0; i < 40; ++i) {
      const float dist = gx - cx;
      const bool right = dist > 0;
      Press(right ? X_INPUT_GAMEPAD_DPAD_RIGHT : X_INPUT_GAMEPAD_DPAD_LEFT);
      Sleep(50);
      float nx;
      if (!ThumbCenter(b, nx) || nx == cx) return;  // at an end, or not moving
      const float step = std::abs(nx - cx);
      if (std::abs(gx - nx) > std::abs(dist)) {
        // Overshot and got further away: undo the last step.
        Press(right ? X_INPUT_GAMEPAD_DPAD_LEFT : X_INPUT_GAMEPAD_DPAD_RIGHT);
        return;
      }
      cx = nx;
      if (std::abs(gx - cx) <= step / 2) return;
    }
  }

  // --- Touch in menus (Android) ---------------------------------------------
  // Inventory-style screens: tap = A at that spot (pick up / place), long
  // press = X (take half / place one), drag = A where the finger started and
  // A where it lifts (move a stack). Button lists: the touch acts as the mouse
  // (tap selects, sliders follow the finger).
  struct TouchEv {
    int action;
    uint32_t id;
    float x, y;
    uint32_t w, h;
  };

  void TouchSetMouse(float x, float y, uint32_t w, uint32_t h) {
    rex::input::mnk::DebugSetMousePosition(int32_t(x), int32_t(y), w, h);
  }
  void TouchLmb(bool down) {
    rex::input::mnk::DebugInjectKey("LMB", down);
  }

  bool TouchToGuest(float x, float y, float& gx, float& gy) const {
    return WindowToGuest(int32_t(x), int32_t(y), touch_w_, touch_h_, gx, gy);
  }

  // Pointer to (x, y) and one press of `button` there.
  void PointerPressAt(float x, float y, uint16_t button) {
    float gx, gy;
    if (!TouchToGuest(x, y, gx, gy) || !MoveTo(gx, gy)) return;
    Press(button);
  }

  void TouchTick(double now) {
    using namespace rex::input;
    std::vector<TouchEv> events;
    {
      std::lock_guard lock(touch_mutex_);
      events.swap(touch_events_);
    }
    for (const auto& ev : events) {
      if (ev.action == 0) {
        if (touch_id_ != kNoTouch || !(menu_active_ || list_active_ || craft_active_)) continue;
        touch_id_ = ev.id;
        touch_down_.store(true, std::memory_order_relaxed);
        touch_w_ = ev.w;
        touch_h_ = ev.h;
        touch_x0_ = touch_x_ = ev.x;
        touch_y0_ = touch_y_ = ev.y;
        touch_t0_ = now;
        touch_moved_ = touch_dragging_ = touch_long_ = false;
        touch_pointer_ = menu_active_;
        if (!touch_pointer_) {
          TouchSetMouse(ev.x, ev.y, ev.w, ev.h);
          TouchLmb(true);
          touch_lmb_ = true;
        }
        continue;
      }
      if (ev.id != touch_id_) continue;
      touch_x_ = ev.x;
      touch_y_ = ev.y;
      const float slop = 0.025f * float(std::max(touch_w_, touch_h_));
      if (std::hypot(ev.x - touch_x0_, ev.y - touch_y0_) > slop) touch_moved_ = true;
      if (ev.action == 1) {
        if (!touch_pointer_) {
          TouchSetMouse(ev.x, ev.y, touch_w_, touch_h_);
        } else if (touch_moved_ && !touch_long_) {
          if (!touch_dragging_) {
            touch_dragging_ = true;
            PointerPressAt(touch_x0_, touch_y0_, X_INPUT_GAMEPAD_A);  // pick up
          }
          float gx, gy;
          const uint32_t p = pointer_elem_ ? pointer_elem_ : LivePointer(0.1);
          if (p && TouchToGuest(ev.x, ev.y, gx, gy)) pointer_.CenterAt(p, gx, gy);
        }
        continue;
      }
      // Up or cancel.
      const bool cancel = ev.action == 3;
      if (!touch_pointer_) {
        TouchSetMouse(ev.x, ev.y, touch_w_, touch_h_);
        // Hold at least 100 ms so the menu code sees the click.
        touch_lmb_release_ = std::max(now, touch_t0_ + 0.10);
      } else if (!cancel && menu_active_) {
        if (touch_dragging_) {
          PointerPressAt(ev.x, ev.y, X_INPUT_GAMEPAD_A);  // put down
        } else if (!touch_long_) {
          PointerPressAt(ev.x, ev.y, X_INPUT_GAMEPAD_A);  // tap
        }
      }
      touch_id_ = kNoTouch;
      touch_down_.store(false, std::memory_order_relaxed);
    }
    // Long press on an inventory slot: X (take half / place one).
    if (touch_id_ != kNoTouch && touch_pointer_ && !touch_moved_ && !touch_long_ &&
        now - touch_t0_ > 0.45 && menu_active_) {
      touch_long_ = true;
      PointerPressAt(touch_x0_, touch_y0_, X_INPUT_GAMEPAD_X);
    }
    if (touch_lmb_ && touch_id_ == kNoTouch && now >= touch_lmb_release_) {
      TouchLmb(false);
      touch_lmb_ = false;
    }
  }

  // --- Crafting screen ------------------------------------------------------
  // TU9's crafting is its own scene: group tabs (LB/RB), a row of recipes with
  // a highlight on the selected one (Left/Right), the selected recipe's
  // variants above/below it (Up/Down), A crafts. Clicks (or taps) map to
  // those: a tab switches group, a recipe selects it, the selected recipe (or
  // the output box) crafts, a variant steps to it. Only the selected tab's
  // TabImage is visible.
  struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool Contains(float px, float py) const {
      return w > 0 && px >= x && px < x + w && py >= y && py < y + h;
    }
  };

  bool ElemVisible(uint32_t e) const {
    uint32_t v;
    return memory_.Read32(e + kXuiVisible, v) && (v & 1) && v < 0x10000;
  }

  // Visible element named `name` at most `depth` levels below `e`.
  uint32_t FindVisible(uint32_t e, const char16_t* name, int depth) const {
    if (!e || depth < 0) return 0;
    uint32_t child = 0;
    memory_.Read32(e + kXuiFirstChild, child);
    for (int i = 0; child && i < 256; ++i) {
      if (ElemVisible(child)) {
        if (pointer_.NameIs(child, name)) return child;
        if (uint32_t hit = FindVisible(child, name, depth - 1)) return hit;
      }
      if (!memory_.Read32(child + kXuiNext, child)) break;
    }
    return 0;
  }

  bool ElemRect(uint32_t e, Rect& r) const {
    return e && pointer_.Absolute(e, r.x, r.y) && pointer_.Size(e, r.w, r.h);
  }

  struct CraftState {
    int tab = -1;  // selected tab, 0-based
    Rect tabs[7];
    int selected = -1;  // selected recipe in the row
    Rect row[10];
    bool row_visible[10] = {};
    Rect highlight, output;
    Rect up, down;  // variant above / below the selected one (w = 0 if none)
  };

  bool ReadCraft(uint32_t panel, CraftState& st) const {
    const uint32_t tabs = pointer_.FindNamed(panel, u"Group_Tab_Images");
    const uint32_t group = pointer_.FindNamed(panel, u"SceneCraftScrollGroup");
    if (!tabs || !group) return false;
    char16_t name[24];
    auto make = [&name](const char* base, int n) {
      std::string s = std::string(base) + std::to_string(n);
      size_t i = 0;
      for (; i < s.size() && i < 23; ++i) name[i] = char16_t(s[i]);
      name[i] = 0;
      return name;
    };
    for (int k = 0; k < 7; ++k) {
      const uint32_t t = pointer_.FindNamed(tabs, make("TabImage", k + 1), 0);
      if (t && ElemRect(t, st.tabs[k]) && ElemVisible(t)) st.tab = k;
    }
    const uint32_t hl = pointer_.FindNamed(group, u"XuiHighlight", 0);
    if (!ElemRect(hl, st.highlight)) return false;
    const float hx = st.highlight.x + st.highlight.w / 2;
    const float hy = st.highlight.y + st.highlight.h / 2;
    for (int k = 0; k < 10; ++k) {
      const uint32_t e = pointer_.FindNamed(group, make("XuiHSlot", k), 0);
      if (!ElemRect(e, st.row[k])) continue;
      st.row_visible[k] = ElemVisible(e);
      // The highlight is in the selected recipe's column: on the row, or on
      // one of its variants above/below.
      // (Its row slot is hidden while the variant column shows.)
      if (st.selected < 0 && std::abs(st.row[k].x + st.row[k].w / 2 - hx) < 4) st.selected = k;
    }
    for (int k : {0, 2}) {
      const uint32_t e = pointer_.FindNamed(group, make("XuiVSlot", k), 0);
      Rect r;
      if (!e || !ElemVisible(e) || !ElemRect(e, r)) continue;
      if (std::abs(r.x + r.w / 2 - hx) > 4) continue;  // not in the selected column
      const float cy = r.y + r.h / 2;
      if (std::abs(cy - hy) < 4) continue;  // the highlighted one itself
      (cy < hy ? st.up : st.down) = r;
    }
    ElemRect(pointer_.FindNamed(panel, u"CraftingOutputRed"), st.output);
    return true;
  }

  void CraftTick(double now) {
    if (menu_active_ || list_active_) {
      if (craft_active_) LeaveCraft();
      return;
    }
    if (now - craft_scan_ < (craft_active_ ? 0.05 : 0.25)) return;
    craft_scan_ = now;
    const uint32_t root = buttons_.Root();
    const uint32_t panel = root ? FindVisible(root, u"XuiCraftingPanel", 4) : 0;
    CraftState st;
    if (!panel || !ReadCraft(panel, st)) {
      if (craft_active_) LeaveCraft();
      return;
    }
    if (!craft_active_) EnterCraft();

    using namespace rex::input;
    using rex::ui::VirtualKey;
    int32_t mx, my;
    uint32_t ww, wh;
    float gx = -1, gy = -1;
    const bool have_mouse = rex::input::mnk::GetMousePosition(mx, my, ww, wh) &&
                            WindowToGuest(mx, my, ww, wh, gx, gy);
    PollClicks();
    const bool clicked = click_latched_;
    click_latched_ = false;
    if (clicked) {
      REXLOG_INFO(
          "mc360: craft click {} at {:.0f},{:.0f} tab {} sel {} tab0 {:.0f},{:.0f} {:.0f}x{:.0f} "
          "row0 {:.0f},{:.0f} hl {:.0f},{:.0f}",
          have_mouse, gx, gy, st.tab, st.selected, st.tabs[0].x, st.tabs[0].y, st.tabs[0].w,
          st.tabs[0].h, st.row[0].x, st.row[0].y, st.highlight.x, st.highlight.y);
    }
    if (clicked && have_mouse) {
      craft_target_tab_ = -1;
      craft_target_slot_ = -1;
      for (int k = 0; k < 7; ++k) {
        if (st.tabs[k].Contains(gx, gy)) craft_target_tab_ = k;
      }
      for (int k = 0; k < 10; ++k) {
        if (st.row_visible[k] && st.row[k].Contains(gx, gy)) craft_target_slot_ = k;
      }
      if (craft_target_tab_ < 0) {
        if (st.up.Contains(gx, gy)) {
          Press(X_INPUT_GAMEPAD_DPAD_UP);
        } else if (st.down.Contains(gx, gy)) {
          Press(X_INPUT_GAMEPAD_DPAD_DOWN);
        } else if (st.highlight.Contains(gx, gy) || st.output.Contains(gx, gy)) {
          craft_target_slot_ = -1;
          Press(X_INPUT_GAMEPAD_A);  // craft
        }
      }
      craft_target_until_ = now + 2.0;
    }
    if (now > craft_target_until_) craft_target_tab_ = craft_target_slot_ = -1;
    // One step per tick toward the clicked tab or recipe.
    if (craft_target_tab_ >= 0 && st.tab >= 0) {
      if (st.tab == craft_target_tab_) {
        craft_target_tab_ = -1;
      } else {
        Press(craft_target_tab_ > st.tab ? X_INPUT_GAMEPAD_RIGHT_SHOULDER
                                         : X_INPUT_GAMEPAD_LEFT_SHOULDER);
      }
    } else if (craft_target_slot_ >= 0 && st.selected >= 0) {
      if (st.selected == craft_target_slot_) {
        craft_target_slot_ = -1;
      } else {
        Press(craft_target_slot_ > st.selected ? X_INPUT_GAMEPAD_DPAD_RIGHT
                                               : X_INPUT_GAMEPAD_DPAD_LEFT);
      }
    }
    const bool esc = Held(VirtualKey::kEscape);
    if (esc && !craft_esc_was_) Press(X_INPUT_GAMEPAD_B);
    craft_esc_was_ = esc;
  }

  void SetCraftKeysSuppressed(bool on) {
    using rex::ui::VirtualKey;
    for (VirtualKey vk : {VirtualKey::kLButton, VirtualKey::kRButton, VirtualKey::kEscape}) {
      rex::input::mnk::SetKeySuppressed(static_cast<uint16_t>(vk), on);
    }
  }

  void EnterCraft() {
    REXLOG_INFO("mc360: crafting mode on");
    craft_active_ = true;
    SetCraftKeysSuppressed(true);
    rex::input::mnk::SetMouseLookActive(false);
    rex::input::mnk::SetHostCursorHidden(false);
    click_poll_was_ = Held(rex::ui::VirtualKey::kLButton);
    click_latched_ = false;
    craft_esc_was_ = true;
    craft_target_tab_ = craft_target_slot_ = -1;
  }

  void LeaveCraft() {
    REXLOG_INFO("mc360: crafting mode off");
    craft_active_ = false;
    SetCraftKeysSuppressed(false);
    rex::input::mnk::SetExtraButtons(0);
    rex::input::mnk::SetMouseLookActive(true);
  }

  static constexpr uint16_t kWheelUpVk = 0x0A, kWheelDownVk = 0x0B;

  void SetListKeysSuppressed(bool on) {
    using rex::ui::VirtualKey;
    for (uint16_t vk : {uint16_t(VirtualKey::kLButton), uint16_t(VirtualKey::kRButton),
                        uint16_t(VirtualKey::kEscape), kWheelUpVk, kWheelDownVk}) {
      rex::input::mnk::SetKeySuppressed(vk, on);
    }
  }

  void EnterList() {
    REXLOG_INFO("mc360: list menu mode on");
    list_active_ = true;
    SetListKeysSuppressed(true);
    rex::input::mnk::SetMouseLookActive(false);
    rex::input::mnk::SetHostCursorHidden(false);
    int32_t mx, my;
    uint32_t ww, wh;
    rex::input::mnk::GetMousePosition(mx, my, ww, wh);
    last_mx_ = mx;
    last_my_ = my;
    click_poll_was_ = Held(rex::ui::VirtualKey::kLButton);
    click_latched_ = false;
    list_esc_was_ = true;
    list_target_ = 0;
    list_click_ = false;
  }

  void LeaveList() {
    REXLOG_INFO("mc360: list menu mode off");
    list_active_ = false;
    SetListKeysSuppressed(false);
    rex::input::mnk::SetExtraButtons(0);
    rex::input::mnk::SetMouseLookActive(true);
  }

  void ListTick(double now) {
    if (menu_active_) {
      if (list_active_) LeaveList();
      return;
    }
    // Look for a list menu a few times a second; more often while one is up.
    if (now - list_scan_ < (list_active_ ? 0.05 : 0.25)) return;
    list_scan_ = now;
    std::vector<MenuButton> buttons = buttons_.Collect();
    if (buttons.empty()) {
      if (list_active_) LeaveList();
      return;
    }
    if (!list_active_) EnterList();

    const MenuButton* focused = nullptr;
    const MenuButton* hovered = nullptr;
    int32_t mx, my;
    uint32_t ww, wh;
    float gx = -1, gy = -1;
    const bool have_mouse = rex::input::mnk::GetMousePosition(mx, my, ww, wh) &&
                            WindowToGuest(mx, my, ww, wh, gx, gy);
    const bool moved = mx != last_mx_ || my != last_my_;
    last_mx_ = mx;
    last_my_ = my;
    for (const auto& b : buttons) {
      if (b.focused) focused = &b;
      if (have_mouse && b.Contains(gx, gy)) hovered = &b;
    }

    using namespace rex::input;
    using rex::ui::VirtualKey;
    // Moving onto a button focuses it; clicking it selects it.
    if (hovered && moved) {
      list_target_ = hovered->elem;
      list_target_until_ = now + (touch_mode_ ? 6.0 : 1.5);
    }
    PollClicks();
    const bool clicked = click_latched_;
    click_latched_ = false;
    if (clicked && hovered) {
      list_target_ = hovered->elem;
      list_target_until_ = now + (touch_mode_ ? 6.0 : 1.5);
      list_click_ = true;
      list_drag_ = hovered->slider ? hovered->elem : 0;
      if (list_drag_) list_click_ = false;  // a slider takes the click as a value
      list_drag_pending_ = list_drag_ != 0;
    }
    // Sliders follow the mouse while the button is held on them (and a click
    // sets them), like Java's.
    // A click on a slider still applies once the focus gets there.
    if (!Held(VirtualKey::kLButton) && !clicked && !list_drag_pending_) list_drag_ = 0;
    if (!list_target_ && list_drag_pending_ && !(focused && focused->elem == list_drag_)) {
      list_drag_pending_ = false;  // gave up reaching it
    }
    if (list_drag_ && have_mouse && focused && focused->elem == list_drag_ && focused->slider &&
        focused->track_w > 0) {
      list_click_ = false;
      list_target_ = 0;
      list_drag_pending_ = false;
      DragSlider(*focused, gx);
    }
    // At a low frame rate the steps take longer: keep going for as long as the
    // focus is still moving, or a tap on a far item stops half way.
    const uint32_t focused_elem = focused ? focused->elem : 0;
    if (list_target_ && focused_elem != list_last_focus_) list_target_until_ = now + (touch_mode_ ? 6.0 : 1.5);
    list_last_focus_ = focused_elem;
    if (now > list_target_until_) {
      list_target_ = 0;
      list_click_ = false;
    }
    if (list_target_ && focused) {
      const MenuButton* target = nullptr;
      for (const auto& b : buttons) {
        if (b.elem == list_target_) target = &b;
      }
      if (!target) {
        list_target_ = 0;
        list_click_ = false;
      } else if (target == focused) {
        list_target_ = 0;
        if (list_click_) {
          list_click_ = false;
          Press(X_INPUT_GAMEPAD_A);
        }
      } else {
        // One D-pad step toward the target; the next tick checks the result.
        const float dy = (target->y + target->h / 2) - (focused->y + focused->h / 2);
        const float dx = (target->x + target->w / 2) - (focused->x + focused->w / 2);
        uint16_t step;
        if (std::abs(dy) > std::min(target->h, focused->h) / 2) {
          step = dy > 0 ? X_INPUT_GAMEPAD_DPAD_DOWN : X_INPUT_GAMEPAD_DPAD_UP;
        } else {
          step = dx > 0 ? X_INPUT_GAMEPAD_DPAD_RIGHT : X_INPUT_GAMEPAD_DPAD_LEFT;
        }
        Press(step);
      }
    }
    // Wheel scrolls, Esc goes back.
    for (int n = WheelSteps(true); n > 0; --n) Press(X_INPUT_GAMEPAD_DPAD_UP);
    for (int n = WheelSteps(false); n > 0; --n) Press(X_INPUT_GAMEPAD_DPAD_DOWN);
    const bool esc = Held(VirtualKey::kEscape);
    if (esc && !list_esc_was_) Press(X_INPUT_GAMEPAD_B);
    list_esc_was_ = esc;
  }

  // ---- Other screens -----------------------------------------------------
  // A screen the pointer and list modes do not cover (skin picker, ...):
  // stop mouse look so the cursor shows and the world stops turning behind
  // it; Esc goes back and a click selects, like in the other menus.
  void GenericTick(double now) {
    if (menu_active_ || list_active_ || craft_active_) {
      if (generic_active_) LeaveGeneric();
      return;
    }
    if (now >= generic_scan_) {
      generic_scan_ = now + 0.1;
      const bool open = buttons_.PlayerSceneOpen();
      if (open && !generic_active_) EnterGeneric();
      if (!open && generic_active_) LeaveGeneric();
    }
    if (!generic_active_) return;
    using rex::ui::VirtualKey;
    const bool esc = Held(VirtualKey::kEscape);
    if (esc && !generic_esc_was_) Press(rex::input::X_INPUT_GAMEPAD_B);
    generic_esc_was_ = esc;
    const bool click = Held(VirtualKey::kLButton);
    if (click && !generic_click_was_) Press(rex::input::X_INPUT_GAMEPAD_A);
    generic_click_was_ = click;
    // Wheel steps left/right (the skin picker's carousel), as in neoLegacy.
    // The carousel ignores a press while it is still sliding: space them.
    for (int n = WheelSteps(true); n > 0; --n) {
      Press(rex::input::X_INPUT_GAMEPAD_DPAD_LEFT);
      Sleep(kCarouselGapMs);
    }
    for (int n = WheelSteps(false); n > 0; --n) {
      Press(rex::input::X_INPUT_GAMEPAD_DPAD_RIGHT);
      Sleep(kCarouselGapMs);
    }
  }

  // Wheel notches since the last call (the driver counts every notch, so a
  // short one is not lost while a Press is still playing), at most 3.
  int WheelSteps(bool up) {
    uint32_t& seen = up ? wheel_seen_up_ : wheel_seen_down_;
    const uint32_t now = rex::input::mnk::WheelPresses(up);
    const uint32_t delta = now - seen;
    seen = now;
    if (delta > 1) REXLOG_INFO("mc360: wheel {} x{}", up ? "up" : "down", delta);
    return int(std::min<uint32_t>(delta, 3));
  }
  void SyncWheel() {
    wheel_seen_up_ = rex::input::mnk::WheelPresses(true);
    wheel_seen_down_ = rex::input::mnk::WheelPresses(false);
  }

  void EnterGeneric() {
    REXLOG_INFO("mc360: screen mode on");
    generic_active_ = true;
    for (auto vk : {rex::ui::VirtualKey::kEscape, rex::ui::VirtualKey::kLButton}) {
      rex::input::mnk::SetKeySuppressed(uint16_t(vk), true);
    }
    rex::input::mnk::SetKeySuppressed(kWheelUpVk, true);
    rex::input::mnk::SetKeySuppressed(kWheelDownVk, true);
    generic_esc_was_ = true;  // the Esc that opened it is not a "back"
    generic_click_was_ = Held(rex::ui::VirtualKey::kLButton);
    rex::input::mnk::SetMouseLookActive(false);
    rex::input::mnk::SetHostCursorHidden(false);
  }

  void LeaveGeneric() {
    REXLOG_INFO("mc360: screen mode off");
    generic_active_ = false;
    for (auto vk : {rex::ui::VirtualKey::kEscape, rex::ui::VirtualKey::kLButton}) {
      rex::input::mnk::SetKeySuppressed(uint16_t(vk), false);
    }
    rex::input::mnk::SetKeySuppressed(kWheelUpVk, false);
    rex::input::mnk::SetKeySuppressed(kWheelDownVk, false);
    // Handing over to another menu mode: keep what it set up (it entered
    // first; the key flags are not counted, so restore its set).
    if (menu_active_) {
      SetMenuKeysSuppressed(true);
      rex::input::mnk::SetMouseLookActive(false);
    } else if (list_active_) {
      SetListKeysSuppressed(true);
      rex::input::mnk::SetMouseLookActive(false);
    } else if (craft_active_) {
      SetCraftKeysSuppressed(true);
      rex::input::mnk::SetMouseLookActive(false);
    } else {
      rex::input::mnk::SetMouseLookActive(true);
    }
  }

  // ---- Mouse look -------------------------------------------------------
  // Like neoLegacy / Java: the mouse turns the camera by exactly how far it
  // moved, instead of pushing the right stick (whose dead zone and fixed
  // turn rate made it feel wrong). The local player (vtable 0x8214EA70) keeps
  // yaw/pitch in degrees at +0x1C0/+0x1C4 and last tick's at +0x1C8/+0x1CC;
  // Java's turn() moves both pairs so the change shows in the same frame.
  static constexpr uint32_t kLookPlayerVtable = 0x8214EA70;
  static constexpr uint32_t kLookYaw = 0x1C0, kLookPitch = 0x1C4;
  static constexpr uint32_t kLookYawOld = 0x1C8, kLookPitchOld = 0x1CC;
  static constexpr float kDegreesPerPixel = 0.15f;  // Java at default sensitivity

  static float AsF(uint32_t v) { float f; std::memcpy(&f, &v, 4); return f; }
  static uint32_t AsU(float f) { uint32_t v; std::memcpy(&v, &f, 4); return v; }

  bool LookPlayerValid(uint32_t p) const {
    uint32_t vt, pitch;
    if (!p || !memory_.Read32(p, vt) || vt != kLookPlayerVtable) return false;
    if (!memory_.Read32(p + kLookPitch, pitch)) return false;
    const float f = AsF(pitch);
    return std::isfinite(f) && f >= -90.5f && f <= 90.5f;
  }

  uint32_t FindLookPlayer() const {
    uint32_t found = 0;
    memory_.ForEachHeapRegion([&](uint32_t base, const uint8_t* host, uint32_t size) {
      if (found || base >= 0x80000000u) return;
      for (uint32_t off = 0; off + 4 <= size; off += 16) {
        const uint8_t* q = host + off;
        if (q[0] != 0x82 || q[1] != 0x14 || q[2] != 0xEA || q[3] != 0x70) continue;
        if (LookPlayerValid(base + off)) {
          found = base + off;
          return;
        }
      }
    });
    return found;
  }

  // Worker thread: keep the player's address current (worlds load and unload).
  void LookTick(double now) {
    const uint32_t p = look_player_.load(std::memory_order_relaxed);
    if (p && LookPlayerValid(p)) return;
    if (now < look_next_scan_) return;
    look_next_scan_ = now + (p ? 0.25 : 1.0);
    const uint32_t found = FindLookPlayer();
    if (found != p) {
      look_player_.store(found, std::memory_order_relaxed);
      if (found) REXLOG_INFO("mc360: mouse look on (player {:08X})", found);
    }
  }

  static bool MouseLookThunk(float dx, float dy, void* context) {
    return static_cast<JavaKeys*>(context)->MouseLook(dx, dy);
  }

  // Pad-poll thread (the game's own input read), so the turn lands in step
  // with the game's frame.
  bool MouseLook(float dx, float dy) {
    const uint32_t p = look_player_.load(std::memory_order_relaxed);
    if (!LookPlayerValid(p)) return false;
    if (dx == 0.0f && dy == 0.0f) return true;
    const float k = kDegreesPerPixel * float(REXCVAR_GET(mnk_sensitivity));
    uint32_t y, x, yo, xo;
    if (!memory_.Read32(p + kLookYaw, y) || !memory_.Read32(p + kLookPitch, x) ||
        !memory_.Read32(p + kLookYawOld, yo) || !memory_.Read32(p + kLookPitchOld, xo)) {
      return false;
    }
    const float yaw_step = dx * k;
    const float pitch = AsF(x);
    const float new_pitch = std::clamp(pitch + dy * k, -90.0f, 90.0f);
    const float pitch_step = new_pitch - pitch;
    memory_.Write32(p + kLookYaw, AsU(AsF(y) + yaw_step));
    memory_.Write32(p + kLookYawOld, AsU(AsF(yo) + yaw_step));
    memory_.Write32(p + kLookPitch, AsU(new_pitch));
    memory_.Write32(p + kLookPitchOld, AsU(AsF(xo) + pitch_step));
    return true;
  }

  void WorkerLoop() {
    bool was_held[9] = {};
    bool drop_was = false, sprint_was = false;
    while (!stop_) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      if (!REXCVAR_GET(mnk_mode)) {
        if (menu_active_) LeaveMenu();
        continue;
      }
      if (touch_mode_) TouchTick(Now());
      if (touch_mode_ && rex::kernel::xam::xeXamIsUIActive()) {
        // A system pop-up is open: press nothing. A step or click still pending
        // for the menu behind it would operate the pop-up's own buttons.
        list_target_ = 0;
        list_click_ = click_latched_ = false;
        list_drag_ = 0;
        list_drag_pending_ = false;
        craft_target_tab_ = craft_target_slot_ = -1;
        continue;
      }
      if (!touch_mode_) LookTick(Now());
      MenuTick(Now());
      ListTick(Now());
      CraftTick(Now());
      if (!touch_mode_) GenericTick(Now());
      // Outside the wheel-driven menus, notches belong to the binds.
      if (!list_active_ && !generic_active_) SyncWheel();
      in_menu_.store(menu_active_ || list_active_ || craft_active_ || generic_active_,
                     std::memory_order_relaxed);
      const std::string binds[9] = {
          REXCVAR_GET(keybind_hotbar_1), REXCVAR_GET(keybind_hotbar_2),
          REXCVAR_GET(keybind_hotbar_3), REXCVAR_GET(keybind_hotbar_4),
          REXCVAR_GET(keybind_hotbar_5), REXCVAR_GET(keybind_hotbar_6),
          REXCVAR_GET(keybind_hotbar_7), REXCVAR_GET(keybind_hotbar_8),
          REXCVAR_GET(keybind_hotbar_9)};
      for (int i = 0; i < 9; ++i) {
        const bool held = BindHeld(binds[i]);
        if (held && !was_held[i]) {
          if (menu_active_) {
            RunCombo([&] { SwapWithHotbar(i); });
          } else if (const uint32_t inv = inventory_.Get()) {
            memory_.Write32(inv + kInventorySelectedOffset, uint32_t(i));
          }
        }
        was_held[i] = held;
      }
      if (drop_keys_.empty()) drop_keys_ = BindKeys(REXCVAR_GET(keybind_b));
      const bool drop = AnyHeld(drop_keys_);
      if (drop && !drop_was) {
        if (menu_active_) {
          const bool whole = CtrlHeld();
          RunCombo([&] { DropFromSlot(whole); });
        } else if (CtrlHeld()) {
          RunCombo([&] { DropHeldStack(); });
        }
      }
      drop_was = drop;
      const bool sprint = !menu_active_ && BindHeld(REXCVAR_GET(keybind_sprint)) &&
                          BindHeld(REXCVAR_GET(keybind_lstick_up));
      if (sprint && !sprint_was) Sprint();
      sprint_was = sprint;
    }
  }

  GuestMemory memory_;
  std::atomic<uint32_t> look_player_{0};
  bool generic_active_ = false, generic_esc_was_ = false, generic_click_was_ = false;
  uint32_t wheel_seen_up_ = 0, wheel_seen_down_ = 0;
  double generic_scan_ = 0;
  double look_next_scan_ = 0;
  LocalInventory inventory_;
  MenuPointer pointer_;
  MenuButtons buttons_;
  bool list_active_ = false;
  double list_scan_ = 0, list_target_until_ = 0;
  uint32_t list_target_ = 0;
  uint32_t list_last_focus_ = 0;
  bool list_click_ = false, list_esc_was_ = false;
  uint32_t list_drag_ = 0;
  bool list_drag_pending_ = false;
  bool click_poll_was_ = false, click_latched_ = false;

  uint32_t pointer_elem_ = 0;
  bool menu_active_ = false;
  uint64_t scan_count_ = 0;
  double scan_seconds_ = 0;
  double lost_time_ = 0;
  uint16_t last_buttons_ = 0;
  double last_input_time_ = 0, last_scan_ = 0, last_validate_ = 0, close_until_ = 0;
  int32_t last_mx_ = -1, last_my_ = -1;
  bool lmb_was_ = false, rmb_was_ = false, close_was_ = false, lmb_quick_move_ = false;
  std::vector<uint16_t> inventory_keys_, drop_keys_;
  bool in_combo_ = false;
  // Crafting screen.
  bool craft_active_ = false, craft_esc_was_ = false;
  double craft_scan_ = 0, craft_target_until_ = 0;
  int craft_target_tab_ = -1, craft_target_slot_ = -1;
  // Touch (Android).
  const bool touch_mode_ = false;
  static constexpr uint32_t kNoTouch = 0xFFFFFFFFu;
  std::mutex touch_mutex_;
  std::vector<TouchEv> touch_events_;
  std::atomic<bool> in_menu_{false}, touch_down_{false};
  uint32_t touch_id_ = kNoTouch, touch_w_ = 0, touch_h_ = 0;
  float touch_x0_ = 0, touch_y0_ = 0, touch_x_ = 0, touch_y_ = 0;
  double touch_t0_ = 0, touch_lmb_release_ = 0;
  bool touch_moved_ = false, touch_dragging_ = false, touch_long_ = false;
  bool touch_pointer_ = false, touch_lmb_ = false;
  static constexpr int kHoldMs = 70;
  static constexpr int kCarouselGapMs = 200;
  std::thread worker_;
  std::atomic<bool> stop_{false};
};

}  // namespace mc360
