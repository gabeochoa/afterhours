#pragma once

// Colour-vision simulation and contrast over a finished frame. The caller
// sets `settings`, renders into a render texture as usual, then calls
// `apply(frame)` after `end_texture_mode()` and before presenting. Typical
// vision at contrast 1 allocates nothing and `apply` returns immediately.
//
// The simulation matrices are Machado, Oliveira and Fernandes (2009),
// "A Physiologically-based Model for Simulation of Color Vision Deficiency",
// at severity 1.0. They apply in linear sRGB, so both shaders decode the
// frame, map it, then encode it again; contrast comes last, on the encoded
// values a player actually sees. This is a simulation for checking whether
// a screen's colour coding survives, not a correction: it doesn't move
// colours apart for a player who can't tell them apart.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

#include "../drawing_helpers.h"
#include "../warn_once.h"
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../graphics.h"
#include "effects.h"
#endif

namespace afterhours {
namespace accessibility {

enum struct Vision { Typical, Protanopia, Deuteranopia, Tritanopia };

struct Settings {
  Vision vision = Vision::Typical;
  float contrast = 1.f;

  [[nodiscard]] bool active() const {
    return vision != Vision::Typical || contrast != 1.f;
  }
  static Settings high_contrast() { return {Vision::Typical, 1.6f}; }
};

inline constexpr std::array<std::array<float, 3>, 3>
matrix_for(Vision vision) {
  switch (vision) {
  case Vision::Protanopia:
    return {{{0.152286f, 1.052583f, -0.204868f},
             {0.114503f, 0.786281f, 0.099216f},
             {-0.003882f, -0.048116f, 1.051998f}}};
  case Vision::Deuteranopia:
    return {{{0.367322f, 0.860646f, -0.227968f},
             {0.280085f, 0.672501f, 0.047413f},
             {-0.011820f, 0.042940f, 0.968881f}}};
  case Vision::Tritanopia:
    return {{{1.255528f, -0.076749f, -0.178779f},
             {-0.078411f, 0.930809f, 0.147602f},
             {0.004733f, 0.691367f, 0.303900f}}};
  case Vision::Typical:
    return {{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}}};
  }
  return {{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}}};
}

inline const char *vision_name(Vision vision) {
  switch (vision) {
  case Vision::Typical:
    return "Typical";
  case Vision::Protanopia:
    return "Protanopia";
  case Vision::Deuteranopia:
    return "Deuteranopia";
  case Vision::Tritanopia:
    return "Tritanopia";
  }
  return "Typical";
}

inline float clamped_contrast(Settings settings) {
  return std::isfinite(settings.contrast)
             ? std::clamp(settings.contrast, 0.f, 3.f)
             : 1.f;
}

// One colour through the same maths the shaders run, for a settings
// preview swatch or a palette check that shouldn't need a frame.
inline Color transform_color(Color color, Settings settings) {
  const auto row = matrix_for(settings.vision);
  const float encoded[3] = {color.r / 255.f, color.g / 255.f,
                            color.b / 255.f};
  float linear[3];
  for (int i = 0; i < 3; i++)
    linear[i] = encoded[i] <= 0.04045f
                    ? encoded[i] / 12.92f
                    : std::pow((encoded[i] + 0.055f) / 1.055f, 2.4f);
  std::uint8_t out[3];
  for (int i = 0; i < 3; i++) {
    const float mapped = std::clamp(row[i][0] * linear[0] +
                                        row[i][1] * linear[1] +
                                        row[i][2] * linear[2],
                                    0.f, 1.f);
    float value = mapped <= 0.0031308f
                      ? mapped * 12.92f
                      : 1.055f * std::pow(mapped, 1.f / 2.4f) - 0.055f;
    value = std::clamp((value - 0.5f) * clamped_contrast(settings) + 0.5f,
                       0.f, 1.f);
    out[i] = static_cast<std::uint8_t>(std::lround(value * 255.f));
  }
  return Color{out[0], out[1], out[2], color.a};
}

struct PostProcess {
  Settings settings;

  [[nodiscard]] bool has_resources() const { return scratch.valid(); }

  // Transforms the frame in place through a scratch target the same size.
  // False means the backend refused and the frame is untouched.
  bool apply(graphics::RenderTextureType &frame) {
    if (!settings.active())
      return true;
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
    const int w = static_cast<int>(effects::texture_width(frame));
    const int h = static_cast<int>(effects::texture_height(frame));
    if (w <= 0 || h <= 0)
      return false;
    scratch.ensure(w, h);
    if (!scratch.valid())
      return false;
    const auto row = matrix_for(settings.vision);
    const float contrast = clamped_contrast(settings);
    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    SuspendedScissor scissor;
#ifdef AFTER_HOURS_SOKOL
    if (!commit_pending_gpu_work())
      return false;
    begin_texture_mode(scratch.rt);
    const ColorQuadParams params{{0.f, 0.f},
                                 {fw, fh},
                                 {fw, fh},
                                 {0.f, 1.f},
                                 {1.f, -1.f},
                                 {0.f, 0.f},
                                 {row[0][0], row[0][1], row[0][2], 0.f},
                                 {row[1][0], row[1][1], row[1][2], 0.f},
                                 {row[2][0], row[2][1], row[2][2], 0.f},
                                 {contrast, 0.f, 0.f, 0.f}};
    const bool mapped =
        color_matrix_render_texture(frame, scratch.rt, params);
    end_texture_mode();
    if (!mapped)
      return false;
    begin_texture_mode(frame);
    const TexturedQuadParams back{{0.f, 0.f}, {0.f, 0.f}, {fw, fh},
                                  {fw, fh},   {0.f, 1.f}, {1.f, -1.f}};
    const bool copied = textured_quad_render_texture(scratch.rt, frame, back);
    end_texture_mode();
    return copied;
#else
    if (!effect)
      effect = effects::Effect::load("accessibility");
    if (!effect->ok())
      return false;
    effect->set("colorRow0", Vector3Type{row[0][0], row[0][1], row[0][2]});
    effect->set("colorRow1", Vector3Type{row[1][0], row[1][1], row[1][2]});
    effect->set("colorRow2", Vector3Type{row[2][0], row[2][1], row[2][2]});
    effect->set("contrast", contrast);
    const RectangleType full{0.f, 0.f, fw, fh};
    const RectangleType flipped{0.f, 0.f, fw, -fh};
    const Color white{255, 255, 255, 255};
    begin_texture_mode(scratch.rt);
    graphics::clear_background(Color{0, 0, 0, 255});
    {
      effects::Effect::Scope scope(*effect);
      draw_texture_pro(effects::texture_of(frame), flipped, full,
                       Vector2Type{0.f, 0.f}, 0.f, white);
    }
    end_texture_mode();
    begin_texture_mode(frame);
    draw_texture_pro(scratch.texture(), flipped, full, Vector2Type{0.f, 0.f},
                     0.f, white);
    end_texture_mode();
    return true;
#endif
#else
    (void)frame;
    warn_once(0, "@notimplemented accessibility::PostProcess on this backend "
                 "(no raylib/sokol render texture); the frame is unchanged");
    return false;
#endif
  }

private:
  RenderTarget scratch;
#ifdef AFTER_HOURS_USE_RAYLIB
  std::optional<effects::Effect> effect;
#endif
};

} // namespace accessibility
} // namespace afterhours
