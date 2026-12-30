#pragma once

// Picks a plugin's platform file, so the plugin and its callers never ask which
// platform they're on. Put each platform's half in rumble_macos.h,
// rumble_windows.h, rumble_linux.h and rumble_emscripten.h, declare the same
// functions in each, and write:
//
//   #include AH_PLATFORM_FILE(rumble)
//
// For a platform this list doesn't know, build with -DAH_PLATFORM=_switch and
// put rumble_switch.h on the include path.
#ifndef AH_PLATFORM
#if defined(__EMSCRIPTEN__)
#define AH_PLATFORM _emscripten
#elif defined(_WIN32)
#define AH_PLATFORM _windows
#elif defined(__APPLE__)
#define AH_PLATFORM _macos
#else
#define AH_PLATFORM _linux
#endif
#endif

#define AH_PLATFORM_STRING(text) #text
#define AH_PLATFORM_PASTE(name, platform) AH_PLATFORM_STRING(name##platform.h)
#define AH_PLATFORM_EXPAND(name, platform) AH_PLATFORM_PASTE(name, platform)
#define AH_PLATFORM_FILE(name) AH_PLATFORM_EXPAND(name, AH_PLATFORM)
