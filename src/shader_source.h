#pragma once

// A shader the app wrote, as text.
//
// The named builtin shaders (blur.fs, ps1_post.fs) are not a shader API:
// sokol recognised two file names and failed closed on everything else, so
// a window background or an in-app shader editor could not run a fragment
// program of its own. This is the text entry point beside them.
//
// The dialect is explicit because there is no honest common language here.
// Raylib compiles GLSL and takes a vertex stage too. Sokol/Metal compiles
// MSL fragment text against a fixed quad vertex stage the library owns, so
// the quad lands where every other 2D draw lands -- same pass, same scissor,
// same blend mode, in paint order -- and a vertex stage is refused rather
// than quietly dropped. Handing either backend the other dialect fails
// closed and says so in last_shader_compile_error().
//
// The MSL contract. The library prepends <metal_stdlib>, `using namespace
// metal;` and this stage-in, then the app's text verbatim:
//
//   struct AfterhoursFragmentIn {
//     float4 position [[position]];  // device pixels, Metal's own
//     float2 uv;                     // 0..1 across the quad, y down
//     float2 pixel;                  // logical pass coordinates
//     float4 color;                  // the tint, 0..1
//     float2 rect_size;              // logical quad size
//   };
//
//   fragment float4 _main(AfterhoursFragmentIn in [[stage_in]]) {
//     return float4(in.uv, 0.25, 1.0) * in.color;
//   }
//
// With sampled_texture set, the entry point also takes
// `texture2d<float> tex [[texture(0)]], sampler smp [[sampler(0)]]` and
// draw_shader_texture() binds it; uv then spans the source rectangle.
// The quad parameters live in the vertex stage, so the fragment's buffers
// are the app's.
//
// GLSL text is raylib's contract unchanged: fragTexCoord spans the quad (or
// the source rectangle), fragColor is the tint, texture0 the sampled
// texture. A custom vertex stage there is the app's, with raylib's own
// attribute names.
//
// Drawing is draw_shader_rect() / draw_shader_texture() in
// drawing_helpers.h, in pass coordinates: a camera or a push_rotation()
// transform does not move a shader quad, because sokol_gl will not say what
// matrix it is holding. begin_shader_mode() plus draw_rectangle() draws the
// same quad, which is how the raylib spelling of this already read.

namespace afterhours::graphics {

enum class ShaderDialect { Glsl, Metal };

struct ShaderSourceDesc {
  // Null or empty means the backend's quad vertex stage. Sokol refuses a
  // vertex stage outright; raylib compiles it.
  const char *vertex = nullptr;
  const char *fragment = nullptr;
  ShaderDialect dialect = ShaderDialect::Glsl;
  // The fragment samples one texture: MSL texture(0)/sampler(0), GLSL
  // texture0. A shader that declares it must be drawn with
  // draw_shader_texture(), and one that does not must not be.
  bool sampled_texture = false;
  const char *label = nullptr;
};

} // namespace afterhours::graphics
