#pragma once

// Windows unhandled exception crash logger writing peggle2_crash.log.
// Respects RECOMPLAUNCHER_DATA (falling back to exe directory) and flushes rex logging.

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include <rex/logging.h>

namespace peggle2 {

namespace detail {

inline std::atomic<bool> g_crash_filter_installed{false};
inline std::atomic<uint32_t> g_crash_entered{0};
inline std::atomic<const char*> g_crash_stage_ptr{nullptr};

inline void SetCrashStageSource(const std::atomic<const char*>* stage_ptr) noexcept {
  (void)stage_ptr;
}

inline const char* ExceptionCodeName(DWORD code) noexcept {
  switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:         return "EXCEPTION_ACCESS_VIOLATION";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case EXCEPTION_BREAKPOINT:               return "EXCEPTION_BREAKPOINT";
    case EXCEPTION_DATATYPE_MISALIGNMENT:    return "EXCEPTION_DATATYPE_MISALIGNMENT";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
    case EXCEPTION_FLT_INVALID_OPERATION:    return "EXCEPTION_FLT_INVALID_OPERATION";
    case EXCEPTION_ILLEGAL_INSTRUCTION:      return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case EXCEPTION_IN_PAGE_ERROR:            return "EXCEPTION_IN_PAGE_ERROR";
    case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case EXCEPTION_PRIV_INSTRUCTION:         return "EXCEPTION_PRIV_INSTRUCTION";
    case EXCEPTION_STACK_OVERFLOW:           return "EXCEPTION_STACK_OVERFLOW";
    case 0xE06D7363u:                        return "C++_EH_EXCEPTION";
    default:                                 return "UNKNOWN_EXCEPTION";
  }
}

inline void FormatModuleOffset(const void* addr, char* out, size_t out_cap) noexcept {
  if (!out || out_cap == 0) return;
  out[0] = '\0';
  HMODULE mod = nullptr;
  if (!addr || !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   static_cast<LPCSTR>(addr), &mod) ||
      !mod) {
    std::snprintf(out, out_cap, "0x%p (unknown module)", addr);
    return;
  }
  char mod_path[MAX_PATH] = {};
  const DWORD len = GetModuleFileNameA(mod, mod_path, MAX_PATH);
  const char* base_name = mod_path;
  if (len > 0) {
    for (DWORD i = len; i > 0; --i) {
      if (mod_path[i - 1] == '\\' || mod_path[i - 1] == '/') {
        base_name = &mod_path[i];
        break;
      }
    }
  } else {
    base_name = "<unnamed>";
  }
  const uintptr_t offset = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(mod);
  std::snprintf(out, out_cap, "%s+0x%llX (0x%p)", base_name,
                static_cast<unsigned long long>(offset), addr);
}

inline HANDLE OpenCrashLogFile() noexcept {
  wchar_t dir_buf[MAX_PATH] = {};
  DWORD dir_len = GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", dir_buf, MAX_PATH);
  if (dir_len > 0 && dir_len < MAX_PATH - 32) {
    CreateDirectoryW(dir_buf, nullptr);
  } else {
    dir_len = GetModuleFileNameW(nullptr, dir_buf, MAX_PATH);
    if (dir_len > 0 && dir_len < MAX_PATH) {
      while (dir_len > 0 && dir_buf[dir_len - 1] != L'\\' && dir_buf[dir_len - 1] != L'/') {
        --dir_len;
      }
      if (dir_len > 0) dir_buf[dir_len - 1] = L'\0';
    } else {
      dir_buf[0] = L'.';
      dir_buf[1] = L'\0';
    }
  }
  wchar_t file_path[MAX_PATH] = {};
  std::swprintf(file_path, MAX_PATH, L"%ls\\peggle2_crash.log", dir_buf);
  return CreateFileW(file_path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                     FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
}

inline void WriteAll(HANDLE h, const char* text, size_t len) noexcept {
  if (h == INVALID_HANDLE_VALUE || !text || len == 0) return;
  DWORD written = 0;
  WriteFile(h, text, static_cast<DWORD>(len), &written, nullptr);
}

inline LONG WINAPI Peggle2UnhandledExceptionFilter(EXCEPTION_POINTERS* ep) noexcept {
  // Flush buffered ReX log first so the events right before the fault reach disk.
  rex::FlushLogging();

  if (g_crash_entered.fetch_add(1, std::memory_order_acq_rel) > 0) {
    return EXCEPTION_EXECUTE_HANDLER;
  }

  const DWORD tid = GetCurrentThreadId();
  const EXCEPTION_RECORD* rec = ep ? ep->ExceptionRecord : nullptr;
  const DWORD code = rec ? rec->ExceptionCode : 0u;
  const void* fault_addr = rec ? rec->ExceptionAddress : nullptr;

  char mod_buf[320] = {};
  FormatModuleOffset(fault_addr, mod_buf, sizeof(mod_buf));

  SYSTEMTIME st{};
  GetLocalTime(&st);

  char buf[2048] = {};
  int pos = std::snprintf(
      buf, sizeof(buf),
      "=== PEGGLE 2 CRASH REPORT ===\r\n"
      "Time: %04u-%02u-%02u %02u:%02u:%02u.%03u\r\n"
      "ThreadId: %lu (0x%lX)\r\n"
      "ExceptionCode: 0x%08lX (%s)\r\n"
      "FaultAddress: %s\r\n"
      "GuestLastPC: 0x%08X  GuestLastLR: 0x%08X\r\n",
      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
      static_cast<unsigned long>(tid), static_cast<unsigned long>(tid),
      static_cast<unsigned long>(code), ExceptionCodeName(code),
      mod_buf,
      rex::GetThreadGuestPC(), rex::GetThreadGuestLR());
  if (pos < 0) pos = 0;

  if (rec && (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR) &&
      rec->NumberParameters >= 2 && pos < static_cast<int>(sizeof(buf))) {
    const ULONG_PTR op = rec->ExceptionInformation[0];
    const ULONG_PTR target = rec->ExceptionInformation[1];
    const char* op_name = (op == 0) ? "READ" : (op == 1 ? "WRITE" : (op == 8 ? "DEP" : "OP"));
    const int n = std::snprintf(buf + pos, sizeof(buf) - pos, "AccessViolation: %s at 0x%llX\r\n",
                                op_name, static_cast<unsigned long long>(target));
    if (n > 0) pos += n;
  }

  HANDLE hFile = OpenCrashLogFile();
  WriteAll(hFile, buf, static_cast<size_t>(pos));
  WriteAll(GetStdHandle(STD_ERROR_HANDLE), buf, static_cast<size_t>(pos));

  // Best-effort symbolicated backtrace (after header is safely on disk).
  void* frames[32] = {};
  const USHORT captured = CaptureStackBackTrace(0, 32, frames, nullptr);
  using SymInitFn = BOOL(WINAPI*)(HANDLE, PCSTR, BOOL);
  using SymFromAddrFn = BOOL(WINAPI*)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO);
  using SymSetOptionsFn = DWORD(WINAPI*)(DWORD);
  HMODULE dbghelp = LoadLibraryA("dbghelp.dll");
  SymFromAddrFn sym_from_addr = nullptr;
  bool syms_ok = false;
  if (dbghelp) {
    auto sym_opts = reinterpret_cast<SymSetOptionsFn>(GetProcAddress(dbghelp, "SymSetOptions"));
    auto sym_init = reinterpret_cast<SymInitFn>(GetProcAddress(dbghelp, "SymInitialize"));
    sym_from_addr = reinterpret_cast<SymFromAddrFn>(GetProcAddress(dbghelp, "SymFromAddr"));
    if (sym_opts) sym_opts(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    if (sym_init) syms_ok = (sym_init(GetCurrentProcess(), nullptr, TRUE) != FALSE);
  }

  const char* bt_hdr = "Backtrace:\r\n";
  WriteAll(hFile, bt_hdr, std::strlen(bt_hdr));
  for (USHORT i = 0; i < captured; ++i) {
    char frame_mod[320] = {};
    FormatModuleOffset(frames[i], frame_mod, sizeof(frame_mod));
    char sym_buf[sizeof(SYMBOL_INFO) + 256] = {};
    char line[700] = {};
    if (syms_ok && sym_from_addr) {
      auto* sym = reinterpret_cast<SYMBOL_INFO*>(sym_buf);
      sym->SizeOfStruct = sizeof(SYMBOL_INFO);
      sym->MaxNameLen = 255;
      DWORD64 disp = 0;
      if (sym_from_addr(GetCurrentProcess(), reinterpret_cast<DWORD64>(frames[i]), &disp, sym)) {
        const int n = std::snprintf(line, sizeof(line), "  [%02u] %s+0x%llX | %s\r\n",
                                    static_cast<unsigned>(i), sym->Name,
                                    static_cast<unsigned long long>(disp), frame_mod);
        if (n > 0) WriteAll(hFile, line, static_cast<size_t>(n));
        continue;
      }
    }
    const int n = std::snprintf(line, sizeof(line), "  [%02u] %s\r\n",
                                static_cast<unsigned>(i), frame_mod);
    if (n > 0) WriteAll(hFile, line, static_cast<size_t>(n));
  }

  if (hFile != INVALID_HANDLE_VALUE) {
    FlushFileBuffers(hFile);
    CloseHandle(hFile);
  }
  rex::FlushLogging();
  return EXCEPTION_EXECUTE_HANDLER;
}

inline LPTOP_LEVEL_EXCEPTION_FILTER& SavedPrevFilter() noexcept {
  static LPTOP_LEVEL_EXCEPTION_FILTER prev = nullptr;
  return prev;
}

struct AutoInstallCrashLogger {
  AutoInstallCrashLogger() noexcept {
    if (!g_crash_filter_installed.exchange(true, std::memory_order_acq_rel)) {
      SavedPrevFilter() = SetUnhandledExceptionFilter(Peggle2UnhandledExceptionFilter);
    }
  }
};

inline AutoInstallCrashLogger g_auto_install_crash_logger;

}  // namespace detail

inline void InstallPeggle2CrashLogger() noexcept {
  LPTOP_LEVEL_EXCEPTION_FILTER cur = SetUnhandledExceptionFilter(detail::Peggle2UnhandledExceptionFilter);
  if (cur != detail::Peggle2UnhandledExceptionFilter && !detail::SavedPrevFilter()) {
    detail::SavedPrevFilter() = cur;
  }
  detail::g_crash_filter_installed.store(true, std::memory_order_release);
}

}  // namespace peggle2

#else

namespace peggle2 {
inline void InstallPeggle2CrashLogger() noexcept {}
}  // namespace peggle2

#endif
