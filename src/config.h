#pragma once

// Central afterhours build configuration.
//
// afterhours core headers include this FIRST, so config resolves consistently
// regardless of user include order. Override any value below with a build flag,
// e.g. -DAFTER_HOURS_MAX_COMPONENTS=256; the #ifndef guards let -D win.

// ---------------------------------------------------------------------------
// Tunable values (override via -D<name>=<value>)
// ---------------------------------------------------------------------------

// Max distinct tag ids an entity can carry.
#ifndef AFTER_HOURS_MAX_ENTITY_TAGS
#define AFTER_HOURS_MAX_ENTITY_TAGS 64
#endif

// Max distinct component types.
#ifndef AFTER_HOURS_MAX_COMPONENTS
#define AFTER_HOURS_MAX_COMPONENTS 256
#endif

// Sprite atlas geometry (texture_manager).
#ifndef AFTERHOURS_SPRITE_SIZE_PX
#define AFTERHOURS_SPRITE_SIZE_PX 32
#endif
#ifndef AFTERHOURS_SPRITE_SHEET_NUM_SPRITES_WIDE
#define AFTERHOURS_SPRITE_SHEET_NUM_SPRITES_WIDE 32
#endif

// ---------------------------------------------------------------------------
// Feature toggles (define via -D<name> to enable; checked in place across the
// codebase). Listed here as the central reference:
//   AFTER_HOURS_USE_RAYLIB            select raylib backend
//   AFTER_HOURS_USE_SOKOL            select sokol backend, API picked by platform
//   AFTER_HOURS_USE_METAL            legacy alias for USE_SOKOL (sokol family)
//   AFTER_HOURS_USE_VULKAN           sokol family + force the Vulkan API
//   AFTER_HOURS_USE_NONE             select none backend (records draw calls)
//   AFTER_HOURS_USE_PSX              select psx validation backend
//   AFTER_HOURS_LEGACY_RAYLIB_DEFAULT
//                                     migration opt-in: no backend macro
//                                     means raylib, as it did before #623
//   AFTER_HOURS_ENABLE_E2E_TESTING   e2e input injection + commands
//   AFTER_HOURS_UI_SINGLE_COLLECTION single UI entity collection
//   AFTERHOURS_SINGLE_RENDER_PASS    one render pass
//   AFTER_HOURS_DEBUG                debug tooling
//   AFTER_HOURS_ENABLE_RANDOM        seedable RandomEngine (see below)
// ---------------------------------------------------------------------------

// Derived: backend selection. Define your backend macro before including
// any afterhours header (or via -D); a late define is silently ignored.
// There is no default backend. The ECS core and other backend-free headers
// need no choice; a header that must pick an implementation (drawing, fonts,
// 3D drawing, graphics) includes backend_required.h and stops with an error
// naming the choices instead of guessing raylib for a unit that may link no
// graphics at all. A build that relied on the old raylib guess either adds
// AFTER_HOURS_USE_RAYLIB -- the spelling to keep -- or, while it is being
// migrated target by target, AFTER_HOURS_LEGACY_RAYLIB_DEFAULT. The opt-in
// is a build-system flag on purpose: the choice is still written down where
// the target is defined, and removing it later is one grep.
// To use sokol, define AFTER_HOURS_USE_SOKOL and the API is picked by
// platform (Metal on Apple, Vulkan on Windows, GLES3 on Emscripten).
// AFTER_HOURS_USE_METAL is a legacy alias for USE_SOKOL;
// AFTER_HOURS_USE_VULKAN forces the Vulkan API.
#if defined(AFTER_HOURS_USE_D3D11)
#error "AFTER_HOURS_USE_D3D11 is not implemented yet"
#endif
#if defined(AFTER_HOURS_USE_RAYLIB) &&                                          \
    (defined(AFTER_HOURS_USE_SOKOL) || defined(AFTER_HOURS_USE_METAL) ||       \
     defined(AFTER_HOURS_USE_VULKAN) || defined(AFTER_HOURS_USE_NONE) ||        \
     defined(AFTER_HOURS_USE_PSX))
#error "AFTER_HOURS_USE_RAYLIB is mutually exclusive with the sokol / none / psx backends"
#endif
#if defined(AFTER_HOURS_USE_NONE) &&                                           \
    (defined(AFTER_HOURS_USE_SOKOL) || defined(AFTER_HOURS_USE_METAL) ||       \
     defined(AFTER_HOURS_USE_VULKAN) || defined(AFTER_HOURS_USE_PSX))
#error "AFTER_HOURS_USE_NONE is mutually exclusive with the sokol / psx backends"
#endif
#if defined(AFTER_HOURS_USE_PSX) &&                                            \
    (defined(AFTER_HOURS_USE_SOKOL) || defined(AFTER_HOURS_USE_METAL) ||       \
     defined(AFTER_HOURS_USE_VULKAN))
#error "AFTER_HOURS_USE_PSX is mutually exclusive with the sokol backends"
#endif
#if defined(AFTER_HOURS_USE_VULKAN) && (defined(__APPLE__) || defined(__EMSCRIPTEN__))
#error "AFTER_HOURS_USE_VULKAN is not available on Apple / Emscripten"
#endif
// The legacy opt-in only fills an empty choice. Beside a real backend it is
// a contradiction worth naming, not a flag to quietly ignore: a target that
// grew a sokol define while the migration flag stayed in shared flags should
// hear about it from the compiler, in that target.
#if defined(AFTER_HOURS_LEGACY_RAYLIB_DEFAULT) &&                              \
    (defined(AFTER_HOURS_USE_SOKOL) || defined(AFTER_HOURS_USE_METAL) ||       \
     defined(AFTER_HOURS_USE_VULKAN) || defined(AFTER_HOURS_USE_NONE) ||        \
     defined(AFTER_HOURS_USE_PSX))
#error "AFTER_HOURS_LEGACY_RAYLIB_DEFAULT only fills an empty backend choice; this unit already selects a non-raylib backend, so drop the legacy flag here"
#endif
#if defined(AFTER_HOURS_LEGACY_RAYLIB_DEFAULT) &&                              \
    !defined(AFTER_HOURS_USE_RAYLIB)
#define AFTER_HOURS_USE_RAYLIB 1
#endif
// 1 when this unit selected a backend, 0 when it is backend-free so far.
// Backend-free is a real state, not a synonym for none: none records draw
// calls and has font and texture types of its own.
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_USE_SOKOL) ||       \
    defined(AFTER_HOURS_USE_METAL) || defined(AFTER_HOURS_USE_VULKAN) ||       \
    defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
#define AFTER_HOURS_HAS_BACKEND 1
#else
#define AFTER_HOURS_HAS_BACKEND 0
#endif
#if defined(AFTER_HOURS_USE_SOKOL) || defined(AFTER_HOURS_USE_METAL) ||       \
    defined(AFTER_HOURS_USE_VULKAN)
#define AFTER_HOURS_SOKOL 1
#endif

// Derived: sokol graphics API. An explicit SOKOL_* (-D) wins; otherwise it
// follows the platform. Generic sokol code checks AFTER_HOURS_SOKOL;
// API-specific code checks SOKOL_METAL / SOKOL_VULKAN / SOKOL_GLES3.
// SOKOL is defined only when a sokol backend is selected: sites check
// defined(), so never default it to 0.
#if defined(AFTER_HOURS_SOKOL) && !defined(SOKOL_METAL) &&                     \
    !defined(SOKOL_VULKAN) && !defined(SOKOL_GLES3) && !defined(SOKOL_D3D11) && \
    !defined(SOKOL_GLCORE)
#if defined(AFTER_HOURS_USE_VULKAN)
#define SOKOL_VULKAN 1
#elif defined(__APPLE__)
#define SOKOL_METAL 1
#elif defined(_WIN32)
#define SOKOL_VULKAN 1
#elif defined(__EMSCRIPTEN__)
#define SOKOL_GLES3 1
#else
#error "Sokol backend on this platform needs an explicit SOKOL_* API define (SOKOL_VULKAN / SOKOL_METAL / SOKOL_GLES3)"
#endif
#endif

// Derived: seedable random. RandomEngine + Library::get_random_match /
// EntityQuery::gen_random. Off by default (no <random> cost).
#if defined(AFTER_HOURS_ENABLE_RANDOM)
#define AFTER_HOURS_RANDOM_ENABLED 1
#else
#define AFTER_HOURS_RANDOM_ENABLED 0
#endif
