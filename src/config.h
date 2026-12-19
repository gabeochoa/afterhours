#pragma once

// Central afterhours build configuration.
//
// afterhours core headers include this FIRST, so config resolves consistently
// regardless of user include order. Override any value below with a build flag,
// e.g. -DAFTER_HOURS_MAX_COMPONENTS=256; the #ifndef guards let -D win.

// A game can keep every choice below in one file it owns, conventionally
// afterhours_config.h, and name it on the command line:
//
//   -DAFTER_HOURS_USER_CONFIG='"afterhours_config.h"' -I.
//
// It is included before anything else here, so it can also declare host
// types and a replaced logger, which no -D can express. Command line -D
// defines land before it, so keep one home per choice: a plain #define in
// the file for the same name is a macro redefinition. The file must not
// include an afterhours header. Nothing here looks for the file on its own:
// without the flag the build is exactly what it was before this existed.
// See tools/afterhours_config.example.h and docs/compiled_mode.md.
#ifdef AFTER_HOURS_USER_CONFIG
#include AFTER_HOURS_USER_CONFIG
#endif

// Compiled mode. AH_COMPILED (presence, like every other toggle here, so
// AH_COMPILED=0 still means compiled; drop the define to turn it off) says
// the non-template bodies live in a static library built from this source
// with this config, and headers only declare them. AFTER_HOURS_COMPILED is
// the same switch under the long name. Header-only is the default and stays
// supported.
//
// AH_DEF marks a definition in a *_impl.h. It is the only spelling a moved
// body needs: the public header declares the function plainly, includes its
// impl header at the bottom only when AH_COMPILED is absent, and a library
// translation unit includes the impl header in compiled mode.
#if defined(AH_COMPILED) || defined(AFTER_HOURS_COMPILED)
#ifndef AH_COMPILED
#define AH_COMPILED 1
#endif
#ifndef AFTER_HOURS_COMPILED
#define AFTER_HOURS_COMPILED 1
#endif
#define AH_DEF
#else
#define AH_DEF inline
#endif

// Part of the link-time config fingerprint (config_fingerprint.h). The
// library owns this one: bump it when a compiled declaration or layout
// changes in a way no config axis below can see, so a stale archive fails
// to link instead of being read through the new headers.
#define AFTER_HOURS_COMPILED_ABI_VERSION 1

// Also fingerprinted. Give a config with custom host types or a replaced
// logger its own integer, because the fingerprint sees type sizes and the
// logging mode, not the text of the headers that provided them.
#ifndef AFTER_HOURS_CONFIG_ID
#define AFTER_HOURS_CONFIG_ID 0
#endif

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
//   AFTER_HOURS_USE_RAYLIB            select raylib backend (the default)
//   AFTER_HOURS_USE_SOKOL            select sokol backend, API picked by platform
//   AFTER_HOURS_USE_METAL            legacy alias for USE_SOKOL (sokol family)
//   AFTER_HOURS_USE_VULKAN           sokol family + force the Vulkan API
//   AFTER_HOURS_USE_NONE             select none backend (records draw calls)
//   AFTER_HOURS_ENABLE_E2E_TESTING   e2e input injection + commands
//   AFTER_HOURS_UI_SINGLE_COLLECTION single UI entity collection
//   AFTERHOURS_SINGLE_RENDER_PASS    one render pass
//   AFTER_HOURS_DEBUG                debug tooling
//   AFTER_HOURS_ENABLE_RANDOM        seedable RandomEngine (see below)
//   AH_COMPILED                      bodies in the static library (see above)
// ---------------------------------------------------------------------------

// Derived: backend selection. Define your backend macro before including
// any afterhours header (or via -D); a late define is silently ignored.
// Default: raylib. To use sokol, define AFTER_HOURS_USE_SOKOL and the API
// is picked by platform (Metal on Apple, Vulkan on Windows, GLES3 on
// Emscripten). AFTER_HOURS_USE_METAL is a legacy alias for USE_SOKOL;
// AFTER_HOURS_USE_VULKAN forces the Vulkan API. AFTER_HOURS_USE_NONE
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
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) &&     \
    !defined(AFTER_HOURS_USE_METAL) && !defined(AFTER_HOURS_USE_VULKAN) &&     \
    !defined(AFTER_HOURS_USE_NONE) && !defined(AFTER_HOURS_USE_PSX)
#define AFTER_HOURS_USE_RAYLIB 1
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
