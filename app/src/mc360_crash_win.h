// mc360 - last-chance crash report on Windows.
//
// A crash outside the guest's own exception handling ends the process with
// nothing in the log. This filter runs only when nothing else handled the
// exception: it logs the exception code, the faulting module and offset, and
// writes crash.dmp next to the logs so the crash can be traced.
#pragma once

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>

#include <rex/logging.h>

namespace mc360 {

inline std::wstring& CrashDumpPath() {
  static std::wstring path;
  return path;
}

// "module + 0xOFFSET" for a code address (resolve the exe's with its .map).
inline std::string Mc360ModuleOffset(const void* addr) {
  HMODULE module = nullptr;
  char name[MAX_PATH] = "?";
  if (addr && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                     GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 static_cast<LPCSTR>(addr), &module)) {
    GetModuleFileNameA(module, name, MAX_PATH);
  }
  const char* base = std::strrchr(name, '\\');
  char buf[MAX_PATH + 32];
  std::snprintf(buf, sizeof(buf), "%s+0x%llX", base ? base + 1 : name,
                (unsigned long long)(module ? uintptr_t(addr) - uintptr_t(module)
                                            : uintptr_t(addr)));
  return buf;
}

// MSVC C++ exception (E06D7363): its type names, and what() for a
// std::exception. Layout of the compiler's ThrowInfo (x64, image-relative).
inline void Mc360LogCxxException(const EXCEPTION_RECORD* rec) {
  if (rec->NumberParameters < 4) return;
  const uintptr_t object = uintptr_t(rec->ExceptionInformation[1]);
  const uintptr_t throw_info = uintptr_t(rec->ExceptionInformation[2]);
  const uintptr_t image = uintptr_t(rec->ExceptionInformation[3]);
  if (!throw_info || !image) return;
  const int32_t cta_rva = *reinterpret_cast<const int32_t*>(throw_info + 12);
  const uintptr_t cta = image + cta_rva;
  const int32_t count = *reinterpret_cast<const int32_t*>(cta);
  bool is_std = false;
  std::string types;
  for (int32_t i = 0; i < count && i < 8; ++i) {
    const uintptr_t ct = image + *reinterpret_cast<const int32_t*>(cta + 4 + 4 * i);
    const uintptr_t td = image + *reinterpret_cast<const int32_t*>(ct + 4);
    const char* type_name = reinterpret_cast<const char*>(td + 16);
    if (!types.empty()) types += ", ";
    types += type_name;
    if (std::strcmp(type_name, ".?AVexception@std@@") == 0) is_std = true;
  }
  REXLOG_CRITICAL("CRASH: C++ exception of type {}", types);
  if (is_std && object) {
    REXLOG_CRITICAL("CRASH: what(): {}",
                    reinterpret_cast<const std::exception*>(object)->what());
  }
}

inline LONG WINAPI Mc360CrashFilter(EXCEPTION_POINTERS* info) {
  const auto* rec = info ? info->ExceptionRecord : nullptr;
  const void* addr = rec ? rec->ExceptionAddress : nullptr;
  HMODULE module = nullptr;
  char module_name[MAX_PATH] = "?";
  if (addr && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                     GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 static_cast<LPCSTR>(addr), &module)) {
    GetModuleFileNameA(module, module_name, MAX_PATH);
  }
  const uintptr_t offset =
      module ? uintptr_t(addr) - uintptr_t(module) : uintptr_t(addr);
  REXLOG_CRITICAL("CRASH: exception {:08X} at {} + 0x{:X} (thread {})",
                  rec ? unsigned(rec->ExceptionCode) : 0u, module_name, offset,
                  GetCurrentThreadId());
  if (rec && rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
    REXLOG_CRITICAL("CRASH: {} of address 0x{:X}",
                    rec->ExceptionInformation[0] == 1 ? "write" : "read",
                    uintptr_t(rec->ExceptionInformation[1]));
  }
  if (rec && rec->ExceptionCode == 0xE06D7363) {
    Mc360LogCxxException(rec);
  }
  // Where it came from: this runs before any unwinding, so the throw (or
  // fault) site is still on the stack.
  {
    void* frames[40];
    const USHORT n = RtlCaptureStackBackTrace(0, 40, frames, nullptr);
    std::string trace;
    for (USHORT i = 0; i < n; ++i) {
      trace += "\n    " + Mc360ModuleOffset(frames[i]);
    }
    REXLOG_CRITICAL("CRASH: stack:{}", trace);
  }
  rex::FlushLogging();
  // The first crash is the cause; a second one while the process unwinds
  // must not overwrite its dump.
  static std::atomic<int> dump_count{0};
  const int dump_index = ++dump_count;
  std::wstring dump_path = CrashDumpPath();
  if (dump_index > 1 && !dump_path.empty()) {
    dump_path.replace(dump_path.size() - 4, 4, L"-" + std::to_wstring(dump_index) + L".dmp");
  }
  if (!dump_path.empty()) {
    HANDLE file = CreateFileW(dump_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
      MINIDUMP_EXCEPTION_INFORMATION mei{};
      mei.ThreadId = GetCurrentThreadId();
      mei.ExceptionPointers = info;
      mei.ClientPointers = FALSE;
      MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
                        MiniDumpWithThreadInfo, info ? &mei : nullptr, nullptr, nullptr);
      CloseHandle(file);
      REXLOG_CRITICAL("CRASH: dump written to {} in the logs folder",
                      std::filesystem::path(dump_path).filename().string());
      rex::FlushLogging();
    }
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

inline void InstallCrashReport(const std::filesystem::path& logs_dir) {
  std::error_code ec;
  std::filesystem::create_directories(logs_dir, ec);
  CrashDumpPath() = (logs_dir / "crash.dmp").wstring();
  SetUnhandledExceptionFilter(Mc360CrashFilter);
  REXLOG_INFO("Crash report on; exe base 0x{:X}", uintptr_t(GetModuleHandleW(nullptr)));
}

}  // namespace mc360
#endif
