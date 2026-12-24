#pragma once

#include <cstdint>

// Shared prewarm draws; included after backend draw calls defined.

namespace afterhours {
bool graphics_prewarm();
} // namespace afterhours

namespace afterhours::prewarm_detail {

inline TextureType scratch_texture() {
  std::uint8_t pixels[8 * 8 * 4];
  for (int i = 0; i < 8 * 8; ++i) {
    pixels[i * 4] = static_cast<std::uint8_t>(i * 4);
    pixels[i * 4 + 1] = static_cast<std::uint8_t>(255 - i * 4);
    pixels[i * 4 + 2] = 128;
    pixels[i * 4 + 3] = 255;
  }
  return load_texture_from_rgba(pixels, 8, 8);
}

// Here, not backend registration: graphics.h-only units need not link draws.
struct Install {
  Install() { graphics::detail::backend_storage().prewarm = graphics_prewarm; }
};
inline Install install{};

inline void draws(TextureType texture, Font font, bool has_font) {
  const bool recording = capture::enabled();
  capture::disable();
  const blend::Mode mode = blend::current();
  const blend::Separate separate = blend::current_separate();
  const std::size_t transitions = blend::detail::transition_count();

  draw_rectangle(RectangleType{0, 0, 64, 64}, Color{24, 28, 38, 255});
  draw_rectangle_gradient_v(RectangleType{0, 0, 32, 32},
                            Color{255, 255, 255, 255}, Color{0, 0, 0, 255});
  draw_rectangle_rounded(RectangleType{4, 36, 28, 24}, 0.4f, 8,
                         Color{45, 110, 230, 255});
  draw_circle_v(Vector2Type{48, 16}, 12.f, Color{235, 110, 45, 255});
  draw_triangle(Vector2Type{36, 60}, Vector2Type{48, 36},
                Vector2Type{60, 60}, Color{39, 201, 63, 255});
  draw_line_ex(Vector2Type{0, 63}, Vector2Type{63, 0}, 2.f,
               Color{255, 255, 255, 200});
  if (texture.width > 0)
    draw_texture_pro(
        texture,
        RectangleType{0, 0, static_cast<float>(texture.width),
                      static_cast<float>(texture.height)},
        RectangleType{16, 16, 32, 32}, Vector2Type{0, 0}, 0.f,
        Color{255, 255, 255, 255}, -1);
  if (has_font)
    draw_text_ex(font, "Ag", Vector2Type{4, 4}, 24.f, 1.f,
                 Color{255, 255, 255, 255});
  for (const blend::Mode each :
       {blend::Mode::Additive, blend::Mode::Multiplied,
        blend::Mode::AlphaPremultiply, blend::Mode::Alpha}) {
    set_blend_mode(each);
    draw_rectangle(RectangleType{8, 8, 48, 48}, Color{255, 255, 255, 64});
  }

  if (mode == blend::Mode::CustomSeparate)
    set_blend_mode_separate(separate);
  else
    set_blend_mode(mode);
  blend::detail::transition_count() = transitions;
  if (recording)
    capture::enable();
}

} // namespace afterhours::prewarm_detail
