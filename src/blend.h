#pragma once

// Blend mode, plus a count of how often it really changed.
//
// Setting the mode already active does nothing, which matters because
// rlSetBlendMode flushes the GPU batch on every difference.

#include <cstddef>

namespace afterhours {
namespace blend {

enum struct Mode {
  Alpha,            // straight src-over, the default
  Additive,         // glow, light accumulation
  Multiplied,       // shadow, darkening
  AlphaPremultiply, // compositing a layer that already carries its alpha
  CustomSeparate,   // separate RGB/alpha factors; see Separate
};

enum struct Factor {
  Zero,
  One,
  SrcColor,
  OneMinusSrcColor,
  SrcAlpha,
  OneMinusSrcAlpha,
  DstColor,
  OneMinusDstColor,
  DstAlpha,
  OneMinusDstAlpha,
  SrcAlphaSaturate,
};

enum struct Equation {
  Add,
  Subtract,
  ReverseSubtract,
  Min,
  Max,
};

// Separate RGB and alpha blend factors and equations. Defaults are
// straight src-over, i.e. Mode::Alpha.
struct Separate {
  Factor src_rgb = Factor::SrcAlpha;
  Factor dst_rgb = Factor::OneMinusSrcAlpha;
  Factor src_alpha = Factor::One;
  Factor dst_alpha = Factor::OneMinusSrcAlpha;
  Equation rgb_eq = Equation::Add;
  Equation alpha_eq = Equation::Add;

  bool operator==(const Separate &) const = default;

  // Multiply the source into the destination RGB while leaving the
  // destination alpha untouched: compositing onto a render texture must
  // not punch alpha holes.
  static Separate multiply_preserving_alpha() {
    Separate s;
    s.src_rgb = Factor::DstColor;
    s.dst_rgb = Factor::Zero;
    s.src_alpha = Factor::Zero;
    s.dst_alpha = Factor::One;
    return s;
  }
};

namespace detail {

inline Mode &current_mode() {
  static Mode m = Mode::Alpha;
  return m;
}

inline Separate &current_separate() {
  static Separate s;
  return s;
}

inline std::size_t &transition_count() {
  static std::size_t n = 0;
  return n;
}

} // namespace detail

// What the backend is set to right now.
inline Mode current() { return detail::current_mode(); }

// The separate factors in effect when current() is CustomSeparate. When the
// mode is anything else this still holds the most recent separate setting, so
// a scope can restore it.
// raylib RL_BLEND_* integer mode -> Mode (custom modes map to
// CustomSeparate with the current separate factors left unchanged).
inline Mode mode_from_int(int mode) {
  switch (mode) {
  case 1: return Mode::Additive;
  case 2: return Mode::Multiplied;
  case 3: // add colours: One/One, add (set_blend_mode(int) sets the factors)
  case 4: // subtract colours: One/One, subtract
    return Mode::CustomSeparate;
  case 5: return Mode::AlphaPremultiply;
  case 6:
  case 7: return Mode::CustomSeparate;
  default: return Mode::Alpha;
  }
}

inline Factor factor_from_gl(int factor) {
  switch (factor) {
  case 0x0000: return Factor::Zero;
  case 0x0001: return Factor::One;
  case 0x0300: return Factor::SrcColor;
  case 0x0301: return Factor::OneMinusSrcColor;
  case 0x0302: return Factor::SrcAlpha;
  case 0x0303: return Factor::OneMinusSrcAlpha;
  case 0x0304: return Factor::DstAlpha;
  case 0x0305: return Factor::OneMinusDstAlpha;
  case 0x0306: return Factor::DstColor;
  case 0x0307: return Factor::OneMinusDstColor;
  case 0x0308: return Factor::SrcAlphaSaturate;
  default: return Factor::One;
  }
}

// OpenGL equation constants, as rlSetBlendFactors takes them. The small
// integers stay accepted as Equation values for existing callers.
inline Equation equation_from_gl(int equation) {
  switch (equation) {
  case 0x8006: return Equation::Add;
  case 0x800A: return Equation::Subtract;
  case 0x800B: return Equation::ReverseSubtract;
  case 0x8007: return Equation::Min;
  case 0x8008: return Equation::Max;
  default:
    return equation >= 0 && equation <= 4
               ? static_cast<Equation>(equation)
               : Equation::Add;
  }
}

inline Separate current_separate() { return detail::current_separate(); }

// Real state changes since the last reset. A count that tracks the draw count
// means every draw is flushing the batch.
inline std::size_t transitions_this_frame() {
  return detail::transition_count();
}

inline void reset_transition_count() { detail::transition_count() = 0; }

} // namespace blend
} // namespace afterhours
