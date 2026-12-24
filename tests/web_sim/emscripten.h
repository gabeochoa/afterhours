#pragma once
#ifndef EM_ASM
#define EM_ASM(...) ((void)0)
#endif
#ifndef EM_ASM_INT
#define EM_ASM_INT(...) 0
#endif
#ifndef EM_ASM_DOUBLE
#define EM_ASM_DOUBLE(...) 0.0
#endif
#ifndef EM_ASM_PTR
#define EM_ASM_PTR(...) 0
#endif

// The real <emscripten.h> shapes, values included. A mock easier than the
// platform is worse than no test: this header used to declare a
// no-argument emscripten_get_callstack() that Emscripten has never had,
// so the crash handler compiled here and nowhere on the web.
#define EM_LOG_CONSOLE 0
#define EM_LOG_WARN 1
#define EM_LOG_ERROR 2
#define EM_LOG_C_STACK 4
#define EM_LOG_JS_STACK 8
#define EM_LOG_DEMANGLE 16
#define EM_LOG_NO_PATHS 32
#define EM_LOG_FUNC_PARAMS 64
#define EM_LOG_NO_FUNC_PARAMS 128

extern "C" int emscripten_get_callstack(int flags, char *out, int maxbytes);
