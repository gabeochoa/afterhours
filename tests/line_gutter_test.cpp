#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/polyline.h>
#include <afterhours/src/plugins/ui/line_gutter.h>

#include <filesystem>
#include <fstream>
#include <set>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

Entity &entity_for(UIComponent *cmp) {
  return UICollectionHolder::getEntityForID(cmp->id).asE();
}

// One call site: mk() hashes the source location, so two lines are two gutters.
LineGutterResult build(ImmTestHarness &h, const LineGutterConfig &cfg,
                       float height = 200.f,
                       ComponentConfig config = ComponentConfig{}) {
  auto box = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(500.f), pixels(height)})
                     .with_flex_direction(FlexDirection::Row)
                     .with_debug_name("editor"));
  auto result = line_gutter(h.context(), mk(box.ent(), 0), cfg, config);
  h.layout_only();
  return result;
}

void press_at(ImmTestHarness &h, float x, float y) {
  h.context().mouse.pos = input::MousePosition{x, y};
  h.context().mouse.left_down = true;
  h.context().mouse.just_pressed = true;
  h.context().mouse.press_moved = false;
  h.context().set_hot(h.context().ROOT);
  h.context().set_active(h.context().ROOT);
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> sys;
  sys.context = &h.context();
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (!e || !e->has<UIComponent>() || !e->has<HasClickListener>())
      continue;
    sys.for_each_with(*e, e->get<UIComponent>(), e->get<HasClickListener>(),
                      0.f);
  }
  h.context().mouse.left_down = false;
  h.context().mouse.just_pressed = false;
}

GutterColumn counting_column(const char *name, float width,
                             std::set<size_t> &seen) {
  return {.name = name,
          .width = width,
          .render = [&seen](Entity &, size_t line) { seen.insert(line); }};
}

} // namespace

TEST(only_lines_touching_the_viewport_are_built) {
  ImmTestHarness h;
  std::set<size_t> seen;
  auto result = build(h, LineGutterConfig{
                             .line_count = 10000,
                             .line_height = 20.f,
                             .scroll_offset = 2010.f,
                             .columns = {counting_column("marks", 16.f, seen),
                                         GutterColumn::numbers()}});
  CHECK(result.first_line == 100);
  CHECK(result.last_line == 111);
  CHECK(seen.size() == 11);
  CHECK(seen.count(99) == 0 && seen.count(111) == 0);
  CHECK_APPROX(h.find("gutter_row_100")->rect().y, -10.f);
  CHECK_APPROX(h.find("gutter_row_110")->rect().y, 190.f);
  CHECK(h.find("gutter_row_99") == nullptr);
  CHECK(entity_for(h.find("gutter_line_numbers_100"))
            .get<HasLabel>()
            .label == "101");
}

TEST(exact_edges_and_overscroll) {
  {
    ImmTestHarness h;
    auto r = build(h, {.line_count = 500,
                       .line_height = 20.f,
                       .scroll_offset = 2000.f});
    CHECK(r.first_line == 100 && r.last_line == 110);
  }
  {
    ImmTestHarness h;
    auto r = build(h, {.line_count = 500,
                       .line_height = 20.f,
                       .scroll_offset = -30.f});
    CHECK(r.first_line == 0 && r.last_line == 9);
    CHECK_APPROX(h.find("gutter_row_0")->rect().y, 30.f);
  }
  {
    ImmTestHarness h;
    std::set<size_t> seen;
    auto r = build(h, {.line_count = 10,
                       .line_height = 20.f,
                       .scroll_offset = 5000.f,
                       .columns = {counting_column("marks", 16.f, seen)}});
    CHECK(r.first_line == r.last_line);
    CHECK(seen.empty());
    CHECK(!r);
  }
  {
    ImmTestHarness h;
    auto empty = build(h, {.line_count = 0, .line_height = 20.f});
    CHECK(empty.first_line == 0 && empty.last_line == 0);
    CHECK(empty.width > 0.f);
  }
  {
    ImmTestHarness h;
    auto bad = build(h, {.line_count = 100, .line_height = 0.f});
    CHECK(bad.first_line == bad.last_line);
  }
}

TEST(numbers_width_moves_on_digits_not_on_lines) {
  const auto width_of = [](LineGutterConfig cfg) {
    ImmTestHarness h;
    return build(h, cfg).width;
  };
  const float w999 = width_of({.line_count = 999, .line_height = 20.f});
  const float w1000 = width_of({.line_count = 1000, .line_height = 20.f});
  const float w1999 = width_of({.line_count = 1999, .line_height = 20.f});
  const float wmin =
      width_of({.line_count = 5, .line_height = 20.f, .min_digits = 4});
  float woffset = 0;
  {
    ImmTestHarness h;
    woffset = build(h, {.line_count = 200,
                        .line_height = 20.f,
                        .first_line_number = 900})
                  .width;
    CHECK(entity_for(h.find("gutter_line_numbers_0")).get<HasLabel>().label ==
          "900");
  }
  CHECK(w1000 > w999 + 1.f);
  CHECK_APPROX(w1000, w1999);
  CHECK_APPROX(wmin, w1000);
  CHECK_APPROX(woffset, w1000);
}

TEST(columns_lay_out_in_order_and_a_pinned_size_wins) {
  {
  ImmTestHarness h;
  std::set<size_t> a, b;
  auto r = build(h, {.line_count = 50,
                     .line_height = 20.f,
                     .columns = {counting_column("breakpoints", 18.f, a),
                                 GutterColumn::numbers(),
                                 counting_column("folds", 16.f, b)},
                     .column_gap = 2.f,
                     .horizontal_padding = 6.f});
  auto *bp = h.find("gutter_breakpoints_0");
  auto *num = h.find("gutter_line_numbers_0");
  auto *fold = h.find("gutter_folds_0");
  CHECK_APPROX(bp->rect().x, 6.f);
  CHECK_APPROX(bp->rect().width, 18.f);
  CHECK_APPROX(num->rect().x, 26.f);
  CHECK_APPROX(fold->rect().x, num->rect().x + num->rect().width + 2.f);
  CHECK_APPROX(h.find("line_gutter")->rect().width, r.width);
  CHECK_APPROX(r.width, fold->rect().x + 16.f + 6.f);
  CHECK(entity_for(num).get<HasLabel>().alignment == TextAlignment::Right);
  CHECK(h.find("line_gutter") != nullptr);
  CHECK(entity_for(h.find("line_gutter")).has<HasClipChildren>());
  CHECK(num->skip_when_tabbing && bp->skip_when_tabbing);
  }
  ImmTestHarness g;
  build(g, {.line_count = 50, .line_height = 20.f}, 200.f,
        ComponentConfig{}.with_size(
            ComponentSize{pixels(90.f), pixels(200.f)}));
  CHECK_APPROX(g.find("line_gutter")->rect().width, 90.f);
}

TEST(the_gutter_reads_the_documents_rendered_offset) {
  ImmTestHarness h;
  Entity *document = nullptr;
  std::optional<LineGutterResult> holder;
  auto frame = [&] {
    auto row = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(500.f), pixels(200.f)})
                       .with_flex_direction(FlexDirection::Row));
    auto doc_pair = mk(row.ent(), 1);
    auto [doc_entity, doc_parent] = deref(doc_pair);
    document = &doc_entity;
    holder.emplace(line_gutter(h.context(), mk(row.ent(), 0),
                         LineGutterConfig{.line_count = 500,
                                          .line_height = 20.f,
                                          .scroll_offset = 0.f,
                                          .scroll_source = &doc_entity}));
    div(h.context(), doc_pair,
        ComponentConfig{}
            .with_size(ComponentSize{expand(), percent(1.f)})
            .with_overflow(Overflow::Scroll, Axis::Y)
            .with_debug_name("document"));
    h.layout_only();
  };
  frame();
  CHECK(holder->first_line == 0);
  CHECK(h.find("line_gutter")->rect().x < h.find("document")->rect().x);

  auto &scroll = document->get<HasScrollView>();
  scroll.scroll_to({0.f, 2010.f});
  scroll.scroll_target.y = 4000.f;
  h.begin_frame();
  frame();
  CHECK(holder->first_line == 100 && holder->last_line == 111);
}

TEST(clicks_name_their_line_and_column) {
  {
  ImmTestHarness h;
  std::set<size_t> seen;
  LineGutterConfig cfg{.line_count = 500,
                       .line_height = 20.f,
                       .scroll_offset = 2000.f,
                       .columns = {counting_column("breakpoints", 18.f, seen),
                                   GutterColumn::numbers()}};
  build(h, cfg);
  auto *slot = h.find("gutter_breakpoints_103");
  press_at(h, slot->rect().x + 9.f, slot->rect().y + 10.f);
  h.begin_frame();
  auto r = build(h, cfg);
  CHECK(r);
  CHECK(r.click && r.click->line == 103);
  CHECK(r.click && r.click->column == 0);
  CHECK(r.click && r.click->column_name == "breakpoints");
  }
  ImmTestHarness g;
  std::set<size_t> seen2;
  LineGutterConfig cfg2{.line_count = 5000,
                        .line_height = 20.f,
                        .scroll_offset = 2000.f,
                        .columns = {counting_column("breakpoints", 18.f, seen2),
                                    GutterColumn::numbers()}};
  build(g, cfg2);
  auto *s2 = g.find("gutter_breakpoints_103");
  press_at(g, s2->rect().x + 9.f, s2->rect().y + 10.f);
  cfg2.scroll_offset = 2000.f + 32.f * 20.f;
  g.begin_frame();
  auto moved = build(g, cfg2);
  CHECK(moved.first_line == 132);
  CHECK(!moved);
}

TEST(clipped_and_disabled_slots_do_not_click) {
  LineGutterConfig cfg{.line_count = 500,
                       .line_height = 20.f,
                       .scroll_offset = 2010.f};
  {
  ImmTestHarness h;
  build(h, cfg);
  auto *slot = h.find("gutter_line_numbers_100");
  press_at(h, slot->rect().x + 4.f, -5.f);
  h.begin_frame();
  CHECK(!build(h, cfg));
  press_at(h, slot->rect().x + 4.f, 5.f);
  h.begin_frame();
  auto r = build(h, cfg);
  CHECK(r.click && r.click->line == 100);
  }
  ImmTestHarness g;
  build(g, cfg, 200.f, ComponentConfig{}.with_disabled(true));
  CHECK(!entity_for(g.find("gutter_line_numbers_100"))
             .has<HasClickListener>());
  press_at(g, g.find("gutter_line_numbers_100")->rect().x + 4.f, 5.f);
  g.begin_frame();
  CHECK(!build(g, cfg, 200.f, ComponentConfig{}.with_disabled(true)));
}

TEST(render_a_scrolled_document_to_png) {
  ImmTestHarness h;
  const Color bg{13, 17, 26, 255};
  const Color editor{22, 28, 40, 255};
  const Color gutter_bg{30, 38, 54, 255};
  const Color ink{214, 224, 238, 255};
  const Color dot{232, 72, 72, 255};
  Entity *document = nullptr;

  const char *text[] = {
      "The harbour office kept its ledger by hand long after",
      "the rest of the port had given in. Every tide got a line,",
      "and every line got a number, so a clerk could name a",
      "morning without describing it.",
      "",
      "Maren read the numbers first. They told her how far",
      "the winter had got, and whether the page in front of",
      "her was the one the letter meant.",
      "",
      "On the last day of November the ink froze in the well.",
      "She wrote in pencil, pressed harder than she needed to,",
      "and the numbers kept their places anyway.",
      "",
      "A gutter that scrolls with the page is a small thing.",
      "It only matters on the morning you need line 108.",
  };

  auto frame = [&] {
    auto screen = div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
                          .with_custom_background(bg)
                          .with_flex_direction(FlexDirection::Column)
                          .with_padding(Padding::all(pixels(32.f)))
                          .with_gap(pixels(18.f)));
    div(h.context(), mk(screen.ent(), 9),
        ComponentConfig{}
            .with_label("Line gutter, scrolled into the document")
            .with_size(ComponentSize{children(), pixels(32.f)})
            .with_custom_text_color(ink)
            .with_font_size(pixels(24.f)));
    div(h.context(), mk(screen.ent(), 8),
        ComponentConfig{}
            .with_label("Breakpoints, numbers and folds stay beside their "
                        "lines; only the visible slots get built.")
            .with_size(ComponentSize{children(), pixels(20.f)})
            .with_custom_text_color(Color{150, 164, 186, 255})
            .with_font_size(pixels(15.f)));

    auto panel = div(h.context(), mk(screen.ent(), 0),
                     ComponentConfig{}
                         .with_size(ComponentSize{percent(1.f), pixels(420.f)})
                         .with_custom_background(editor)
                         .with_flex_direction(FlexDirection::Row)
                         .with_border(Color{58, 70, 92, 255}, pixels(1.f)));
    auto doc_pair = mk(panel.ent(), 1);
    auto [doc_entity, doc_parent] = deref(doc_pair);
    document = &doc_entity;

    GutterColumn breakpoints;
    breakpoints.name = "breakpoints";
    breakpoints.width = 20.f;
    breakpoints.render = [&](Entity &slot, size_t line) {
      if (line != 105 && line != 112)
        return;
      div(h.context(), mk(slot, 0),
          ComponentConfig{}
              .with_size(ComponentSize{percent(1.f), percent(1.f)})
              .with_transparent_bg()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_debug_name(fmt::format("dot_{}", line))
              .with_on_draw_fg([dot](RectangleType r) {
                afterhours::draw_circle_v(
                    {r.x + r.width / 2.f, r.y + r.height / 2.f}, 6.f, dot);
              }));
    };
    GutterColumn folds;
    folds.name = "folds";
    folds.width = 18.f;
    folds.render = [&](Entity &slot, size_t line) {
      if (line != 102 && line != 108 && line != 115)
        return;
      const bool open = line != 108;
      div(h.context(), mk(slot, 0),
          ComponentConfig{}
              .with_size(ComponentSize{percent(1.f), percent(1.f)})
              .with_transparent_bg()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_on_draw_fg([open](RectangleType r) {
                polyline::draw_chevron_in_rect(
                    RectangleType{r.x + 4.f, r.y + 7.f, r.width - 8.f,
                                  r.height - 14.f},
                    open ? polyline::ChevronDirection::Down
                         : polyline::ChevronDirection::Right,
                    2.f, Color{170, 186, 208, 255});
              }));
    };
    line_gutter(h.context(), mk(panel.ent(), 0),
                LineGutterConfig{.line_count = 160,
                                 .line_height = 24.f,
                                 .scroll_source = &doc_entity,
                                 .current_line = 107,
                                 .columns = {breakpoints,
                                             GutterColumn::numbers(), folds}},
                ComponentConfig{}
                    .with_custom_background(gutter_bg)
                    .with_font_size(pixels(15.f)));

    auto doc = div(h.context(), doc_pair,
                   ComponentConfig{}
                       .with_size(ComponentSize{expand(), percent(1.f)})
                       .with_overflow(Overflow::Scroll, Axis::Y)
                       .with_flex_direction(FlexDirection::Column)
                       .with_custom_background(editor)
                       .with_debug_name("document"));
    for (int i = 0; i < 160; i++) {
      div(h.context(), mk(doc.ent(), i),
          ComponentConfig{}
              .with_label(text[i % 15])
              .with_size(ComponentSize{percent(1.f), pixels(24.f)})
              .with_alignment(TextAlignment::Left)
              .with_text_inset(16.f, 0.f)
              .with_font_size(pixels(16.f))
              .with_custom_text_color(i == 107 ? ink
                                               : Color{178, 190, 208, 255})
              .with_auto_text_color(false)
              .with_custom_background(i == 107 ? Color{34, 48, 74, 255}
                                                : editor)
              .with_skip_tabbing(true)
              .with_debug_name(fmt::format("doc_line_{}", i)));
    }
    h.layout_only();
  };

  frame();
  document->get<HasScrollView>().scroll_to({0.f, 101.f * 24.f + 12.f});
  h.begin_frame();
  frame();
  CHECK(h.find("gutter_row_101") != nullptr);
  CHECK_APPROX(h.find("gutter_row_101")->rect().y,
               h.find("line_gutter")->rect().y - 12.f);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  auto sample = [&](const std::vector<unsigned char> &px, int w, float x,
                    float y) {
    const size_t i = (static_cast<size_t>(y) * w + static_cast<size_t>(x)) * 4;
    return Color{px[i], px[i + 1], px[i + 2], px[i + 3]};
  };
  auto *dot_slot = h.find("gutter_breakpoints_105");
  const float dot_x = dot_slot->rect().x + dot_slot->rect().width / 2.f;
  const float dot_y = dot_slot->rect().y + dot_slot->rect().height / 2.f;

  const auto render = [&](auto renderer) {
    graphics::begin_frame();
    graphics::clear_background(bg);
    renderer.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
    graphics::end_frame();
    return capture_render_texture_rgba(graphics::get_render_texture());
  };
  const auto check_pixels = [&](const auto &rgba) {
    CHECK(rgba.has_value());
    if (!rgba)
      return;
    Color at_dot = sample(rgba->pixels, rgba->width, dot_x, dot_y);
    CHECK(at_dot.r > 180 && at_dot.g < 110);
    Color above = sample(rgba->pixels, rgba->width,
                         h.find("line_gutter")->rect().x + 20.f,
                         h.find("line_gutter")->rect().y - 8.f);
    CHECK(above.r == bg.r && above.g == bg.g);
  };
  check_pixels(render(RenderImm<ui_test::TestInputAction>{}));
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (png) {
    std::ofstream file("/tmp/wordproc-wp-p10-line-gutter.png",
                       std::ios::binary);
    file.write(reinterpret_cast<const char *>(png->bytes.data()),
               static_cast<std::streamsize>(png->bytes.size()));
    file.close();
    CHECK(std::filesystem::file_size("/tmp/wordproc-wp-p10-line-gutter.png") >
          1000);
  }

  h.begin_frame();
  frame();
  check_pixels(render(RenderBatched<ui_test::TestInputAction>{}));
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("line gutter");
  graphics::shutdown();
  return result;
}
