#pragma once

// EM_ASM mocks discard JS; where it matters, a named AFTERHOURS_WEB_SIM bridge plus a Node probe replaces them.
#ifndef AFTERHOURS_WEB_SIM
#define AFTERHOURS_WEB_SIM 1
#endif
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

extern "C" char *emscripten_get_callstack(void);
