// chamfer_corners_test.cpp
// Chamfered corners (R-115): a straight 45-degree cut sized by the corner
// radius, per corner, honoured by fill, outline, border, shadow, glow and
// the focus ring in both renderers. This one source serves both backends:
// RAYLIB_TESTS builds it as chamfer_corners_test, and
// sokol_chamfer_corners_test.cpp includes it for the sokol target.
//
// Geometry shared by the pixel probes: rects are 120x80 at roundness 1.0,
// so the corner radius is 40 (half the short side). A chamfer's diagonal
// joins the points 40px along each edge; a rounded corner's arc bulges
// past that diagonal toward the corner. Probes sit between the two curves
// so each style is told apart from the other, and from a square corner.
//
// Headless init failure fails the run: in GPU-less CI these pixels are the
// only evidence, so a vacuous pass would hide a broken backend.
//
// Set AH_CHAMFER_SCREENSHOT=/path/out.png to also write a showcase frame.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif
// No stb_image_write implementation define here: raylib links its own and
// the sokol impl TU defines it, so either backend already provides the
// symbols capture_async::save_png calls.
#include <afterhours/src/capture_async.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include "ui_test_harness.h"

#include <bitset>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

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

static constexpr int W = 480;
static constexpr int H = 360;
static const Color kBg{0, 0, 0, 255};
static const Color kFg{255, 255, 255, 255};
static const Color kRed{255, 0, 0, 255};
static const Color kBlue{0, 0, 255, 255};
static const Color kCyan{0, 255, 255, 255};
static const Color kMagenta{255, 0, 255, 255};

// Corner bits: 3=TL, 2=TR, 1=BL, 0=BR.
static std::bitset<4> bits(std::initializer_list<int> set) {
  std::bitset<4> b;
  for (int i : set)
    b.set(static_cast<size_t>(i));
  return b;
}
// Mixed scene: TL chamfered, TR rounded, BL sharp, BR both bits set
// (the chamfer must win there).
static const std::bitset<4> kMixedRounded = bits({2, 0});
static const std::bitset<4> kMixedChamfer = bits({3, 0});

template <typename Draw> static std::vector<uint8_t> render(Draw draw) {
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, kBg);
  draw();
  g::end_frame();
  auto shot = afterhours::capture_render_texture_rgba(g::get_render_texture());
  if (!shot)
    return {};
  return shot->pixels;
}

static int channel(const std::vector<uint8_t> &px, int x, int y, int c) {
  if (px.size() != static_cast<size_t>(W) * H * 4 || x < 0 || y < 0 ||
      x >= W || y >= H)
    return -1;
  return px[(static_cast<size_t>(y) * W + x) * 4 + c];
}
static bool lit(const std::vector<uint8_t> &px, int x, int y) {
  return channel(px, x, y, 0) > 127;
}
static bool is_color(const std::vector<uint8_t> &px, int x, int y, Color c,
                     int tol = 40) {
  return channel(px, x, y, 0) >= 0 &&
         std::abs(channel(px, x, y, 0) - c.r) < tol &&
         std::abs(channel(px, x, y, 1) - c.g) < tol &&
         std::abs(channel(px, x, y, 2) - c.b) < tol;
}
static bool any_color(const std::vector<uint8_t> &px, int x0, int y0, int x1,
                      int y1, Color c, int tol = 40) {
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++)
      if (is_color(px, x, y, c, tol))
        return true;
  return false;
}
static bool any_lit(const std::vector<uint8_t> &px, int x0, int y0, int x1,
                    int y1) {
  return any_color(px, x0, y0, x1, y1, kFg, 128);
}

// Fill probes for a 120x80 mixed rect whose origin is (x, y).
static void check_mixed_fill(const std::vector<uint8_t> &px, int x, int y,
                             const std::string &where) {
  check(px.size() == static_cast<size_t>(W) * H * 4,
        where + ": capture has pixels");
  check(!lit(px, x + 12, y + 22),
        where + ": TL chamfer cuts the arc-only pixel (12,22)");
  check(lit(px, x + 30, y + 30), where + ": TL interior below diagonal lit");
  check(lit(px, x + 100, y + 15),
        where + ": TR rounded keeps the arc pixel (100,15)");
  check(!lit(px, x + 118, y + 2), where + ": TR rounded cuts its extreme");
  check(lit(px, x + 1, y + 78), where + ": BL sharp corner stays square");
  check(!lit(px, x + 105, y + 65),
        where + ": BR chamfer wins over rounded at (105,65)");
  check(lit(px, x + 95, y + 55), where + ": BR interior below diagonal lit");
}

// Outline probes for the same mixed rect: ink on each corner's own curve.
static void check_mixed_outline(const std::vector<uint8_t> &px, int x, int y,
                                const std::string &where) {
  check(!any_lit(px, x - 2, y - 2, x + 4, y + 4),
        where + ": TL extreme carries no outline ink");
  check(any_lit(px, x + 16, y + 16, x + 24, y + 24),
        where + ": TL diagonal carries outline ink");
  check(any_lit(px, x + 105, y + 9, x + 111, y + 15),
        where + ": TR arc carries outline ink");
  check(!any_lit(px, x + 116, y - 2, x + 122, y + 4),
        where + ": TR extreme carries no outline ink");
  check(any_lit(px, x - 2, y + 76, x + 4, y + 82),
        where + ": BL sharp corner carries outline ink");
  check(any_lit(px, x + 96, y + 56, x + 104, y + 64),
        where + ": BR diagonal carries outline ink");
  check(!any_lit(px, x + 116, y + 76, x + 122, y + 82),
        where + ": BR extreme carries no outline ink");
}

// Border probes for the same mixed rect with a 6px border.
static void check_mixed_border(const std::vector<uint8_t> &px, int x, int y,
                               const std::string &where) {
  check(!any_color(px, x, y, x + 4, y + 4, kRed),
        where + ": TL extreme carries no border");
  check(any_color(px, x + 15, y + 15, x + 25, y + 25, kRed),
        where + ": TL diagonal carries border");
  check(any_color(px, x + 103, y + 8, x + 113, y + 16, kRed),
        where + ": TR arc carries border");
  check(!any_color(px, x + 116, y, x + 119, y + 3, kRed),
        where + ": TR extreme carries no border");
  check(is_color(px, x + 2, y + 77, kRed),
        where + ": BL sharp corner carries border");
  check(any_color(px, x + 95, y + 55, x + 105, y + 65, kRed),
        where + ": BR diagonal carries border");
  check(!any_color(px, x + 116, y + 76, x + 119, y + 79, kRed),
        where + ": BR extreme carries no border");
  check(!is_color(px, x + 60, y + 40, kRed),
        where + ": border interior stays empty");
}

// ---- config plumbing (no GPU) -------------------------------------------

static void check_config_plumbing() {
  check(RoundedCorners().chamfer(TOP_LEFT).get_chamfered() == bits({3}),
        "chamfer(TOP_LEFT) sets bit 3 only");
  check(RoundedCorners().chamfer_left().get_chamfered() == bits({3, 1}),
        "chamfer_left sets TL+BL");
  check(RoundedCorners().all_chamfer().get_chamfered().all(),
        "all_chamfer sets every bit");
  check(!RoundedCorners().has_explicit_chamfer(),
        "default RoundedCorners leaves chamfer unset");
  check(!RoundedCorners().round(TOP_LEFT).has_explicit_chamfer(),
        "round() leaves chamfer unset");
  check(RoundedCorners().top_round().get_chamfer_touched() == bits({1, 0}),
        "top_round decides only the sharp corners' chamfer");
  check(RoundedCorners().clear_chamfer().has_explicit_chamfer(),
        "clear_chamfer counts as explicit");
  check(RoundedCorners().chamfer(TOP_LEFT).clear_chamfer().get_chamfered().none(),
        "clear_chamfer empties the mask");

  {
    auto cfg = ComponentConfig{}
                   .with_chamfer_corners(bits({3}))
                   .with_rounded_corners(RoundedCorners().top_round());
    check(cfg.chamfer_corners && *cfg.chamfer_corners == bits({3}),
          "with_rounded_corners preserves a prior with_chamfer_corners");
    check(cfg.rounded_corners && *cfg.rounded_corners == bits({3, 2}),
          "with_rounded_corners still takes the rounded bits");
  }
  {
    auto cfg = ComponentConfig{}
                   .with_rounded_corners(RoundedCorners().chamfer(TOP_LEFT))
                   .with_rounded_corners(RoundedCorners().all_round());
    check(cfg.chamfer_corners && *cfg.chamfer_corners == bits({3}),
          "a later RoundedCorners without chamfer keeps the earlier chamfer");
    check(cfg.rounded_corners && cfg.rounded_corners->all(),
          "the later RoundedCorners takes the rounded bits");
  }
  {
    auto cfg = ComponentConfig{}
                   .with_chamfer_corners(bits({3}))
                   .with_rounded_corners(RoundedCorners().clear_chamfer());
    check(cfg.chamfer_corners && cfg.chamfer_corners->none(),
          "clear_chamfer explicitly replaces a prior chamfer");
  }
  {
    auto cfg = ComponentConfig{}
                   .with_chamfer_corners(bits({3, 0}))
                   .with_rounded_corners(RoundedCorners().sharp(TOP_LEFT));
    check(cfg.chamfer_corners && *cfg.chamfer_corners == bits({0}),
          "sharp(TOP_LEFT) clears only that corner's chamfer");
  }
  {
    auto cfg = ComponentConfig{}
                   .with_chamfer_corners(bits({3, 2}))
                   .with_rounded_corners(RoundedCorners().left_sharp());
    check(cfg.chamfer_corners && *cfg.chamfer_corners == bits({2}),
          "left_sharp clears the left chamfers, keeps the right");
  }
  {
    auto cfg = ComponentConfig{}
                   .with_chamfer_corners(bits({3}))
                   .with_rounded_corners(RoundedCorners().round(TOP_LEFT));
    check(cfg.chamfer_corners && *cfg.chamfer_corners == bits({3}),
          "round(TOP_LEFT) leaves the chamfer (chamfer wins over rounded)");
  }
  {
    auto cfg = ComponentConfig{}
                   .with_chamfer_corners(bits({1}))
                   .with_rounded_corners(bits({3, 2}));
    check(cfg.chamfer_corners && *cfg.chamfer_corners == bits({1}),
          "the bitset with_rounded_corners preserves chamfer");
  }
  {
    auto cfg = ComponentConfig{}
                   .with_rounded_corners(RoundedCorners().chamfer(TOP_RIGHT))
                   .with_chamfer_corners(bits({1}));
    check(cfg.chamfer_corners && *cfg.chamfer_corners == bits({1}),
          "with_chamfer_corners after RoundedCorners wins");
  }
  {
    auto cfg = ComponentConfig{}
                   .with_chamfer_corners(bits({3, 0}))
                   .with_rounded_corners(bits({3, 2, 1, 0}))
                   .disable_rounded_corners();
    check(cfg.rounded_corners && cfg.rounded_corners->none(),
          "disable_rounded_corners clears the rounded bits");
    check(cfg.chamfer_corners && cfg.chamfer_corners->none(),
          "disable_rounded_corners clears the chamfer bits");
  }
  {
    ComponentConfig base;
    base.with_chamfer_corners(bits({3}));
    ComponentConfig over;
    over.with_rounded_corners(bits({2}));
    base.apply_overrides_from(over);
    check(base.chamfer_corners && *base.chamfer_corners == bits({3}),
          "apply_overrides: a rounded-only override keeps chamfer");
    ComponentConfig off;
    off.disable_rounded_corners();
    base.apply_overrides_from(off);
    check(base.chamfer_corners && base.chamfer_corners->none(),
          "apply_overrides: disable propagates the chamfer clear");
  }
}

static void check_component_plumbing() {
  {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    auto el = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(120), pixels(80)})
                      .with_chamfer_corners(bits({3})));
    check(el.ent().has<HasRoundedCorners>(),
          "chamfer-only config creates HasRoundedCorners");
    if (el.ent().has<HasRoundedCorners>()) {
      const auto &c = el.ent().get<HasRoundedCorners>();
      check(c.chamfer_corners == bits({3}),
            "chamfer-only config lands its chamfer bit");
      // Unset rounded bits take the theme default at init; the chamfer
      // bit must survive that fill-in.
      check(c.rounded_corners.all(),
            "chamfer-only config takes the theme rounded default");
    }
  }
  {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    auto el = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(120), pixels(80)})
                      .with_rounded_corners(kMixedRounded)
                      .with_chamfer_corners(kMixedChamfer));
    check(el.ent().has<HasRoundedCorners>(), "mixed config creates the component");
    if (el.ent().has<HasRoundedCorners>()) {
      const auto &c = el.ent().get<HasRoundedCorners>();
      check(c.rounded_corners == kMixedRounded &&
                c.chamfer_corners == kMixedChamfer,
            "mixed config lands both masks unchanged");
    }
  }
  {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    auto el = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(120), pixels(80)})
                      .with_chamfer_corners(bits({3}))
                      .disable_rounded_corners());
    check(!el.ent().has<HasRoundedCorners>(),
          "disabled corners create no HasRoundedCorners");
  }
}

// ---- UI scenes -----------------------------------------------------------

struct UiShot {
  std::vector<uint8_t> px;
  RectangleType rect{};
};

static UiShot render_element(bool batched, const ComponentConfig &cfg,
                             bool focused = false) {
  ui_test::ImmTestHarness h;
  h.context().theme.focus = kMagenta;
  h.context().theme.focus_ring_thickness = 3.f;
  h.context().theme.focus_ring_offset = 0.f;
  h.context().theme.focus_ring_contrast = false;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.begin_frame();
  auto el = div(h.context(), mk(h.root(), 0), cfg);
  if (focused) {
    h.context().focus_id = el.ent().id;
    h.context().visual_focus_id = el.ent().id;
  }
  h.layout_only();
  UiShot shot;
  shot.rect = el.ent().get<UIComponent>().rect();
  shot.px = render([&] {
    if (batched) {
      RenderBatched<ui_test::TestInputAction> renderer;
      renderer.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
    } else {
      RenderImm<ui_test::TestInputAction> renderer;
      renderer.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
    }
  });
  return shot;
}

static ComponentConfig base_element() {
  return ComponentConfig{}
      .with_size({pixels(120), pixels(80)})
      .with_absolute_position(60, 60)
      .with_skip_grid_snap(true)
      .with_roundness(1.0f)
      .with_segments(16);
}

static void check_ui_scenes() {
  for (bool batched : {false, true}) {
    const std::string path = batched ? "batched" : "immediate";

    // Fill + border in one element.
    {
      auto cfg = base_element()
                     .with_custom_background(Color{30, 30, 30, 255})
                     .with_rounded_corners(kMixedRounded)
                     .with_chamfer_corners(kMixedChamfer)
                     .with_border(kRed, pixels(6));
      auto shot = render_element(batched, cfg);
      const int x = static_cast<int>(shot.rect.x);
      const int y = static_cast<int>(shot.rect.y);
      check_mixed_border(shot.px, x, y, path + " element border");
      check(channel(shot.px, x + 12, y + 22, 0) < 10,
            path + " element fill: TL chamfer leaves bg at (12,22)");
      check(channel(shot.px, x + 60, y + 40, 0) > 10,
            path + " element fill: center painted");
    }

    // A lone top border on a chamfer-only element still follows the
    // diagonals (the stroke gate must see the chamfer mask, not just the
    // rounded bits).
    {
      auto cfg = base_element()
                     .with_custom_background(Color{30, 30, 30, 255})
                     .with_rounded_corners(bits({}))
                     .with_chamfer_corners(bits({3, 2}))
                     .with_border_top(kRed, pixels(6));
      auto shot = render_element(batched, cfg);
      const int x = static_cast<int>(shot.rect.x);
      const int y = static_cast<int>(shot.rect.y);
      check(is_color(shot.px, x + 60, y + 2, kRed),
            path + " top border: top edge paints");
      check(any_color(shot.px, x + 13, y + 7, x + 25, y + 19, kRed),
            path + " top border: TL diagonal carries the stroke");
      check(any_color(shot.px, x + 95, y + 7, x + 107, y + 19, kRed),
            path + " top border: TR diagonal carries the stroke");
      check(!any_color(shot.px, x, y, x + 4, y + 4, kRed),
            path + " top border: TL extreme carries no stroke");
      check(!is_color(shot.px, x + 60, y + 78, kRed),
            path + " top border: bottom edge stays empty");
    }

    // Hard shadow behind a BR-chamfered element.
    {
      auto cfg = base_element()
                     .with_absolute_position(70, 70)
                     .with_custom_background(kFg)
                     .with_rounded_corners(bits({}))
                     .with_chamfer_corners(bits({0}))
                     .with_hard_shadow(14.f, 14.f, kBlue);
      auto shot = render_element(batched, cfg);
      // Shadow rect is the element rect offset by (14,14); its BR diagonal
      // joins (sx+120, sy+40) to (sx+80, sy+80).
      const int sx = static_cast<int>(shot.rect.x) + 14;
      const int sy = static_cast<int>(shot.rect.y) + 14;
      check(!is_color(shot.px, sx + 106, sy + 66, kBlue),
            path + " shadow: BR chamfer cuts (106,66) of the shadow");
      check(is_color(shot.px, sx + 91, sy + 51, kBlue),
            path + " shadow: below the BR diagonal stays blue");
      check(is_color(shot.px, sx + 119, sy + 1, kBlue),
            path + " shadow: sharp TR corner stays square");
    }

    // Glow: same element chamfered vs rounded at TL. The probe sits
    // between the chamfer diagonal and the arc, outside the element, so
    // only glow layers can light it.
    {
      auto glow_cfg = [&](bool chamfered) {
        auto cfg = base_element()
                       .with_absolute_position(90, 90)
                       .with_custom_background(Color{30, 30, 30, 255})
                       .with_roundness(0.5f)
                       .with_glow(kCyan, 24.f);
        if (chamfered)
          cfg.with_rounded_corners(bits({})).with_chamfer_corners(bits({3}));
        else
          cfg.with_rounded_corners(bits({3}));
        return cfg;
      };
      auto chamfered = render_element(batched, glow_cfg(true));
      auto rounded = render_element(batched, glow_cfg(false));
      const int x = static_cast<int>(chamfered.rect.x);
      const int y = static_cast<int>(chamfered.rect.y);
      // (x-12, y-12) is inside the rounded glow's arc but above the
      // chamfer diagonal of every glow layer.
      check(channel(rounded.px, x - 12, y - 12, 2) > 2,
            path + " glow: rounded TL glow lights the arc probe");
      check(channel(chamfered.px, x - 12, y - 12, 2) <= 2,
            path + " glow: chamfered TL glow leaves the probe dark");
      check(channel(chamfered.px, x + 60, y - 6, 2) > 10,
            path + " glow: chamfered glow still paints above the element");
      check(channel(chamfered.px, x - 30, y - 30, 2) <= 2,
            path + " glow: nothing past the glow radius");
    }

    // Focus ring around the mixed element.
    {
      auto cfg = base_element()
                     .with_custom_background(Color{30, 30, 30, 255})
                     .with_rounded_corners(kMixedRounded)
                     .with_chamfer_corners(kMixedChamfer);
      auto shot = render_element(batched, cfg, /*focused=*/true);
      const int x = static_cast<int>(shot.rect.x);
      const int y = static_cast<int>(shot.rect.y);
      check(any_color(shot.px, x + 16, y + 16, x + 24, y + 24, kMagenta),
            path + " focus ring: TL diagonal carries ring ink");
      check(!any_color(shot.px, x, y, x + 4, y + 4, kMagenta),
            path + " focus ring: TL extreme carries no ring ink");
      check(any_color(shot.px, x + 104, y + 8, x + 112, y + 16, kMagenta),
            path + " focus ring: TR arc carries ring ink");
      check(any_color(shot.px, x - 2, y + 76, x + 4, y + 82, kMagenta),
            path + " focus ring: BL sharp corner carries ring ink");
      check(any_color(shot.px, x + 96, y + 56, x + 104, y + 64, kMagenta),
            path + " focus ring: BR diagonal carries ring ink");
      check(!any_color(shot.px, x + 116, y + 76, x + 122, y + 82, kMagenta),
            path + " focus ring: BR extreme carries no ring ink");
    }
  }
}

// ---- showcase screenshot -------------------------------------------------

static void write_screenshot(const char *path) {
  ui_test::ImmTestHarness h;
  h.context().theme.focus = kMagenta;
  h.context().theme.focus_ring_thickness = 3.f;
  h.context().theme.focus_ring_offset = 2.f;
  h.context().theme.focus_ring_contrast = false;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.begin_frame();
  auto mixed = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(200), pixels(130)})
                       .with_absolute_position(30, 40)
                       .with_skip_grid_snap(true)
                       .with_label("mixed corners")
                       .with_alignment(TextAlignment::Center)
                       .with_custom_background(Color{38, 84, 124, 255})
                       .with_roundness(0.6f)
                       .with_segments(24)
                       .with_rounded_corners(kMixedRounded)
                       .with_chamfer_corners(kMixedChamfer)
                       .with_border(kFg, pixels(3))
                       .with_glow(kCyan, 22.f)
                       .with_hard_shadow(10.f, 10.f, Color{0, 0, 0, 160}));
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size({pixels(190), pixels(130)})
          .with_absolute_position(260, 40)
          .with_skip_grid_snap(true)
          .with_label("all chamfer")
          .with_alignment(TextAlignment::Center)
          .with_custom_background(Color{124, 62, 38, 255})
          .with_roundness(0.6f)
          .with_segments(24)
          .with_rounded_corners(bits({}))
          .with_chamfer_corners(bits({3, 2, 1, 0}))
          .with_border(Color{255, 210, 120, 255}, pixels(3))
          .with_glow(Color{255, 170, 60, 200}, 20.f));
  div(h.context(), mk(h.root(), 2),
      ComponentConfig{}
          .with_size({pixels(200), pixels(110)})
          .with_absolute_position(30, 215)
          .with_skip_grid_snap(true)
          .with_label("rounded only")
          .with_alignment(TextAlignment::Center)
          .with_custom_background(Color{46, 110, 70, 255})
          .with_roundness(0.6f)
          .with_segments(24)
          .with_rounded_corners(bits({3, 2, 1, 0})));
  div(h.context(), mk(h.root(), 3),
      ComponentConfig{}
          .with_size({pixels(190), pixels(110)})
          .with_absolute_position(260, 215)
          .with_skip_grid_snap(true)
          .with_label("chamfer left")
          .with_alignment(TextAlignment::Center)
          .with_custom_background(Color{86, 64, 128, 255})
          .with_roundness(0.6f)
          .with_segments(24)
          .with_rounded_corners(RoundedCorners().chamfer_left().right_sharp())
          .with_border(Color{210, 190, 255, 255}, pixels(3)));
  h.context().focus_id = mixed.ent().id;
  h.context().visual_focus_id = mixed.ent().id;
  h.layout_only();
  g::begin_frame();
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, Color{18, 22, 30, 255});
  RenderImm<ui_test::TestInputAction> renderer;
  renderer.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  g::end_frame();
  auto shot = afterhours::capture_render_texture_rgba(g::get_render_texture());
  check(shot.has_value(), "screenshot: capture succeeded");
  if (shot)
    check(capture_async::save_png(*shot, path),
          std::string("screenshot: wrote ") + path);
}

int main() {
  printf("=== chamfer corners tests ===\n\n");
#ifdef AFTER_HOURS_USE_RAYLIB
  printf("backend: raylib\n");
#else
  printf("backend: sokol\n");
#endif

  check_config_plumbing();
  check_component_plumbing();

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "chamfer corners test";
  if (!g::init(cfg)) {
    fprintf(stderr,
            "FAIL: headless init failed; pixel checks cannot run, so this "
            "run proves nothing and must not pass\n");
    return 1;
  }

  const RectangleType rect{40, 40, 120, 80};

  // Direct backend helpers: fill, outline, rotation, zero radius.
  check_mixed_fill(
      render([&] {
        afterhours::draw_rectangle_rounded(rect, 1.0f, 16, kFg,
                                           kMixedRounded, kMixedChamfer);
      }),
      40, 40, "fill");
  check_mixed_outline(
      render([&] {
        afterhours::draw_rectangle_rounded_lines(rect, 1.0f, 16, kFg,
                                                 kMixedRounded,
                                                 kMixedChamfer);
      }),
      40, 40, "outline");
  {
    auto px = render([&] {
      afterhours::draw_rectangle_rounded_rotated(rect, 1.0f, 16, kFg,
                                                 bits({}), 180.f, bits({3}));
    });
    check(lit(px, 41, 41), "rotated 180: former BR sharp corner is now TL");
    check(!lit(px, 145, 105),
          "rotated 180: TL chamfer lands on BR and cuts (145,105)");
    check(lit(px, 135, 95), "rotated 180: BR interior below diagonal lit");
  }
  {
    auto px = render([&] {
      afterhours::draw_rectangle_rounded(rect, 0.0f, 16, kFg, bits({}),
                                         bits({3, 2, 1, 0}));
    });
    check(lit(px, 41, 41) && lit(px, 158, 118),
          "roundness 0: chamfer bits cut nothing");
  }

  // The imm border primitive.
  check_mixed_border(
      render([&] {
        draw_uniform_border(rect, 1.0f, 16, kMixedRounded, 6.f, kRed,
                                    BorderEdge::All, kMixedChamfer);
      }),
      40, 40, "draw_uniform_border");

  // Batched primitives: fill, border and outline in one buffer.
  {
    Arena arena(Arena::DEFAULT_CAPACITY);
    RenderCommandBuffer buffer(arena);
    buffer.add_rounded_rectangle(rect, kFg, 1.0f, 16, kMixedRounded, 0, -1,
                                 0.f, 0.f, 0.f, kMixedChamfer);
    buffer.add_border(RectangleType{200, 40, 120, 80}, kRed, 1.0f, 16,
                      kMixedRounded, 6.f, 0, -1, BorderEdge::All,
                      kMixedChamfer);
    buffer.add_rounded_rectangle_outline(RectangleType{40, 160, 120, 80}, kFg,
                                         1.0f, 16, kMixedRounded, 0, -1, 0.f,
                                         0.f, 0.f, 0.f, kMixedChamfer);
    check(buffer.commands().size() == 3, "batched: three commands queued");
    if (buffer.commands().size() == 3) {
      check(buffer.commands()[0].data.rectangle.chamfer == kMixedChamfer,
            "batched: fill command stores the chamfer mask");
      check(buffer.commands()[1].data.outline.chamfer == kMixedChamfer,
            "batched: border command stores the chamfer mask");
      check(buffer.commands()[2].data.outline.chamfer == kMixedChamfer,
            "batched: outline command stores the chamfer mask");
    }
    FontManager fonts;
    auto px = render([&] { BatchedRenderer{}.render(buffer, fonts); });
    check_mixed_fill(px, 40, 40, "batched fill");
    check_mixed_border(px, 200, 40, "batched border");
    check_mixed_outline(px, 40, 160, "batched outline");
  }

  check_ui_scenes();

  if (const char *shot = std::getenv("AH_CHAMFER_SCREENSHOT"))
    write_screenshot(shot);

  g::shutdown();
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
