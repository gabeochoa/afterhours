
#pragma once

#include <cassert>
#include <concepts>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <memory>
#include <string_view>
#include <utility>

#include "core/base_component.h"
#include "core/entity_query.h"
#include "core/system.h"
#include "texture_options.h"
#include "type_name.h"

// When the raylib backend is selected, auto-set type macros to raylib types.
// Consumers can still override by defining the macros before including this
// header. Requires raylib to be included (in namespace raylib) beforehand.
#ifdef AFTER_HOURS_USE_RAYLIB
#if !defined(RAYLIB_H)
#if defined(__has_include)
#if __has_include(<raylib.h>)
namespace raylib {
#include <raylib.h>
}
#endif
#endif
#endif
#ifndef Vector2Type
#define Vector2Type raylib::Vector2
#endif
#ifndef Vector3Type
#define Vector3Type raylib::Vector3
#endif
#ifndef Vector4Type
#define Vector4Type raylib::Vector4
#endif
#ifndef MatrixType
#define MatrixType raylib::Matrix
#endif
#ifndef RectangleType
#define RectangleType raylib::Rectangle
#endif
#ifndef TextureType
#define TextureType raylib::Texture2D
#endif
#ifndef ColorType
#define ColorType raylib::Color
#endif
#ifndef FontType
#define FontType raylib::Font
#endif
#ifndef BoundingBoxType
#define BoundingBoxType raylib::BoundingBox
#endif
#ifndef MeshType
#define MeshType raylib::Mesh
#endif
#endif // AFTER_HOURS_USE_RAYLIB

namespace afterhours {
#ifndef PI
constexpr float PI = 3.14159265358979323846f;
#endif
#ifndef DEG2RAD
constexpr float DEG2RAD = PI / 180.0f;
#endif
#ifndef RAD2DEG
constexpr float RAD2DEG = 57.29577951308232f; // 180 / PI
#endif
} // namespace afterhours

#ifndef TextureType
#ifdef AFTER_HOURS_SOKOL
// sokol backend: the texture carries GPU handles (sg_image / sg_view /
// sg_sampler ids) so load_texture / draw_texture_* can bind it. Mirrors
// graphics::RenderTextureType's handle layout. Scoped to the sokol backend so
// other backends (e.g. "none") don't pay for fields they never use.
struct MyTexture {
  float width = 0;
  float height = 0;
  uint32_t img_id = 0;
  uint32_t view_id = 0;
  uint32_t sampler_id = 0;
  // What it was created for (texture_options.h), so an update honours it.
  afterhours::TextureOptions options{};
};
#elif defined(AFTER_HOURS_USE_PSX)
struct MyTexture {
  float width = 0;
  float height = 0;
  uint64_t budget_id = 0;
};
#else
// Fallback / "none" backend: no GPU, so a texture is its dimensions and an
// identity. The identity is what lets a recorded frame say two images sampled
// the same atlas, which dimensions can't; nothing here loads one, so a caller
// building a scene for the recording backend sets it.
struct MyTexture {
  float width = 0;
  float height = 0;
  uint32_t id = 0;
};
#endif
using TextureType = MyTexture;
#endif

#ifndef RectangleType
struct MyRectangle {
  float x, y, width, height;
};
using RectangleType = MyRectangle;
#endif

#ifndef ColorType
struct MyColor {
  unsigned char r, g, b, a;
};
#define ColorType MyColor
#endif

#ifndef FontType
struct MyFont {};
#define FontType MyFont
#endif

#ifndef Vector2Type
struct MyVec2 {
  float x;
  float y;

  MyVec2 operator+(const MyVec2 &other) const {
    return MyVec2{x + other.x, y + other.y};
  }
  MyVec2 operator-(const MyVec2 &other) const {
    return MyVec2{x - other.x, y - other.y};
  }
  bool operator<(const MyVec2 &other) const {
    if (x != other.x)
      return x < other.x;
    return y < other.y;
  }
  bool operator==(const MyVec2 &other) const {
    return x == other.x && y == other.y;
  }
};
using Vector2Type = MyVec2;
#endif

#ifndef Vector3Type
struct MyVec3 {
  float x;
  float y;
  float z;

  MyVec3 operator+(const MyVec3 &other) const {
    return MyVec3{x + other.x, y + other.y, z + other.z};
  }
  MyVec3 operator-(const MyVec3 &other) const {
    return MyVec3{x - other.x, y - other.y, z - other.z};
  }
  MyVec3 operator*(float s) const { return MyVec3{x * s, y * s, z * s}; }
  bool operator<(const MyVec3 &other) const {
    if (x != other.x)
      return x < other.x;
    if (y != other.y)
      return y < other.y;
    return z < other.z;
  }
  bool operator==(const MyVec3 &other) const {
    return x == other.x && y == other.y && z == other.z;
  }
};
using Vector3Type = MyVec3;
#endif

#ifndef BoundingBoxType
struct MyBoundingBox {
  Vector3Type min;
  Vector3Type max;
};
using BoundingBoxType = MyBoundingBox;
#endif

#ifndef MeshType
struct MyMesh {
  std::uint32_t id = 0;
};
using MeshType = MyMesh;
#endif

#ifndef Vector4Type
struct MyVec4 {
  float x;
  float y;
  float z;
  float w;
};
using Vector4Type = MyVec4;
#endif

#ifndef MatrixType
struct MyMatrix {
  float m0, m4, m8, m12;
  float m1, m5, m9, m13;
  float m2, m6, m10, m14;
  float m3, m7, m11, m15;
};
using MatrixType = MyMatrix;
#endif

// The raylib backend defines the type names as macros (RectangleType ->
// raylib::Rectangle, ...), so `afterhours::RectangleType` would wrongly expand
// to `afterhours::raylib::Rectangle` and fail to compile. Capture the macro
// targets under temp names, drop the macros, then re-expose them as REAL type
// aliases inside namespace afterhours (with a global re-export so existing
// unqualified `RectangleType` usage keeps working). Placed after the fallback
// block above so the #undef can't re-trigger it. (Non-raylib backends already
// use real `using` aliases.)
#ifdef AFTER_HOURS_USE_RAYLIB
namespace afterhours::detail_rl_types {
using v2 = Vector2Type;
using v3 = Vector3Type;
using v4 = Vector4Type;
using mat = MatrixType;
using rect = RectangleType;
using tex = TextureType;
using col = ColorType;
using font = FontType;
using bbox = BoundingBoxType;
using mesh = MeshType;
} // namespace afterhours::detail_rl_types
#undef Vector2Type
#undef Vector3Type
#undef Vector4Type
#undef MatrixType
#undef RectangleType
#undef TextureType
#undef ColorType
#undef FontType
#undef BoundingBoxType
#undef MeshType
namespace afterhours {
using Vector2Type = detail_rl_types::v2;
using Vector3Type = detail_rl_types::v3;
using Vector4Type = detail_rl_types::v4;
using MatrixType = detail_rl_types::mat;
using RectangleType = detail_rl_types::rect;
using TextureType = detail_rl_types::tex;
using ColorType = detail_rl_types::col;
using FontType = detail_rl_types::font;
using BoundingBoxType = detail_rl_types::bbox;
using MeshType = detail_rl_types::mesh;
} // namespace afterhours
using afterhours::BoundingBoxType;
using afterhours::MeshType;
using afterhours::ColorType;
using afterhours::FontType;
using afterhours::RectangleType;
using afterhours::TextureType;
using afterhours::Vector2Type;
using afterhours::Vector3Type;
using afterhours::Vector4Type;
using afterhours::MatrixType;
#endif // AFTER_HOURS_USE_RAYLIB

namespace afterhours {

// Low-level draw enums (shared by low_level_draw.h and backend helpers).
enum class DrawMode {
  Points,
  Lines,
  LineStrip,
  Triangles,
  TriangleStrip,
  Quads,
};
enum class MatrixMode {
  Modelview,
  Projection,
  Texture,
};

// raylib MemAlloc/MemFree equivalents for interop with raylib-owned
// buffers (LoadFileData-style APIs). Prefer std::vector in new code.
inline void *mem_alloc(unsigned int size) { return std::malloc(size); }
inline void mem_free(void *ptr) { std::free(ptr); }

// printf-style formatting returning an owned string (raylib TextFormat
// returns a shared static buffer; this cannot dangle).
inline std::string text_format(const char *fmt, ...) {
  char buf[1024];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  return std::string(buf);
}

// Codepoint count of UTF-8 text (raylib TextLength semantics).
inline int text_length(const char *text) {
  if (!text)
    return 0;
  int count = 0;
  for (const unsigned char *p =
           reinterpret_cast<const unsigned char *>(text);
       *p; p++)
    if ((*p & 0xC0) != 0x80)
      count++;
  return count;
}

constexpr float distance_sq(const Vector2Type a, const Vector2Type b) {
  return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}
} // namespace afterhours
using afterhours::distance_sq;

namespace afterhours {

// TODO move into a dedicated file?
namespace util {
template <class... Ts> struct overloaded : Ts... {
  using Ts::operator()...;
};

template <class... Ts> overloaded(Ts...) -> overloaded<Ts...>;

template <typename T> int sgn(const T val) {
  return (T(0) < val) - (val < T(0));
}

} // namespace util
} // namespace afterhours

#include "plugin.h"
