#pragma once

// Copy to afterhours_config.h; -DAFTER_HOURS_USER_CONFIG='"afterhours_config.h"' -I. No afterhours includes; one home per choice.

// Backend. Raylib is the default when none of these is defined.
// #define AFTER_HOURS_USE_RAYLIB
// #define AFTER_HOURS_USE_SOKOL
// #define AFTER_HOURS_USE_NONE
// #define AFTER_HOURS_USE_PSX

// Layout (changes Entity).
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

// Logging (replaced logger must be visible in library units).
// #define AFTER_HOURS_LEAN_LOGGING
// #define AFTER_HOURS_REPLACE_LOGGING
// #include "my_log.h"

// Own integer for custom logger/types.
// #define AFTER_HOURS_CONFIG_ID 1

// Host types (README: Host type macros).
// #include <cstdint>
// namespace game { struct Vec2 { float x; float y; }; }
// #define Vector2Type game::Vec2
