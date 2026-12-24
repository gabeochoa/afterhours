// tooltip_style_test.cpp
// A theme, or one widget, can say how its tooltip is painted. These cases
// go through ComponentConfig, UpdateTooltips and RenderTooltip and read the
// frame back, because a style that only survives in a struct is not a style
// anyone can see.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/tooltip.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

const Color kBackdrop{12, 18, 28, 255};
const Color kYellow{255, 255, 225, 255};
const Color kBlack{0, 0, 0, 255};

TooltipState &ensure_state() {
  if (!EntityHelper::has_singleton<TooltipState>()) {
    auto &e = EntityHelper::createPermanentEntity();
    e.addComponent<TooltipState>();
    EntityHelper::registerSingleton<TooltipState>(e);
  }
  if (!EntityHelper::has_singleton<FontManager>()) {
    auto &fe = EntityHelper::createPermanentEntity();
    auto &fm = fe.addComponent<FontManager>();
    fm.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fm.load_font(UIComponent::UNSET_FONT, get_default_font());
    EntityHelper::registerSingleton<FontManager>(fe);
  }
  auto &s = *EntityHelper::get_singleton_cmp<TooltipState>();
  s.hovered = -1;
  s.showing = -1;
  s.elapsed = 0.f;
  s.text.clear();
  s.style.reset();
  return s;
}

bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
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

// Hover an element the way the update system expects: the first pass notices
// the new owner, the second lets its zero delay elapse.
void show(ImmTestHarness &h, EntityID id) {
  h.context().hot_id = id;
  UpdateTooltips<ui_test::TestInputAction> update;
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  update.for_each_with(h.context_entity(), h.context(), 0.f);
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
  graphics::clear_background(kBackdrop);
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
  h.context().theme.tooltip_style.background = kYellow;
  h.begin_frame();
  auto w = anchor(h, 0, 100, 100, "Save the document");
  h.layout_only();
  show(h, w.ent().id);
  auto p = paint_tooltip(h);
  CHECK(p.has_value());
  if (!p)
    return;
  CHECK(same(p->background, kYellow));
  // Nobody named a foreground, so it is judged against the yellow that got
  // picked rather than inheriting light text meant for a dark surface.
  CHECK(same(p->text, h.context().theme.darkfont));
  CHECK(same(p->border, h.context().theme.subtle_border()));
  CHECK(!corner_is_fill(*p));
  CHECK(count_color(p->img, p->box, kYellow) > 500);
  CHECK(count_color(p->img, p->box, p->text, 32) > 20);
}

TEST(a_widget_overrides_the_theme_field_by_field) {
  ImmTestHarness h;
  ensure_state();
  const Color themed_bg{30, 80, 160, 255};
  const Color themed_fg{240, 248, 255, 255};
  h.context().theme.tooltip_style = TooltipStyle{
      .background = themed_bg,
      .foreground = themed_fg,
      .border = Color{200, 40, 40, 255},
      .corner_radius = 16.f};
  h.begin_frame();
  // Only the edge is this widget's business.
  auto w = anchor(h, 0, 100, 100, "Save the document",
                  ComponentConfig{}.with_tooltip_style(
                      TooltipStyle{.border = kBlack, .corner_radius = 0.f}));
  h.layout_only();
  show(h, w.ent().id);
  auto p = paint_tooltip(h);
  CHECK(p.has_value());
  if (!p)
    return;
  CHECK(same(p->background, themed_bg));
  CHECK(same(p->text, themed_fg));
  CHECK(same(p->border, kBlack));
  // Square means the fill reaches the corner. The border line straddles
  // the edge, so its pixels live just outside the box as well as in it.
  CHECK(corner_is_fill(*p));
  CHECK(count_color(p->img, grown(p->box, 3.f), kBlack) > 50);

  // A style-only override restyles a config that already has its tooltip,
  // and an empty override leaves the style where it was.
  const auto base = ComponentConfig{}.with_tooltip("hint");
  const auto styled = base.apply_overrides(
      ComponentConfig{}.with_tooltip_style(TooltipStyle{.background = kYellow}));
  CHECK(styled.tooltip_style.has_value());
  CHECK(styled.tooltip_text == "hint");
  const auto kept = styled.apply_overrides(ComponentConfig{});
  CHECK(kept.tooltip_style.has_value() &&
        same(*kept.tooltip_style->background, kYellow));
}

TEST(an_explicit_radius_beats_a_theme_that_turned_corners_off) {
  ImmTestHarness h;
  ensure_state();
  h.context().theme.rounded_corners.reset();
  h.begin_frame();
  auto w = anchor(h, 0, 100, 100, "Save the document",
                  ComponentConfig{}.with_tooltip_style(TooltipStyle{
                      .background = kYellow, .corner_radius = 18.f}));
  h.layout_only();
  show(h, w.ent().id);
  auto p = paint_tooltip(h);
  CHECK(p.has_value());
  if (!p)
    return;
  CHECK(!corner_is_fill(*p));
  CHECK(count_color(p->img, p->box, kYellow) > 500);
}

TEST(a_nonsense_radius_is_square_and_a_huge_one_stops_at_a_pill) {
  for (const float radius :
       {std::numeric_limits<float>::quiet_NaN(), -20.f, 10000.f}) {
    ImmTestHarness h;
    ensure_state();
    h.begin_frame();
    auto w = anchor(h, 0, 100, 100, "Save the document",
                    ComponentConfig{}.with_tooltip_style(TooltipStyle{
                        .background = kYellow,
                        .border = kBlack,
                        .corner_radius = radius}));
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
    CHECK(count_color(p->img, p->box, kYellow) > 300);
  }
}

TEST(dropping_the_style_on_a_rebuild_goes_back_to_the_theme) {
  ImmTestHarness h;
  ensure_state();
  h.begin_frame();
  auto first = anchor(h, 0, 100, 100, "Save the document",
                      ComponentConfig{}.with_tooltip_style(TooltipStyle{
                          .background = kYellow, .corner_radius = 0.f}));
  const EntityID id = first.ent().id;
  h.layout_only();
  show(h, id);
  auto styled = paint_tooltip(h);
  CHECK(styled.has_value() && same(styled->background, kYellow));

  h.begin_frame();
  auto again = anchor(h, 0, 100, 100, "Save the document");
  CHECK(again.ent().id == id);
  CHECK(!again.ent().get<HasTooltip>().style.has_value());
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
          .with_custom_text_color(kBlack)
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
          .with_custom_text_color(kBlack)
          .with_border(Color{60, 60, 60, 255}, 1.f)
          .disable_rounded_corners()
          .with_tooltip("Save the document. Pale yellow, black edge, square.",
                        0.f)
          .with_tooltip_font_size(pixels(23))
          .with_tooltip_padding(16.f)
          .with_tooltip_style(TooltipStyle{.background = kYellow,
                                           .foreground = kBlack,
                                           .border = kBlack,
                                           .corner_radius = 0.f}));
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
    CHECK(count_color(*img, {422, 300, 336, 242}, kYellow) > 1000);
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

int main() {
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
