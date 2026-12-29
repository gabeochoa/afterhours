// A fragment program the app wrote, on both backends from one source:
// MSL against the library's quad on sokol, GLSL on raylib. The checks are
// pixels, because the interesting failures are all silent ones -- a quad
// that lands in the wrong place, a scissor that does not apply to a draw
// issued beside sokol_gl's list, a layer repainted over the shader, a
// blend mode the pipeline never heard of, and a compiler message thrown
// away on the way to {0}.
//
// AH_SHOT_DIR=<dir> also writes the procedural backdrop the PR shows.

#include <cmath>
#include <cstdio>
#include <cstdlib>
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
static const char *kAurora = R"(
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]]) {
  float2 p = in.uv;
  float wave = sin(p.x * 9.0 + sin(p.y * 5.0) * 1.7) * 0.5 + 0.5;
  float wave2 = sin((p.x + p.y) * 13.0 - 2.0) * 0.5 + 0.5;
  float glow = exp(-4.5 * distance(p, float2(0.72, 0.24)));
  float3 deep = float3(0.035, 0.06, 0.14);
  float3 teal = float3(0.05, 0.55, 0.48);
  float3 violet = float3(0.38, 0.18, 0.68);
  float3 c = mix(deep, teal, pow(wave, 2.4) * (1.0 - p.y));
  c = mix(c, violet, pow(wave2, 3.0) * 0.65);
  c += float3(0.95, 0.62, 0.28) * glow * 0.55;
  return float4(c, 1.0);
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
static const char *kAurora = R"(#version 330
in vec2 fragTexCoord; out vec4 finalColor;
void main() {
  vec2 p = fragTexCoord;
  float wave = sin(p.x * 9.0 + sin(p.y * 5.0) * 1.7) * 0.5 + 0.5;
  float wave2 = sin((p.x + p.y) * 13.0 - 2.0) * 0.5 + 0.5;
  float glow = exp(-4.5 * distance(p, vec2(0.72, 0.24)));
  vec3 c = mix(vec3(0.035, 0.06, 0.14), vec3(0.05, 0.55, 0.48),
               pow(wave, 2.4) * (1.0 - p.y));
  c = mix(c, vec3(0.38, 0.18, 0.68), pow(wave2, 3.0) * 0.65);
  c += vec3(0.95, 0.62, 0.28) * glow * 0.55;
  finalColor = vec4(c, 1.0);
}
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
  // So raylib's compiler lines are readable here too; a no-op on sokol.
  g::route_backend_logs(LogSeverity::LOG_INFO);

  auto gradient = load(kGradient, false, "gradient");
  check(g::is_shader_valid(gradient), "user fragment text compiles");
  check(g::last_shader_compile_error().empty(), "a good compile says nothing");

  // Order, place, uv and tint in one frame. The translucent white under the
  // quad is the repaint detector: flushing sokol_gl mid-pass and again at
  // pass end would lay it over the shader and lift every channel.
  {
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

  // Scissor and blend are the pass's, not the shader's to ignore.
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

  // A sampled texture, and the two ways to get the pairing wrong.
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

  // The raylib spelling, on sokol too.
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

  // Refusals, each with its reason and no handle.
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

  // An unloaded shader draws nothing and says so by returning false.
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

  if (const char *dir = std::getenv("AH_SHOT_DIR")) {
    std::filesystem::create_directories(dir);
    auto aurora = load(kAurora, false, "aurora");
    auto rt = load_render_texture(640, 400);
    begin_texture_mode(rt);
    draw_shader_rect(aurora, RectangleType{0, 0, 640, 400},
                     Color{255, 255, 255, 255});
    // Ordinary draws over it, in order: a card, its title bar, three rows.
    draw_rectangle_rounded(RectangleType{64, 56, 360, 288}, 0.09f, 12,
                           Color{18, 20, 28, 232}, std::bitset<4>().set());
    draw_rectangle_rounded(RectangleType{64, 56, 360, 44}, 0.3f, 12,
                           Color{38, 42, 58, 255}, std::bitset<4>().set());
    for (int i = 0; i < 3; ++i)
      draw_rectangle_rounded(
          RectangleType{92, 132.f + i * 62, 304.f - i * 64, 16}, 1.f, 8,
          Color{120, 132, 160, 255}, std::bitset<4>().set());
    draw_circle(544, 318, 34, Color{245, 180, 90, 255});
    end_texture_mode();
    capture_render_texture(rt, std::filesystem::path(dir) / "user_shader.png");
    unload_render_texture(rt);
    g::unload_shader(aurora);
  }

  g::unload_shader(gradient);
  g::unload_shader(flat);
  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
