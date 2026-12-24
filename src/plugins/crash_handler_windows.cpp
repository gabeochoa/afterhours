// The Windows half of crash_handler.h. Compile this one file on Windows and
// link dbghelp (MSVC gets it from the pragma below; MinGW/zig want -ldbghelp).
//
// Signals are not how Windows crashes: an access violation is a structured
// exception, so install also takes the unhandled-exception filter and walks
// the faulting CONTEXT with StackWalk64. abort and std::terminate arrive
// through the shared handlers and use CaptureStackBackTrace. Symbols are
// initialized at install, never in the handler; a frame with no symbol still
// reports its address, because an address plus the PDB is a stack and a
// missing line is not.

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <dbghelp.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "crash_handler.h"

#if defined(_MSC_VER)
#pragma comment(lib, "dbghelp.lib")
#endif

namespace afterhours::crash::detail {
namespace {

CONTEXT *fault_context = nullptr;
LPTOP_LEVEL_EXCEPTION_FILTER previous_filter = nullptr;
bool symbols_ready = false;

int collect_frames(void **frames, int capacity) {
  if (fault_context == nullptr)
    return static_cast<int>(
        CaptureStackBackTrace(0, static_cast<ULONG>(capacity), frames, nullptr));

  CONTEXT context = *fault_context;
  STACKFRAME64 frame{};
  DWORD machine = 0;
#if defined(_M_X64)
  machine = IMAGE_FILE_MACHINE_AMD64;
  frame.AddrPC.Offset = context.Rip;
  frame.AddrFrame.Offset = context.Rbp;
  frame.AddrStack.Offset = context.Rsp;
#elif defined(_M_ARM64)
  machine = IMAGE_FILE_MACHINE_ARM64;
  frame.AddrPC.Offset = context.Pc;
  frame.AddrFrame.Offset = context.Fp;
  frame.AddrStack.Offset = context.Sp;
#elif defined(_M_IX86)
  machine = IMAGE_FILE_MACHINE_I386;
  frame.AddrPC.Offset = context.Eip;
  frame.AddrFrame.Offset = context.Ebp;
  frame.AddrStack.Offset = context.Esp;
#else
  return static_cast<int>(
      CaptureStackBackTrace(0, static_cast<ULONG>(capacity), frames, nullptr));
#endif
  frame.AddrPC.Mode = AddrModeFlat;
  frame.AddrFrame.Mode = AddrModeFlat;
  frame.AddrStack.Mode = AddrModeFlat;

  HANDLE process = GetCurrentProcess();
  HANDLE thread = GetCurrentThread();
  int count = 0;
  while (count < capacity &&
         StackWalk64(machine, process, thread, &frame, &context, nullptr,
                     SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) {
    if (frame.AddrPC.Offset == 0)
      break;
    frames[count++] = reinterpret_cast<void *>(frame.AddrPC.Offset);
  }
  return count;
}

void emit(std::FILE *out, const char *line) {
  if (out)
    std::fprintf(out, "%s\n", line);
  else
    report_line(line);
}

LONG WINAPI on_unhandled(EXCEPTION_POINTERS *pointers) {
  if (pointers == nullptr || pointers->ExceptionRecord == nullptr)
    return EXCEPTION_CONTINUE_SEARCH;
  const DWORD code = pointers->ExceptionRecord->ExceptionCode;
  const char *name = "structured exception";
  switch (code) {
  case EXCEPTION_ACCESS_VIOLATION: name = "access violation"; break;
  case EXCEPTION_STACK_OVERFLOW: name = "stack overflow"; break;
  case EXCEPTION_ILLEGAL_INSTRUCTION: name = "illegal instruction"; break;
  case EXCEPTION_INT_DIVIDE_BY_ZERO: name = "integer divide by zero"; break;
  case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: name = "array bounds exceeded"; break;
  default: break;
  }
  char what[160];
  std::snprintf(what, sizeof(what), "%s (0x%08lx at %p)", name,
                static_cast<unsigned long>(code),
                pointers->ExceptionRecord->ExceptionAddress);
  fault_context = pointers->ContextRecord;
  report(what);
  fault_context = nullptr;
  return previous_filter ? previous_filter(pointers)
                         : EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

void windows_write_backtrace(std::FILE *out) {
  void *frames[64];
  const int count = collect_frames(frames, 64);
  if (count <= 0) {
    emit(out, "  stack trace unavailable (no frames)");
    return;
  }
  HANDLE process = GetCurrentProcess();
  const int first = fault_context ? 0 : 2;
  for (int i = first; i < count; ++i) {
    const DWORD64 address = reinterpret_cast<DWORD64>(frames[i]);
    char storage[sizeof(SYMBOL_INFO) + MAX_SYM_NAME] = {};
    auto *symbol = reinterpret_cast<SYMBOL_INFO *>(storage);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = MAX_SYM_NAME;
    DWORD64 displacement = 0;
    char line[1024];
    if (symbols_ready &&
        SymFromAddr(process, address, &displacement, symbol)) {
      IMAGEHLP_LINE64 source{};
      source.SizeOfStruct = sizeof(source);
      DWORD line_displacement = 0;
      if (SymGetLineFromAddr64(process, address, &line_displacement, &source))
        std::snprintf(line, sizeof(line), "  #%-2d %s +0x%llx (%s:%lu)",
                      i - first, symbol->Name,
                      static_cast<unsigned long long>(displacement),
                      source.FileName, static_cast<unsigned long>(source.LineNumber));
      else
        std::snprintf(line, sizeof(line), "  #%-2d %s +0x%llx", i - first,
                      symbol->Name,
                      static_cast<unsigned long long>(displacement));
    } else {
      std::snprintf(line, sizeof(line), "  #%-2d 0x%016llx", i - first,
                    static_cast<unsigned long long>(address));
    }
    emit(out, line);
  }
}

void windows_install() {
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
  symbols_ready =
      SymInitialize(GetCurrentProcess(), nullptr, TRUE) != FALSE;
  previous_filter = SetUnhandledExceptionFilter(on_unhandled);
}

void windows_uninstall() {
  SetUnhandledExceptionFilter(previous_filter);
  previous_filter = nullptr;
  if (symbols_ready)
    SymCleanup(GetCurrentProcess());
  symbols_ready = false;
  fault_context = nullptr;
}

} // namespace afterhours::crash::detail

#endif
