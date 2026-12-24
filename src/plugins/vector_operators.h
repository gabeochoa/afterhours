#pragma once

#include "math3d.h"

namespace afterhours::vector_operators {

// ADL cannot find these: types live elsewhere; using namespace is opt-in.
// No Color/stream/epsilon equality; vector2_equals is explicit.
// vector2_equals already says that out loud.
#define AFTERHOURS_VECTOR_OPERATORS(Type, prefix)                              \
  inline Type operator-(Type a) { return prefix##_negate(a); }               \
  inline Type operator/(Type a, float s) { return prefix##_scale(a, 1.f / s); } \
  inline Type operator*(float s, Type a) { return prefix##_scale(a, s); }    \
  inline Type operator*(Type a, Type b) { return prefix##_multiply(a, b); }  \
  inline Type operator/(Type a, Type b) { return prefix##_divide(a, b); }    \
  inline Type &operator+=(Type &a, Type b) { return a = prefix##_add(a, b); } \
  inline Type &operator-=(Type &a, Type b) {                                  \
    return a = prefix##_subtract(a, b);                                       \
  }                                                                            \
  inline Type &operator*=(Type &a, float s) { return a = prefix##_scale(a, s); } \
  inline Type &operator/=(Type &a, float s) {                                 \
    return a = prefix##_scale(a, 1.f / s);                                    \
  }

AFTERHOURS_VECTOR_OPERATORS(Vec2, vector2)
AFTERHOURS_VECTOR_OPERATORS(Vec3, vector3)
AFTERHOURS_VECTOR_OPERATORS(Vec4, vector4)
#undef AFTERHOURS_VECTOR_OPERATORS

// Fallback MyVec members would make free twins ambiguous.
#ifdef AFTER_HOURS_USE_RAYLIB
inline Vec2 operator+(Vec2 a, Vec2 b) { return vector2_add(a, b); }
inline Vec2 operator-(Vec2 a, Vec2 b) { return vector2_subtract(a, b); }
inline Vec3 operator+(Vec3 a, Vec3 b) { return vector3_add(a, b); }
inline Vec3 operator-(Vec3 a, Vec3 b) { return vector3_subtract(a, b); }
inline Vec3 operator*(Vec3 a, float s) { return vector3_scale(a, s); }
#endif
inline Vec2 operator*(Vec2 a, float s) { return vector2_scale(a, s); }
inline Vec4 operator+(Vec4 a, Vec4 b) { return vector4_add(a, b); }
inline Vec4 operator-(Vec4 a, Vec4 b) { return vector4_subtract(a, b); }
inline Vec4 operator*(Vec4 a, float s) { return vector4_scale(a, s); }
inline MatrixType operator*(MatrixType a, MatrixType b) {
  return matrix_multiply(a, b);
}

}
