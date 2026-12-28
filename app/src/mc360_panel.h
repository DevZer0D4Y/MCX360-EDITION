// mc360 - what the second-screen panel shows: the player's state, the hotbar
// and (mc360_map.h) the terrain map. Also reads the game's textures for it.
//
// Game state read here (TU9, title 584111F7, see mc360_input.h):
//   Inventory +0x08 items, +0x10 armor, +0x18 selected slot, +0x1C its player
//   ItemInstance +0x10 count, +0x18 item id, +0x20 damage / variant
//   Player +0x20 food, +0x100 XP level, +0x108 XP progress (float),
//     +0x90/+0x98/+0xA0 position (doubles), -0x11C health, -0x2A8 yaw (float)

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/filesystem/vfs.h>
#include <rex/runtime.h>

#include "mc360_input.h"
#include "mc360_map.h"

namespace mc360::panel {

class Bridge {
 public:
  explicit Bridge(std::function<rex::Runtime*()> runtime)
      : runtime_(runtime), memory_(std::move(runtime)), inventory_(memory_) {
    map::g_memory.store(&memory_, std::memory_order_release);
  }
  ~Bridge() {
    stop_ = true;
    if (toggler_.joinable()) toggler_.join();
    map::g_state.player.store(0);
    map::g_memory.store(nullptr);
  }

  enum : int {
    kValid,
    kSelected,
    kSlots,  // 9 x (id, count, damage)
    kX = kSlots + 27,
    kY,
    kZ,
    kYaw,
    kHealth,
    kFood,
    kArmor,
    kLevel,
    kProgress,
    kSnapshotSize
  };

  void Snapshot(float* out) {
    std::fill(out, out + kSnapshotSize, 0.0f);
    if (!Read(out)) map::g_state.player.store(0, std::memory_order_release);
  }

  // A panel button: 0 inventory, 1 crafting, 2 pause. Opens its screen; closes
  // it if it is the one open; with another one open, closes that and opens its
  // own. (With a chest or the like open, it only closes that.) press gets
  // controller buttons to press for a moment.
  void Toggle(int button, std::function<void(uint16_t)> press) {
    if (button < 0 || button > 2 || toggling_.exchange(true)) return;
    if (toggler_.joinable()) toggler_.join();
    toggler_ = std::thread([this, button, press = std::move(press)] {
      using Screen = MenuButtons::Screen;
      static constexpr Screen kScreens[3] = {Screen::kInventory, Screen::kCrafting,
                                             Screen::kPause};
      static constexpr uint16_t kOpen[3] = {0x8000, 0x4000, 0x0010};  // Y, X, Start
      constexpr uint16_t kBack = 0x2000;                              // B
      const Screen before = menus_.OpenScreen();
      // B first dismisses a tutorial hint, or leaves a submenu: repeat it.
      Screen now = before;
      for (int tries = 0; now != Screen::kNone && tries < 6 && !stop_; ++tries) {
        press(kBack);
        for (int i = 0; i < 12 && !stop_; ++i) {
          std::this_thread::sleep_for(std::chrono::milliseconds(50));
          if ((now = menus_.OpenScreen()) == Screen::kNone) break;
        }
      }
      const bool open = before == Screen::kNone ||
                        (before != kScreens[button] && before != Screen::kOther);
      if (open && now == Screen::kNone && !stop_) {
        if (before != Screen::kNone) {
          std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        press(kOpen[button]);
        // Until it is up, so that a second tap closes it.
        for (int i = 0; i < 16 && !stop_ && menus_.OpenScreen() == Screen::kNone; ++i) {
          std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
      }
      toggling_ = false;
    });
  }

  int OpenScreen() { return int(menus_.OpenScreen()); }

  void Select(int slot) {
    if (slot < 0 || slot > 8) return;
    if (const uint32_t inv = inventory_.Get()) {
      memory_.Write32(inv + kInventorySelectedOffset, uint32_t(slot));
    }
  }

  // A file of the game (a folder or an ISO), e.g. "res\\1_2_2\\terrain.png".
  std::vector<uint8_t> ReadGameFile(const std::string& path) const {
    std::vector<uint8_t> data;
    auto* runtime = runtime_();
    auto* fs = runtime ? runtime->file_system() : nullptr;
    auto* entry = fs ? fs->ResolvePath("game:\\" + path) : nullptr;
    if (!entry || !entry->size() || entry->size() > 4u << 20) return data;
    rex::filesystem::File* file = nullptr;
    if (entry->Open(rex::filesystem::FileAccess::kGenericRead, &file) != 0 || !file) return data;
    data.resize(entry->size());
    size_t read = 0;
    if (file->ReadSync(std::span<uint8_t>(data), 0, &read) != 0) read = 0;
    data.resize(read);
    file->Destroy();
    return data;
  }

 private:
  bool Read(float* out) {
    // Finding the inventory scans the heaps: with no world loaded, retry
    // every 2 s rather than on every panel refresh.
    const auto now = std::chrono::steady_clock::now();
    if (!found_ && now < next_search_) return false;
    const uint32_t inv = inventory_.Get();
    found_ = inv != 0;
    if (!found_) next_search_ = now + std::chrono::seconds(2);
    uint32_t selected, items, player;
    if (!inv || !memory_.Read32(inv + kInventorySelectedOffset, selected) || selected > 8 ||
        !memory_.Read32(inv + kInventoryItemsOffset, items) ||
        !memory_.Read32(inv + kInventoryPlayerOffset, player)) {
      return false;
    }
    double position[3];
    for (int axis = 0; axis < 3; ++axis) {
      if (!ReadDouble(player + 0x90 + axis * 8, position[axis]) ||
          !std::isfinite(position[axis]) || std::abs(position[axis]) > 1.0e7) {
        return false;
      }
      out[kX + axis] = float(position[axis]);
    }
    out[kSelected] = float(selected);
    for (uint32_t slot = 0; slot < 9; ++slot) {
      uint32_t id, count, damage;
      if (!ReadItem(items + slot * 8, id, count, damage)) continue;
      out[kSlots + slot * 3] = float(id);
      out[kSlots + slot * 3 + 1] = float(count);
      out[kSlots + slot * 3 + 2] = float(damage);
    }
    uint32_t value;
    if (memory_.Read32(player - 0x2A8, value)) out[kYaw] = AsFloat(value);
    if (memory_.Read32(player - 0x11C, value)) out[kHealth] = float(std::min(value, 20u));
    if (memory_.Read32(player + 0x20, value)) out[kFood] = float(std::min(value, 20u));
    if (memory_.Read32(player + 0x100, value)) out[kLevel] = float(std::min(value, 9999u));
    if (memory_.Read32(player + 0x108, value)) {
      const float progress = AsFloat(value);
      out[kProgress] = progress > 0.0f && progress <= 1.0f ? progress : 0.0f;
    }
    out[kArmor] = float(Armor(inv));
    if (!std::isfinite(out[kYaw])) out[kYaw] = 0.0f;
    out[kValid] = 1.0f;

    map::g_state.block_x = int(std::floor(position[0]));
    map::g_state.block_z = int(std::floor(position[2]));
    map::g_state.player.store(player, std::memory_order_release);
    return true;
  }

  int Armor(uint32_t inv) const {
    // Ids 298-317: leather, chain, iron, diamond, gold x helmet to boots.
    static constexpr int kPoints[5][4] = {
        {1, 3, 2, 1}, {2, 5, 4, 1}, {2, 6, 5, 2}, {3, 8, 6, 3}, {2, 5, 3, 1}};
    uint32_t armor;
    if (!memory_.Read32(inv + 0x10, armor)) return 0;
    int total = 0;
    for (uint32_t slot = 0; slot < kInventoryArmorCount; ++slot) {
      uint32_t id, count, damage;
      if (ReadItem(armor + slot * 8, id, count, damage) && id >= 298 && id <= 317) {
        total += kPoints[(id - 298) / 4][(id - 298) % 4];
      }
    }
    return std::min(total, 20);
  }

  bool ReadItem(uint32_t slot, uint32_t& id, uint32_t& count, uint32_t& damage) const {
    uint32_t item;
    return memory_.Read32(slot, item) && item && memory_.Read32(item + kItemCountOffset, count) &&
           count && count <= 255 && memory_.Read32(item + 0x18, id) && id && id < 4096 &&
           memory_.Read32(item + 0x20, damage) && damage < 65536;
  }

  static float AsFloat(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
  }

  bool ReadDouble(uint32_t addr, double& out) const {
    uint32_t hi, lo;
    if (!memory_.Read32(addr, hi) || !memory_.Read32(addr + 4, lo)) return false;
    const uint64_t bits = uint64_t(hi) << 32 | lo;
    std::memcpy(&out, &bits, sizeof(out));
    return true;
  }

  std::function<rex::Runtime*()> runtime_;
  GuestMemory memory_;
  LocalInventory inventory_;
  MenuButtons menus_{memory_};
  std::thread toggler_;
  std::atomic<bool> toggling_{false}, stop_{false};
  bool found_ = false;
  std::chrono::steady_clock::time_point next_search_{};
};

}  // namespace mc360::panel
