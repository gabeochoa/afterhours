// Compile this one file with your game (afterhours.mm on a Mac). It holds what
// headers can't: each plugin's compiled half, JSON, and sokol. A new plugin or
// platform adds a line here, so no game's makefile has to change.

#if defined(_WIN32) && defined(AFTER_HOURS_USE_RAYLIB)
#include "graphics/platform/headless_gl_windows.cpp"
#endif

// Before anything else that reads the backend: on Windows it turns raylib off.
#include "plugins/files.cpp"

#include "../vendor/yyjson/yyjson.c"
#include "plugins/file_watcher.cpp"

#ifdef __OBJC__
#include "plugins/native_dialogs_macos.mm"
#else
#include "plugins/native_dialogs.cpp"
#endif

#ifdef AFTER_HOURS_SOKOL
#include "backends/sokol/impl.h"
#endif

#ifdef __APPLE__
// So a game passes no -framework flags. The linker drops the ones nothing uses,
// so NSWorkspace is named here to keep AppKit: reduced_motion.h and appearance.h
// only look their classes up at runtime.
#define AH_FRAMEWORK(name) ".linker_option \"-framework\", \"" name "\"\n"
__asm__(AH_FRAMEWORK("Cocoa") AH_FRAMEWORK("IOKit") AH_FRAMEWORK("OpenGL")
        AH_FRAMEWORK("CoreVideo") AH_FRAMEWORK("CoreAudio")
        AH_FRAMEWORK("AudioToolbox") AH_FRAMEWORK("Metal")
        AH_FRAMEWORK("MetalKit") AH_FRAMEWORK("QuartzCore")
        ".linker_option \"-lobjc\"\n"
        ".section __DATA,__ah_link,regular,no_dead_strip\n"
        ".p2align 3\n"
        ".quad _OBJC_CLASS_$_NSWorkspace\n"
        ".text\n");
#undef AH_FRAMEWORK
#endif
