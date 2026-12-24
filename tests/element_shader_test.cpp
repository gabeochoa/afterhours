// Element shader effects, in pixels, in both renderers.
//
// The case that matters is two neighbouring widgets sharing one program:
// with_shader() alone left the uniforms to whoever set them last, and the
// batched renderer treated an adjacent end/start of the same program as
// nothing happening. Here the first widget is red, the second green, from
// the same shader in the same frame -- a renderer that uploads once, or
// dedupes the second start, paints both the same colour.
//
// AH_SHOT_DIR=<dir> also writes the picture the PR shows.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
namespace g = afterhours::graphics;

namespace {

#ifdef AFTER_HOURS_SOKOL
constexpr g::ShaderDialect kDialect = g::ShaderDialect::Metal;
// Sokol runs a user program on plain rectangles only (shader_source.h), so
// these are flat divs with no corners and no label: exactly the surface
// both backends agree on.
const char *kFragment = R"(
struct Uniforms { float3 base; float3 accent; float u_progress; };
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]],
                      constant Uniforms &u [[buffer(0)]]) {
  float3 c = mix(u.base, u.accent, clamp(u.u_progress, 0.0, 1.0));
  float sheen = smoothstep(0.35, 0.5, in.uv.x + in.uv.y * 0.35) *
                smoothstep(0.85, 0.6, in.uv.x + in.uv.y * 0.35);
  return float4(c + sheen * 0.18, in.color.a);
}
)";
#else
constexpr g::ShaderDialect kDialect = g::ShaderDialect::Glsl;
// Raylib's batch gives a plain rectangle the white texture, so there is no
// per-element uv to shade with; the wave keys off gl_FragCoord instead, and
// a program that needs the element's own frame has to be handed it as a
// uniform. Texture alpha is kept, which is what stops the same shader from
// turning a label into solid glyph boxes.
const char *kFragment = R"(#version 330
in vec2 fragTexCoord; in vec4 fragColor;
uniform sampler2D texture0;
uniform vec3 base; uniform vec3 accent; uniform float u_progress;
out vec4 finalColor;
void main() {
  vec3 c = mix(base, accent, clamp(u_progress, 0.0, 1.0));
  float wave = sin((gl_FragCoord.x + gl_FragCoord.y * 1.7) * 0.055 +
                   u_progress * 6.2831) * 0.5 + 0.5;
  c *= 0.86 + 0.22 * wave;
  finalColor = vec4(c, texture(texture0, fragTexCoord).a * fragColor.a);
}
)";
#endif

// Declared layout: vec3, vec3, float. A vec3 takes sixteen bytes.
struct Block {
  float base[3]{};
  float pad0 = 0.f;
  float accent[3]{};
  float pad1 = 0.f;
  float u_progress = 0.f;
  float pad2[3]{};
};
static_assert(sizeof(Block) == 48);

g::ShaderType &program() {
  static g::ShaderType shader = [] {
    g::ShaderSourceDesc desc;
    desc.fragment = kFragment;
    desc.dialect = kDialect;
    desc.label = "element shader test";
    desc.uniforms = {{"base", g::ShaderUniformKind::Vec3},
                     {"accent", g::ShaderUniformKind::Vec3},
                     {"u_progress", g::ShaderUniformKind::Float}};
    return g::load_shader_source(desc);
  }();
  return shader;
}

Block block(float br, float bg, float bb, float ar, float ag, float ab,
            float progress = 0.f) {
  Block b;
  b.base[0] = br; b.base[1] = bg; b.base[2] = bb;
  b.accent[0] = ar; b.accent[1] = ag; b.accent[2] = ab;
  b.u_progress = progress;
  return b;
}

ComponentConfig box(float x, float y, float w = 120.f, float h = 70.f) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_corner_radius(0)
      .with_skip_grid_snap(true)
      .with_custom_background(Color{255, 255, 255, 255});
}

struct Frame {
  std::optional<RGBACapture> capture;
  Color pixel(int x, int y) const {
    const size_t i =
        (static_cast<size_t>(y) * capture->width + static_cast<size_t>(x)) * 4;
    return Color{capture->pixels[i], capture->pixels[i + 1],
                 capture->pixels[i + 2], capture->pixels[i + 3]};
  }
};

Frame render_frame(ui_test::ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{12, 14, 20, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  Frame frame;
  frame.capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(frame.capture.has_value());
  return frame;
}

bool dark(Color c) { return c.r < 40 && c.g < 40 && c.b < 50; }

void check_elements(bool batched) {
  CHECK(g::is_shader_valid(program()));
  ui_test::ImmTestHarness h;
  h.begin_frame();
  // Adjacent, same program, different blocks and progress.
  div(h.context(), mk(h.root(), 0),
      box(20, 20).with_element_shader(
          ElementShader(program())
              .with_uniform_block(block(0.85f, 0.12f, 0.10f, 1, 1, 1))
              .with_progress(0.f)));
  // The block says progress 0 (blue); with_progress wins, so green.
  div(h.context(), mk(h.root(), 1),
      box(160, 20).with_element_shader(
          ElementShader(program())
              .with_uniform_block(block(0.05f, 0.15f, 0.9f, 0.05f, 0.8f, 0.25f))
              .with_progress(1.f)));
  // Halfway between red and blue, clipped to its left half.
  div(h.context(), mk(h.root(), 2),
      box(20, 120).with_element_shader(
          ElementShader(program())
              .with_uniform_block(block(0.9f, 0.05f, 0.05f, 0.05f, 0.1f, 0.95f))
              .with_progress(0.5f)
              .with_clip(ShaderClip::inset_fraction(0.f, 0.f, 0.5f, 0.f))));
  // Insets that cross: nothing draws, and the widget after it still does.
  div(h.context(), mk(h.root(), 3),
      box(160, 120).with_element_shader(
          ElementShader(program())
              .with_uniform_block(block(1, 1, 0, 1, 1, 0))
              .with_clip(ShaderClip::inset_fraction(0.6f, 0.f, 0.6f, 0.f))));
  div(h.context(), mk(h.root(), 4),
      box(300, 120, 60, 70).with_custom_background(Color{230, 180, 40, 255}));

  Frame f = render_frame(h, batched);
  if (!f.capture) return;
  const Color a = f.pixel(40, 35), b = f.pixel(180, 35);
  CHECK(a.r > 170 && a.g < 90 && a.b < 90);          // its own block
  CHECK(b.g > 160 && b.r < 90 && b.b < 120);         // not the first's
  const Color mid = f.pixel(40, 135);
  CHECK(mid.r > 80 && mid.r < 170 && mid.b > 80 && mid.b < 180);
  CHECK(dark(f.pixel(110, 135)));                     // clipped half
  CHECK(dark(f.pixel(220, 155)));                     // closed mask
  const Color after = f.pixel(330, 155);
  CHECK(after.r > 180 && after.g > 130 && after.b < 90); // scissor let go
}

void check_ancestor_clip(bool batched) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto parent = div(h.context(), mk(h.root(), 0),
                    box(20, 20, 100, 90)
                        .with_transparent_bg()
                        .with_overflow(Overflow::Hidden));
  // Wider than the parent, and masked off its left quarter: only the
  // intersection may paint.
  div(h.context(), mk(parent.ent(), 0),
      box(0, 10, 200, 60).with_element_shader(
          ElementShader(program())
              .with_uniform_block(block(0.1f, 0.75f, 0.8f, 0.1f, 0.75f, 0.8f))
              .with_clip(ShaderClip::inset_fraction(0.25f, 0.f, 0.f, 0.f))));
  Frame f = render_frame(h, batched);
  if (!f.capture) return;
  CHECK(dark(f.pixel(40, 60)));        // inside the parent, masked off
  const Color in = f.pixel(90, 60);
  CHECK(in.g > 140 && in.b > 140);     // the intersection
  CHECK(dark(f.pixel(160, 60)));       // masked in, outside the parent
}

} // namespace

TEST(element_shaders_imm) { check_elements(false); }
TEST(element_shaders_batched) { check_elements(true); }
TEST(element_shader_clip_meets_ancestor_imm) { check_ancestor_clip(false); }
TEST(element_shader_clip_meets_ancestor_batched) { check_ancestor_clip(true); }

TEST(shader_clip_math) {
  const RectangleType r{100, 50, 200, 80};
  const auto a = ShaderClip::inset_px(10, 5, 30, 15).resolve(r);
  CHECK(a.x == 110 && a.y == 55 && a.width == 160 && a.height == 60);
  const auto b = ShaderClip::inset_fraction(0.25f, 0, 0.25f, 0.5f).resolve(r);
  CHECK(b.x == 150 && b.width == 100 && b.height == 40);
  CHECK(ShaderClip::bounds().resolve(r).width == 200);
  CHECK(ShaderClip::inset_px(150, 0, 150, 0).resolve(r).width == 0);
  // A name the program never declared uploads nothing and says so.
  ElementShader e(program());
  e.with_progress(0.5f, "no_such_uniform");
  CHECK(!e.apply());
  // apply_overrides carries the effect, and a plain with_shader clears it.
  ComponentConfig base;
  base.with_element_shader(ElementShader(program()).with_progress(0.25f));
  const auto merged = ComponentConfig{}.apply_overrides(base);
  CHECK(merged.element_shader && merged.element_shader->progress == 0.25f);
  const auto plain = base.apply_overrides(ComponentConfig{}.with_shader(program()));
  CHECK(plain.shader && !plain.element_shader);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("element shaders");
  if (const char *dir = std::getenv("AH_SHOT_DIR")) {
    // The PR picture: one program, six elements, six answers. Labels sit
    // under each panel as siblings, since a shaded element's own label
    // would go through the program too.
    ui_test::ImmTestHarness h;
    h.begin_frame();
    struct Panel { const char *label; ElementShader effect; };
    auto fx = [](Block b, float p) {
      return ElementShader(program()).with_uniform_block(b).with_progress(p);
    };
    std::vector<Panel> panels;
    panels.push_back({"progress 0", fx(block(.12f,.16f,.55f,.95f,.45f,.15f), 0.f)});
    panels.push_back({"progress .5", fx(block(.12f,.16f,.55f,.95f,.45f,.15f), .5f)});
    panels.push_back({"progress 1", fx(block(.12f,.16f,.55f,.95f,.45f,.15f), 1.f)});
    panels.push_back({"other block", fx(block(.05f,.45f,.30f,.75f,.90f,.35f), .35f)});
    auto wiped = fx(block(.45f,.12f,.60f,.90f,.30f,.65f), .6f);
    wiped.with_clip(ShaderClip::inset_fraction(0.f, 0.f, .38f, 0.f));
    panels.push_back({"clip: right 38% gone", wiped});
    auto inset = fx(block(.10f,.35f,.65f,.20f,.80f,.85f), .7f);
    inset.with_clip(ShaderClip::inset_px(18, 14, 18, 14));
    panels.push_back({"clip: inset px", inset});
    int id = 0;
    for (size_t i = 0; i < panels.size(); i++) {
      const float x = 30.f + static_cast<float>(i % 3) * 250.f;
      const float y = 45.f + static_cast<float>(i / 3) * 280.f;
      div(h.context(), mk(h.root(), id++),
          box(x, y, 215, 195).with_element_shader(panels[i].effect));
      div(h.context(), mk(h.root(), id++),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(215), pixels(26)})
              .with_absolute_position(x, y + 208)
              .with_transparent_bg()
              .with_label(panels[i].label)
              .with_font(UIComponent::DEFAULT_FONT, pixels(19))
              .with_custom_text_color(Color{220, 226, 240, 255}));
    }
    Frame f = render_frame(h, true);
    if (auto png = capture_render_texture_png(graphics::get_render_texture())) {
      std::filesystem::create_directories(dir);
      std::ofstream out(std::filesystem::path(dir) / "element-shaders.png",
                        std::ios::binary);
      out.write(reinterpret_cast<const char *>(png->bytes.data()),
                static_cast<std::streamsize>(png->bytes.size()));
    }
  }
  graphics::shutdown();
  return result;
}
