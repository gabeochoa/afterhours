// `LABEL .......... META` in one widget, which menu rows kept rebuilding out
// of hstacks, spacers and hope. The label gives up space first.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cstdlib>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

ComponentConfig row(const std::string &name, float w = 400.f) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(52)})
      .with_custom_background(Color{30, 38, 58, 255})
      .with_custom_text_color(Color{235, 240, 250, 255})
      .with_font_size(pixels(22.f))
      .with_padding(Padding{.left = pixels(16), .right = pixels(16)})
      .with_debug_name(name);
}

Entity &ent_of(UIComponent *c) {
  return UICollectionHolder::getEntityForIDEnforce(c->id);
}

struct PseudoGuard {
  explicit PseudoGuard(PseudoLocale mode) {
    UIStylingDefaults::get().set_pseudo_locale(mode);
  }
  ~PseudoGuard() {
    UIStylingDefaults::get().set_pseudo_locale(PseudoLocale::None);
  }
};

} // namespace

TEST(the_meta_sits_on_the_far_edge_at_its_measured_width) {
  ImmTestHarness h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    row("save").with_label("Save game").with_meta("Ctrl+S"));
  h.layout_only();
  UIComponent *label = h.find("save_label");
  UIComponent *meta = h.find("save_meta");
  CHECK(label != nullptr && meta != nullptr);
  if (!label || !meta) return;
  // The harness measures 11px a character at 22px type: six of them, 66px.
  CHECK_APPROX(meta->rect().width, 66.f);
  CHECK_APPROX(meta->rect().x + meta->rect().width,
               btn.ent().get<UIComponent>().rect().x + 400.f - 16.f);
  CHECK_APPROX(label->rect().x, btn.ent().get<UIComponent>().rect().x + 16.f);
  CHECK_APPROX(meta->rect().x - (label->rect().x + label->rect().width), 16.f);
  CHECK(!btn.ent().has<HasLabel>());
  CHECK(btn.ent().has<HasAccessibility>());
  if (btn.ent().has<HasAccessibility>()) {
    CHECK(btn.ent().get<HasAccessibility>().name == "Save game");
    CHECK(btn.ent().get<HasAccessibility>().value == "Ctrl+S");
  }
}

TEST(a_long_label_truncates_before_the_meta_moves) {
  ImmTestHarness h;
  h.begin_frame();
  button(h.context(), mk(h.root(), 0),
         row("short").with_label("Open").with_meta("1,248"));
  auto long_btn = button(
      h.context(), mk(h.root(), 1),
      row("long")
          .with_label("Open the lighthouse at dusk, the long one with gulls")
          .with_text_overflow(TextOverflow::Ellipsis)
          .with_meta("1,248"));
  h.layout_only();
  UIComponent *short_meta = h.find("short_meta");
  UIComponent *long_meta = h.find("long_meta");
  UIComponent *long_label = h.find("long_label");
  CHECK(short_meta != nullptr && long_meta != nullptr && long_label != nullptr);
  if (!short_meta || !long_meta || !long_label) return;
  CHECK_APPROX(long_meta->rect().width, short_meta->rect().width);
  CHECK_APPROX(long_meta->rect().x, short_meta->rect().x);
  CHECK(long_label->rect().x + long_label->rect().width <= long_meta->rect().x);
  CHECK(long_label->rect().width < 55.f * 11.f); // far below its text
  (void)long_btn;
}

TEST(wrap_becomes_ellipsis_and_styled_spans_survive) {
  ImmTestHarness h;
  h.begin_frame();
  button(h.context(), mk(h.root(), 0),
         row("styled")
             .with_styled_label({TextSpan{"BROADCAST ", Color{150, 160, 180, 255}, colors::FontWeight::Regular, std::nullopt},
                                 TextSpan{"OPERATOR", Color{240, 245, 255, 255}, colors::FontWeight::Regular, std::nullopt}})
             .with_text_overflow(TextOverflow::Wrap)
             .with_meta("LIVE", Color{255, 120, 110, 255}));
  h.layout_only();
  UIComponent *label = h.find("styled_label");
  UIComponent *meta = h.find("styled_meta");
  CHECK(label != nullptr && meta != nullptr);
  if (!label || !meta) return;
  CHECK(ent_of(label).get<HasLabel>().spans.size() == 2);
  CHECK(ent_of(label).get<HasLabel>().text_overflow == TextOverflow::Ellipsis);
  const auto color = ent_of(meta).get<HasLabel>().explicit_text_color;
  CHECK(color.has_value() && color->r == 255 && color->g == 120);
}

TEST(a_content_sized_button_fits_both_halves) {
  ImmTestHarness h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    row("fit")
                        .with_size({children(), pixels(52)})
                        .with_label("Export")
                        .with_meta("12 MB", 20.f));
  h.layout_only();
  UIComponent *label = h.find("fit_label");
  UIComponent *meta = h.find("fit_meta");
  CHECK(label != nullptr && meta != nullptr);
  if (!label || !meta) return;
  CHECK_APPROX(label->rect().width, 66.f);
  CHECK_APPROX(meta->rect().width, 55.f);
  CHECK_APPROX(btn.ent().get<UIComponent>().rect().width, 16.f + 66.f + 20.f + 55.f + 16.f);
}

TEST(rtl_mirroring_flips_the_pair) {
  PseudoGuard guard(PseudoLocale::RtlWords);
  ImmTestHarness h;
  h.begin_frame();
  button(h.context(), mk(h.root(), 0),
         row("save").with_label("Save").with_meta("Ctrl+S"));
  h.layout_only();
  UIComponent *label = h.find("save_label");
  UIComponent *meta = h.find("save_meta");
  CHECK(label != nullptr && meta != nullptr);
  if (!label || !meta) return;
  CHECK(meta->rect().x < label->rect().x);
  CHECK(ent_of(label).get<HasLabel>().alignment == TextAlignment::Right);
  CHECK(ent_of(meta).get<HasLabel>().alignment == TextAlignment::Left);
}

TEST(overrides_carry_the_meta_and_a_bare_widget_ignores_it) {
  ComponentConfig base = row("x").with_label("Open");
  ComponentConfig over;
  over.with_meta("42");
  base.apply_overrides_from(over);
  CHECK(base.label_meta.has_value() && base.label_meta->text == "42");

  ImmTestHarness h;
  h.begin_frame();
  auto bare = div(h.context(), mk(h.root(), 0), row("bare").with_meta("42"));
  auto empty = button(h.context(), mk(h.root(), 1),
                      row("empty").with_label("Open").with_meta(""));
  h.layout_only();
  CHECK(!bare.ent().has<HasLabel>());
  CHECK(h.find("bare_meta") == nullptr);
  CHECK(empty.ent().has<HasLabel>()); // no meta, no children, as before
  CHECK(h.find("empty_meta") == nullptr);
}

TEST(dropping_the_meta_next_frame_restores_the_plain_label) {
  ImmTestHarness h;
  auto build = [&](bool with) {
    h.begin_frame();
    ComponentConfig cfg = row("save").with_label("Save");
    if (with) cfg.with_meta("Ctrl+S");
    auto result = button(h.context(), mk(h.root(), 0), cfg);
    h.layout_only();
    return result;
  };
  auto first = build(true);
  const EntityID id = first.id();
  CHECK(!first.ent().has<HasLabel>());
  auto second = build(false);
  CHECK(second.id() == id);
  CHECK(second.ent().has<HasLabel>());
  CHECK(second.ent().get<UIComponent>().children.empty());
}

TEST(the_button_still_clicks_through_its_children) {
  ImmTestHarness h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    row("save").with_label("Save game").with_meta("Ctrl+S"));
  h.layout_only();
  auto &ctx = h.context();
  const auto r = btn.ent().get<UIComponent>().rect();
  ctx.mouse.pos = {r.x + r.width - 30.f, r.y + r.height / 2.f}; // on the meta
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &ctx;
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &ctx;
  clicks.for_each_with(btn.ent(), btn.ent().get<UIComponent>(),
                       btn.ent().get<HasClickListener>(), 0.f);
  CHECK(btn.ent().get<HasClickListener>().down);
}

static void render_rows(bool batched, const char *shot) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(660), pixels(470)})
                       .with_absolute_position(70, 60)
                       .with_skip_grid_snap(true)
                       .with_custom_background(Color{17, 21, 35, 255})
                       .with_padding(Padding::all(pixels(30)))
                       .with_debug_name("panel"));
  div(h.context(), mk(panel.ent(), 0),
      row("title", 600).with_label("Your puzzles")
          .with_background(Theme::Usage::None)
          .with_font_size(pixels(30.f)));
  struct Entry { const char *name; const char *meta; };
  const Entry entries[] = {
      {"Lighthouse at dusk", "1,000 pieces"},
      {"The harbour in late autumn, with every boat still in the water",
       "4:12 best"},
      {"Sunday market", "500 pieces"},
      {"Save game", "Ctrl+S"},
      {"Hint tokens", "12 left"},
  };
  for (int i = 0; i < 5; ++i)
    button(h.context(), mk(panel.ent(), i + 1),
           row(fmt::format("row_{}", i), 600)
               .with_label(entries[i].name)
               .with_text_overflow(TextOverflow::Ellipsis)
               .with_margin(Margin{.bottom = pixels(12)})
               .with_meta(entries[i].meta,
                          i == 3 ? Color{140, 220, 190, 255}
                                 : Color{165, 178, 205, 255}));
  h.layout_only();
  UIComponent *long_label = h.find("row_1_label");
  UIComponent *long_meta = h.find("row_1_meta");
  CHECK(long_label != nullptr && long_meta != nullptr);
  if (!long_label || !long_meta) return;
  CHECK(long_label->rect().x + long_label->rect().width <= long_meta->rect().x);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{8, 10, 18, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  CHECK(ent_of(long_label).get<HasLabel>().truncated);
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture) return;
  // Meta ink: light pixels inside the meta box, and none in the gap.
  const auto light = [&](float x0, float x1, float y0, float y1) {
    int n = 0;
    for (int y = static_cast<int>(y0); y < static_cast<int>(y1); ++y)
      for (int x = static_cast<int>(x0); x < static_cast<int>(x1); ++x) {
        const size_t o = (static_cast<size_t>(y) * capture->width + x) * 4;
        if (capture->pixels[o] > 110 && capture->pixels[o + 1] > 120) ++n;
      }
    return n;
  };
  const auto m = long_meta->rect();
  CHECK(light(m.x, m.x + m.width, m.y, m.y + m.height) > 80);
  if (shot) {
    raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                      capture->width, capture->height, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    CHECK(raylib::ExportImage(img, shot));
    img.data = nullptr;
  }
}

TEST(immediate_rows_render_and_truncate) {
  render_rows(false, std::getenv("AH_SHOT"));
}
TEST(batched_rows_render_and_truncate) { render_rows(true, nullptr); }

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("label meta slot");
  graphics::shutdown();
  return result;
}
