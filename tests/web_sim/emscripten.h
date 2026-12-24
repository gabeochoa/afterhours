#pragma once

// Stand-in for <emscripten.h> in the simulated web builds. The EM_ASM
// macros below throw their JavaScript away, which is fine for code whose
// behaviour isn't the subject of a test and dangerous for code whose
// behaviour is: crash_handler's mock hid a call real Emscripten rejects.
// Where the JavaScript does matter, the header declares a named bridge
// function under AFTERHOURS_WEB_SIM instead, the test supplies a fake
// browser, and a Node probe runs the real EM_ASM body out of the header.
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
