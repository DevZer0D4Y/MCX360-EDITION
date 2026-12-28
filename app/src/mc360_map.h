// mc360 - terrain map for the second-screen panel.
//
// The world around the player, drawn like a held map. The game's own thread
// reads it, a few columns at a time, before each frame (see main.cpp), so the world can't change or unload while it is read.
//
// Game state read here (TU9, title 584111F7):
//   Player -0x2F4 level (the client's world, vtable 0x8214E98C)
//   Level +0x280 table of loaded chunks, +0x284 its side; index
//     ((x>>4) + side/2) * side + ((z>>4) + side/2)
//   LevelChunk +0x1A4 height map (z<<4 | x), one byte per column
//   sub_8267D298 (level, x, y, z) -> block id

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>

#include "generated/default/mc360_init.h"

#include "mc360_input.h"

namespace mc360::map {

constexpr int kSize = 128;      // columns shown, each way
constexpr int kReach = 56;      // how far from the player columns are read
constexpr uint32_t kLevelVtable = 0x8214E98C;
constexpr int32_t kPlayerLevelOffset = -0x2F4;

struct State {
  std::atomic<uint32_t> player{0};  // 0: no one is looking, nothing is read
  std::atomic<int> block_x{0}, block_z{0};
  std::atomic<int> origin_x{0}, origin_z{0};
  std::atomic<uint32_t> version{0};
  std::array<std::atomic<uint32_t>, kSize * kSize> argb{};  // 0 = not explored
  // Only the game's thread:
  std::array<uint8_t, kSize * kSize> height{};
  int row = 0;
  uint32_t level = 0;
  std::chrono::steady_clock::time_point next{};
};
inline State g_state;

// Minecraft's map colours, and the one each block shows. 0 = see-through: the
// block below shows.
constexpr uint32_t kColors[14] = {0,        0x7FB238, 0xF7E9A3, 0xA7A7A7, 0xFF0000,
                                  0xA0A0FF, 0xA7A7A7, 0x007C00, 0xFFFFFF, 0xA4A8B8,
                                  0xB76A2F, 0x707070, 0x4040FF, 0x685332};
constexpr int kWater = 12;

constexpr std::array<uint8_t, 256> MakeBlockColors() {
  constexpr uint8_t kPairs[][2] = {
      {1, 11},   {2, 1},    {3, 10},   {4, 11},   {5, 13},   {6, 7},    {7, 11},   {8, 12},
      {9, 12},   {10, 4},   {11, 4},   {12, 2},   {13, 2},   {14, 11},  {15, 11},  {16, 11},
      {17, 13},  {18, 7},   {19, 3},   {21, 11},  {22, 11},  {23, 11},  {24, 11},  {25, 13},
      {26, 3},   {29, 11},  {30, 3},   {31, 7},   {32, 7},   {33, 11},  {34, 11},  {35, 3},
      {37, 7},   {38, 7},   {39, 7},   {40, 7},   {41, 6},   {42, 6},   {43, 11},  {44, 11},
      {45, 11},  {46, 4},   {47, 13},  {48, 11},  {49, 11},  {52, 11},  {53, 13},  {54, 13},
      {56, 11},  {57, 6},   {58, 13},  {59, 7},   {60, 10},  {61, 11},  {62, 11},  {63, 13},
      {64, 13},  {67, 11},  {68, 13},  {70, 11},  {71, 6},   {72, 13},  {73, 11},  {74, 11},
      {78, 8},   {79, 5},   {80, 8},   {81, 7},   {82, 9},   {83, 7},   {84, 13},  {85, 13},
      {86, 7},   {87, 11},  {88, 2},   {91, 7},   {95, 13},  {96, 13},  {97, 9},   {98, 11},
      {99, 13},  {100, 13}, {101, 6},  {103, 7},  {104, 7},  {105, 7},  {106, 7},  {107, 13},
      {108, 11}, {109, 11}, {110, 1},  {111, 7},  {112, 11}, {113, 11}, {114, 11}, {115, 7},
      {116, 11}, {117, 6},  {118, 6},  {120, 11}, {121, 11}, {122, 7}};
  std::array<uint8_t, 256> table{};
  for (const auto& pair : kPairs) table[pair[0]] = pair[1];
  return table;
}
inline constexpr std::array<uint8_t, 256> kBlockColors = MakeBlockColors();

inline int FloorTo(int value, int step) {
  const int rest = value % step;
  return value - (rest < 0 ? rest + step : rest);
}

inline void Clear() {
  for (auto& pixel : g_state.argb) pixel.store(0, std::memory_order_relaxed);
  g_state.height.fill(0);
  g_state.row = 0;
  g_state.version.fetch_add(1, std::memory_order_release);
}

// One row of columns. On the game's thread only.
inline void ReadRow(const GuestMemory& memory, PPCContext& game_ctx, uint8_t* base) {
  State& s = g_state;
  const uint32_t player = s.player.load(std::memory_order_acquire);
  uint32_t vtable, level, chunks, side;
  if (!player || !memory.Read32(player, vtable) || vtable != kLocalPlayerVtable ||
      !memory.Read32(player + kPlayerLevelOffset, level) || !memory.Read32(level, vtable) ||
      vtable != kLevelVtable || !memory.Read32(level + 0x280, chunks) ||
      !memory.Read32(level + 0x284, side) || !side || side > 256) {
    return;
  }
  const int px = s.block_x.load(std::memory_order_relaxed);
  const int pz = s.block_z.load(std::memory_order_relaxed);
  // Scrolls by whole chunks, keeping what is already known.
  const int ox = FloorTo(px, 16) + 8 - kSize / 2, oz = FloorTo(pz, 16) + 8 - kSize / 2;
  const int old_x = s.origin_x.load(std::memory_order_relaxed);
  const int old_z = s.origin_z.load(std::memory_order_relaxed);
  if (level != s.level) {
    s.level = level;
    Clear();
    s.origin_x = ox;
    s.origin_z = oz;
  } else if (ox != old_x || oz != old_z) {
    static std::array<uint32_t, kSize * kSize> argb;
    static std::array<uint8_t, kSize * kSize> height;
    argb.fill(0);
    height.fill(0);
    for (int z = 0; z < kSize; ++z) {
      for (int x = 0; x < kSize; ++x) {
        const int from_x = x + ox - old_x, from_z = z + oz - old_z;
        if (from_x < 0 || from_z < 0 || from_x >= kSize || from_z >= kSize) continue;
        argb[z * kSize + x] = s.argb[from_z * kSize + from_x].load(std::memory_order_relaxed);
        height[z * kSize + x] = s.height[from_z * kSize + from_x];
      }
    }
    for (size_t i = 0; i < argb.size(); ++i) s.argb[i].store(argb[i], std::memory_order_relaxed);
    s.height = height;
    s.origin_x = ox;
    s.origin_z = oz;
    s.version.fetch_add(1, std::memory_order_release);
  }

  const int z = pz - kReach + s.row;
  if (++s.row > 2 * kReach) s.row = 0;
  const int mz = z - oz;
  if (mz < 0 || mz >= kSize) return;

  PPCContext ctx = game_ctx;
  auto block = [&](int x, int y) {
    ctx.r3.u64 = level;
    ctx.r4.s64 = x;
    ctx.r5.s64 = y;
    ctx.r6.s64 = z;
    sub_8267D298(ctx, base);
    return ctx.r3.u32 & 0xFF;
  };

  bool changed = false;
  int chunk_x = INT32_MIN;
  uint32_t heights = 0;
  for (int x = px - kReach; x <= px + kReach; ++x) {
    const int mx = x - ox;
    if (mx < 0 || mx >= kSize) continue;
    if ((x >> 4) != chunk_x) {
      chunk_x = x >> 4;
      heights = 0;
      const int half = int(side) / 2, cx = chunk_x + half, cz = (z >> 4) + half;
      uint32_t chunk;
      if (cx >= 0 && cz >= 0 && cx < int(side) && cz < int(side) &&
          memory.Read32(chunks + uint32_t(cx * int(side) + cz) * 4, chunk) && chunk &&
          !memory.Read32(chunk + 0x1A4, heights)) {
        heights = 0;
      }
    }
    uint32_t word;
    const uint32_t cell = heights + uint32_t((z & 15) << 4 | (x & 15));
    if (!heights || !memory.Read32(cell & ~3u, word)) continue;
    const int top = int(word >> (24 - 8 * (cell & 3)) & 0xFF);

    int y = std::min(top, 127), color = 0;
    // The height map is where the light stops: snow and plants stand on it.
    for (int steps = 0; y > 0 && steps < 12; --y, ++steps) {
      color = kBlockColors[block(x, y)];
      if (color) break;
    }
    if (!color) continue;
    int shade = 1;
    const size_t index = size_t(mz * kSize + mx);
    const double dither = (mx + mz) & 1;
    if (color == kWater) {
      int depth = 0;
      while (depth < 10 && y - 1 - depth > 0 &&
             kBlockColors[block(x, y - 1 - depth)] == kWater) {
        ++depth;
      }
      const double d = depth * 0.1 + dither * 0.2;
      shade = d < 0.5 ? 2 : d > 0.9 ? 0 : 1;
    } else {
      const int north = mz > 0 && s.height[index - kSize] ? s.height[index - kSize] : y;
      const double d = (y - north) + (dither - 0.5) * 0.4;
      shade = d > 0.6 ? 2 : d < -0.6 ? 0 : 1;
    }
    const uint32_t light = shade == 2 ? 255 : shade == 1 ? 220 : 180, c = kColors[color];
    const uint32_t argb = 0xFF000000u | ((c >> 16 & 255) * light / 255) << 16 |
                          ((c >> 8 & 255) * light / 255) << 8 | ((c & 255) * light / 255);
    s.height[index] = uint8_t(y);
    if (s.argb[index].exchange(argb, std::memory_order_relaxed) != argb) changed = true;
  }
  if (changed) s.version.fetch_add(1, std::memory_order_release);
}

inline std::atomic<const GuestMemory*> g_memory{nullptr};

// Before each frame, on the game's main thread.
inline void Poll(PPCContext& ctx, uint8_t* base) {
  if (!g_state.player.load(std::memory_order_relaxed)) return;
  const auto* memory = g_memory.load(std::memory_order_acquire);
  if (!memory) return;
  const auto now = std::chrono::steady_clock::now();
  if (now < g_state.next) return;
  g_state.next = now + std::chrono::milliseconds(12);
  ReadRow(*memory, ctx, base);
}

}  // namespace mc360::map
