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

// The real declarations, copied from Emscripten 7.0.3's
// emscripten/emscripten.h. This header used to declare a zero-argument
// emscripten_get_callstack that has not existed for years, which is how a
// crash handler no web build could compile stayed green here.
#define EM_LOG_C_STACK 8
#define EM_LOG_JS_STACK 16
#ifdef __cplusplus
extern "C" {
#endif
int emscripten_get_callstack(int flags, char *out, int maxbytes);
#ifdef __cplusplus
}
#endif
