#pragma once

// Sokol/Metal takes MSL fragment text only (a vertex stage is refused) and prepends
// <metal_stdlib> plus AfterhoursFragmentIn {position, uv 0..1 y-down, pixel in
// logical pass coords, color, rect_size}; write `fragment float4
// _main(AfterhoursFragmentIn in [[stage_in]])`, adding `texture2d<float>
// [[texture(0)]], sampler [[sampler(0)]]` when sampled_texture is set.
// Raylib takes GLSL under its own contract, vertex stage included. Quads use pass
// coordinates: camera/rotation transforms don't move them.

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
