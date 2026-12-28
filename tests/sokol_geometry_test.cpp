// sokol_geometry_test.cpp
// Pixel-level proofs for the hanabi rendering-nits batch (todo.md item 14).
// Each block names its nit and asserts what the GPU actually produced, in
// the style of sokol_blend_test: headless Metal, offscreen readback.
//
//   #78 draw_circle_v truncated its centre to int (sokol only; raylib
//       passes the float centre through), and its residue: a fixed 32
//       chords whatever the radius, so a big disc showed its flats.
//   #25 a rounded rect with mixed round/sharp corners drew a diagonal
//       slice across the sharp corners.
//   #80/#110 boxes rasterize 1px bigger / shifted up-left: probed with a
//       fractional-origin rect whose exact pixel coverage is known.
//
// macOS/Metal only -- registered in tests/Makefile behind UNAME_S == Darwin.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/arc_segments.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include "ui_test_harness.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
namespace ui = afterhours::ui;
namespace imm = afterhours::ui::imm;
using afterhours::Color;
using afterhours::Entity;
using afterhours::EntityHelper;
using ui_test::ImmTestHarness;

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
static const Color BLACK{0, 0, 0, 255};
static const Color WHITE{255, 255, 255, 255};

// Draw one frame: black backdrop, then the caller's shapes; return pixels.
template <typename Draw> static std::vector<uint8_t> render(Draw draw) {
  g::begin_drawing();
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, BLACK);
  afterhours::draw_rectangle(RectangleType{0, 0, W, H}, BLACK);
  draw();
  g::end_drawing();
  auto shot = afterhours::capture_render_texture_rgba(
      g::metal_detail::g_headless_rt);
  if (!shot) return {};
  return shot->pixels;
}

static bool lit(const std::vector<uint8_t> &px, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * W + x) * 4;
  return px.size() == static_cast<size_t>(W) * H * 4 && px[i] > 127;
}

int main() {
  printf("=== sokol geometry tests ===\n\n");

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "geometry test";
  if (!g::init(cfg)) {
    printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }

  // #78: a circle centred at (20.9, 20.9) must be centred there, not at
  // (20, 20). Judged by the centroid of the filled pixels, in pixel-centre
  // coordinates, which is robust to rasterization edge rules.
  {
    auto px = render([] {
      afterhours::draw_circle_v(Vector2Type{20.9f, 20.9f}, 6.f, WHITE);
    });
    double sx = 0, sy = 0;
    long n = 0;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        if (lit(px, x, y)) { sx += x + 0.5; sy += y + 0.5; n++; }
    check(n > 50, "#78 circle rasterized");
    if (n > 0) {
      const double cx = sx / n, cy = sy / n;
      printf("  #78 centroid: (%.2f, %.2f) for centre (20.9, 20.9)\n", cx, cy);
      check(std::abs(cx - 20.9) < 0.35 && std::abs(cy - 20.9) < 0.35,
            "#78 circle centroid sits at the fractional centre");
    }
  }


  // #78 residue: the chord count follows the radius. Judged on the pixels,
  // not on the count function returning what the test expects -- a polygon
  // sits inside its circle, so the area it fails to paint is the flat a
  // reader sees, and comparing that against the same disc drawn at an
  // explicit 32 through draw_circle_sector puts old and new in one frame, on
  // one GPU, with no constant from this machine baked in.
  {
    namespace arc = afterhours::arc;
    // Small curves are untouched. This is the promise that makes the change
    // safe to take, so it gets pinned across the sizes UI actually draws.
    bool small_unchanged = true;
    for (const float r : {0.5f, 1.f, 3.7f, 4.f, 8.f, 16.f, 20.f, 32.f, 50.f})
      small_unchanged =
          small_unchanged && arc::segments_for_radius(r) == 32;
    check(small_unchanged, "#78 small circles keep exactly 32 chords");
    check(arc::segments_for_radius(200.f) > 32 &&
              arc::segments_for_radius(400.f) >
                  arc::segments_for_radius(200.f) &&
              arc::segments_for_radius(1000.f) >
                  arc::segments_for_radius(400.f),
          "#78 the count grows with the radius");
    check(arc::segments_for_radius(1e9f) == arc::kMaxSegments &&
              arc::segments_for_radius(-5.f) == 32 &&
              arc::segments_for_radius(0.f) == 32,
          "#78 a stray radius is clamped, not cast from a NaN");
    // The quarter pixel is the criterion, so check the arithmetic holds at
    // every radius below the ceiling rather than pinning a table of counts.
    bool within = true;
    for (float r = 1.f; r <= 3000.f; r *= 1.25f) {
      const int n = arc::segments_for_radius(r);
      const double sagitta = r * (1.0 - std::cos(3.14159265358979 / n));
      within = within && sagitta <= 0.26;
    }
    check(within, "#78 no chord sags more than a quarter pixel inside");
    check(arc::segments_for_sweep(100.f, 360.f) ==
                  arc::segments_for_radius(100.f) &&
              arc::segments_for_sweep(100.f, 90.f) <
                  arc::segments_for_radius(100.f) &&
              arc::segments_for_sweep(100.f, -90.f) ==
                  arc::segments_for_sweep(100.f, 90.f) &&
              arc::segments_for_sweep(100.f, 0.f) == 4,
          "#78 a sweep gets its share of the whole turn");

    // Pixels a shape leaves unpainted inside its true circle, and pixels it
    // paints outside one. The second number is the guard against fixing the
    // flats by simply drawing a bigger disc.
    auto deficit = [&](const std::vector<uint8_t> &px, float cx, float cy,
                       float r, long &outside) {
      long missing = 0;
      outside = 0;
      for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
          const double d = std::hypot(x + 0.5 - cx, y + 0.5 - cy);
          // Half a pixel of slack either way: rasterisation owns the boundary
          // pixels, and this test has no business pinning a tie-break rule.
          if (d <= r - 0.5 && !lit(px, x, y)) missing++;
          if (d >= r + 0.5 && lit(px, x, y)) outside++;
        }
      return missing;
    };

    // Sections of big circles, since the target is 200x200 and the flats only
    // matter past r=52. A disc centred off the corner puts a long stretch of
    // rim across the frame at the radius under test.
    const float cx = -160.f, cy = -160.f, r = 330.f;
    long outside_new = 0, outside_old = 0;
    auto now = render([&] { afterhours::draw_circle_v({cx, cy}, r, WHITE); });
    auto was = render([&] {
      afterhours::draw_circle_sector({cx, cy}, r, 0.f, 360.f, 32, WHITE);
    });
    const long missing_new = deficit(now, cx, cy, r, outside_new);
    const long missing_old = deficit(was, cx, cy, r, outside_old);
    printf("  #78 r=330 rim deficit: 32 chords %ld px, adaptive (%d) %ld px; "
           "outside %ld/%ld\n",
           missing_old, arc::segments_for_radius(r), missing_new, outside_old,
           outside_new);
    check(missing_old > 40, "#78 the old 32 chords really did cut the rim");
    check(missing_new * 3 < missing_old,
          "#78 adaptive chords put the rim back on the circle");
    check(outside_new == 0, "#78 and don't paint outside it");

    // A ring and a disc of one radius used to disagree, because the ring's
    // copied heuristic asked for fewer chords than the disc's fixed 32. The
    // ring that asks us to pick should now match the disc's rim exactly.
    auto ring = render([&] {
      afterhours::draw_ring_segment(cx, cy, 0.f, r, 0.f, 360.f, 0, WHITE);
    });
    auto sector = render([&] {
      afterhours::draw_circle_sector({cx, cy}, r, 0.f, 360.f, 0, WHITE);
    });
    long ring_differs = 0, sector_differs = 0;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        if (lit(ring, x, y) != lit(now, x, y)) ring_differs++;
        if (lit(sector, x, y) != lit(now, x, y)) sector_differs++;
      }
    printf("  #78 rim disagreement with the disc: ring %ld px, sector %ld px\n",
           ring_differs, sector_differs);
    check(ring_differs == 0, "#78 a ring shares the disc's rim");
    check(sector_differs == 0, "#78 so does a sector");

    // An explicit count is still the caller's polygon. Nothing here should
    // round off a shape someone asked to be an octagon.
    auto octagon = render([&] {
      afterhours::draw_ring_segment(100.f, 100.f, 0.f, 90.f, 0.f, 360.f, 8,
                                    WHITE);
    });
    long outside_oct = 0;
    const long missing_oct = deficit(octagon, 100.f, 100.f, 90.f, outside_oct);
    printf("  #78 explicit 8 chords: %ld px inside its circle unpainted\n",
           missing_oct);
    check(missing_oct > 500, "#78 an explicit count still draws that polygon");

    // The dot hanabi filed #78 about: r=3.7 on a half pixel. Same 32 chords,
    // so the centroid pin above still describes it and this says the small
    // case didn't quietly get coarser to pay for the big one.
    auto dot = render(
        [] { afterhours::draw_circle_v(Vector2Type{15.5f, 15.5f}, 3.7f, WHITE); });
    long outside_dot = 0;
    check(deficit(dot, 15.5f, 15.5f, 3.7f, outside_dot) == 0 && outside_dot == 0,
          "#78 the 3.7px dot still covers its circle exactly");

    // Outlines adapt too, and a gradient disc's rim moves with the fill's.
    auto outline = render(
        [&] { afterhours::draw_circle_lines_v({cx, cy}, r, WHITE); });
    long stray = 0, rim = 0;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        if (lit(outline, x, y)) {
          rim++;
          if (std::abs(std::hypot(x + 0.5 - cx, y + 0.5 - cy) - r) > 1.5) stray++;
        }
    printf("  #78 outline: %ld px, %ld of them off the circle\n", rim, stray);
    check(rim > 100 && stray == 0, "#78 the outline follows the circle");

    auto gradient = render([&] {
      afterhours::draw_circle_gradient(static_cast<int>(cx), static_cast<int>(cy),
                                       r, WHITE, WHITE);
    });
    long outside_grad = 0;
    const long missing_grad = deficit(gradient, cx, cy, r, outside_grad);
    check(missing_grad == missing_new && outside_grad == 0,
          "#78 a gradient disc shares the filled disc's rim");
  }

  // #25: only the top-left corner rounded (bit 3). The sharp corners must
  // stay square and the rounded corner must actually curve.
  {
    auto px = render([] {
      std::bitset<4> corners;
      corners.set(3);
      afterhours::draw_rectangle_rounded(
          RectangleType{40, 40, 80, 60}, 1.0f, 8, WHITE, corners);
    });
    check(!lit(px, 40, 40), "#25 rounded TL corner cuts its pixel");
    check(lit(px, 49, 49), "#25 TL arc interior is filled");
    check(lit(px, 119, 40), "#25 sharp TR corner stays square");
    check(lit(px, 119, 99), "#25 sharp BR corner stays square");
    check(lit(px, 40, 99), "#25 sharp BL corner stays square");
  }

  // #80/#110: a rect at (10.4, 10.4) sized 20.3x20.3 covers exactly the
  // pixels whose centres fall inside it: 10..30 on both axes (21x21).
  {
    auto px = render([] {
      afterhours::draw_rectangle(RectangleType{10.4f, 10.4f, 20.3f, 20.3f},
                                 WHITE);
    });
    int min_x = W, max_x = -1, min_y = H, max_y = -1;
    long n = 0;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        if (lit(px, x, y)) {
          min_x = std::min(min_x, x); max_x = std::max(max_x, x);
          min_y = std::min(min_y, y); max_y = std::max(max_y, y);
          n++;
        }
    printf("  #80 bbox: x %d..%d, y %d..%d, %ld px (expect 10..30, 441)\n",
           min_x, max_x, min_y, max_y, n);
    check(min_x == 10 && max_x == 30 && min_y == 10 && max_y == 30 &&
              n == 441,
          "#80 rect covers exactly the pixels its geometry spans");
  }

  // #375: a bordered element (the border a focused text field gets) must
  // paint all four edges, top included, under both renderers; the focus
  // ring around it must paint its top stroke too.
  {
    const Color kBorder{255, 0, 255, 255};
    const Color kRing{0, 255, 255, 255};
    auto render_ui = [&](bool batched, bool focused, bool self_clip = false) {
      ImmTestHarness h;
      h.context().theme.focus = kRing;
      h.context().theme.focus_ring_thickness = 2.f;
      h.context().theme.focus_ring_offset = 0.f;
      auto config = imm::ComponentConfig{}
                        .with_size({ui::pixels(120), ui::pixels(40)})
                        .with_absolute_position(40, 40)
                        .with_transparent_bg()
                        .with_border(kBorder, ui::pixels(2));
      if (self_clip) config.with_clip_children();
      auto el = imm::div(h.context(), imm::mk(h.root(), 0), config);
      if (focused) {
        h.context().focus_id = el.ent().id;
        h.context().visual_focus_id = el.ent().id;
      }
      h.layout_only();
      Entity &font_ent = EntityHelper::createPermanentEntity();
      auto &fm = font_ent.addComponent<ui::FontManager>();
      fm.load_font(ui::UIComponent::DEFAULT_FONT,
                   afterhours::get_default_font());
      g::begin_drawing();
      afterhours::draw_rectangle(RectangleType{0, 0, W, H}, BLACK);
      afterhours::draw_rectangle(RectangleType{0, 0, W, H}, BLACK);
      if (batched) {
        ui::RenderBatched<ui_test::TestInputAction> renderer;
        renderer.for_each_with_derived(h.root(), h.context(), fm, 0.f);
      } else {
        ui::RenderImm<ui_test::TestInputAction> renderer;
        renderer.for_each_with_derived(h.root(), h.context(), fm, 0.f);
      }
      g::end_drawing();
      auto shot = afterhours::capture_render_texture_rgba(
          g::metal_detail::g_headless_rt);
      return shot ? shot->pixels : std::vector<uint8_t>{};
    };
    auto is = [&](const std::vector<uint8_t> &px, int x, int y, Color c) {
      const size_t i = (static_cast<size_t>(y) * W + x) * 4;
      return px.size() == static_cast<size_t>(W) * H * 4 &&
             std::abs(px[i] - c.r) < 40 && std::abs(px[i + 1] - c.g) < 40 &&
             std::abs(px[i + 2] - c.b) < 40;
    };
    for (bool batched : {false, true}) {
      const char *path = batched ? "batched" : "immediate";
      auto px = render_ui(batched, false);
      check(is(px, 100, 40, kBorder) && is(px, 100, 41, kBorder),
            std::string("#375 border top edge paints (") + path + ")");
      check(is(px, 100, 78, kBorder) && is(px, 100, 79, kBorder),
            std::string("#375 border bottom edge paints (") + path + ")");
      check(is(px, 40, 60, kBorder) && is(px, 159, 60, kBorder),
            std::string("#375 border side edges paint (") + path + ")");
      check(!is(px, 100, 60, kBorder),
            std::string("#375 border interior stays empty (") + path + ")");
      auto fx = render_ui(batched, true);
      check(is(fx, 100, 39, kRing) || is(fx, 100, 38, kRing),
            std::string("#375 focus ring top stroke paints (") + path + ")");
      // A text field clips its own contents (HasClipChildren); that
      // self-clip must not eat the ring, which lives outside the rect.
      auto cx = render_ui(batched, true, true);
      check(is(cx, 100, 39, kRing) || is(cx, 100, 38, kRing),
            std::string("#375 ring top stroke survives self-clip (") + path +
                ")");
      auto bx = render_ui(batched, false, true);
      check(is(bx, 100, 40, kBorder) && is(bx, 100, 41, kBorder),
            std::string("#375 border top survives self-clip (") + path + ")");
    }
  }

  // Rounded gradient stops and a cross, under both UI renderers on Metal.
  // The tessellation is shared with raylib, so this is the block that says
  // sokol's per-vertex colours, winding, and texture state agree with it:
  // green at the middle of the top edge only happens when interior stops
  // clip the outline into slabs.
  {
    auto render_ui = [&](bool batched, bool hover) {
      ImmTestHarness h;
      h.begin_frame();
      if (hover) {
        const auto gradient = [](float y) {
          return imm::ComponentConfig{}
              .with_size({ui::pixels(160), ui::pixels(50)})
              .with_absolute_position(20, y)
              .with_gradient(Color{40, 40, 40, 255},
                             Color{240, 240, 240, 255});
        };
        auto hot = imm::div(h.context(), imm::mk(h.root(), 0), gradient(20));
        imm::div(h.context(), imm::mk(h.root(), 1), gradient(110));
        h.context().set_hot(hot.ent().id);
      } else {
        imm::div(h.context(), imm::mk(h.root(), 0),
                 imm::ComponentConfig{}
                     .with_size({ui::pixels(120), ui::pixels(70)})
                     .with_absolute_position(20, 20)
                     .with_rounded_corners(imm::RoundedCorners().top_round())
                     .with_corner_radius(24.f)
                     .with_gradient_stops({{0.f, Color{255, 0, 0, 255}},
                                           {0.5f, Color{0, 255, 0, 255}},
                                           {1.f, Color{0, 0, 255, 255}}}));
        imm::div(h.context(), imm::mk(h.root(), 1),
                 imm::ComponentConfig{}
                     .with_size({ui::pixels(100), ui::pixels(50)})
                     .with_absolute_position(20, 120)
                     .with_line(Vector2Type{0.f, 0.f}, Vector2Type{1.f, 1.f},
                                Color{255, 220, 60, 255}, 3.f)
                     .with_line(Vector2Type{0.f, 1.f}, Vector2Type{1.f, 0.f},
                                Color{60, 220, 255, 255}, 3.f));
      }
      h.layout_only();
      Entity &font_ent = EntityHelper::createPermanentEntity();
      auto &fm = font_ent.addComponent<ui::FontManager>();
      fm.load_font(ui::UIComponent::DEFAULT_FONT,
                   afterhours::get_default_font());
      fm.load_font(ui::UIComponent::UNSET_FONT, afterhours::get_default_font());
      g::begin_drawing();
      afterhours::draw_rectangle(RectangleType{0, 0, W, H}, BLACK);
      afterhours::draw_rectangle(RectangleType{0, 0, W, H}, BLACK);
      if (batched) {
        ui::RenderBatched<ui_test::TestInputAction> renderer;
        renderer.for_each_with_derived(h.root(), h.context(), fm, 0.f);
      } else {
        ui::RenderImm<ui_test::TestInputAction> renderer;
        renderer.for_each_with_derived(h.root(), h.context(), fm, 0.f);
      }
      g::end_drawing();
      auto shot = afterhours::capture_render_texture_rgba(
          g::metal_detail::g_headless_rt);
      return shot ? shot->pixels : std::vector<uint8_t>{};
    };
    auto pixel = [&](const std::vector<uint8_t> &px, int x, int y) {
      const size_t i = (static_cast<size_t>(y) * W + x) * 4;
      return px.size() == static_cast<size_t>(W) * H * 4
                 ? Color{px[i], px[i + 1], px[i + 2], px[i + 3]}
                 : Color{0, 0, 0, 0};
    };
    for (bool batched : {false, true}) {
      const char *path = batched ? "batched" : "immediate";
      auto px = render_ui(batched, false);
      check(pixel(px, 22, 22).r < 40 && pixel(px, 22, 22).b < 40,
            std::string("rounded gradient cuts its corner (") + path + ")");
      const Color middle = pixel(px, 80, 23);
      check(middle.g > 200 && middle.r < 40 && middle.b < 40,
            std::string("interior stop is green at the top edge (") + path +
                ")");
      const Color sharp = pixel(px, 22, 87);
      check(sharp.r > 200 && sharp.b < 60,
            std::string("sharp gradient corner stays square (") + path + ")");
      const Color falling = pixel(px, 35, 128);
      const Color rising = pixel(px, 35, 163);
      check(falling.r > 200 && falling.b < 120 && rising.b > 200 &&
                rising.r < 120,
            std::string("one widget paints both diagonals (") + path + ")");
      auto hov = render_ui(batched, true);
      check(pixel(hov, 25, 45).r > pixel(hov, 25, 135).r + 15 &&
                pixel(hov, 175, 45).r + 15 < pixel(hov, 175, 135).r,
            std::string("hover tints each gradient stop (") + path + ")");
    }
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
