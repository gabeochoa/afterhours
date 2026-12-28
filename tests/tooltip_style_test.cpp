#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/tooltip.h>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

// One TooltipStyle for both consumers that asked for it. Cartographer
// C-030: a settings screen rewrote the theme radius after building its
// tabs just to round the tooltips. Wordproc: a theme paints every tooltip
// square and pale yellow, with one widget allowed to differ. The cases
// read frames back, because a style that only survives in a struct isn't a
// style anyone can see.

namespace {

std::string SHOT_PATH;
constexpr Color CREAM{246, 236, 205, 255};
constexpr Color INK{42, 54, 44, 255};
constexpr Color RUST{178, 62, 48, 255};
constexpr Color BACKDROP{52, 66, 58, 255};
constexpr Color DARK_BACKDROP{12, 18, 28, 255};
constexpr Color PALE_YELLOW{255, 255, 225, 255};

bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool near_color(Color a, Color b, int tol = 14) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

Color pixel_at(const RGBACapture &cap, int x, int y) {
  const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(cap.width) +
                      static_cast<size_t>(x)) * 4;
  return Color{cap.pixels[off], cap.pixels[off + 1], cap.pixels[off + 2],
               cap.pixels[off + 3]};
}

TooltipStyle journal_style() {
  return {.corner_radius = 18.f,
          .background = CREAM,
          .text = INK,
          .border = RUST,
          .border_thickness = 3.f};
}

TooltipState &ensure_state() {
  if (!EntityHelper::has_singleton<TooltipState>()) {
    auto &e = EntityHelper::createPermanentEntity();
    e.addComponent<TooltipState>();
    EntityHelper::registerSingleton<TooltipState>(e);
  }
  auto &s = *EntityHelper::get_singleton_cmp<TooltipState>();
  s.hovered = -1;
  s.showing = -1;
  s.elapsed = 0.f;
  s.text.clear();
  s.style = {};
  if (!EntityHelper::has_singleton<FontManager>()) {
    auto &fe = EntityHelper::createPermanentEntity();
    auto &fm = fe.addComponent<FontManager>();
    fm.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fm.load_font(UIComponent::UNSET_FONT, get_default_font());
    EntityHelper::registerSingleton<FontManager>(fe);
  }
  return s;
}

void ensure_fonts() {
  if (EntityHelper::has_singleton<FontManager>())
    return;
  auto &e = EntityHelper::createPermanentEntity();
  auto &fm = e.addComponent<FontManager>();
  fm.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fm.load_font(UIComponent::UNSET_FONT, get_default_font());
  EntityHelper::registerSingleton<FontManager>(e);
}

void show(ui_test::ImmTestHarness &h, EntityID id) {
  h.context().hot_id = id;
  UpdateTooltips<ui_test::TestInputAction> update;
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  update.for_each_with(h.context_entity(), h.context(), 1.f);
}

Color pixel(const RGBACapture &img, int x, int y) {
  const size_t o =
      (static_cast<size_t>(y) * static_cast<size_t>(img.width) +
       static_cast<size_t>(x)) *
      4;
  return {img.pixels[o], img.pixels[o + 1], img.pixels[o + 2],
          img.pixels[o + 3]};
}

int count_color(const RGBACapture &img, const RectangleType &r, Color want,
                int tolerance = 2) {
  int n = 0;
  for (int y = static_cast<int>(r.y); y < static_cast<int>(r.y + r.height);
       ++y)
    for (int x = static_cast<int>(r.x); x < static_cast<int>(r.x + r.width);
         ++x) {
      if (x < 0 || y < 0 || x >= img.width || y >= img.height)
        continue;
      const Color c = pixel(img, x, y);
      if (std::abs(int(c.r) - want.r) <= tolerance &&
          std::abs(int(c.g) - want.g) <= tolerance &&
          std::abs(int(c.b) - want.b) <= tolerance)
        ++n;
    }
  return n;
}

struct Painted {
  RGBACapture img;
  RectangleType box{};
  Color background{};
  Color border{};
  Color text{};
};

// Only the tooltip, over a backdrop no theme would pick, so the corner
// pixels say whether anything was rounded away.
std::optional<Painted> paint_tooltip(ImmTestHarness &h) {
  capture::enable();
  capture::clear();
  graphics::begin_frame();
  graphics::clear_background(DARK_BACKDROP);
  RenderTooltip<ui_test::TestInputAction> renderer;
  renderer.for_each_with(h.context_entity(), h.context(), 0.f);
  graphics::end_frame();
  auto img = capture_render_texture_rgba(graphics::get_render_texture());
  if (!img)
    return std::nullopt;
  Painted out;
  out.img = *img;
  bool found = false;
  for (const auto &call : capture::calls()) {
    if (call.op == "rectangle_rounded") {
      out.box = call.rect;
      out.background = call.color;
      found = true;
    } else if (call.op == "rectangle_rounded_lines") {
      out.border = call.color;
    } else if (call.op == "text") {
      out.text = call.color;
    }
  }
  capture::disable();
  if (!found)
    return std::nullopt;
  return out;
}

ElementResult anchor(ImmTestHarness &h, int slot, float x, float y,
                     const std::string &tip, ComponentConfig config = {}) {
  return div(h.context(), mk(h.root(), slot),
             config.with_size({pixels(180), pixels(44)})
                 .with_absolute_position(x, y)
                 .with_tooltip(tip, 0.f)
                 .with_tooltip_font_size(pixels(22))
                 .with_tooltip_padding(12.f)
                 .with_tooltip_gap(0.f));
}

// The fill, specifically. A rounded corner still has the border arc passing
// through that pixel, so "not the backdrop" would call every tooltip square.
bool corner_is_fill(const Painted &p) {
  return same(pixel(p.img, static_cast<int>(p.box.x) + 1,
                    static_cast<int>(p.box.y) + 1),
              p.background);
}

RectangleType grown(const RectangleType &r, float by) {
  return {r.x - by, r.y - by, r.width + 2 * by, r.height + 2 * by};
}

} // namespace

TEST(empty_style_is_the_theme_exactly) {
  Theme theme;
  theme.corner_radius = 2.f;
  const RectangleType box{10, 10, 180, 48};
  const auto paint = ui::detail::resolve_tooltip_style({}, theme, box);
  CHECK(paint.roundness ==
        resolve_roundness(theme.corner_radius, theme.roundness, box));
  CHECK(paint.segments == theme.segments);
  CHECK(paint.corners == theme.rounded_corners);
  CHECK(same(paint.background, theme.raised_surface()));
  CHECK(same(paint.border, theme.subtle_border()));
  CHECK(same(paint.text, colors::auto_text_color(theme.raised_surface(),
                                                 theme.font, theme.darkfont)));
  CHECK(!paint.border_thickness.has_value());

  // A theme that speaks in roundness fractions keeps doing so.
  theme.corner_radius.reset();
  theme.roundness = 0.25f;
  CHECK(ui::detail::resolve_tooltip_style({}, theme, box).roundness == 0.25f);
  // And a pixel radius on the tooltip beats that fraction.
  CHECK(ui::detail::resolve_tooltip_style({.corner_radius = 12.f}, theme, box)
            .roundness == resolve_roundness(12.f, 0.25f, box));
}

TEST(partial_style_leaves_the_rest_of_the_theme_alone) {
  Theme theme;
  const RectangleType box{0, 0, 180, 48};
  const auto paint =
      ui::detail::resolve_tooltip_style({.background = INK}, theme, box);
  CHECK(same(paint.background, INK));
  CHECK(same(paint.border, theme.subtle_border()));
  CHECK(paint.segments == theme.segments);
  // Text follows the overridden background rather than stranding dark on dark.
  CHECK(same(paint.text,
             colors::auto_text_color(INK, theme.font, theme.darkfont)));
  const auto full = ui::detail::resolve_tooltip_style(journal_style(), theme, box);
  CHECK(same(full.background, CREAM));
  CHECK(same(full.text, INK));
  CHECK(same(full.border, RUST));
  CHECK(full.border_thickness == 3.f);
}

TEST(style_reaches_state_refreshes_and_merges) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  // One call site, so a rebuild really is the same widget.
  auto emit = [&](std::optional<TooltipStyle> style) {
    h.begin_frame();
    ComponentConfig config = ComponentConfig{}
                                 .with_label("Aa")
                                 .with_size(ComponentSize{pixels(64), pixels(52)})
                                 .with_absolute_position(100, 100)
                                 .with_corner_radius(2.f)
                                 .with_tooltip("Language", 0.f);
    if (style)
      config.with_tooltip_style(*style);
    auto tab = button(h.context(), mk(h.root(), 0), config);
    h.layout_only();
    return tab;
  };
  auto tab = emit(journal_style());
  const EntityID id = tab.ent().id;
  show(h, id);
  CHECK(state.is_showing());
  CHECK(state.style.corner_radius == 18.f);
  CHECK(state.style.border_thickness == 3.f);

  // Rebuild without the style: last frame's paint doesn't stick.
  auto plain = emit(std::nullopt);
  CHECK(plain.ent().id == id);
  CHECK(!plain.ent().get<HasTooltip>().style.corner_radius.has_value());

  // An override can style a tooltip the base config declared.
  const ComponentConfig base = ComponentConfig{}.with_tooltip("Language");
  const ComponentConfig merged = base.apply_overrides(
      ComponentConfig{}.with_tooltip_corner_radius(14.f));
  CHECK(merged.tooltip_text == "Language");
  CHECK(merged.tooltip_style.has_value());
  CHECK(merged.tooltip_style->corner_radius == 14.f);
}

TEST(default_and_overridden_tooltips_render_side_by_side) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  ensure_fonts();
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.context().theme.corner_radius = 2.f;
  const Color theme_bg = h.context().theme.raised_surface();

  h.begin_frame();
  auto plain = button(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_label("Aa")
                          .with_size(ComponentSize{pixels(72), pixels(56)})
                          .with_absolute_position(150, 150)
                          .with_corner_radius(2.f)
                          .with_tooltip("Language", 0.f)
                          .with_tooltip_font_size(pixels(22))
                          .with_tooltip_padding(14.f)
                          .with_tooltip_gap(10.f)
                          .with_debug_name("plain_tab"));
  auto styled = button(h.context(), mk(h.root(), 1),
                       ComponentConfig{}
                           .with_label("Aa")
                           .with_size(ComponentSize{pixels(72), pixels(56)})
                           .with_absolute_position(520, 150)
                           .with_corner_radius(2.f)
                           .with_tooltip("Language", 0.f)
                           .with_tooltip_font_size(pixels(22))
                           .with_tooltip_padding(14.f)
                           .with_tooltip_gap(10.f)
                           .with_tooltip_style(journal_style())
                           .with_debug_name("styled_tab"));
  h.layout_only();

  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  draw_text("Same tab, same theme. Only the right tooltip carries a style.",
            110, 90, 22, Color{240, 236, 220, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  // One tooltip shows at a time in an app; the shot drives the real update
  // and renderer once per tab so both can sit in one frame.
  RenderTooltip<ui_test::TestInputAction> renderer;
  show(h, plain.ent().id);
  CHECK(state.is_showing());
  renderer.for_each_with(h.context_entity(), h.context(), 0.f);
  show(h, styled.ent().id);
  CHECK(state.is_showing());
  renderer.for_each_with(h.context_entity(), h.context(), 0.f);
  draw_text("theme tooltip", 130, 330, 20, Color{220, 224, 210, 255});
  draw_text("radius 18, cream, ink, 3px rust border", 430, 330, 20,
            Color{220, 224, 210, 255});
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;

  // Tooltips sit below their tabs (206 + gap). Scan each half for the paint
  // rather than trusting one hand-computed coordinate.
  const auto count = [&](int x0, int x1, Color want) {
    int n = 0;
    for (int y = 210; y < 320; ++y)
      for (int x = x0; x < x1; ++x)
        if (near_color(pixel_at(*capture, x, y), want, 10))
          ++n;
    return n;
  };
  CHECK(count(80, 380, theme_bg) > 800);
  CHECK(count(80, 380, CREAM) == 0);
  CHECK(count(420, 760, CREAM) > 800);
  CHECK(count(420, 760, RUST) > 100);
  CHECK(count(420, 760, theme_bg) == 0);

  if (!SHOT_PATH.empty()) {
    raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                      capture->width, capture->height, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    CHECK(raylib::ExportImage(img, SHOT_PATH.c_str()));
    img.data = nullptr;
  }
}

TEST(no_style_anywhere_paints_the_tooltip_it_always_did) {
  ImmTestHarness h;
  ensure_state();
  CHECK(h.context().theme.tooltip_style.empty());
  h.begin_frame();
  auto w = anchor(h, 0, 100, 100, "Save the document");
  h.layout_only();
  show(h, w.ent().id);
  auto p = paint_tooltip(h);
  CHECK(p.has_value());
  if (!p)
    return;
  const Theme &theme = h.context().theme;
  CHECK(same(p->background, theme.raised_surface()));
  CHECK(same(p->border, theme.subtle_border()));
  CHECK(same(p->text, colors::auto_text_color(theme.raised_surface(),
                                              theme.font, theme.darkfont)));
  // The theme's 8px corner is still cut, and the fill is really there.
  CHECK(!corner_is_fill(*p));
  CHECK(count_color(p->img, p->box, theme.raised_surface()) > 500);
  // Glyph cores, not exact texels: the face is antialiased.
  CHECK(count_color(p->img, p->box, p->text, 32) > 20);
}

TEST(a_theme_background_alone_keeps_readable_text_and_the_old_corners) {
  ImmTestHarness h;
  ensure_state();
  h.context().theme.tooltip_style.background = PALE_YELLOW;
  h.begin_frame();
  auto w = anchor(h, 0, 100, 100, "Save the document");
  h.layout_only();
  show(h, w.ent().id);
  auto p = paint_tooltip(h);
  CHECK(p.has_value());
  if (!p)
    return;
  CHECK(same(p->background, PALE_YELLOW));
  // Nobody named a text colour, so it is judged against the yellow that got
  // picked rather than inheriting light text meant for a dark surface.
  CHECK(same(p->text, h.context().theme.darkfont));
  CHECK(same(p->border, h.context().theme.subtle_border()));
  CHECK(!corner_is_fill(*p));
  CHECK(count_color(p->img, p->box, PALE_YELLOW) > 500);
  CHECK(count_color(p->img, p->box, p->text, 32) > 20);
}

TEST(a_widget_overrides_the_theme_field_by_field) {
  ImmTestHarness h;
  ensure_state();
  const Color themed_bg{30, 80, 160, 255};
  const Color themed_text{240, 248, 255, 255};
  h.context().theme.tooltip_style = TooltipStyle{
      .corner_radius = 16.f,
      .background = themed_bg,
      .text = themed_text,
      .border = Color{200, 40, 40, 255}};
  h.begin_frame();
  // Only the edge is this widget's business.
  auto w = anchor(h, 0, 100, 100, "Save the document",
                  ComponentConfig{}.with_tooltip_style(
                      TooltipStyle{.corner_radius = 0.f, .border = BLACK}));
  h.layout_only();
  show(h, w.ent().id);
  auto p = paint_tooltip(h);
  CHECK(p.has_value());
  if (!p)
    return;
  CHECK(same(p->background, themed_bg));
  CHECK(same(p->text, themed_text));
  CHECK(same(p->border, BLACK));
  // Square means the fill reaches the corner. The border line straddles
  // the edge, so its pixels live just outside the box as well as in it.
  CHECK(corner_is_fill(*p));
  CHECK(count_color(p->img, grown(p->box, 3.f), BLACK) > 50);

  // A style-only override restyles a config that already has its tooltip,
  // and an empty override leaves the style where it was.
  const auto base = ComponentConfig{}.with_tooltip("hint");
  const auto styled = base.apply_overrides(
      ComponentConfig{}.with_tooltip_style(TooltipStyle{.background = PALE_YELLOW}));
  CHECK(styled.tooltip_style.has_value());
  CHECK(styled.tooltip_text == "hint");
  const auto kept = styled.apply_overrides(ComponentConfig{});
  CHECK(kept.tooltip_style.has_value() &&
        same(*kept.tooltip_style->background, PALE_YELLOW));
}

TEST(an_explicit_radius_beats_a_theme_that_turned_corners_off) {
  ImmTestHarness h;
  ensure_state();
  h.context().theme.rounded_corners.reset();
  h.begin_frame();
  auto w = anchor(h, 0, 100, 100, "Save the document",
                  ComponentConfig{}.with_tooltip_style(TooltipStyle{.corner_radius = 18.f, .background = PALE_YELLOW}));
  h.layout_only();
  show(h, w.ent().id);
  auto p = paint_tooltip(h);
  CHECK(p.has_value());
  if (!p)
    return;
  CHECK(!corner_is_fill(*p));
  CHECK(count_color(p->img, p->box, PALE_YELLOW) > 500);
}

TEST(a_nonsense_radius_is_square_and_a_huge_one_stops_at_a_pill) {
  for (const float radius :
       {std::numeric_limits<float>::quiet_NaN(), -20.f, 10000.f}) {
    ImmTestHarness h;
    ensure_state();
    h.begin_frame();
    auto w = anchor(h, 0, 100, 100, "Save the document",
                    ComponentConfig{}.with_tooltip_style(TooltipStyle{
                        .corner_radius = radius,
                        .background = PALE_YELLOW,
                        .border = BLACK}));
    h.layout_only();
    show(h, w.ent().id);
    auto p = paint_tooltip(h);
    CHECK(p.has_value());
    if (!p)
      continue;
    if (radius > 1000.f)
      CHECK(!corner_is_fill(*p));
    else
      CHECK(corner_is_fill(*p));
    CHECK(count_color(p->img, p->box, PALE_YELLOW) > 300);
  }
}

TEST(dropping_the_style_on_a_rebuild_goes_back_to_the_theme) {
  ImmTestHarness h;
  ensure_state();
  h.begin_frame();
  auto first = anchor(h, 0, 100, 100, "Save the document",
                      ComponentConfig{}.with_tooltip_style(TooltipStyle{
                          .corner_radius = 0.f, .background = PALE_YELLOW}));
  const EntityID id = first.ent().id;
  h.layout_only();
  show(h, id);
  auto styled = paint_tooltip(h);
  CHECK(styled.has_value() && same(styled->background, PALE_YELLOW));

  h.begin_frame();
  auto again = anchor(h, 0, 100, 100, "Save the document");
  CHECK(again.ent().id == id);
  CHECK(again.ent().get<HasTooltip>().style.empty());
  h.layout_only();
  show(h, id);
  auto p = paint_tooltip(h);
  CHECK(p.has_value());
  if (!p)
    return;
  CHECK(same(p->background, h.context().theme.raised_surface()));
  CHECK(!corner_is_fill(*p));
}

TEST(render_the_default_beside_a_square_yellow_tooltip) {
  ImmTestHarness h;
  ensure_state();
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(800), pixels(600)})
          .with_absolute_position(0, 0)
          .with_custom_background(Color{16, 22, 31, 255}));
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size({pixels(700), pixels(44)})
          .with_absolute_position(50, 36)
          .with_label("Tooltip style")
          .with_custom_text_color(Color{235, 240, 247, 255})
          .with_font_size(pixels(34))
          .with_transparent_bg());
  div(h.context(), mk(h.root(), 2),
      ComponentConfig{}
          .with_size({pixels(700), pixels(30)})
          .with_absolute_position(52, 88)
          .with_label("Nothing set on the left. One widget styled on the right.")
          .with_custom_text_color(Color{179, 190, 205, 255})
          .with_font_size(pixels(19))
          .with_transparent_bg());

  // Two columns, so the tooltips sit in the chrome they'd actually serve.
  div(h.context(), mk(h.root(), 3),
      ComponentConfig{}
          .with_size({pixels(336), pixels(392)})
          .with_absolute_position(42, 150)
          .with_custom_background(Color{25, 34, 47, 255})
          .with_border(Color{58, 72, 92, 255}, 1.f)
          .with_corner_radius(12.f));
  div(h.context(), mk(h.root(), 4),
      ComponentConfig{}
          .with_size({pixels(336), pixels(392)})
          .with_absolute_position(422, 150)
          .with_custom_background(Color{192, 192, 192, 255})
          .with_border(Color{80, 80, 80, 255}, 1.f)
          .disable_rounded_corners());
  div(h.context(), mk(h.root(), 5),
      ComponentConfig{}
          .with_size({pixels(280), pixels(32)})
          .with_absolute_position(72, 182)
          .with_label("Theme default")
          .with_custom_text_color(Color{235, 240, 247, 255})
          .with_font_size(pixels(22))
          .with_transparent_bg());
  div(h.context(), mk(h.root(), 6),
      ComponentConfig{}
          .with_size({pixels(280), pixels(32)})
          .with_absolute_position(452, 182)
          .with_label("Word processor")
          .with_custom_text_color(BLACK)
          .with_font_size(pixels(22))
          .with_transparent_bg());

  auto plain = button(
      h.context(), mk(h.root(), 7),
      ComponentConfig{}
          .with_size({pixels(220), pixels(58)})
          .with_absolute_position(72, 242)
          .with_label("Save")
          .with_font_size(pixels(22))
          .with_tooltip("Save the document. The theme still paints this one.",
                        0.f)
          .with_tooltip_font_size(pixels(23))
          .with_tooltip_padding(16.f));
  auto styled = button(
      h.context(), mk(h.root(), 8),
      ComponentConfig{}
          .with_size({pixels(220), pixels(58)})
          .with_absolute_position(452, 242)
          .with_label("Save")
          .with_font_size(pixels(22))
          .with_custom_background(Color{192, 192, 192, 255})
          .with_custom_text_color(BLACK)
          .with_border(Color{60, 60, 60, 255}, 1.f)
          .disable_rounded_corners()
          .with_tooltip("Save the document. Pale yellow, black edge, square.",
                        0.f)
          .with_tooltip_font_size(pixels(23))
          .with_tooltip_padding(16.f)
          .with_tooltip_style(TooltipStyle{.corner_radius = 0.f,
                                           .background = PALE_YELLOW,
                                           .text = BLACK,
                                           .border = BLACK}));
  h.layout_only();

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{16, 22, 31, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  // Only one tooltip is ever up, because the cursor is only in one place.
  // The capture paints two successive real states into one frame so they
  // can be judged side by side.
  RenderTooltip<ui_test::TestInputAction> renderer;
  show(h, plain.ent().id);
  renderer.for_each_with(h.context_entity(), h.context(), 0.f);
  show(h, styled.ent().id);
  renderer.for_each_with(h.context_entity(), h.context(), 0.f);
  graphics::end_frame();

  const auto img = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(img.has_value());
  if (img) {
    CHECK(count_color(*img, {422, 300, 336, 242}, PALE_YELLOW) > 1000);
    CHECK(count_color(*img, {42, 300, 336, 242},
                      h.context().theme.raised_surface()) > 1000);
  }
  const auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  const std::filesystem::path out =
      "/tmp/wordproc-wp-fr08b-tooltip-style.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);
}

int main(int argc, char **argv) {
  for (int i = 1; i + 1 < argc; ++i)
    if (std::strcmp(argv[i], "--shot") == 0)
      SHOT_PATH = argv[i + 1];
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("tooltip style");
  graphics::shutdown();
  return result;
}
