#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "../src/drawing_helpers.h"
#include "../src/graphics.h"

using namespace afterhours;
namespace g = afterhours::graphics;
using Kind = g::ShaderUniformKind;

static int checks = 0, failures = 0;
static void check(bool ok, const char *what) {
  ++checks;
  if (!ok) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}
static bool near(int a, int b, int tol = 8) { return std::abs(a - b) <= tol; }

#ifdef AFTER_HOURS_SOKOL
static constexpr g::ShaderDialect kDialect = g::ShaderDialect::Metal;
static const char *kProbe = R"(
struct Uniforms {
  float u_time; float3 tint; int mode; float2 mouse; float4 palette[2];
  int2 cell; int3 shade; int4 flags; float4x4 transform;
};
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]],
                      constant Uniforms &u [[buffer(0)]]) {
  if (in.uv.x < 0.2) return float4(u.tint, 1.0);
  if (in.uv.x < 0.4) return u.palette[1];
  if (in.uv.x < 0.6)
    return float4((u.transform * float4(0, 0, 0, 1)).rgb, 1.0);
  if (in.uv.x < 0.8)
    return float4(u.u_time, u.mouse.x, float(u.mode) / 4.0, 1.0);
  return float4(float(u.cell.x) / 100.0, float(u.shade.y) / 100.0,
                float(u.flags.z) / 100.0, 1.0);
}
)";
static const char *kTypeless = R"(
struct Uniforms { float4 colour; };
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]],
                      constant Uniforms &u [[buffer(0)]]) {
  return u.colour;
}
)";
static const char *kSampled = R"(
struct Uniforms { float gain; };
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]],
                      texture2d<float> tex [[texture(0)]],
                      sampler smp [[sampler(0)]],
                      constant Uniforms &u [[buffer(0)]]) {
  return float4(tex.sample(smp, in.uv).rgb * u.gain, 1.0);
}
)";
#else
static constexpr g::ShaderDialect kDialect = g::ShaderDialect::Glsl;
static const char *kProbe = R"(#version 330
in vec2 fragTexCoord; out vec4 finalColor;
uniform float u_time; uniform vec3 tint; uniform int mode;
uniform vec2 mouse; uniform vec4 palette[2]; uniform ivec2 cell;
uniform ivec3 shade; uniform ivec4 flags; uniform mat4 transform;
void main() {
  if (fragTexCoord.x < 0.2) finalColor = vec4(tint, 1.0);
  else if (fragTexCoord.x < 0.4) finalColor = palette[1];
  else if (fragTexCoord.x < 0.6)
    finalColor = vec4((transform * vec4(0, 0, 0, 1)).rgb, 1.0);
  else if (fragTexCoord.x < 0.8)
    finalColor = vec4(u_time, mouse.x, float(mode) / 4.0, 1.0);
  else
    finalColor = vec4(float(cell.x) / 100.0, float(shade.y) / 100.0,
                      float(flags.z) / 100.0, 1.0);
}
)";
static const char *kSampled = R"(#version 330
in vec2 fragTexCoord; uniform sampler2D texture0; uniform float gain;
out vec4 finalColor;
void main() {
  finalColor = vec4(texture(texture0, fragTexCoord).rgb * gain, 1.0);
}
)";
#endif

static constexpr int W = 200, H = 100;
struct Px { int r, g, b; };
static Px at(const RGBACapture &c, int x, int y = H / 2) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return {c.pixels[i], c.pixels[i + 1], c.pixels[i + 2]};
}
template <typename Draw> static RGBACapture frame(Draw &&draw) {
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  draw_rectangle(RectangleType{0, 0, W, H}, Color{10, 10, 14, 255});
  draw();
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  if (!shot) {
    check(false, "readback");
    return RGBACapture{W, H, std::vector<uint8_t>(W * H * 4, 0)};
  }
  return *shot;
}

static std::vector<g::ShaderUniformField> probe_fields() {
  return {{"u_time", Kind::Float},   {"tint", Kind::Vec3},
          {"mode", Kind::Int},       {"mouse", Kind::Vec2},
          {"palette", Kind::Vec4, 2}, {"cell", Kind::IVec2},
          {"shade", Kind::IVec3},    {"flags", Kind::IVec4},
          {"transform", Kind::Mat4}};
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "shader uniforms test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  g::ShaderSourceDesc desc;
  desc.fragment = kProbe;
  desc.dialect = kDialect;
  desc.label = "probe";
  desc.uniforms = probe_fields();
  auto shader = g::load_shader_source(desc);
  check(g::is_shader_valid(shader), "a shader with a declared block compiles");

  const auto layout = g::shader_uniforms(shader);
  check(layout.size() == 9, "the layout comes back whole");
  const size_t want[] = {0, 16, 32, 40, 48, 80, 96, 112, 128};
  bool offsets = layout.size() == 9;
  for (size_t i = 0; offsets && i < 9; ++i)
    offsets = layout[i].offset == want[i];
  check(offsets, "Metal's offsets, vec3 padding and all");
  check(g::get_shader_location(shader, "palette") >= 0,
        "a declared name resolves");
  check(g::get_shader_location(shader, "no_such_uniform") == -1,
        "an undeclared one does not");

  const float time = 0.25f, tint[3] = {0.8f, 0.2f, 0.1f};
  const int mode = 3;
  const float mouse[2] = {0.6f, 0.9f};
  const float palette[8] = {0, 0, 0, 1, 0.1f, 0.7f, 0.3f, 1};
  const int cell[2] = {40, 7}, shade[3] = {1, 80, 2}, flags[4] = {0, 0, 60, 1};
  MatrixType matrix{};
  matrix.m0 = matrix.m5 = matrix.m10 = matrix.m15 = 1.f;
  matrix.m12 = 0.2f;
  matrix.m13 = 0.4f;
  matrix.m14 = 0.6f;

  const auto set = [&](const char *name, const void *value, int type) {
    g::set_shader_value(shader, g::get_shader_location(shader, name), value,
                        type);
  };
  set("u_time", &time, g::SHADER_UNIFORM_FLOAT);
  set("tint", tint, g::SHADER_UNIFORM_VEC3);
  set("mode", &mode, g::SHADER_UNIFORM_INT);
  set("mouse", mouse, g::SHADER_UNIFORM_VEC2);
  g::set_shader_value_v(shader, g::get_shader_location(shader, "palette"),
                        palette, g::SHADER_UNIFORM_VEC4, 2);
  set("cell", cell, g::SHADER_UNIFORM_IVEC2);
  set("shade", shade, g::SHADER_UNIFORM_IVEC3);
  set("flags", flags, g::SHADER_UNIFORM_IVEC4);
  g::set_shader_value_matrix(
      shader, g::get_shader_location(shader, "transform"), matrix);

  const auto named = frame([&] {
    draw_shader_rect(shader, RectangleType{0, 0, W, H},
                     Color{255, 255, 255, 255});
  });
  std::printf("  strips %d,%d,%d | %d,%d,%d | %d,%d,%d | %d,%d,%d | %d,%d,%d\n",
              at(named, 20).r, at(named, 20).g, at(named, 20).b,
              at(named, 60).r, at(named, 60).g, at(named, 60).b,
              at(named, 100).r, at(named, 100).g, at(named, 100).b,
              at(named, 140).r, at(named, 140).g, at(named, 140).b,
              at(named, 180).r, at(named, 180).g, at(named, 180).b);
  check(near(at(named, 20).r, 204) && near(at(named, 20).g, 51),
        "vec3 tint arrived");
  check(near(at(named, 60).g, 179) && near(at(named, 60).b, 77),
        "the second palette entry arrived, not the first");
  check(near(at(named, 100).r, 51) && near(at(named, 100).g, 102) &&
            near(at(named, 100).b, 153),
        "the matrix's translation is where a column-major program reads it");
  check(near(at(named, 140).r, 64) && near(at(named, 140).g, 153) &&
            near(at(named, 140).b, 191),
        "float, vec2 and int around the vec3's padding");
  check(near(at(named, 180).r, 102) && near(at(named, 180).g, 204) &&
            near(at(named, 180).b, 153),
        "ivec2, ivec3 and ivec4 arrived as integers");

  {
    std::vector<uint8_t> block(192, 0);
    const auto put = [&](size_t offset, const void *value, size_t size) {
      std::memcpy(block.data() + offset, value, size);
    };
    put(0, &time, 4);
    put(16, tint, 12);
    put(32, &mode, 4);
    put(40, mouse, 8);
    put(48, palette, 32);
    put(80, cell, 8);
    put(96, shade, 12);
    put(112, flags, 16);
    const float columns[16] = {1, 0, 0, 0, 0, 1, 0, 0,
                               0, 0, 1, 0, 0.2f, 0.4f, 0.6f, 1};
    put(128, columns, 64);
    const float wrong[3] = {0, 0, 1};
    set("tint", wrong, g::SHADER_UNIFORM_VEC3);
    check(g::set_shader_uniforms(shader, block.data(), block.size()),
          "the block is accepted whole");
    const auto bytes = frame([&] {
      draw_shader_rect(shader, RectangleType{0, 0, W, H},
                       Color{255, 255, 255, 255});
    });
    check(bytes.pixels == named.pixels,
          "bytes and names paint the same frame, pixel for pixel");
    check(!g::set_shader_uniforms(shader, block.data(), block.size() + 64),
          "a block larger than declared is refused");
  }

  {
    const auto shot = frame([&] {
      const float red[3] = {0.9f, 0.1f, 0.1f}, green[3] = {0.1f, 0.9f, 0.1f};
      set("tint", red, g::SHADER_UNIFORM_VEC3);
      draw_shader_rect(shader, RectangleType{0, 0, 90, H},
                       Color{255, 255, 255, 255});
      set("tint", green, g::SHADER_UNIFORM_VEC3);
      draw_shader_rect(shader, RectangleType{110, 0, 90, H},
                       Color{255, 255, 255, 255});
    });
    check(at(shot, 5).r > 200 && at(shot, 115).g > 200,
          "each quad kept the uniforms it was drawn with");
  }

  {
    const uint8_t px[4] = {100, 60, 20, 255};
    TextureType tex = load_texture_from_rgba(px, 1, 1, 0);
    g::ShaderSourceDesc sampled;
    sampled.fragment = kSampled;
    sampled.dialect = kDialect;
    sampled.label = "sampled";
    sampled.uniforms = {{"gain", Kind::Float},
#ifdef AFTER_HOURS_SOKOL
                        {"tex", Kind::Sampler2D}};
#else
                        {"texture0", Kind::Sampler2D}};
#endif
    auto s = g::load_shader_source(sampled);
    check(g::is_shader_valid(s), "a sampler field declares the texture");
    const float gain = 2.f;
    g::set_shader_value(s, g::get_shader_location(s, "gain"), &gain,
                        g::SHADER_UNIFORM_FLOAT);
#ifdef AFTER_HOURS_SOKOL
    g::set_shader_value_texture(s, g::get_shader_location(s, "tex"), tex);
    const auto shot = frame([&] {
      check(draw_shader_rect(s, RectangleType{20, 20, 80, 60},
                             Color{255, 255, 255, 255}),
            "a bound sampler draws without handing the texture again");
    });
#else
    const auto shot = frame([&] {
      check(draw_shader_texture(s, tex, RectangleType{0, 0, 1, 1},
                                RectangleType{20, 20, 80, 60},
                                Color{255, 255, 255, 255}),
            "the sampled quad draws");
    });
#endif
    check(near(at(shot, 60).r, 200) && near(at(shot, 60).g, 120),
          "the texture and the gain both arrived");
    g::unload_shader(s);
  }

#ifdef AFTER_HOURS_SOKOL
  {
    g::ShaderSourceDesc typeless;
    typeless.fragment = kTypeless;
    typeless.dialect = kDialect;
    typeless.uniform_block_size = 16;
    auto s = g::load_shader_source(typeless);
    const float colour[4] = {0.2f, 0.5f, 0.9f, 1};
    check(g::is_shader_valid(s) &&
              g::set_shader_uniforms(s, colour, sizeof(colour)),
          "a typeless block for an app that owns the struct");
    const auto shot = frame([&] {
      draw_shader_rect(s, RectangleType{0, 0, W, H},
                       Color{255, 255, 255, 255});
    });
    check(near(at(shot, 100).b, 230), "and the program read it");
    g::unload_shader(s);

    const std::string blur = std::filesystem::exists("resources/shaders/blur.fs")
                                 ? "resources/shaders/blur.fs"
                                 : "../resources/shaders/blur.fs";
    auto b = g::load_shader(nullptr, blur.c_str());
    check(g::is_shader_valid(b) && g::get_shader_location(b, "resolution") == 1 &&
              g::get_shader_location(b, "direction") == 2,
          "blur's two vec2s still resolve");
    const float dir[2] = {0.01f, 0};
    g::set_shader_value(b, 2, dir, g::SHADER_UNIFORM_VEC2);
    g::unload_shader(b);
  }
#endif

  {
    g::ShaderSourceDesc bad = desc;
    bad.uniforms = {{"tint", Kind::Vec3}, {"tint", Kind::Float}};
    check(g::load_shader_source(bad).id == 0, "a name declared twice");
    bad.uniforms = {{"a", Kind::Sampler2D}, {"b", Kind::Sampler2D}};
    check(g::load_shader_source(bad).id == 0, "a second sampler");
    bad.uniforms = probe_fields();
    bad.uniform_block_size = 16;
    check(g::load_shader_source(bad).id == 0,
          "a block smaller than its fields");
    check(g::last_shader_compile_error().find("smaller") != std::string::npos,
          "and the reason names the size");
  }

  g::unload_shader(shader);
  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
