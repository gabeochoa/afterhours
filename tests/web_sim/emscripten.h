#pragma once

// EM_ASM mocks discard JS; Node probes run real bodies where it matters.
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
