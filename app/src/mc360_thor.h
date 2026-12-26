// mc360 - second-screen panel bridge (Android).
//
// On a dual-screen handheld (AYN Thor) the Java side shows a panel on the
// bottom display: hotbar, coordinates, a trail map and buttons. It reads game
// state and presses buttons through the JNI functions below. Buttons go
// through the runtime's app pad (rex/input/apppad), a virtual controller that
// merges into player 1 like a real pad.
//
// Game state read here (TU9, title 584111F7, see mc360_input.h):
//   Inventory +0x08 items, +0x18 selected slot, +0x1C owning player
//   ItemInstance +0x10 count, +0x18 item id
//   Player +0x90/+0x98/+0xA0 position x/y/z (doubles)

#pragma once

#include <jni.h>

#include <memory>
#include <mutex>

#include <rex/input/apppad/app_pad_input_driver.h>

#include "mc360_input.h"

namespace mc360::thor {

constexpr uint32_t kItemIdOffset = 0x18, kPlayerPosOffset = 0x90;

class Bridge {
 public:
  explicit Bridge(std::function<rex::Runtime*()> runtime)
      : memory_(std::move(runtime)), inventory_(memory_) {}

  // out: [valid, selected, id0, count0, ... id8, count8, x, y, z]
  void Snapshot(float* out) {
    std::fill(out, out + kSnapshotSize, 0.0f);
    // Finding the inventory scans the heaps: with no world loaded, retry
    // every 2 s rather than on every panel refresh.
    const auto now = std::chrono::steady_clock::now();
    if (!found_ && now < next_search_) return;
    const uint32_t inv = inventory_.Get();
    found_ = inv != 0;
    if (!found_) next_search_ = now + std::chrono::seconds(2);
    uint32_t selected, items, player;
    if (!inv || !memory_.Read32(inv + kInventorySelectedOffset, selected) || selected > 8 ||
        !memory_.Read32(inv + kInventoryItemsOffset, items) ||
        !memory_.Read32(inv + kInventoryPlayerOffset, player)) {
      return;
    }
    out[0] = 1.0f;
    out[1] = float(selected);
    for (uint32_t slot = 0; slot < 9; ++slot) {
      uint32_t item = 0, id = 0, count = 0;
      if (memory_.Read32(items + slot * 8, item) && item &&
          memory_.Read32(item + kItemCountOffset, count) && count && count <= 255 &&
          memory_.Read32(item + kItemIdOffset, id) && id && id < 4096) {
        out[2 + slot * 2] = float(id);
        out[3 + slot * 2] = float(count);
      }
    }
    for (int axis = 0; axis < 3; ++axis) {
      double value;
      if (ReadDouble(player + kPlayerPosOffset + axis * 8, value) && std::isfinite(value) &&
          std::abs(value) < 1.0e7) {
        out[20 + axis] = float(value);
      }
    }
  }

  void Select(int slot) {
    if (slot < 0 || slot > 8) return;
    if (const uint32_t inv = inventory_.Get()) {
      memory_.Write32(inv + kInventorySelectedOffset, uint32_t(slot));
    }
  }

  static constexpr int kSnapshotSize = 23;

 private:
  bool ReadDouble(uint32_t addr, double& out) const {
    uint32_t hi, lo;
    if (!memory_.Read32(addr, hi) || !memory_.Read32(addr + 4, lo)) return false;
    const uint64_t bits = uint64_t(hi) << 32 | lo;
    std::memcpy(&out, &bits, sizeof(out));
    return true;
  }

  GuestMemory memory_;
  LocalInventory inventory_;
  bool found_ = false;
  std::chrono::steady_clock::time_point next_search_{};
};

inline std::mutex g_mutex;
inline std::unique_ptr<Bridge> g_bridge;

inline void Install(std::function<rex::Runtime*()> runtime) {
  std::lock_guard lock(g_mutex);
  g_bridge = std::make_unique<Bridge>(std::move(runtime));
}

inline void Uninstall() {
  std::lock_guard lock(g_mutex);
  g_bridge.reset();
}

}  // namespace mc360::thor

// Called from com.devz.mc360.BottomScreen.
extern "C" {

JNIEXPORT void JNICALL Java_com_devz_mc360_BottomScreen_nativePress(JNIEnv*, jclass, jint buttons,
                                                                    jint ms) {
  rex::input::apppad::Pulse(uint16_t(buttons), uint32_t(ms));
}

JNIEXPORT void JNICALL Java_com_devz_mc360_BottomScreen_nativeHold(JNIEnv*, jclass,
                                                                   jint buttons) {
  rex::input::apppad::SetHeld(uint16_t(buttons));
}

JNIEXPORT void JNICALL Java_com_devz_mc360_BottomScreen_nativeTriggers(JNIEnv*, jclass, jint lt,
                                                                       jint rt) {
  rex::input::apppad::SetTriggers(uint8_t(lt), uint8_t(rt));
}

JNIEXPORT void JNICALL Java_com_devz_mc360_BottomScreen_nativeSelect(JNIEnv*, jclass, jint slot) {
  std::lock_guard lock(mc360::thor::g_mutex);
  if (mc360::thor::g_bridge) mc360::thor::g_bridge->Select(slot);
}

JNIEXPORT jboolean JNICALL Java_com_devz_mc360_BottomScreen_nativeSnapshot(JNIEnv* env, jclass,
                                                                           jfloatArray out) {
  if (!out || env->GetArrayLength(out) < mc360::thor::Bridge::kSnapshotSize) return JNI_FALSE;
  float values[mc360::thor::Bridge::kSnapshotSize] = {};
  {
    std::lock_guard lock(mc360::thor::g_mutex);
    if (!mc360::thor::g_bridge) return JNI_FALSE;
    mc360::thor::g_bridge->Snapshot(values);
  }
  env->SetFloatArrayRegion(out, 0, mc360::thor::Bridge::kSnapshotSize, values);
  return values[0] != 0.0f ? JNI_TRUE : JNI_FALSE;
}

}  // extern "C"
