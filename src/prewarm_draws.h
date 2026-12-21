#pragma once

// The draws graphics::prewarm() submits, shared by the backends that have a
// GPU. Included at the end of a backend's drawing helpers, because it is
// written against the draw calls they define and there is no third copy of
// those to include instead.
//
// What is here is what a first frame usually discovers: the untextured
// pipeline, the textured one, the font atlas and its upload, and a pipeline
// per blend mode. Custom shaders are not here and cannot be -- the library
// does not know which ones an app will load, and compiling a shader nobody
// asked for warms nothing. Neither are an app's glyphs at an app's sizes;
// prewarm_text is that call.

namespace afterhours::prewarm_detail {

inline void draws(TextureType texture, Font font, bool has_font) {
  // The caller may be recording what it drew. This is not that.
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
  // Each mode is its own pipeline on sokol and its own state change on raylib.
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
  // A count of how often an app changed blend mode should not include this.
  blend::detail::transition_count() = transitions;
  if (recording)
    capture::enable();
}

} // namespace afterhours::prewarm_detail
