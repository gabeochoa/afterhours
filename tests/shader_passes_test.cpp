// Ordered shader passes over real render textures. Order is the thing
// worth proving in pixels, so the same two channel passes run both
// ways round and have to land on different, predicted colours; a
// disabled pass and a broken shader both have to leave no trace. The
// shipped blur then goes through the chain twice, once per axis.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "../src/graphics.h"
#include "../src/plugins/effects.h"
#include "../src/plugins/files.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static constexpr int W = 320, H = 200;
static std::array<int, 3> at(const RGBACapture &c, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return {c.pixels[i], c.pixels[i + 1], c.pixels[i + 2]};
}
static bool near(std::array<int, 3> p, int r, int g_, int b, int slack = 6) {
  return std::abs(p[0] - r) <= slack && std::abs(p[1] - g_) <= slack &&
         std::abs(p[2] - b) <= slack;
}
static void show(const char *label, std::array<int, 3> p) {
  std::printf("  %-28s %d,%d,%d\n", label, p[0], p[1], p[2]);
}

static const char *kSwap = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
out vec4 finalColor;
void main() {
  vec4 c = texture(texture0, fragTexCoord);
  finalColor = vec4(c.g, c.r, c.b, c.a) * colDiffuse * fragColor;
}
)";

// Deliberately not invertible, so running it before or after the swap
// can't come out the same.
static const char *kScaleRed = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform float amount;
out vec4 finalColor;
void main() {
  vec4 c = texture(texture0, fragTexCoord);
  c.r *= amount;
  finalColor = c * colDiffuse * fragColor;
}
)";

static effects::Effect swap_effect() {
  return effects::Effect::load_from_memory("swap_rg", {"", kSwap});
}
static bool add_scale(effects::ShaderPasses &chain) {
  return chain.add("scale_red",
                   effects::Effect::load_from_memory("scale_red", {"", kScaleRed}),
                   [](effects::Effect &e, int, int) { e.set("amount", 0.25f); });
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("shader_passes_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "shader passes test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  files::init("shader_passes_test");

  // A little kart scene: sky, track, a kart, and one flat patch whose
  // colour the channel maths below predicts exactly.
  auto source = load_render_texture(W, H);
  begin_texture_mode(source);
  g::clear_background(Color{90, 150, 210, 255});
  draw_circle(272, 38, 22, Color{250, 220, 120, 255});
  draw_rectangle(RectangleType{0, 120, W, 80}, Color{70, 140, 80, 255});
  draw_triangle({70, 200}, {250, 200}, {176, 118}, Color{58, 58, 66, 255});
  draw_rectangle(RectangleType{154, 132, 8, 26}, Color{245, 245, 240, 255});
  draw_rectangle(RectangleType{132, 150, 56, 20}, Color{210, 60, 50, 255});
  draw_circle(142, 175, 10, Color{24, 24, 28, 255});
  draw_circle(180, 175, 10, Color{24, 24, 28, 255});
  draw_rectangle(RectangleType{16, 16, 72, 56}, Color{200, 100, 50, 255});
  end_texture_mode();
  const auto src = capture_render_texture_rgba(source);
  check(src && near(at(*src, 52, 44), 200, 100, 50), "source patch is 200,100,50");

  effects::ShaderPasses swap_first;
  check(swap_first.add("swap_rg", swap_effect()), "swap pass added");
  check(add_scale(swap_first), "scale pass added");
  check(!swap_first.add("swap_rg", swap_effect()), "a duplicate name is refused");
  check(swap_first.passes.size() == 2, "the refused pass didn't sneak in");

  effects::ShaderPasses scale_first;
  check(add_scale(scale_first), "scale added first");
  check(scale_first.add("swap_rg", swap_effect()), "swap added second");

  auto &a_rt = swap_first.apply(source);
  const auto a = capture_render_texture_rgba(a_rt);
  auto &b_rt = scale_first.apply(source);
  const auto b = capture_render_texture_rgba(b_rt);
  check(a.has_value() && b.has_value(), "both chains read back");
  if (a && b) {
    show("swap then scale red", at(*a, 52, 44));
    show("scale red then swap", at(*b, 52, 44));
    // (200,100,50) -> swap -> (100,200,50) -> quarter red -> (25,200,50)
    check(near(at(*a, 52, 44), 25, 200, 50), "swap-then-scale lands where the maths says");
    // (200,100,50) -> quarter red -> (50,100,50) -> swap -> (100,50,50)
    check(near(at(*b, 52, 44), 100, 50, 50), "scale-then-swap lands somewhere else");
    check(at(*a, 52, 44) != at(*b, 52, 44), "order matters in pixels");
    // Sky stays at the top: two ping-pong blits would flip the image if
    // either one got the render texture's orientation wrong. Sky blue
    // (90,150,210) through swap+quarter-red is (37,90,210).
    check(near(at(*a, 300, 8), 37, 90, 210, 10), "the image is still upright after two passes");
  }
  check(swap_first.last_order.size() == 2 &&
            swap_first.last_order[0] == "swap_rg" &&
            swap_first.last_order[1] == "scale_red",
        "last_order names what ran");
  check(swap_first.width() == W && swap_first.height() == H,
        "intermediates followed the input size");

  // The shot: source, then the same two passes in each order.
  {
    auto combined = load_render_texture(W * 3 + 16, H);
    begin_texture_mode(combined);
    g::clear_background(Color{12, 12, 16, 255});
    draw_render_texture(source, 0, 0, Color{255, 255, 255, 255});
    draw_render_texture(a_rt, W + 8, 0, Color{255, 255, 255, 255});
    draw_render_texture(b_rt, W * 2 + 16, 0, Color{255, 255, 255, 255});
    end_texture_mode();
    const auto all = capture_render_texture_rgba(combined);
    check(all && near(at(*all, 52, 44), 200, 100, 50) &&
              near(at(*all, W + 60, 44), 25, 200, 50) &&
              near(at(*all, W * 2 + 68, 44), 100, 50, 50),
          "the composite carries all three");
    if (const char *dir = std::getenv("SHADER_PASSES_SHOT_DIR")) {
      std::filesystem::create_directories(dir);
      check(capture_render_texture(combined, std::filesystem::path(dir) /
                                                 "pass_order.png"),
            "shot written");
    }
    unload_render_texture(combined);
  }

  // Disabled really means skipped, not run with a neutral uniform.
  check(swap_first.set_enabled("scale_red", false), "scale turned off");
  check(!swap_first.is_enabled("scale_red"), "and reports off");
  auto &only_swap = swap_first.apply(source);
  const auto os = capture_render_texture_rgba(only_swap);
  if (os) {
    show("swap alone", at(*os, 52, 44));
    check(near(at(*os, 52, 44), 100, 200, 50), "a disabled pass leaves no trace");
  }
  check(swap_first.last_order.size() == 1 && swap_first.last_skipped == 1,
        "one ran, one skipped");
  check(!swap_first.set_enabled("no_such_pass", true),
        "toggling a name that isn't there says so");

  // Nothing enabled: the input itself comes back, so callers can always
  // composite the return value.
  swap_first.set_enabled("swap_rg", false);
  check(&swap_first.apply(source) == &source, "an all-off chain returns its input");

  // A shader that didn't compile is skipped rather than drawn with
  // raylib's fallback, and describe() is where a person finds out.
  effects::ShaderPasses broken;
  broken.add("broken", effects::Effect::load_from_memory(
                           "broken", {"", "#version 330\nthis is not glsl\n"}));
  broken.add("swap_rg", swap_effect());
  auto &br = broken.apply(source);
  const auto br_img = capture_render_texture_rgba(br);
  check(br_img && near(at(*br_img, 52, 44), 100, 200, 50),
        "the pass after a broken shader still runs on clean input");
  check(broken.last_order.size() == 1 && broken.last_skipped == 1,
        "the broken pass counted as skipped");
  check(broken.describe().find("shader failed") != std::string::npos,
        "describe names the failed shader");
  std::printf("describe:\n%s", broken.describe().c_str());
  check(broken.remove("broken") && broken.passes.size() == 1, "remove drops a pass");

  // The shipped blur, once per axis, with the texel step derived from
  // the target size in the uniform callback.
  auto sharp = load_render_texture(W, H);
  begin_texture_mode(sharp);
  g::clear_background(Color{0, 0, 0, 255});
  draw_rectangle(RectangleType{W / 2.f, 0, W / 2.f, H}, Color{255, 255, 255, 255});
  end_texture_mode();
  effects::ShaderPasses blur;
  check(blur.add("blur_h", effects::Effect::load("blur"),
                 [](effects::Effect &e, int w, int) {
                   e.set("direction", Vector2Type{18.f / 6.46f / float(w), 0.f});
                 }),
        "horizontal blur added");
  check(blur.add("blur_v", effects::Effect::load("blur"),
                 [](effects::Effect &e, int, int h) {
                   e.set("direction", Vector2Type{0.f, 18.f / 6.46f / float(h)});
                 }),
        "vertical blur added");
  auto &soft = blur.apply(sharp);
  const auto soft_img = capture_render_texture_rgba(soft);
  if (soft_img) {
    const int edge = at(*soft_img, W / 2 - 4, H / 2)[0];
    const int far = at(*soft_img, 8, H / 2)[0];
    std::printf("  blur: 4px into the dark side 0 -> %d, far side %d\n", edge, far);
    check(edge > 20, "two blur passes spread the edge");
    check(far < 10, "and leave the far side alone");
  } else {
    check(false, "blur result read back");
  }

  // Resize follows the next input, explicit resize included.
  auto small = load_render_texture(160, 100);
  begin_texture_mode(small);
  g::clear_background(Color{200, 100, 50, 255});
  end_texture_mode();
  swap_first.set_enabled("swap_rg", true);
  swap_first.set_enabled("scale_red", true);
  auto &small_out = swap_first.apply(small);
  check(swap_first.width() == 160 && swap_first.height() == 100,
        "a smaller input resizes the intermediates");
  const auto small_img = capture_render_texture_rgba(small_out);
  check(small_img && small_img->width == 160 &&
            near(at(*small_img, 80, 50), 25, 200, 50),
        "and the chain is right at the new size");
  swap_first.resize(64, 64);
  check(swap_first.width() == 64, "explicit resize reallocates");
  auto &again = swap_first.apply(source);
  const auto again_img = capture_render_texture_rgba(again);
  check(again_img && again_img->width == W &&
            near(at(*again_img, 52, 44), 25, 200, 50),
        "growing back works too");

  // An odd number of passes ends on the other ping-pong target; three
  // swaps is one swap, wherever it lands.
  effects::ShaderPasses three;
  three.add("s1", swap_effect());
  three.add("s2", swap_effect());
  three.add("s3", swap_effect());
  const auto three_img = capture_render_texture_rgba(three.apply(source));
  check(three_img && near(at(*three_img, 52, 44), 100, 200, 50),
        "three passes ping-pong correctly");

  unload_render_texture(source);
  unload_render_texture(sharp);
  unload_render_texture(small);
  g::shutdown();
  std::printf("shader_passes_test: %d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
