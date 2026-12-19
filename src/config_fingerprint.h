#pragma once

// The link-time config fingerprint for compiled mode.
//
// A static library built inside one game is only valid for that game's
// config: backend and component limits change layouts, host types sit
// inside components, E2E and profiling change bodies, and std::function
// and friends in public layouts mean the compiler and standard library
// have to match too. Nothing in a plain archive says any of that, so a
// stale or borrowed libafterhours.a would otherwise be read through the
// wrong headers and fail later, somewhere unrelated.
//
// So the library defines one sentinel whose type encodes the whole config,
// and every compiled-mode translation unit that sees the host types
// references the sentinel for its own config. A mismatch is one undefined
// symbol at link time, with every axis labelled in the demangled name:
//
//   afterhours::detail::AFTERHOURS_config_fingerprint__...(
//       afterhours::detail::config_fingerprint<
//           afterhours::detail::backend<8>,
//           afterhours::detail::max_components<192>, ...>*)
//
// To see the other side, demangle the same symbol in the archive:
// `nm -C libafterhours.a | grep config_fingerprint` (c++filt on ELF).
//
// Axes are template arguments rather than text pasted into a name, because
// sizeof a host type is not a preprocessor value and a limit need not be a
// plain literal. Add an axis here in the same change that adds a macro a
// compiled body or layout can see; docs/compiled_mode.md says how.
//
// Header-only mode pays nothing for this: the whole header is empty
// without AH_COMPILED.

#include "config.h"
#include "developer.h"
#include "core/system_timing.h"
#include "logging.h"

#ifdef AH_COMPILED

#include <bit>
#include <cstdint>

// Backend, with the sokol graphics API spelled out: Metal and GLES3 sokol
// do not share texture or drawing bodies.
#if defined(AFTER_HOURS_USE_RAYLIB)
#define AH_FP_BACKEND 1
#elif defined(AFTER_HOURS_SOKOL) && defined(SOKOL_METAL)
#define AH_FP_BACKEND 2
#elif defined(AFTER_HOURS_SOKOL) && defined(SOKOL_VULKAN)
#define AH_FP_BACKEND 3
#elif defined(AFTER_HOURS_SOKOL) && defined(SOKOL_GLES3)
#define AH_FP_BACKEND 4
#elif defined(AFTER_HOURS_SOKOL) && defined(SOKOL_GLCORE)
#define AH_FP_BACKEND 5
#elif defined(AFTER_HOURS_SOKOL) && defined(SOKOL_D3D11)
#define AH_FP_BACKEND 6
#elif defined(AFTER_HOURS_SOKOL)
#define AH_FP_BACKEND 7
#elif defined(AFTER_HOURS_USE_NONE)
#define AH_FP_BACKEND 8
#elif defined(AFTER_HOURS_USE_PSX)
#define AH_FP_BACKEND 9
#else
#define AH_FP_BACKEND 0
#endif

#ifdef AFTER_HOURS_ENTITY_ALLOC_DEBUG
#define AH_FP_ENTITY_ALLOC_DEBUG 1
#else
#define AH_FP_ENTITY_ALLOC_DEBUG 0
#endif

#ifdef SKIP_ENTITY_QUERY_MODIFICATIONS
#define AH_FP_SKIP_QUERY_MODIFICATIONS 1
#else
#define AH_FP_SKIP_QUERY_MODIFICATIONS 0
#endif

#ifdef AFTER_HOURS_UI_SINGLE_COLLECTION
#define AH_FP_SINGLE_COLLECTION 1
#else
#define AH_FP_SINGLE_COLLECTION 0
#endif

#ifdef AFTERHOURS_SINGLE_RENDER_PASS
#define AH_FP_SINGLE_RENDER_PASS 1
#else
#define AH_FP_SINGLE_RENDER_PASS 0
#endif

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#define AH_FP_E2E 1
#else
#define AH_FP_E2E 0
#endif

#ifdef AFTER_HOURS_ENABLE_MCP
#define AH_FP_MCP 1
#else
#define AH_FP_MCP 0
#endif

// A value, not a presence toggle: system_timing.h defaults it to 0.
#ifdef AFTERHOURS_ENABLE_PROFILING
#if AFTERHOURS_ENABLE_PROFILING
#define AH_FP_PROFILING 1
#else
#define AH_FP_PROFILING 0
#endif
#else
#define AH_FP_PROFILING 0
#endif

#ifdef AFTER_HOURS_DEBUG
#define AH_FP_DEBUG 1
#else
#define AH_FP_DEBUG 0
#endif

#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
#define AH_FP_DEBUG_TEXT_OVERFLOW 1
#else
#define AH_FP_DEBUG_TEXT_OVERFLOW 0
#endif

#ifdef AFTER_HOURS_ENABLE_MACOS_GESTURES
#define AH_FP_MACOS_GESTURES 1
#else
#define AH_FP_MACOS_GESTURES 0
#endif

// Logging the way logging.h resolves it: replaced beats lean, and a
// standard library without <format> is lean whether asked for or not.
// 0 normal, 1 lean, 2 replaced.
#if defined(AFTER_HOURS_REPLACE_LOGGING)
#define AH_FP_LOGGING 2
#elif defined(AFTER_HOURS_LEAN_LOGGING) || !AFTER_HOURS_HAS_FORMAT
#define AH_FP_LOGGING 1
#else
#define AH_FP_LOGGING 0
#endif

#ifdef AFTER_HOURS_REPLACE_VALIDATE
#define AH_FP_REPLACE_VALIDATE 1
#else
#define AH_FP_REPLACE_VALIDATE 0
#endif

// 0 none, 1 log only, 2 assert, matching the resolution in ui/utilities.h
// including its default.
#if defined(AFTER_HOURS_INPUT_VALIDATION_ASSERT)
#define AH_FP_INPUT_VALIDATION 2
#elif defined(AFTER_HOURS_INPUT_VALIDATION_NONE) &&                           \
    !defined(AFTER_HOURS_INPUT_VALIDATION_LOG_ONLY)
#define AH_FP_INPUT_VALIDATION 0
#else
#define AH_FP_INPUT_VALIDATION 1
#endif

// Settings output, defaulting to JSON as settings.h does. JSON_TYPE itself
// is not named here: it can name a type this translation unit has not
// included, so a custom one needs its own AFTER_HOURS_CONFIG_ID.
#if defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
#define AH_FP_SETTINGS_OUTPUT 2
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING) &&                        \
    !defined(AFTERHOURS_SETTINGS_OUTPUT_JSON)
#define AH_FP_SETTINGS_OUTPUT 1
#else
#define AH_FP_SETTINGS_OUTPUT 0
#endif

#ifdef JSON_TYPE
#define AH_FP_CUSTOM_JSON_TYPE 1
#else
#define AH_FP_CUSTOM_JSON_TYPE 0
#endif

// Tunables whose defaults live in the subsystem that reads them. Those
// headers are included after developer.h, so at this point only a value
// from the command line or the user config is visible, which is the point:
// an unset tunable fingerprints as the shared default in every translation
// unit, however much of the library that unit included.
#ifndef AFTERHOURS_FONT_ATLAS_SIZE
#define AH_FP_FONT_ATLAS_SIZE 2048
#else
#define AH_FP_FONT_ATLAS_SIZE AFTERHOURS_FONT_ATLAS_SIZE
#endif

#ifndef AFTERHOURS_SG_PIPELINE_POOL_SIZE
#define AH_FP_SG_PIPELINE_POOL 128
#else
#define AH_FP_SG_PIPELINE_POOL AFTERHOURS_SG_PIPELINE_POOL_SIZE
#endif

#ifndef AFTERHOURS_SG_IMAGE_POOL_SIZE
#define AH_FP_SG_IMAGE_POOL 256
#else
#define AH_FP_SG_IMAGE_POOL AFTERHOURS_SG_IMAGE_POOL_SIZE
#endif

#ifndef AFTERHOURS_SG_SAMPLER_POOL_SIZE
#define AH_FP_SG_SAMPLER_POOL 256
#else
#define AH_FP_SG_SAMPLER_POOL AFTERHOURS_SG_SAMPLER_POOL_SIZE
#endif

#ifndef AFTERHOURS_SG_BUFFER_POOL_SIZE
#define AH_FP_SG_BUFFER_POOL 256
#else
#define AH_FP_SG_BUFFER_POOL AFTERHOURS_SG_BUFFER_POOL_SIZE
#endif

#ifndef AFTERHOURS_DEFAULT_TEXT_INSET
#define AH_FP_DEFAULT_TEXT_INSET 0.f
#else
#define AH_FP_DEFAULT_TEXT_INSET AFTERHOURS_DEFAULT_TEXT_INSET
#endif

#ifndef AFTERHOURS_MIN_FONT_SIZE
#define AH_FP_MIN_FONT_SIZE 16.0f
#else
#define AH_FP_MIN_FONT_SIZE AFTERHOURS_MIN_FONT_SIZE
#endif

#ifndef AFTERHOURS_SPRING_CRITICAL_ZETA
#define AH_FP_SPRING_CRITICAL_ZETA 0.9999f
#else
#define AH_FP_SPRING_CRITICAL_ZETA AFTERHOURS_SPRING_CRITICAL_ZETA
#endif

#ifndef AFTERHOURS_SPRING_REST_RATIO
#define AH_FP_SPRING_REST_RATIO 1e-3f
#else
#define AH_FP_SPRING_REST_RATIO AFTERHOURS_SPRING_REST_RATIO
#endif

// Raylib only when it is the backend. Another backend's translation unit
// may have included raylib.h for its own reasons, and that must not make
// it disagree with the library.
#if defined(AFTER_HOURS_USE_RAYLIB) && defined(RAYLIB_VERSION_MAJOR)
#define AH_FP_RAYLIB_VERSION                                                   \
  (RAYLIB_VERSION_MAJOR * 10000 + RAYLIB_VERSION_MINOR * 100 +                \
   RAYLIB_VERSION_PATCH)
#else
#define AH_FP_RAYLIB_VERSION 0
#endif

// 1 Apple clang, 2 clang, 3 gcc, 4 MSVC. Clang also defines __GNUC__ and,
// on Windows, _MSC_VER, so the order is the test.
#if defined(__clang__) && defined(__apple_build_version__)
#define AH_FP_COMPILER 1
#define AH_FP_COMPILER_VERSION __apple_build_version__
#elif defined(__clang__)
#define AH_FP_COMPILER 2
#define AH_FP_COMPILER_VERSION                                                 \
  (__clang_major__ * 10000 + __clang_minor__ * 100 + __clang_patchlevel__)
#elif defined(_MSC_VER)
#define AH_FP_COMPILER 4
#define AH_FP_COMPILER_VERSION _MSC_VER
#elif defined(__GNUC__)
#define AH_FP_COMPILER 3
#define AH_FP_COMPILER_VERSION                                                 \
  (__GNUC__ * 10000 + __GNUC_MINOR__ * 100 + __GNUC_PATCHLEVEL__)
#else
#define AH_FP_COMPILER 0
#define AH_FP_COMPILER_VERSION 0
#endif

// 1 libc++, 2 libstdc++, 3 Microsoft STL.
#if defined(_LIBCPP_VERSION)
#define AH_FP_STDLIB 1
#define AH_FP_STDLIB_VERSION _LIBCPP_VERSION
#elif defined(_GLIBCXX_RELEASE)
#define AH_FP_STDLIB 2
#define AH_FP_STDLIB_VERSION _GLIBCXX_RELEASE
#elif defined(_MSVC_STL_VERSION)
#define AH_FP_STDLIB 3
#define AH_FP_STDLIB_VERSION _MSVC_STL_VERSION
#else
#define AH_FP_STDLIB 0
#define AH_FP_STDLIB_VERSION 0
#endif

// MSVC reports an old __cplusplus unless asked not to.
#ifdef _MSVC_LANG
#define AH_FP_CXX_STANDARD _MSVC_LANG
#else
#define AH_FP_CXX_STANDARD __cplusplus
#endif

#if defined(__EMSCRIPTEN__)
#define AH_FP_TARGET_OS 1
#elif defined(_WIN32)
#define AH_FP_TARGET_OS 2
#elif defined(__APPLE__)
#define AH_FP_TARGET_OS 3
#elif defined(__linux__)
#define AH_FP_TARGET_OS 4
#else
#define AH_FP_TARGET_OS 0
#endif

#ifdef __ENVIRONMENT_OS_VERSION_MIN_REQUIRED__
#define AH_FP_DEPLOYMENT_TARGET __ENVIRONMENT_OS_VERSION_MIN_REQUIRED__
#else
#define AH_FP_DEPLOYMENT_TARGET 0
#endif

#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || defined(_CPPUNWIND)
#define AH_FP_EXCEPTIONS 1
#else
#define AH_FP_EXCEPTIONS 0
#endif

#if defined(__GXX_RTTI) || defined(_CPPRTTI)
#define AH_FP_RTTI 1
#else
#define AH_FP_RTTI 0
#endif

// NDEBUG is an axis on purpose, even though the library is built at -O2
// and the game at -O0: optimisation and debug level are not config, but
// NDEBUG changes VALIDATE and assert bodies, so one build picks one value
// and the glue passes it to both sides.
#ifdef NDEBUG
#define AH_FP_NDEBUG 1
#else
#define AH_FP_NDEBUG 0
#endif

#ifdef _ITERATOR_DEBUG_LEVEL
#define AH_FP_ITERATOR_DEBUG_LEVEL _ITERATOR_DEBUG_LEVEL
#else
#define AH_FP_ITERATOR_DEBUG_LEVEL 0
#endif

#if defined(__clang__)
#if __has_feature(address_sanitizer)
#define AH_FP_ADDRESS_SANITIZER 1
#else
#define AH_FP_ADDRESS_SANITIZER 0
#endif
#if __has_feature(thread_sanitizer)
#define AH_FP_THREAD_SANITIZER 1
#else
#define AH_FP_THREAD_SANITIZER 0
#endif
#else
#ifdef __SANITIZE_ADDRESS__
#define AH_FP_ADDRESS_SANITIZER 1
#else
#define AH_FP_ADDRESS_SANITIZER 0
#endif
#ifdef __SANITIZE_THREAD__
#define AH_FP_THREAD_SANITIZER 1
#else
#define AH_FP_THREAD_SANITIZER 0
#endif
#endif

namespace afterhours::detail {

template <typename... Axes> struct config_fingerprint;

#define AH_FP_AXIS(name)                                                       \
  template <long long Value> struct name

AH_FP_AXIS(compiled_abi_version);
AH_FP_AXIS(config_id);
AH_FP_AXIS(backend);
AH_FP_AXIS(max_components);
AH_FP_AXIS(max_entity_tags);
AH_FP_AXIS(entity_alloc_debug);
AH_FP_AXIS(skip_query_modifications);
AH_FP_AXIS(random_enabled);
AH_FP_AXIS(single_collection);
AH_FP_AXIS(single_render_pass);
AH_FP_AXIS(e2e);
AH_FP_AXIS(mcp);
AH_FP_AXIS(profiling);
AH_FP_AXIS(debug);
AH_FP_AXIS(debug_text_overflow);
AH_FP_AXIS(macos_gestures);
AH_FP_AXIS(logging);
AH_FP_AXIS(replace_validate);
AH_FP_AXIS(input_validation);
AH_FP_AXIS(settings_output);
AH_FP_AXIS(custom_json_type);
AH_FP_AXIS(sprite_size_px);
AH_FP_AXIS(sprite_sheet_num_sprites_wide);
AH_FP_AXIS(font_atlas_size);
AH_FP_AXIS(sg_pipeline_pool_size);
AH_FP_AXIS(sg_image_pool_size);
AH_FP_AXIS(sg_sampler_pool_size);
AH_FP_AXIS(sg_buffer_pool_size);
AH_FP_AXIS(default_text_inset_bits);
AH_FP_AXIS(min_font_size_bits);
AH_FP_AXIS(spring_critical_zeta_bits);
AH_FP_AXIS(spring_rest_ratio_bits);
AH_FP_AXIS(raylib_version);
AH_FP_AXIS(compiler);
AH_FP_AXIS(compiler_version);
AH_FP_AXIS(stdlib);
AH_FP_AXIS(stdlib_version);
AH_FP_AXIS(cxx_standard);
AH_FP_AXIS(target_os);
AH_FP_AXIS(deployment_target);
AH_FP_AXIS(pointer_bits);
AH_FP_AXIS(exceptions);
AH_FP_AXIS(rtti);
AH_FP_AXIS(ndebug);
AH_FP_AXIS(iterator_debug_level);
AH_FP_AXIS(address_sanitizer);
AH_FP_AXIS(thread_sanitizer);

#undef AH_FP_AXIS

// The type itself as well as its size: two host types can be the same size
// and mean different things, and one name can be defined two ways.
#define AH_FP_HOST(name)                                                       \
  template <typename Type, long long Size, long long Alignment> struct name

AH_FP_HOST(host_vector2);
AH_FP_HOST(host_vector3);
AH_FP_HOST(host_vector4);
AH_FP_HOST(host_matrix);
AH_FP_HOST(host_rectangle);
AH_FP_HOST(host_texture);
AH_FP_HOST(host_color);
AH_FP_HOST(host_font);
AH_FP_HOST(host_bounding_box);
AH_FP_HOST(host_mesh);

#undef AH_FP_HOST

constexpr long long config_float_bits(float value) {
  return static_cast<long long>(std::bit_cast<std::uint32_t>(value));
}

using current_config_fingerprint = config_fingerprint<
    compiled_abi_version<AFTER_HOURS_COMPILED_ABI_VERSION>,
    config_id<AFTER_HOURS_CONFIG_ID>, backend<AH_FP_BACKEND>,
    max_components<AFTER_HOURS_MAX_COMPONENTS>,
    max_entity_tags<AFTER_HOURS_MAX_ENTITY_TAGS>,
    entity_alloc_debug<AH_FP_ENTITY_ALLOC_DEBUG>,
    skip_query_modifications<AH_FP_SKIP_QUERY_MODIFICATIONS>,
    random_enabled<AFTER_HOURS_RANDOM_ENABLED>,
    single_collection<AH_FP_SINGLE_COLLECTION>,
    single_render_pass<AH_FP_SINGLE_RENDER_PASS>, e2e<AH_FP_E2E>,
    mcp<AH_FP_MCP>, profiling<AH_FP_PROFILING>, debug<AH_FP_DEBUG>,
    debug_text_overflow<AH_FP_DEBUG_TEXT_OVERFLOW>,
    macos_gestures<AH_FP_MACOS_GESTURES>, logging<AH_FP_LOGGING>,
    replace_validate<AH_FP_REPLACE_VALIDATE>,
    input_validation<AH_FP_INPUT_VALIDATION>,
    settings_output<AH_FP_SETTINGS_OUTPUT>,
    custom_json_type<AH_FP_CUSTOM_JSON_TYPE>,
    sprite_size_px<AFTERHOURS_SPRITE_SIZE_PX>,
    sprite_sheet_num_sprites_wide<AFTERHOURS_SPRITE_SHEET_NUM_SPRITES_WIDE>,
    font_atlas_size<AH_FP_FONT_ATLAS_SIZE>,
    sg_pipeline_pool_size<AH_FP_SG_PIPELINE_POOL>,
    sg_image_pool_size<AH_FP_SG_IMAGE_POOL>,
    sg_sampler_pool_size<AH_FP_SG_SAMPLER_POOL>,
    sg_buffer_pool_size<AH_FP_SG_BUFFER_POOL>,
    default_text_inset_bits<config_float_bits(AH_FP_DEFAULT_TEXT_INSET)>,
    min_font_size_bits<config_float_bits(AH_FP_MIN_FONT_SIZE)>,
    spring_critical_zeta_bits<config_float_bits(AH_FP_SPRING_CRITICAL_ZETA)>,
    spring_rest_ratio_bits<config_float_bits(AH_FP_SPRING_REST_RATIO)>,
    host_vector2<Vector2Type, sizeof(Vector2Type), alignof(Vector2Type)>,
    host_vector3<Vector3Type, sizeof(Vector3Type), alignof(Vector3Type)>,
    host_vector4<Vector4Type, sizeof(Vector4Type), alignof(Vector4Type)>,
    host_matrix<MatrixType, sizeof(MatrixType), alignof(MatrixType)>,
    host_rectangle<RectangleType, sizeof(RectangleType),
                   alignof(RectangleType)>,
    host_texture<TextureType, sizeof(TextureType), alignof(TextureType)>,
    host_color<ColorType, sizeof(ColorType), alignof(ColorType)>,
    host_font<FontType, sizeof(FontType), alignof(FontType)>,
    host_bounding_box<BoundingBoxType, sizeof(BoundingBoxType),
                      alignof(BoundingBoxType)>,
    host_mesh<MeshType, sizeof(MeshType), alignof(MeshType)>,
    raylib_version<AH_FP_RAYLIB_VERSION>, compiler<AH_FP_COMPILER>,
    compiler_version<AH_FP_COMPILER_VERSION>, stdlib<AH_FP_STDLIB>,
    stdlib_version<AH_FP_STDLIB_VERSION>, cxx_standard<AH_FP_CXX_STANDARD>,
    target_os<AH_FP_TARGET_OS>, deployment_target<AH_FP_DEPLOYMENT_TARGET>,
    pointer_bits<sizeof(void *) * 8>, exceptions<AH_FP_EXCEPTIONS>,
    rtti<AH_FP_RTTI>, ndebug<AH_FP_NDEBUG>,
    iterator_debug_level<AH_FP_ITERATOR_DEBUG_LEVEL>,
    address_sanitizer<AH_FP_ADDRESS_SANITIZER>,
    thread_sanitizer<AH_FP_THREAD_SANITIZER>>;

// Defined by src/lib/config_fingerprint.cpp, the one library translation
// unit every compiled build includes. Never define it in a header.
// clang-format off
int AFTERHOURS_config_fingerprint__link_libafterhours_built_with_exactly_this_config(current_config_fingerprint *);
// clang-format on

#ifndef AFTER_HOURS_CONFIG_FINGERPRINT_EXEMPT
namespace {

// Per translation unit, and internal on purpose. An inline variable is one
// COMDAT the linker may satisfy from a matching unit and discard from the
// unit that disagrees, which is the one this exists to catch. A static
// initializer is also a linker root, so dead stripping keeps the reference
// where an uncalled function would lose it. The sentinel reads no globals,
// so initialisation order cannot matter.
//
// AFTER_HOURS_CONFIG_FINGERPRINT_EXEMPT, defined before the first
// afterhours header, is for a unit that deliberately compiles a slice of
// the library under another config and shares no layout with the rest.
// It is a claim the author of that unit has to be able to defend, not a
// way to quiet a mismatch.
[[maybe_unused]] const int config_fingerprint_anchor =
    AFTERHOURS_config_fingerprint__link_libafterhours_built_with_exactly_this_config(
        nullptr);

} // namespace
#endif

} // namespace afterhours::detail

namespace afterhours {

// The explicit spelling of what the anchor above already does, for a build
// that would rather say so. Returns 0; the check is that it links.
inline int config_fingerprint_check() {
  return detail::
      AFTERHOURS_config_fingerprint__link_libafterhours_built_with_exactly_this_config(
          nullptr);
}

} // namespace afterhours

#undef AH_FP_BACKEND
#undef AH_FP_ENTITY_ALLOC_DEBUG
#undef AH_FP_SKIP_QUERY_MODIFICATIONS
#undef AH_FP_SINGLE_COLLECTION
#undef AH_FP_SINGLE_RENDER_PASS
#undef AH_FP_E2E
#undef AH_FP_MCP
#undef AH_FP_PROFILING
#undef AH_FP_DEBUG
#undef AH_FP_DEBUG_TEXT_OVERFLOW
#undef AH_FP_MACOS_GESTURES
#undef AH_FP_LOGGING
#undef AH_FP_REPLACE_VALIDATE
#undef AH_FP_INPUT_VALIDATION
#undef AH_FP_SETTINGS_OUTPUT
#undef AH_FP_CUSTOM_JSON_TYPE
#undef AH_FP_FONT_ATLAS_SIZE
#undef AH_FP_SG_PIPELINE_POOL
#undef AH_FP_SG_IMAGE_POOL
#undef AH_FP_SG_SAMPLER_POOL
#undef AH_FP_SG_BUFFER_POOL
#undef AH_FP_DEFAULT_TEXT_INSET
#undef AH_FP_MIN_FONT_SIZE
#undef AH_FP_SPRING_CRITICAL_ZETA
#undef AH_FP_SPRING_REST_RATIO
#undef AH_FP_RAYLIB_VERSION
#undef AH_FP_COMPILER
#undef AH_FP_COMPILER_VERSION
#undef AH_FP_STDLIB
#undef AH_FP_STDLIB_VERSION
#undef AH_FP_CXX_STANDARD
#undef AH_FP_TARGET_OS
#undef AH_FP_DEPLOYMENT_TARGET
#undef AH_FP_EXCEPTIONS
#undef AH_FP_RTTI
#undef AH_FP_NDEBUG
#undef AH_FP_ITERATOR_DEBUG_LEVEL
#undef AH_FP_ADDRESS_SANITIZER
#undef AH_FP_THREAD_SANITIZER

#endif // AH_COMPILED
