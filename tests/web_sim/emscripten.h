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

// Real Emscripten 7.0.3 declaration and values; a friendlier mock proves nothing.
#define EM_LOG_C_STACK 8
#define EM_LOG_JS_STACK 16

extern "C" int emscripten_get_callstack(int flags, char *out, int maxbytes);
