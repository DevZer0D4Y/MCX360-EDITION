// mc360 - second-screen panel, Java side's bridge (Android).
//
// On a dual-screen handheld (AYN Thor) com.devz.mc360.BottomScreen draws a
// panel on the bottom display. It reads the game's state (mc360_panel.h) and
// presses buttons through the functions below. Buttons go through the
// runtime's app pad (rex/input/apppad), a virtual controller that merges into
// player 1 like a real pad.

#pragma once

#include <jni.h>

#include <memory>
#include <mutex>

#include <rex/input/apppad/app_pad_input_driver.h>

#include "mc360_panel.h"

namespace mc360::thor {

inline std::mutex g_mutex;
inline std::unique_ptr<panel::Bridge> g_bridge;

inline void Install(std::function<rex::Runtime*()> runtime) {
  std::lock_guard lock(g_mutex);
  g_bridge = std::make_unique<panel::Bridge>(std::move(runtime));
}

inline void Uninstall() {
  std::lock_guard lock(g_mutex);
  g_bridge.reset();
}

}  // namespace mc360::thor

// Called from com.devz.mc360.BottomScreen.
extern "C" {

JNIEXPORT void JNICALL Java_com_devz_mc360_BottomScreen_nativeToggle(JNIEnv*, jclass,
                                                                     jint button) {
  std::lock_guard lock(mc360::thor::g_mutex);
  if (mc360::thor::g_bridge) {
    mc360::thor::g_bridge->Toggle(
        button, [](uint16_t buttons) { rex::input::apppad::Pulse(buttons, 120); });
  }
}

JNIEXPORT void JNICALL Java_com_devz_mc360_BottomScreen_nativeSelect(JNIEnv*, jclass, jint slot) {
  std::lock_guard lock(mc360::thor::g_mutex);
  if (mc360::thor::g_bridge) mc360::thor::g_bridge->Select(slot);
}

JNIEXPORT jboolean JNICALL Java_com_devz_mc360_BottomScreen_nativeSnapshot(JNIEnv* env, jclass,
                                                                           jfloatArray out) {
  using mc360::panel::Bridge;
  if (!out || env->GetArrayLength(out) < Bridge::kSnapshotSize) return JNI_FALSE;
  float values[Bridge::kSnapshotSize] = {};
  {
    std::lock_guard lock(mc360::thor::g_mutex);
    if (!mc360::thor::g_bridge) return JNI_FALSE;
    mc360::thor::g_bridge->Snapshot(values);
  }
  env->SetFloatArrayRegion(out, 0, Bridge::kSnapshotSize, values);
  return values[Bridge::kValid] != 0.0f ? JNI_TRUE : JNI_FALSE;
}

// Fills the 128x128 map (ARGB, 0 = unexplored) and origin {x, z} if it changed
// since version; returns the current version.
JNIEXPORT jint JNICALL Java_com_devz_mc360_BottomScreen_nativeMap(JNIEnv* env, jclass, jint version,
                                                                  jintArray pixels,
                                                                  jintArray origin) {
  using namespace mc360::map;
  const jint now = jint(g_state.version.load(std::memory_order_acquire));
  if (now == version || !pixels || !origin || env->GetArrayLength(pixels) < kSize * kSize ||
      env->GetArrayLength(origin) < 2) {
    return now;
  }
  std::vector<jint> copy(kSize * kSize);
  for (size_t i = 0; i < copy.size(); ++i) {
    copy[i] = jint(g_state.argb[i].load(std::memory_order_relaxed));
  }
  const jint at[2] = {g_state.origin_x.load(), g_state.origin_z.load()};
  env->SetIntArrayRegion(pixels, 0, kSize * kSize, copy.data());
  env->SetIntArrayRegion(origin, 0, 2, at);
  return now;
}

// A file of the game, or null while the game isn't running yet.
JNIEXPORT jbyteArray JNICALL Java_com_devz_mc360_BottomScreen_nativeGameFile(JNIEnv* env, jclass,
                                                                             jstring path) {
  if (!path) return nullptr;
  const char* text = env->GetStringUTFChars(path, nullptr);
  std::vector<uint8_t> data;
  if (text) {
    std::lock_guard lock(mc360::thor::g_mutex);
    if (mc360::thor::g_bridge) data = mc360::thor::g_bridge->ReadGameFile(text);
    env->ReleaseStringUTFChars(path, text);
  }
  if (data.empty()) return nullptr;
  jbyteArray out = env->NewByteArray(jsize(data.size()));
  if (out) {
    env->SetByteArrayRegion(out, 0, jsize(data.size()),
                            reinterpret_cast<const jbyte*>(data.data()));
  }
  return out;
}

}  // extern "C"
