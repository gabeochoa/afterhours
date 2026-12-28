
#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

#include "../config.h"
#include "../core/base_component.h"
#include "../developer.h"

namespace afterhours {

#ifdef AFTER_HOURS_USE_RAYLIB
using Color = raylib::Color;
#else
using Color = ColorType;
#endif

namespace colors {
using afterhours::Color;

#ifndef RAYLIB_H
constexpr Color LIGHTGRAY = {200, 200, 200, 255};
constexpr Color GRAY = {130, 130, 130, 255};
constexpr Color DARKGRAY = {80, 80, 80, 255};
constexpr Color YELLOW = {253, 249, 0, 255};
constexpr Color GOLD = {255, 203, 0, 255};
constexpr Color ORANGE = {255, 161, 0, 255};
constexpr Color PINK = {255, 109, 194, 255};
constexpr Color RED = {230, 41, 55, 255};
constexpr Color MAROON = {190, 33, 55, 255};
constexpr Color GREEN = {0, 228, 48, 255};
constexpr Color LIME = {0, 158, 47, 255};
constexpr Color DARKGREEN = {0, 117, 44, 255};
constexpr Color SKYBLUE = {102, 191, 255, 255};
constexpr Color BLUE = {0, 121, 241, 255};
constexpr Color DARKBLUE = {0, 82, 172, 255};
constexpr Color PURPLE = {200, 122, 255, 255};
constexpr Color VIOLET = {135, 60, 190, 255};
constexpr Color DARKPURPLE = {112, 31, 126, 255};
constexpr Color BEIGE = {211, 176, 131, 255};
constexpr Color BROWN = {127, 106, 79, 255};
constexpr Color DARKBROWN = {76, 63, 47, 255};
constexpr Color WHITE = {255, 255, 255, 255};
constexpr Color BLACK = {0, 0, 0, 255};
constexpr Color BLANK = {0, 0, 0, 0};
constexpr Color MAGENTA = {255, 0, 255, 255};
constexpr Color RAYWHITE = {245, 245, 245, 255};
#endif

constexpr Color UI_BLACK = BLACK;
constexpr Color UI_RED = RED;
constexpr Color UI_GREEN = GREEN;
constexpr Color UI_BLUE = BLUE;
// Auto-text fallback must agree across backends: use raylib's value everywhere.
constexpr Color UI_WHITE = RAYWHITE;
#ifdef AFTER_HOURS_USE_RAYLIB
constexpr Color UI_PINK = PINK;
#else
constexpr Color UI_PINK = {250, 200, 200, 255};
#endif

} // namespace colors

namespace colors {

// ============================================================
// Constexpr Color Constructors
// ============================================================

// Named basics
constexpr Color white() { return {255, 255, 255, 255}; }
constexpr Color black() { return {0, 0, 0, 255}; }
constexpr Color transparent() { return {0, 0, 0, 0}; }

// Grayscale
constexpr Color gray(unsigned char value) { return {value, value, value, 255}; }
constexpr Color gray_25() { return gray(64); }
constexpr Color gray_50() { return gray(128); }
constexpr Color gray_75() { return gray(192); }

// Explicit RGB/RGBA constructors
constexpr Color rgb(unsigned char r, unsigned char g, unsigned char b) {
  return {r, g, b, 255};
}

constexpr Color rgba(unsigned char r, unsigned char g, unsigned char b,
                     unsigned char a) {
  return {r, g, b, a};
}

// Hex color constructor (0xRRGGBB or 0xRRGGBBAA)
constexpr Color hex(uint32_t value) {
  if (value <= 0xFFFFFF) {
    return {static_cast<unsigned char>((value >> 16) & 0xFF),
            static_cast<unsigned char>((value >> 8) & 0xFF),
            static_cast<unsigned char>(value & 0xFF), 255};
  }
  return {static_cast<unsigned char>((value >> 24) & 0xFF),
          static_cast<unsigned char>((value >> 16) & 0xFF),
          static_cast<unsigned char>((value >> 8) & 0xFF),
          static_cast<unsigned char>(value & 0xFF)};
}

// Semantic UI colors
constexpr Color error() { return hex(0xDC3545); }
constexpr Color warning() { return hex(0xFFC107); }
constexpr Color success() { return hex(0x28A745); }
constexpr Color info() { return hex(0x17A2B8); }

// ============================================================
// Legacy named color constants (prefer functions above)
// ============================================================

static const Color red = UI_RED;
static const Color transleucent_green = Color{0, 250, 50, 5};
static const Color transleucent_red = Color{250, 0, 50, 5};
static const Color pacific_blue = Color{71, 168, 189, 255};
static const Color oxford_blue = Color{12, 27, 51, 255};
static const Color orange_soda = Color{240, 100, 73, 255};
static const Color isabelline = Color{237, 230, 227, 255};
static const Color tea_green =
    Color{166, 185, 189, 255}; // 195, 232, 189, 255};

// Soft UI colors for settings/icons
static const Color soft_green = Color{85, 175, 125, 255};
static const Color soft_blue = Color{65, 145, 215, 255};
static const Color soft_purple = Color{145, 95, 185, 255};
static const Color soft_red = Color{215, 85, 85, 255};
static const Color soft_orange = Color{235, 155, 65, 255};
static const Color soft_yellow = Color{215, 155, 65, 255};

inline Color darken(const Color &color, const float factor = 0.8f) {
  Color darkerColor;
  darkerColor.r = static_cast<unsigned char>(color.r * factor);
  darkerColor.g = static_cast<unsigned char>(color.g * factor);
  darkerColor.b = static_cast<unsigned char>(color.b * factor);
  darkerColor.a = color.a;
  return darkerColor;
}

inline Color lighten(const Color &color, const float amount = 0.2f) {
  Color lighterColor;
  lighterColor.r = static_cast<unsigned char>(
      std::min(255, static_cast<int>(color.r + (255 - color.r) * amount)));
  lighterColor.g = static_cast<unsigned char>(
      std::min(255, static_cast<int>(color.g + (255 - color.g) * amount)));
  lighterColor.b = static_cast<unsigned char>(
      std::min(255, static_cast<int>(color.b + (255 - color.b) * amount)));
  lighterColor.a = color.a;
  return lighterColor;
}

inline Color lerp(const Color &a, const Color &b, float t) {
  return Color{
      static_cast<unsigned char>(a.r + static_cast<int>((b.r - a.r) * t)),
      static_cast<unsigned char>(a.g + static_cast<int>((b.g - a.g) * t)),
      static_cast<unsigned char>(a.b + static_cast<int>((b.b - a.b) * t)),
      static_cast<unsigned char>(a.a + static_cast<int>((b.a - a.a) * t)),
  };
}

inline Color increase(const Color &color, const int factor = 10) {
  Color darkerColor;
  darkerColor.r = static_cast<unsigned char>(color.r + factor);
  darkerColor.g = static_cast<unsigned char>(color.g + factor);
  darkerColor.b = static_cast<unsigned char>(color.b + factor);
  darkerColor.a = color.a;
  return darkerColor;
}

inline Color set_opacity(const Color &color, const unsigned char alpha) {
  Color transparentColor = color;
  transparentColor.a = alpha;
  return transparentColor;
}

inline Color opacity_pct(const Color &color, const float percentage) {
  Color transparentColor = color;
  // Scale the alpha the colour already had, do not replace it: setting 255*pct
  // made a fully transparent fill become half-opaque at opacity 0.5, which is
  // how a disabled ghost button grew a background it never asked for.
  transparentColor.a = static_cast<unsigned char>(
      color.a * std::clamp(percentage, 0.0f, 1.0f));
  return transparentColor;
}

// Additional color utility functions
inline Color get_opposite(const Color &color) {
  Color opposite;
  opposite.r = static_cast<unsigned char>(255 - color.r);
  opposite.g = static_cast<unsigned char>(255 - color.g);
  opposite.b = static_cast<unsigned char>(255 - color.b);
  opposite.a = color.a;
  return opposite;
}

inline unsigned char comp_min(const Color &a) {
  return static_cast<unsigned char>(std::min({a.r, a.g, a.b}));
}

inline unsigned char comp_max(const Color &a) {
  return static_cast<unsigned char>(std::max({a.r, a.g, a.b}));
}

inline bool is_empty(const Color &c) {
  return c.r == 0 && c.g == 0 && c.b == 0 && c.a == 0;
}

// ============================================================
// HSV conversion and hex strings
// ============================================================

struct HSV {
  float h = 0.f; // degrees, 0..360
  float s = 0.f; // 0..1
  float v = 0.f; // 0..1
};

HSV to_hsv(const Color &color);

Color from_hsv(const HSV &hsv, unsigned char alpha = 255);

// "RRGGBB", or "RRGGBBAA" with include_alpha. No leading '#'.
std::string to_hex_string(const Color &color, bool include_alpha = false);

// Accepts an optional '#', then 3 ("36C" -> 33 66 CC), 6, or 8 hex digits.
std::optional<Color> parse_hex(std::string_view text);

// Accessibility and contrast utilities inspired by Aether's Garnish library
// https://github.com/Aeastr/Garnish

// Helper: linearize a single sRGB component for luminance calculation
float linearize_srgb_component(unsigned char component);

// Relative luminance per WCAG 2.1 (returns 0.0 to 1.0)
// Uses sRGB linearization as specified by WCAG
float luminance(const Color &color);

// Perceived brightness (0.0 to 1.0) - simpler weighted average
// Formula: (0.299*R + 0.587*G + 0.114*B) / 255
inline float brightness(const Color &color) {
  return (0.299f * static_cast<float>(color.r) +
          0.587f * static_cast<float>(color.g) +
          0.114f * static_cast<float>(color.b)) /
         255.0f;
}

// Classification: is the color perceived as light?
bool is_light(const Color &color, float threshold = 0.5f);

// Classification: is the color perceived as dark?
bool is_dark(const Color &color, float threshold = 0.5f);

// The automatic hover look for one colour: dark lightens, light darkens.
// HasColor::hover_bg applies it to a flat fill and the gradient renderers
// apply it to each stop, so the two can't drift into different hovers.
Color hover_variant(const Color &color);

// Returns contrast ratio between two colors (1:1 to 21:1)
// Formula: (L1 + 0.05) / (L2 + 0.05) where L1 >= L2
float contrast_ratio(const Color &foreground, const Color &background);

enum struct WCAGLevel {
  Fail,     // < 3:1
  AALarge,  // >= 3:1 (large text: 18pt+ or 14pt bold)
  AA,       // >= 4.5:1 (normal text)
  AAALarge, // >= 4.5:1 (large text enhanced)
  AAA       // >= 7:1 (normal text enhanced)
};

// Determine WCAG compliance level for a color pair
WCAGLevel wcag_compliance(const Color &foreground, const Color &background);

// Check if color pair meets WCAG AA (4.5:1 for normal text)
bool meets_wcag_aa(const Color &foreground, const Color &background);

// Check if color pair meets WCAG AAA (7:1 for normal text)
bool meets_wcag_aaa(const Color &foreground, const Color &background);

// Monochromatic: Returns white or black text based on background luminance
Color auto_text_color(const Color &background);

// Bi-chromatic: Returns one of two provided colors for best contrast
// Falls back to pure white/black if neither option achieves minimum contrast
Color auto_text_color(const Color &background, const Color &light_option,
                      const Color &dark_option, float min_contrast = 4.5f);

// Mix two colors with weighted blend (weight 0.0 = all a, 1.0 = all b)
inline Color mix(const Color &a, const Color &b, float weight = 0.5f) {
  weight = std::clamp(weight, 0.0f, 1.0f);
  float inv_weight = 1.0f - weight;
  return Color{
      static_cast<unsigned char>(a.r * inv_weight + b.r * weight),
      static_cast<unsigned char>(a.g * inv_weight + b.g * weight),
      static_cast<unsigned char>(a.b * inv_weight + b.b * weight),
      static_cast<unsigned char>(a.a * inv_weight + b.a * weight),
  };
}

// Adjust color luminance to achieve target contrast against background
Color ensure_contrast(const Color &color, const Color &background,
                      float min_contrast = 4.5f);

// Generate an optimal contrasting shade of the input color
Color contrasting_shade(const Color &color, float target_contrast = 4.5f);

enum struct FontWeight {
  Light = 300,
  Regular = 400,
  Medium = 500,
  SemiBold = 600,
  Bold = 700
};

// Suggests minimum font weight for readability given contrast ratio
// Lower contrast requires bolder fonts for legibility
FontWeight suggested_font_weight(const Color &foreground,
                                 const Color &background);

} // namespace colors

struct HasColor : BaseComponent {
private:
  mutable Color color_;

public:
  using FetchFn = std::function<Color()>;
  bool is_dynamic = false;
  FetchFn fetch_fn = nullptr;
  bool skip_hover_override = false;
  std::optional<Color> hover_color; // Per-component hover background override
  std::optional<Vector2Type> bg_inset; // fill inset from the widget rect

  HasColor(const Color c) : color_(c) {}
  HasColor(const FetchFn &fetch)
      : color_(fetch()), is_dynamic(true), fetch_fn(fetch) {}

  Color color() const {
    if (fetch_fn) {
      color_ = fetch_fn();
    }
    return color_;
  }

  // Hover background: explicit override if set, else a luminance-derived tint
  // of the widget's own color (dark -> lighter, light -> darker). Avoids the
  // old default of flashing to the theme Background on hover.
  Color hover_bg() const {
    if (hover_color.has_value())
      return hover_color.value();
    return colors::hover_variant(color());
  }
  auto &set(const Color col) {
    color_ = col;
    return *this;
  }
};
} // namespace afterhours

#ifndef AH_COMPILED
#include "color_impl.h"
#endif
