// sokol_blend_test.cpp
// D1: the sokol backend had alpha blending disabled. sgl_defaults() loads
// sokol_gl's default pipeline and sokol_gfx defaults blending OFF, so every
// colour's alpha byte reached sgl_c4b and was then discarded -- translucent
// backgrounds filled opaque and transparent texture texels blitted as black.
// Three separately-filed symptoms across two downstream apps, one cause.
//
// This is the first sokol test binary in the repo. It renders headless (no
// window, no WindowServer) into an offscreen texture and reads the pixels back,
// so the assertion is on what the GPU actually produced rather than on which
// calls were issued.
//
// macOS/Metal only -- registered in tests/Makefile behind UNAME_S == Darwin.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include "ui_test_harness.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
namespace ui = afterhours::ui;
namespace imm = afterhours::ui::imm;
using afterhours::Color;
using afterhours::Entity;
using afterhours::EntityHelper;
using afterhours::ui::ComponentSize;
using afterhours::ui::pixels;
using afterhours::ui::imm::ComponentConfig;
using afterhours::ui::imm::mk;
// RectangleType is at global scope (developer.h), not in afterhours::.

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static constexpr int W = 200;
static constexpr int H = 200;

struct Px {
  int r, g, b, a;
};

// Render one frame through the real backend and read back the centre pixel.
static bool render_and_sample(const Color &under, const Color &over, Px &out) {
  g::begin_drawing();
  // Fill twice rather than using a clear colour: begin_texture_mode loads the
  // existing contents (SG_LOADACTION_LOAD), and we want a known backdrop that
  // the second draw composites against.
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, under);
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, over);
  g::end_drawing();

  // Raw RGBA, w*h*4 -- not PNG (capture_impl.h), so index it directly.
  std::vector<uint8_t> px = afterhours::capture_render_texture_rgba(
      g::metal_detail::g_headless_rt).value().pixels;
  if (px.size() != static_cast<size_t>(W) * H * 4) {
    fprintf(stderr, "  capture returned %zu bytes, expected %d\n", px.size(),
            W * H * 4);
    return false;
  }
  const size_t i = (static_cast<size_t>(H / 2) * W + (W / 2)) * 4;
  out = {px[i], px[i + 1], px[i + 2], px[i + 3]};
  return true;
}

static bool near(int a, int b, int tol = 6) {
  return (a > b ? a - b : b - a) <= tol;
}

// Same thing one layer up: build a real imm widget with a translucent
// background, run the real renderer, and sample the result. This is the level
// the bug was reported at.
static bool render_ui_over_blue(Px &out) {
  ui_test::ImmTestHarness h;
  imm::div(h.context(), mk(h.root(), 0),
           ComponentConfig{}
               .with_size(ComponentSize{pixels(W), pixels(H)})
               .with_custom_background(Color{255, 0, 0, 128}));
  h.layout_only();

  Entity &font_ent = EntityHelper::createPermanentEntity();
  auto &fm = font_ent.addComponent<ui::FontManager>();
  fm.load_font(ui::UIComponent::DEFAULT_FONT, afterhours::get_default_font());

  g::begin_drawing();
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, Color{0, 0, 255, 255});
  ui::RenderImm<ui_test::TestInputAction> renderer;
  renderer.for_each_with_derived(h.root(), h.context(), fm, 0.f);
  g::end_drawing();

  std::vector<uint8_t> px = afterhours::capture_render_texture_rgba(
      g::metal_detail::g_headless_rt).value().pixels;
  if (px.size() != static_cast<size_t>(W) * H * 4)
    return false;
  const size_t i = (static_cast<size_t>(H / 2) * W + (W / 2)) * 4;
  out = {px[i], px[i + 1], px[i + 2], px[i + 3]};
  return true;
}

int main() {
  printf("=== sokol blend tests ===\n\n");

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "blend test";
  if (!g::init(cfg)) {
    // No GPU (CI container, remote session). Skip rather than fail: a red
    // suite for "this machine has no Metal device" teaches nothing.
    printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }

  const Color opaque_blue{0, 0, 255, 255};
  const Color half_red{255, 0, 0, 128};
  const Color opaque_green{0, 255, 0, 255};

  // 1. The bug. Blue underneath, half-alpha red on top.
  //    Blended  -> ~(128, 0, 127): src*a + dst*(1-a).
  //    Unblended -> exactly (255, 0, 0), the alpha byte thrown away.
  {
    Px p{};
    if (render_and_sample(opaque_blue, half_red, p)) {
      check(!(p.r == 255 && p.g == 0 && p.b == 0),
            "half-alpha red does not overwrite as pure red");
      check(near(p.r, 128) && near(p.g, 0) && near(p.b, 127),
            "half-alpha red composites over blue");
      if (!(near(p.r, 128) && near(p.b, 127)))
        fprintf(stderr, "        got rgba(%d, %d, %d, %d)\n", p.r, p.g, p.b,
                p.a);
    } else {
      check(false, "captured a frame for the blended case");
    }
  }

  // 2. Opaque drawing must be untouched. This is what makes enabling blending
  //    safe as a global default: with a == 255, src-over is src*1 + dst*0.
  {
    Px p{};
    if (render_and_sample(opaque_blue, opaque_green, p)) {
      check(near(p.r, 0) && near(p.g, 255) && near(p.b, 0),
            "opaque draw still fully replaces what is under it");
      if (!near(p.g, 255))
        fprintf(stderr, "        got rgba(%d, %d, %d, %d)\n", p.r, p.g, p.b,
                p.a);
    } else {
      check(false, "captured a frame for the opaque case");
    }
  }

  // 3. Fully transparent source must leave the backdrop alone -- the texture
  //    case, where a=0 texels were blitting as black.
  {
    Px p{};
    if (render_and_sample(opaque_blue, Color{255, 0, 0, 0}, p)) {
      check(near(p.b, 255) && near(p.r, 0),
            "a fully transparent draw leaves the backdrop unchanged");
      if (!near(p.b, 255))
        fprintf(stderr, "        got rgba(%d, %d, %d, %d)\n", p.r, p.g, p.b,
                p.a);
    } else {
      check(false, "captured a frame for the transparent case");
    }
  }

  // 4. End to end through the UI layer, which is where this was actually
  //    reported: with_custom_background(Color{r,g,b,a<255}) filled opaque and
  //    with_opacity() had no effect. Cases 1-3 drive draw_rectangle directly,
  //    so they would still pass if the fix somehow did not reach imm widgets.
  {
    Px p{};
    if (render_ui_over_blue(p)) {
      check(!(p.r == 255 && p.g == 0 && p.b == 0),
            "a translucent div background is not filled opaque");
      check(near(p.r, 128, 12) && near(p.b, 127, 12),
            "with_custom_background alpha composites over what is behind it");
      if (!near(p.r, 128, 12))
        fprintf(stderr, "        got rgba(%d, %d, %d, %d)\n", p.r, p.g, p.b,
                p.a);
    } else {
      check(false, "rendered a UI frame");
    }
  }

  // 5. Nested texture modes resume the outer target with its blend,
  //    camera and scissor intact. Resuming runs sgl_defaults(), which
  //    loads the blend-off default pipeline and identities the matrices
  //    while blend::current() still names the tracked mode -- so without
  //    a reapply, the first draw after a resume used the wrong pipeline
  //    and no camera, even though every state query said otherwise.
  {
    auto outer = afterhours::load_render_texture(32, 32);
    auto inner = afterhours::load_render_texture(16, 16);
    auto sample = [](const g::RenderTextureType &rt, int x, int y, Px &out) {
      auto cap = afterhours::capture_render_texture_rgba(rt);
      if (!cap || cap->pixels.size() != static_cast<size_t>(rt.width) *
                                            static_cast<size_t>(rt.height) * 4)
        return false;
      const size_t i = (static_cast<size_t>(y) * rt.width + x) * 4;
      out = {cap->pixels[i], cap->pixels[i + 1], cap->pixels[i + 2],
             cap->pixels[i + 3]};
      return true;
    };
    const Color blue{0, 0, 255, 255};
    const Color green{0, 255, 0, 255};
    const Color red{255, 0, 0, 255};
    const Color yellow{255, 255, 0, 255};
    Px p{};

    // Additive blend survives a nested detour: half-red over blue keeps
    // the full blue channel under Additive (dst ONE), halves it under
    // the alpha pipeline a bare resume used to load.
    check(afterhours::begin_texture_mode(outer), "outer begin succeeds");
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, blue);
    afterhours::set_blend_mode(afterhours::blend::Mode::Additive);
    check(afterhours::begin_texture_mode(inner), "inner begin succeeds");
    afterhours::draw_rectangle(RectangleType{0, 0, 16, 16}, green);
    afterhours::end_texture_mode();
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32},
                               Color{255, 0, 0, 128});
    afterhours::end_texture_mode();
    check(sample(outer, 16, 16, p), "captured the additive resume");
    check(near(p.r, 128, 12) && near(p.b, 255, 12),
          "resume reapplies the tracked Additive blend");
    afterhours::set_blend_mode(afterhours::blend::Mode::Alpha);

    // Separate factors survive too: multiply-preserve-alpha turns an
    // opaque red draw over blue into black, not red.
    check(afterhours::begin_texture_mode(outer), "outer begin again");
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, blue);
    afterhours::set_blend_mode_separate(
        afterhours::blend::Separate::multiply_preserving_alpha());
    check(afterhours::begin_texture_mode(inner), "inner begin again");
    afterhours::draw_rectangle(RectangleType{0, 0, 16, 16}, green);
    afterhours::end_texture_mode();
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, red);
    afterhours::end_texture_mode();
    check(sample(outer, 16, 16, p), "captured the separate resume");
    // RGB only: black proves DstColor/Zero (alpha would be red), while CI
    // Metal reads BGRA render-target alpha back as zero. Local alpha is 255.
    check(near(p.r, 0, 12) && near(p.g, 0, 12) && near(p.b, 0, 12),
          "resume reapplies the tracked separate factors");
    if (!(near(p.r, 0, 12) && near(p.g, 0, 12) && near(p.b, 0, 12)))
      fprintf(stderr, "        separate resume got rgba(%d, %d, %d, %d)\n",
              p.r, p.g, p.b, p.a);
    afterhours::set_blend_mode(afterhours::blend::Mode::Alpha);

    // Camera transform survives: a rect at the origin lands at x=8.
    check(afterhours::begin_texture_mode(outer), "outer begin for camera");
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, blue);
    g::Camera2D camera{};
    camera.offset = {8.f, 0.f};
    camera.target = {0.f, 0.f};
    camera.rotation = 0.f;
    camera.zoom = 1.f;
    g::begin_mode_2d(camera);
    check(afterhours::begin_texture_mode(inner), "inner begin for camera");
    afterhours::draw_rectangle(RectangleType{0, 0, 16, 16}, green);
    afterhours::end_texture_mode();
    afterhours::draw_rectangle(RectangleType{0, 0, 4, 4}, red);
    g::end_mode_2d();
    afterhours::end_texture_mode();
    check(sample(outer, 9, 1, p), "captured the camera resume");
    check(near(p.r, 255, 12), "resume restores the camera transform");
    check(sample(outer, 1, 1, p), "captured the camera backdrop");
    check(near(p.b, 255, 12) && near(p.r, 0, 12),
          "resumed draw did not land untransformed");

    // Scissor survives the detour, and the inner target starts unclipped.
    check(afterhours::begin_texture_mode(outer), "outer begin for scissor");
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, blue);
    afterhours::begin_scissor_mode(0, 0, 8, 32);
    check(afterhours::begin_texture_mode(inner), "inner begin for scissor");
    afterhours::draw_rectangle(RectangleType{12, 12, 4, 4}, green);
    afterhours::end_texture_mode();
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, red);
    afterhours::end_scissor_mode();
    afterhours::end_texture_mode();
    check(sample(inner, 13, 13, p), "captured the inner scissor case");
    check(near(p.g, 255, 12), "inner target starts with a full scissor");
    check(sample(outer, 4, 20, p), "captured the scissor resume");
    check(near(p.r, 255, 12), "resumed draw lands inside the scissor");
    check(sample(outer, 20, 20, p), "captured outside the scissor");
    check(near(p.b, 255, 12) && near(p.r, 0, 12),
          "resume restores the suspended scissor");

    // Re-beginning the active target counts: one end resumes it, the
    // second returns to the screen.
    check(afterhours::begin_texture_mode(outer), "same-target begin");
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, blue);
    check(afterhours::begin_texture_mode(outer), "same-target nested begin");
    afterhours::draw_rectangle(RectangleType{0, 0, 4, 4}, red);
    afterhours::end_texture_mode();
    afterhours::draw_rectangle(RectangleType{24, 24, 4, 4}, yellow);
    afterhours::end_texture_mode();
    check(sample(outer, 25, 25, p), "captured the same-target case");
    check(near(p.r, 255, 12) && near(p.g, 255, 12),
          "drawing after one same-target end still targets the texture");
    check(sample(outer, 1, 1, p), "captured the same-target draw");
    check(near(p.r, 255, 12) && near(p.g, 0, 12),
          "same-target nested draw lands in the target");

    // A target unloaded while suspended is dropped on resume instead of
    // binding destroyed views; the next begin works normally.
    check(afterhours::begin_texture_mode(outer), "outer begin for stale");
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, blue);
    check(afterhours::begin_texture_mode(inner), "inner begin for stale");
    afterhours::draw_rectangle(RectangleType{0, 0, 16, 16}, green);
    afterhours::unload_render_texture(outer);
    afterhours::end_texture_mode();
    auto fresh = afterhours::load_render_texture(32, 32);
    check(afterhours::begin_texture_mode(fresh), "begin after stale drop");
    afterhours::draw_rectangle(RectangleType{0, 0, 32, 32}, yellow);
    afterhours::end_texture_mode();
    check(sample(fresh, 16, 16, p), "captured after the stale drop");
    check(near(p.r, 255, 12) && near(p.g, 255, 12),
          "texture modes work after a stale frame is dropped");
    afterhours::unload_render_texture(fresh);
    afterhours::unload_render_texture(inner);
  }

  g::shutdown();

  // Separate-factor mapping is pure: it must hold before any GPU exists, so
  // a caller can rely on the desc without a device in hand.
  {
    const auto factor = afterhours::graphics::metal_detail::to_sg_factor;
    check(factor(afterhours::blend::Factor::Zero) == SG_BLENDFACTOR_ZERO,
          "zero maps to SG_BLENDFACTOR_ZERO");
    check(factor(afterhours::blend::Factor::One) == SG_BLENDFACTOR_ONE,
          "one maps to SG_BLENDFACTOR_ONE");
    check(factor(afterhours::blend::Factor::SrcAlpha) ==
              SG_BLENDFACTOR_SRC_ALPHA,
          "src alpha maps");
    check(factor(afterhours::blend::Factor::OneMinusSrcAlpha) ==
              SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
          "one minus src alpha maps");
    check(factor(afterhours::blend::Factor::DstColor) ==
              SG_BLENDFACTOR_DST_COLOR,
          "dst color maps");
    check(factor(afterhours::blend::Factor::DstAlpha) ==
              SG_BLENDFACTOR_DST_ALPHA,
          "dst alpha maps");
    check(factor(afterhours::blend::Factor::SrcColor) ==
              SG_BLENDFACTOR_SRC_COLOR,
          "src color maps");
    check(factor(afterhours::blend::Factor::SrcAlphaSaturate) ==
              SG_BLENDFACTOR_SRC_ALPHA_SATURATED,
          "src alpha saturate maps");

    const auto equation = afterhours::graphics::metal_detail::to_sg_equation;
    check(equation(afterhours::blend::Equation::Add) == SG_BLENDOP_ADD,
          "add maps");
    check(equation(afterhours::blend::Equation::Subtract) ==
              SG_BLENDOP_SUBTRACT,
          "subtract maps");
    check(equation(afterhours::blend::Equation::ReverseSubtract) ==
              SG_BLENDOP_REVERSE_SUBTRACT,
          "reverse subtract maps");
    check(equation(afterhours::blend::Equation::Min) == SG_BLENDOP_MIN,
          "min maps");
    check(equation(afterhours::blend::Equation::Max) == SG_BLENDOP_MAX,
          "max maps");

    const auto keep = afterhours::blend::Separate::multiply_preserving_alpha();
    check(afterhours::graphics::metal_detail::separate_key(keep) ==
              afterhours::graphics::metal_detail::separate_key(keep),
          "separate key is stable");
    check(afterhours::graphics::metal_detail::separate_key(keep) !=
              afterhours::graphics::metal_detail::separate_key(
                  afterhours::blend::Separate{}),
          "separate key distinguishes settings");
  }

  // The D19 hidpi assertions live in sokol_hidpi_test: they need their own
  // process, because a second init() after this shutdown yields a render
  // target that silently never receives draws.

  // D20: load_texture built no mip chain, so a texture drawn much smaller than
  // its source sampled the full-res level and thin detail aliased. sokol has no
  // runtime mipmap generation, so the chain is built on the CPU at load.
  {
    // 4x4 -> 2x2 -> 1x1
    std::vector<unsigned char> solid(4 * 4 * 4, 0);
    for (int i = 0; i < 4 * 4; i++) {
      solid[i * 4 + 0] = 10;
      solid[i * 4 + 1] = 20;
      solid[i * 4 + 2] = 30;
      solid[i * 4 + 3] = 255;
    }
    const auto mips = afterhours::metal_texture_detail::build_mip_chain(solid.data(), 4, 4);
    check(mips.size() == 2, "4x4 produces two smaller levels");
    if (mips.size() == 2) {
      check(mips[0].size() == 2u * 2 * 4, "first level is 2x2");
      check(mips[1].size() == 4u, "last level is 1x1");
      check(mips[1][0] == 10 && mips[1][1] == 20 && mips[1][2] == 30,
            "a solid image stays the same colour all the way down");
    }

    // A 2x2 half-black half-white averages to mid grey, which is the whole
    // point: the small level is the average, not one of the source texels.
    std::vector<unsigned char> checker = {
        0,   0,   0,   255, 255, 255, 255, 255,
        255, 255, 255, 255, 0,   0,   0,   255};
    const auto cm = afterhours::metal_texture_detail::build_mip_chain(checker.data(), 2, 2);
    check(cm.size() == 1 && cm[0].size() == 4u, "2x2 produces one 1x1 level");
    if (cm.size() == 1)
      check(cm[0][0] == 128, "1x1 level is the average of the 2x2 block");

    // Non-square and odd sizes must terminate rather than loop or divide to 0.
    const std::vector<unsigned char> odd(5 * 3 * 4, 200);
    const auto om = afterhours::metal_texture_detail::build_mip_chain(odd.data(), 5, 3);
    check(!om.empty() && om.back().size() == 4u,
          "an odd non-square image still reduces to 1x1");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
