#pragma once

// Copy this to afterhours_config.h in your game, keep the lines that are
// yours, and name it on every command line that compiles afterhours,
// the library units included:
//
//   -DAFTER_HOURS_USER_CONFIG='"afterhours_config.h"' -I.
//
// The build glue does that for you from one variable. Without the flag
// afterhours never looks for this file, so a game that keeps its choices
// in -D flags and in-source defines is unchanged.
//
// Rules for the file:
//   * It is included before any afterhours header does anything, so it
//     must not include an afterhours header itself.
//   * It includes what it uses. Nothing has been included for it.
//   * One home per choice. A -D for the same name is a macro
//     redefinition, not an override.
//   * In compiled mode it is the config the archive was built with, and
//     the fingerprint holds every unit to it. See docs/compiled_mode.md.

// Backend. Raylib is the default when none of these is defined.
// #define AFTER_HOURS_USE_RAYLIB
// #define AFTER_HOURS_USE_SOKOL
// #define AFTER_HOURS_USE_NONE
// #define AFTER_HOURS_USE_PSX

// Layout. These change Entity, so they are the reason a prebuilt archive
// cannot be shared between games.
// #define AFTER_HOURS_MAX_COMPONENTS 192
// #define AFTER_HOURS_MAX_ENTITY_TAGS 64

// Features and bodies.
// #define AFTER_HOURS_ENABLE_E2E_TESTING
// #define AFTER_HOURS_ENABLE_MCP
// #define AFTER_HOURS_UI_SINGLE_COLLECTION
// #define AFTERHOURS_SINGLE_RENDER_PASS
// #define AFTER_HOURS_ENABLE_RANDOM
// #define AFTER_HOURS_DEBUG
// #define AFTERHOURS_ENABLE_PROFILING 1
// #define AFTERHOURS_FONT_ATLAS_SIZE 4096

// Logging. A replaced logger has to be visible inside the library units,
// which is the thing a command line could never do and this file can.
// #define AFTER_HOURS_LEAN_LOGGING
// #define AFTER_HOURS_REPLACE_LOGGING
// #include "my_log.h"

// Your own integer, if you replace the logger or hand afterhours your own
// types. The fingerprint sees sizes and modes, not header text.
// #define AFTER_HOURS_CONFIG_ID 1

// Host types. Define the type here, or include the header that does, then
// name it. The table of macros and the fields afterhours reads is in the
// README under "Host type macros".
//
// #include <cstdint>
// namespace game {
// struct Vec2 { float x; float y; };
// }
// #define Vector2Type game::Vec2
