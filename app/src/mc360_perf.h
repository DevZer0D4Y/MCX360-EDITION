// mc360 - keeps the game's two critical threads fast enough (Android).
//
// Each frame goes through the game's main thread and the GPU thread, one
// waiting for the other. Both sleep for moments many times a frame, so Android
// sees them as light work: it moves them to the slowest cores and lowers the
// clocks, and frames come late on a chip that could do them easily. An app
// can't raise its threads' priority, but it can:
//   - keep them off the slowest group of cores, and
//   - tell the system how long a frame may take and how long it took
//     (performance hints, Android 13+), which sets the clocks to match.

#pragma once

#if defined(__ANDROID__)

#include <dirent.h>
#include <dlfcn.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DECLARE(bool, performance_hints);

namespace mc360::perf {

class FramePacer {
 public:
  // On the game's main thread, before each frame.
  void Frame() {
    if (!REXCVAR_GET(performance_hints)) return;
    const auto now = std::chrono::steady_clock::now();
    if (!gpu_thread_) {
      if (now < next_look_) return;
      next_look_ = now + std::chrono::seconds(1);
      gpu_thread_ = FindThread("GPU Commands");
      if (!gpu_thread_) return;
      Start();
      last_ = now;
      last_main_ = CpuTime(gettid());
      last_gpu_ = CpuTime(gpu_thread_);
      return;
    }
    if (!session_) return;
    const int64_t main = CpuTime(gettid()), gpu = CpuTime(gpu_thread_);
    const int64_t frame = std::chrono::duration_cast<std::chrono::nanoseconds>(now - last_).count();
    // On time: how much of the frame was work, so the clocks can come down
    // again. Late: the whole frame, waits included, as they are the problem.
    const int64_t work = std::max(main - last_main_, gpu - last_gpu_);
    last_ = now;
    last_main_ = main;
    last_gpu_ = gpu;
    if (frame > 250'000'000) return;  // loading, or the app was in the background
    const int64_t spent = frame > kTarget * 11 / 10 ? frame : std::min(work, kTarget);
    if (spent > 0) report_(session_, spent);
  }

 private:
  static constexpr int64_t kTarget = 16'666'667;

  void Start() {
    const int main = gettid();
    cpu_set_t fast;
    int count = 0;
    if (FastCores(fast, count)) {
      const bool ok = sched_setaffinity(main, sizeof(fast), &fast) == 0 &&
                      sched_setaffinity(gpu_thread_, sizeof(fast), &fast) == 0;
      REXLOG_INFO("performance: game and GPU threads on the {} faster cores: {}", count,
                  ok ? "yes" : "refused");
    }
    void* lib = dlopen("libandroid.so", RTLD_NOW);
    if (!lib) return;
    auto get = reinterpret_cast<void* (*)()>(dlsym(lib, "APerformanceHint_getManager"));
    auto create = reinterpret_cast<void* (*)(void*, const int32_t*, size_t, int64_t)>(
        dlsym(lib, "APerformanceHint_createSession"));
    report_ = reinterpret_cast<int (*)(void*, int64_t)>(
        dlsym(lib, "APerformanceHint_reportActualWorkDuration"));
    void* manager = get && create && report_ ? get() : nullptr;
    const int32_t threads[2] = {main, gpu_thread_};
    session_ = manager ? create(manager, threads, 2, kTarget) : nullptr;
    REXLOG_INFO("performance: hints {}", session_ ? "on" : "not supported here");
  }

  // Every core but those of the slowest group; false if all are alike or too
  // few would be left.
  static bool FastCores(cpu_set_t& set, int& count) {
    long capacity[CPU_SETSIZE] = {}, lowest = 0, highest = 0;
    const int cores = int(std::min(sysconf(_SC_NPROCESSORS_CONF), 64L));
    for (int i = 0; i < cores; ++i) {
      for (const char* what : {"cpu_capacity", "cpufreq/cpuinfo_max_freq"}) {
        char path[96];
        std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/%s", i, what);
        if (FILE* file = std::fopen(path, "r")) {
          if (std::fscanf(file, "%ld", &capacity[i]) != 1) capacity[i] = 0;
          std::fclose(file);
        }
        if (capacity[i] > 0) break;
      }
      if (capacity[i] <= 0) return false;
      lowest = i ? std::min(lowest, capacity[i]) : capacity[i];
      highest = std::max(highest, capacity[i]);
    }
    CPU_ZERO(&set);
    count = 0;
    for (int i = 0; i < cores; ++i) {
      if (capacity[i] > lowest) {
        CPU_SET(i, &set);
        ++count;
      }
    }
    return lowest * 4 < highest * 3 && count >= 3;
  }

  static int FindThread(const char* name) {
    int found = 0;
    if (DIR* dir = opendir("/proc/self/task")) {
      while (const dirent* entry = readdir(dir)) {
        char path[64], text[32] = {};
        std::snprintf(path, sizeof(path), "/proc/self/task/%.20s/comm", entry->d_name);
        if (FILE* file = std::fopen(path, "r")) {
          if (std::fgets(text, sizeof(text), file) && !std::strncmp(text, name, std::strlen(name))) {
            found = std::atoi(entry->d_name);
          }
          std::fclose(file);
        }
        if (found) break;
      }
      closedir(dir);
    }
    return found;
  }

  static int64_t CpuTime(int thread) {
    // The kernel's clock id for another thread of this process.
    const clockid_t clock = clockid_t((~unsigned(thread) << 3) | 6);
    timespec t{};
    return clock_gettime(clock, &t) == 0 ? t.tv_sec * 1'000'000'000LL + t.tv_nsec : 0;
  }

  int gpu_thread_ = 0;
  void* session_ = nullptr;
  int (*report_)(void*, int64_t) = nullptr;
  std::chrono::steady_clock::time_point next_look_{}, last_{};
  int64_t last_main_ = 0, last_gpu_ = 0;
};

}  // namespace mc360::perf

#endif  // __ANDROID__
