#pragma once

// The colour bodies that touch pow, fmod, strings or a search. Channel
// arithmetic stays inline in color.h, where a render loop can have it
// without a call; these are the ones that were being parsed and generated
// in every unit that included a theme.

#include "color.h"

#include <cmath>

namespace afterhours::colors {

AH_DEF HSV to_hsv(const Color &color) {
  const float r = color.r / 255.f;
  const float g = color.g / 255.f;
  const float b = color.b / 255.f;
  const float cmax = std::max({r, g, b});
  const float cmin = std::min({r, g, b});
  const float delta = cmax - cmin;

  HSV hsv{0.f, cmax == 0.f ? 0.f : delta / cmax, cmax};
  if (delta == 0.f)
    return hsv;
  if (cmax == r)
    hsv.h = 60.f * std::fmod((g - b) / delta, 6.f);
  else if (cmax == g)
    hsv.h = 60.f * ((b - r) / delta + 2.f);
  else
    hsv.h = 60.f * ((r - g) / delta + 4.f);
  hsv.h = std::fmod(hsv.h + 360.f, 360.f);
  return hsv;
}

AH_DEF Color from_hsv(const HSV &hsv, unsigned char alpha) {
  const float h = std::fmod(std::fmod(hsv.h, 360.f) + 360.f, 360.f);
  const float s = std::clamp(hsv.s, 0.f, 1.f);
  const float v = std::clamp(hsv.v, 0.f, 1.f);
  const float c = v * s;
  const float x = c * (1.f - std::abs(std::fmod(h / 60.f, 2.f) - 1.f));
  const float m = v - c;

  float r = 0.f, g = 0.f, b = 0.f;
  if (h < 60.f) { r = c; g = x; }
  else if (h < 120.f) { r = x; g = c; }
  else if (h < 180.f) { g = c; b = x; }
  else if (h < 240.f) { g = x; b = c; }
  else if (h < 300.f) { r = x; b = c; }
  else { r = c; b = x; }

  return Color{static_cast<unsigned char>(std::round((r + m) * 255.f)),
               static_cast<unsigned char>(std::round((g + m) * 255.f)),
               static_cast<unsigned char>(std::round((b + m) * 255.f)), alpha};
}

AH_DEF std::string to_hex_string(const Color &color,
                                 bool include_alpha) {
  static constexpr char digits[] = "0123456789ABCDEF";
  const unsigned char bytes[4] = {color.r, color.g, color.b, color.a};
  std::string out;
  const int count = include_alpha ? 4 : 3;
  out.reserve(static_cast<size_t>(count * 2));
  for (int i = 0; i < count; i++) {
    out += digits[bytes[i] >> 4];
    out += digits[bytes[i] & 0xF];
  }
  return out;
}

AH_DEF std::optional<Color> parse_hex(std::string_view text) {
  if (!text.empty() && text.front() == '#')
    text.remove_prefix(1);
  if (text.size() != 3 && text.size() != 6 && text.size() != 8)
    return std::nullopt;

  auto digit = [](char ch) -> int {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
  };
  unsigned char bytes[4] = {0, 0, 0, 255};
  if (text.size() == 3) {
    for (int i = 0; i < 3; i++) {
      const int d = digit(text[static_cast<size_t>(i)]);
      if (d < 0) return std::nullopt;
      bytes[i] = static_cast<unsigned char>(d * 16 + d);
    }
  } else {
    const int count = text.size() == 6 ? 3 : 4;
    for (int i = 0; i < count; i++) {
      const int hi = digit(text[static_cast<size_t>(i * 2)]);
      const int lo = digit(text[static_cast<size_t>(i * 2 + 1)]);
      if (hi < 0 || lo < 0) return std::nullopt;
      bytes[i] = static_cast<unsigned char>(hi * 16 + lo);
    }
  }
  return Color{bytes[0], bytes[1], bytes[2], bytes[3]};
}

AH_DEF float linearize_srgb_component(unsigned char component) {
  float c = static_cast<float>(component) / 255.0f;
  if (c <= 0.04045f) {
    return c / 12.92f;
  }
  return std::pow((c + 0.055f) / 1.055f, 2.4f);
}

AH_DEF float luminance(const Color &color) {
  float r = linearize_srgb_component(color.r);
  float g = linearize_srgb_component(color.g);
  float b = linearize_srgb_component(color.b);
  return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

AH_DEF bool is_light(const Color &color, float threshold) {
  return luminance(color) >= threshold;
}

AH_DEF bool is_dark(const Color &color, float threshold) {
  return luminance(color) < threshold;
}

AH_DEF Color hover_variant(const Color &color) {
  return is_dark(color) ? lighten(color, 0.15f) : darken(color, 0.85f);
}

AH_DEF float contrast_ratio(const Color &foreground, const Color &background) {
  float l1 = luminance(foreground);
  float l2 = luminance(background);
  // Ensure l1 is the lighter luminance
  if (l1 < l2) {
    std::swap(l1, l2);
  }
  return (l1 + 0.05f) / (l2 + 0.05f);
}

AH_DEF WCAGLevel wcag_compliance(const Color &foreground,
                                 const Color &background) {
  float ratio = contrast_ratio(foreground, background);
  if (ratio >= 7.0f) {
    return WCAGLevel::AAA;
  }
  if (ratio >= 4.5f) {
    return WCAGLevel::AA;
  }
  if (ratio >= 3.0f) {
    return WCAGLevel::AALarge;
  }
  return WCAGLevel::Fail;
}

AH_DEF bool meets_wcag_aa(const Color &foreground, const Color &background) {
  return contrast_ratio(foreground, background) >= 4.5f;
}

AH_DEF bool meets_wcag_aaa(const Color &foreground, const Color &background) {
  return contrast_ratio(foreground, background) >= 7.0f;
}

AH_DEF Color auto_text_color(const Color &background) {
  // Use luminance threshold of ~0.179 (W3C recommendation for text)
  // This is derived from the contrast ratio formula
  if (luminance(background) > 0.179f) {
    return UI_BLACK;
  }
  return UI_WHITE;
}

AH_DEF Color auto_text_color(const Color &background, const Color &light_option,
                             const Color &dark_option,
                             float min_contrast) {
  float light_contrast = contrast_ratio(light_option, background);
  float dark_contrast = contrast_ratio(dark_option, background);

  // Pick the better of the two provided options
  Color best_option =
      (light_contrast > dark_contrast) ? light_option : dark_option;
  float best_contrast = std::max(light_contrast, dark_contrast);

  // If neither achieves minimum contrast, fall back to pure white/black
  if (best_contrast < min_contrast) {
    float white_contrast = contrast_ratio(UI_WHITE, background);
    float black_contrast = contrast_ratio(UI_BLACK, background);
    return (white_contrast > black_contrast) ? UI_WHITE : UI_BLACK;
  }

  return best_option;
}

AH_DEF Color ensure_contrast(const Color &color, const Color &background,
                             float min_contrast) {
  float current = contrast_ratio(color, background);
  if (current >= min_contrast) {
    return color; // Already meets requirement
  }

  // Determine if we should lighten or darken the color
  float bg_lum = luminance(background);
  bool should_lighten = bg_lum < 0.5f;

  // Binary search for the right adjustment amount
  Color result = color;
  float lo = 0.0f, hi = 1.0f;
  for (int i = 0; i < 16; ++i) { // 16 iterations for precision
    float mid = (lo + hi) / 2.0f;
    Color candidate =
        should_lighten ? lighten(color, mid) : darken(color, 1.0f - mid);
    float ratio = contrast_ratio(candidate, background);
    if (ratio >= min_contrast) {
      result = candidate;
      hi = mid; // Try less adjustment
    } else {
      lo = mid; // Need more adjustment
    }
  }
  return result;
}

AH_DEF Color contrasting_shade(const Color &color,
                               float target_contrast) {
  // Create a contrasting version by adjusting luminance significantly
  float lum = luminance(color);
  if (lum > 0.5f) {
    // Color is light, create a dark shade
    return ensure_contrast(darken(color, 0.3f), color, target_contrast);
  } else {
    // Color is dark, create a light shade
    return ensure_contrast(lighten(color, 0.5f), color, target_contrast);
  }
}

AH_DEF FontWeight suggested_font_weight(const Color &foreground,
                                        const Color &background) {
  float ratio = contrast_ratio(foreground, background);
  if (ratio >= 7.0f) {
    return FontWeight::Light; // High contrast, any weight works
  }
  if (ratio >= 4.5f) {
    return FontWeight::Regular; // AA compliant, normal weight
  }
  if (ratio >= 3.0f) {
    return FontWeight::Medium; // Large text threshold, bump weight
  }
  // Below AA, recommend bolder fonts for readability
  return FontWeight::Bold;
}

} // namespace afterhours::colors
