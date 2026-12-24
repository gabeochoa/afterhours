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

// The real <emscripten.h> spelling. This used to declare a legacy 0-arg
// char* version, which is exactly why the web-sim test passed while a real
// emcc build of crash_handler.h did not compile (plant G1): a mock may fake
// behaviour, but it must not fake signatures. EM_LOG_C_STACK's value here
// only has to be a distinct flag bit for the simulation -- production code
// reads the real value from the real header and never sees this file.
#ifndef EM_LOG_C_STACK
#define EM_LOG_C_STACK 32
#endif

extern "C" int emscripten_get_callstack(int flags, char *out, int maxbytes);
