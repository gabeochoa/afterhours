#pragma once

// Sokol MSL fragments only (AfterhoursFragmentIn, pass coords); raylib GLSL.

namespace afterhours::graphics {

enum class ShaderDialect { Glsl, Metal };

struct ShaderSourceDesc {
  const char *vertex = nullptr;
  const char *fragment = nullptr;
  ShaderDialect dialect = ShaderDialect::Glsl;
  // Declared textures must draw via draw_shader_texture(), others must not.
  bool sampled_texture = false;
  const char *label = nullptr;
};

} // namespace afterhours::graphics
