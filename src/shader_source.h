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
// Uniforms are declared, not reflected. Metal will not say what a compiled
// program's buffer holds, and guessing from the text would be a parser
// pretending to be a compiler, so the app names its fields once --
// ShaderSourceDesc::uniforms -- and the library lays them out by Metal's
// rules, tells the app where they landed (graphics::shader_uniforms()), and
// writes them by name, by location, or as one block of bytes. The MSL side
// is the same struct in the same order:
//
//   struct Uniforms { float time; float2 mouse; float4 palette[4]; };
//   fragment float4 _main(AfterhoursFragmentIn in [[stage_in]],
//                         constant Uniforms &u [[buffer(0)]]) { ... }
//
// A vec3 takes sixteen bytes and the next field starts after them, which is
// Metal's rule and the one an app hand-rolling a struct gets wrong. On
// raylib the same declaration names GLSL uniforms, and a block of bytes is
// unpacked field by field, so one struct feeds both. A block with no fields
// at all (uniform_block_size alone) is sokol's typeless form for an app that
// owns the struct end to end; raylib has nothing to unpack it into and says
// so. One sampler field is the sampled texture, not bytes in the block.
//
// Drawing is draw_shader_rect() / draw_shader_texture() in
// drawing_helpers.h, in pass coordinates: a camera or a push_rotation()
// transform does not move a shader quad, because sokol_gl will not say what
// matrix it is holding. begin_shader_mode() plus draw_rectangle() draws the
// same quad, which is how the raylib spelling of this already read.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace afterhours::graphics {

enum class ShaderDialect { Glsl, Metal };

enum class ShaderUniformKind {
  Float,
  Vec2,
  Vec3,
  Vec4,
  Int,
  IVec2,
  IVec3,
  IVec4,
  Mat4,
  Sampler2D,
};

struct ShaderUniformField {
  std::string name;
  ShaderUniformKind kind = ShaderUniformKind::Float;
  int count = 1; // array length
  // Where the library put it, filled in on load and read back through
  // graphics::shader_uniforms(). A sampler has no bytes and says so with
  // npos.
  std::size_t offset = static_cast<std::size_t>(-1);
};

namespace shader_uniform_detail {

// Bytes one element carries on the CPU side of set_shader_value: a vec3 is
// three floats there and sixteen bytes in the block.
inline std::size_t packed_size(ShaderUniformKind kind) {
  switch (kind) {
  case ShaderUniformKind::Float:
  case ShaderUniformKind::Int:
    return 4;
  case ShaderUniformKind::Vec2:
  case ShaderUniformKind::IVec2:
    return 8;
  case ShaderUniformKind::Vec3:
  case ShaderUniformKind::IVec3:
    return 12;
  case ShaderUniformKind::Vec4:
  case ShaderUniformKind::IVec4:
    return 16;
  case ShaderUniformKind::Mat4:
    return 64;
  case ShaderUniformKind::Sampler2D:
    return 0;
  }
  return 0;
}

// Metal's alignment, which is also the array stride.
inline std::size_t alignment(ShaderUniformKind kind) {
  switch (kind) {
  case ShaderUniformKind::Float:
  case ShaderUniformKind::Int:
    return 4;
  case ShaderUniformKind::Vec2:
  case ShaderUniformKind::IVec2:
    return 8;
  case ShaderUniformKind::Mat4:
    return 16;
  default:
    return 16;
  }
}

inline std::size_t stride(ShaderUniformKind kind) {
  return kind == ShaderUniformKind::Mat4 ? 64 : alignment(kind);
}

struct ResolvedUniforms {
  std::vector<ShaderUniformField> fields;
  std::size_t block_size = 0;
  bool sampled_texture = false;
  std::string error;
};

inline ResolvedUniforms resolve(const std::vector<ShaderUniformField> &in,
                                 std::size_t declared_block,
                                 bool sampled_texture) {
  ResolvedUniforms out;
  out.sampled_texture = sampled_texture;
  std::size_t at = 0;
  int samplers = 0;
  for (ShaderUniformField field : in) {
    if (field.name.empty()) {
      out.error = "a uniform field with no name";
      return out;
    }
    for (const auto &seen : out.fields)
      if (seen.name == field.name) {
        out.error = "uniform '" + field.name + "' declared twice";
        return out;
      }
    if (field.count <= 0 || field.count > 1024) {
      out.error = "uniform '" + field.name + "' has a count of " +
                  std::to_string(field.count);
      return out;
    }
    if (field.kind == ShaderUniformKind::Sampler2D) {
      if (++samplers > 1 || field.count != 1) {
        out.error = "one sampled texture per shader quad; '" + field.name +
                    "' is a second one";
        return out;
      }
      out.sampled_texture = true;
      field.offset = static_cast<std::size_t>(-1);
      out.fields.push_back(std::move(field));
      continue;
    }
    const std::size_t align = alignment(field.kind);
    at = (at + align - 1) / align * align;
    field.offset = at;
    at += stride(field.kind) * static_cast<std::size_t>(field.count);
    out.fields.push_back(std::move(field));
  }
  if (declared_block && declared_block < at) {
    out.error = "uniform_block_size " + std::to_string(declared_block) +
                " is smaller than the " + std::to_string(at) +
                " bytes the fields lay out to";
    return out;
  }
  out.block_size = declared_block ? declared_block : (at + 15) / 16 * 16;
  if (out.block_size > 65536) {
    out.error = "a uniform block of " + std::to_string(out.block_size) +
                " bytes; a quad's uniforms are not a texture";
    return out;
  }
  return out;
}

} // namespace shader_uniform_detail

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
  // The fragment's uniform block, in MSL struct order (above). Empty with
  // a size is the typeless block; both empty is no block at all.
  std::vector<ShaderUniformField> uniforms;
  std::size_t uniform_block_size = 0;
};

} // namespace afterhours::graphics
