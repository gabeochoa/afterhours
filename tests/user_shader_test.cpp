#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "../src/drawing_helpers.h"
#include "../src/graphics.h"

using namespace afterhours;
namespace g = afterhours::graphics;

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
static const char *kGradient = R"(
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]]) {
  return float4(in.uv.x, in.uv.y, 0.25, 1.0) * in.color;
}
)";
static const char *kFlat = R"(
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]]) {
  return in.color;
}
)";
static const char *kInvert = R"(
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]],
                      texture2d<float> tex [[texture(0)]],
                      sampler smp [[sampler(0)]]) {
  float4 c = tex.sample(smp, in.uv);
  return float4(1.0 - c.rgb, 1.0);
}
)";
static const char *kBroken = R"(
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]]) {
  return this_is_not_a_colour;
}
)";
#else
static constexpr g::ShaderDialect kDialect = g::ShaderDialect::Glsl;
static const char *kGradient = R"(#version 330
in vec2 fragTexCoord; in vec4 fragColor; out vec4 finalColor;
void main() { finalColor = vec4(fragTexCoord, 0.25, 1.0) * fragColor; }
)";
static const char *kFlat = R"(#version 330
in vec4 fragColor; out vec4 finalColor;
void main() { finalColor = fragColor; }
)";
static const char *kInvert = R"(#version 330
in vec2 fragTexCoord; uniform sampler2D texture0; out vec4 finalColor;
void main() { vec4 c = texture(texture0, fragTexCoord);
              finalColor = vec4(1.0 - c.rgb, 1.0); }
)";
static const char *kBroken = R"(#version 330
out vec4 finalColor;
void main() { finalColor = this_is_not_a_colour; }
)";
#endif

static constexpr int W = 160, H = 120;
struct Px { int r, g, b, a; };
static Px at(const RGBACapture &c, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return {c.pixels[i], c.pixels[i + 1], c.pixels[i + 2], c.pixels[i + 3]};
}

template <typename Draw> static RGBACapture frame(Draw &&draw) {
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  draw_rectangle(RectangleType{0, 0, W, H}, Color{12, 14, 20, 255});
  draw();
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  if (!shot) {
    check(false, "render texture readback");
    return RGBACapture{W, H, std::vector<uint8_t>(W * H * 4, 0)};
  }
  return *shot;
}

static g::ShaderType load(const char *fragment, bool sampled = false,
                          const char *label = "test") {
  g::ShaderSourceDesc desc;
  desc.fragment = fragment;
  desc.dialect = kDialect;
  desc.sampled_texture = sampled;
  desc.label = label;
  return g::load_shader_source(desc);
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "user shader test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  g::route_backend_logs(LogSeverity::LOG_INFO);

  auto gradient = load(kGradient, false, "gradient");
  check(g::is_shader_valid(gradient), "user fragment text compiles");
  check(g::last_shader_compile_error().empty(), "a good compile says nothing");

  {
    // Translucent white underneath detects a sokol_gl repaint over the shader.
    const auto shot = frame([&] {
      draw_rectangle(RectangleType{0, 0, W, H}, Color{255, 255, 255, 128});
      check(draw_shader_rect(gradient, RectangleType{20, 20, 100, 80},
                             Color{255, 255, 255, 255}),
            "shader quad draws");
      draw_rectangle(RectangleType{100, 80, 40, 30}, Color{220, 30, 30, 255});
    });
    const Px tl = at(shot, 25, 25), br = at(shot, 115, 75);
    std::printf("  gradient tl=%d,%d,%d br=%d,%d,%d under=%d after=%d,%d\n",
                tl.r, tl.g, tl.b, br.r, br.g, br.b, at(shot, 5, 5).r,
                at(shot, 115, 95).r, at(shot, 115, 95).g);
    check(tl.r < 30 && tl.g < 40, "uv starts at the quad's top left");
    check(br.r > 220 && br.g > 160, "uv ends at the quad's bottom right");
    check(near(tl.b, 64) && near(br.b, 64),
          "what was under the quad was not repainted over it");
    check(at(shot, 5, 5).r > 110, "the quad stayed inside its rectangle");
    check(near(at(shot, 115, 95).r, 220) && near(at(shot, 115, 95).g, 30),
          "a draw after the shader still paints, on top");
  }

  auto flat = load(kFlat, false, "flat");
  {
    const auto shot = frame([&] {
      begin_scissor_mode(0, 0, W / 2, H);
      draw_shader_rect(flat, RectangleType{0, 0, W, H},
                       Color{30, 200, 90, 255});
      end_scissor_mode();
    });
    check(near(at(shot, 40, 60).g, 200), "inside the scissor the shader paints");
    check(near(at(shot, 120, 60).r, 12) && near(at(shot, 120, 60).g, 14),
          "outside it the backdrop is untouched");
  }
  {
    const auto shot = frame([&] {
      draw_rectangle(RectangleType{0, 0, W, H}, Color{0, 0, 100, 255});
      blend_scope additive(blend::Mode::Additive);
      draw_shader_rect(flat, RectangleType{10, 10, 60, 60},
                       Color{128, 0, 0, 255});
    });
    const Px p = at(shot, 40, 40);
    std::printf("  additive=%d,%d,%d\n", p.r, p.g, p.b);
    check(near(p.r, 128) && near(p.b, 100),
          "the pipeline carries the blend mode in force");
  }

  {
    const uint8_t teal[4] = {0, 180, 180, 255};
    TextureType tex = load_texture_from_rgba(teal, 1, 1, 0);
    auto invert = load(kInvert, true, "invert");
    check(g::is_shader_valid(invert), "a sampling shader compiles");
    const auto shot = frame([&] {
      check(draw_shader_texture(invert, tex, RectangleType{0, 0, 1, 1},
                                RectangleType{30, 30, 80, 60},
                                Color{255, 255, 255, 255}),
            "shader texture quad draws");
      check(!draw_shader_rect(invert, RectangleType{0, 0, 10, 10},
                              Color{255, 255, 255, 255}) ||
#ifdef AFTER_HOURS_SOKOL
                false,
#else
                true, // GLSL has no declared pairing to check against
#endif
            "sokol refuses a sampling shader drawn without its texture");
    });
    const Px p = at(shot, 70, 60);
    check(near(p.r, 255) && near(p.g, 75) && near(p.b, 75),
          "the fragment sampled the texture it was handed");
    g::unload_shader(invert);
  }

  {
    const auto shot = frame([&] {
      g::begin_shader_mode(flat);
      draw_rectangle(RectangleType{40, 30, 70, 50}, Color{20, 60, 230, 255});
      g::end_shader_mode();
      draw_rectangle(RectangleType{0, 0, 20, 20}, Color{240, 220, 40, 255});
    });
    check(near(at(shot, 70, 50).b, 230),
          "begin_shader_mode plus a rectangle runs the program");
    check(near(at(shot, 10, 10).r, 240), "and ending it really ends it");
  }

  {
    auto broken = load(kBroken, false, "broken");
    check(broken.id == 0, "a failed compile is {0}, not a fallback");
    const std::string why = g::last_shader_compile_error();
    std::printf("  compiler said: %.160s\n", why.c_str());
    check(why.find("this_is_not_a_colour") != std::string::npos ||
              why.find("error") != std::string::npos,
          "the compiler's own words come back");
    g::ShaderSourceDesc wrong;
    wrong.fragment = kFlat;
    wrong.dialect = kDialect == g::ShaderDialect::Metal
                        ? g::ShaderDialect::Glsl
                        : g::ShaderDialect::Metal;
    check(g::load_shader_source(wrong).id == 0,
          "the other backend's dialect fails closed");
    check(!g::last_shader_compile_error().empty(), "and says why");
    check(load("", false, "empty").id == 0, "no source is no shader");
#ifdef AFTER_HOURS_SOKOL
    g::ShaderSourceDesc vs;
    vs.vertex = "vertex float4 _main() { return 0; }";
    vs.fragment = kFlat;
    vs.dialect = kDialect;
    check(g::load_shader_source(vs).id == 0,
          "sokol refuses a vertex stage instead of dropping it");
    check(g::get_shader_location(gradient, "resolution") == -1,
          "a builtin's uniform names are not a user shader's");

    const auto path =
        std::filesystem::temp_directory_path() / "ah_user_shader.metal";
    std::ofstream(path) << kFlat;
    auto from_file = g::load_shader(nullptr, path.string().c_str());
    check(g::is_shader_valid(from_file), "a .metal file compiles by path");
    g::unload_shader(from_file);
    std::filesystem::remove(path);
#endif
  }

  {
    auto gone = load(kFlat, false, "gone");
    g::unload_shader(gone);
    check(!g::is_shader_valid(gone), "unload really unloads");
    const auto shot = frame([&] {
      check(!draw_shader_rect(gone, RectangleType{0, 0, W, H},
                              Color{255, 0, 0, 255}),
            "drawing an unloaded shader is refused");
    });
    check(near(at(shot, 80, 60).r, 12), "and paints nothing");
  }

  g::unload_shader(gradient);
  g::unload_shader(flat);
  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
