// mc360 - reading game memory that the game may free at any moment.
//
// The menu and HUD helpers read guest memory from their own thread. A page can
// be checked readable and then freed by the game before the read lands (world
// loading frees whole menu heaps); on Windows that read faults and ends the
// process. SafeCopy turns such a fault into "not readable".
#pragma once

#include <cstddef>
#include <cstring>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <csetjmp>
#include <mutex>

#include <rex/exception_handler.h>
#endif

namespace mc360 {

// Out of line so the fault happens inside a call made from the guarded region.
#if defined(_WIN32)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
inline void SafeCopyBytes(void* dst, const void* src, size_t n) {
  auto* d = static_cast<volatile unsigned char*>(dst);
  auto* s = static_cast<const volatile unsigned char*>(src);
  for (size_t i = 0; i < n; ++i) d[i] = s[i];
}

#if defined(_WIN32)

__declspec(noinline) inline bool SafeCopy(void* dst, const void* src, size_t n) {
  __try {
    SafeCopyBytes(dst, src, n);
    return true;
  } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
    return false;
  }
}

#else

inline sigjmp_buf*& SafeCopyJump() {
  static thread_local sigjmp_buf* jump = nullptr;
  return jump;
}

// Runs after the SDK's own handler has declined the fault (a real guest fault
// is never inside SafeCopy).
inline bool SafeCopyFaultHandler(rex::arch::Exception* ex, void*) {
  sigjmp_buf* jump = SafeCopyJump();
  if (!jump || ex->code() != rex::arch::Exception::Code::kAccessViolation) return false;
  SafeCopyJump() = nullptr;
  siglongjmp(*jump, 1);
}

inline bool SafeCopy(void* dst, const void* src, size_t n) {
  static std::once_flag installed;
  std::call_once(installed,
                 [] { rex::arch::ExceptionHandler::Install(SafeCopyFaultHandler, nullptr); });
  sigjmp_buf jump;
  if (sigsetjmp(jump, 1)) {
    SafeCopyJump() = nullptr;
    return false;
  }
  SafeCopyJump() = &jump;
  SafeCopyBytes(dst, src, n);
  SafeCopyJump() = nullptr;
  return true;
}

#endif

}  // namespace mc360
