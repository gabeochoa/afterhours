// Cards over a virtual list's culled rows, checked in pixels in both
// renderers: rows clip to the card's interior, the border sits over them
// and under the scrollbar, and a card nobody built costs no entity.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/systems.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

constexpr Color BACKDROP{13, 15, 20, 255};
constexpr Color CARD{30, 34, 44, 255};
constexpr Color EDGE{120, 180, 255, 255};
constexpr Color ADD{22, 52, 38, 255};
constexpr Color REMOVE{64, 30, 36, 255};
constexpr Color HEADER{42, 48, 64, 255};
constexpr Color ESCAPE{255, 0, 255, 255};

constexpr std::array<const char *, 11> DIFF_LINES = {
    "+  auto regions = cards_for(files);",
    "-  paint_border_overlay(scroll, files);",
    "   for (const auto &row : visible_rows) {",
    "+    clip_to_card(row, regions);",
    "-    nudge_glyphs_off_the_edge(row);",
    "     render_line(row);",
    "+  }",
    "-  flush_spacers();",
    "   update_scrollbar();",
    "+  return regions.size();",
    "-  return 0;"};

struct Fixture {
  ImmTestHarness h;
  FontManager fonts;
  int built_rows = 0;
  Entity *list = nullptr;
  float scroll_y = 0.f;
  bool escaping_row = false;

  Fixture() {
    fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  }

  // 200 file cards of 12 rows each, 24px rows, a blank row between cards.
  static constexpr size_t CARDS = 200;
  static constexpr size_t ROWS_PER_CARD = 13;

  void build() {
    h.begin_frame();
    built_rows = 0;
    auto pair = mk(h.root(), 0);
    std::vector<VirtualRowRegion> regions;
    for (size_t c = 0; c < CARDS; c++) {
      VirtualRowRegion region;
      region.first = c * ROWS_PER_CARD;
      region.last = region.first + 12;
      region.border_color = EDGE;
      region.border_thickness = 2.f;
      region.corner_radius = 8.f;
      region.left_inset = 16.f;
      region.right_inset = 28.f;
      region.background = CARD;
      regions.push_back(region);
    }
    set_virtual_row_regions(deref(pair).first, regions);
    if (list && list->has<HasScrollView>()) {
      auto &scroll = list->get<HasScrollView>();
      scroll.scroll_offset.y = scroll.scroll_target.y =
          scroll.last_eased_offset.y = scroll_y;
    }
    auto result = virtual_list(
        h.context(), pair, CARDS * ROWS_PER_CARD, 24.f,
        [this](size_t i, Entity &row) {
          built_rows++;
          const size_t in_card = i % ROWS_PER_CARD;
          if (in_card == 12)
            return;
          const Color bg = in_card == 0   ? HEADER
                           : in_card % 3 == 1 ? ADD
                           : in_card % 3 == 2 ? REMOVE
                                              : CARD;
          auto cfg = ComponentConfig{}
                         .with_size(ComponentSize{percent(1.f), percent(1.f)})
                         .with_label(in_card == 0
                                         ? fmt::format("src/plugins/ui/file_{:03}.h",
                                                       i / ROWS_PER_CARD)
                                         : std::string(
                                               DIFF_LINES[(in_card - 1) % 11]))
                         .with_font_size(15.f)
                         .with_alignment(TextAlignment::Left)
                         .with_text_inset(28.f, 0.f)
                         .with_custom_background(bg)
                         .with_custom_text_color(Color{220, 226, 238, 255})
                         .with_skip_tabbing(true);
          div(h.context(), mk(row, 0), cfg);
          if (escaping_row && in_card == 5)
            div(h.context(), mk(row, 1),
                ComponentConfig{}
                    .with_size(ComponentSize{pixels(900), pixels(24)})
                    .with_absolute_position(-100, 0)
                    .with_skip_grid_snap(true)
                    .with_custom_background(ESCAPE)
                    .with_debug_name("escaping"));
        },
        ComponentConfig{}
            .with_size(ComponentSize{pixels(640), pixels(400)})
            .with_absolute_position(80, 80)
            .with_skip_grid_snap(true)
            .with_custom_background(BACKDROP)
            .with_debug_name("diff"));
    list = &result.ent();
    h.layout_only();
  }

  std::vector<uint8_t> render(bool batched) {
    graphics::begin_frame();
    graphics::clear_background(BACKDROP);
    if (batched)
      RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), fonts, 0.f);
    else
      RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), fonts, 0.f);
    graphics::end_frame();
    auto capture = capture_render_texture_rgba(graphics::get_render_texture());
    CHECK(capture.has_value());
    return capture ? capture->pixels : std::vector<uint8_t>{};
  }
};

std::array<int, 3> px(const std::vector<uint8_t> &pixels, int x, int y) {
  const size_t o = (static_cast<size_t>(y) * 800 + x) * 4;
  return {pixels[o], pixels[o + 1], pixels[o + 2]};
}

bool is(const std::array<int, 3> &p, Color c) {
  return p[0] == c.r && p[1] == c.g && p[2] == c.b;
}

size_t count_color(const std::vector<uint8_t> &pixels, Color c) {
  size_t n = 0;
  for (size_t i = 0; i + 3 < pixels.size(); i += 4)
    if (pixels[i] == c.r && pixels[i + 1] == c.g && pixels[i + 2] == c.b)
      n++;
  return n;
}

} // namespace

TEST(only_window_regions_are_built_and_none_is_an_entity) {
  Fixture f;
  f.build();
  f.build();
  const auto &state = f.list->get<HasVirtualRowRegions>();
  printf("  built %d rows, %zu regions of %zu\n", f.built_rows,
         state.built.size(), state.regions.size());
  CHECK(state.regions.size() == 200);
  CHECK(state.built.size() <= 3);
  CHECK(f.built_rows <= 32);
  int children = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponent>() &&
        e->get<UIComponent>().parent == f.list->id)
      children++;
  // Rows in the window, and nothing per card.
  CHECK(children <= f.built_rows + 1);
}

TEST(rows_clip_to_the_card_and_the_border_paints_in_both_renderers) {
  for (bool batched : {false, true}) {
    Fixture f;
    f.escaping_row = true;
    f.build();
    f.build();
    const auto pixels = f.render(batched);
    if (pixels.empty())
      return;
    // List at (80,80), card inset 16/28: the card runs x 96..692 and its
    // first card y 80..368. The escaping row is card row 5, y 200..224.
    CHECK(is(px(pixels, 96, 210), EDGE));
    CHECK(is(px(pixels, 689, 210), ESCAPE));
    CHECK(is(px(pixels, 691, 210), EDGE));
    CHECK(is(px(pixels, 84, 210), BACKDROP));
    CHECK(is(px(pixels, 700, 210), BACKDROP));
    CHECK(is(px(pixels, 300, 80), EDGE));
    CHECK(is(px(pixels, 300, 367), EDGE));
    CHECK(is(px(pixels, 300, 380), BACKDROP));
    // A row background in the gap between cards would be a card that
    // outgrew its rows.
    CHECK(count_color(pixels, EDGE) > 1000);
    printf("  %s: edge %zu escaping %zu\n", batched ? "batched" : "immediate",
           count_color(pixels, EDGE), count_color(pixels, ESCAPE));
  }
}

TEST(partly_scrolled_card_has_no_border_across_the_viewport_top) {
  for (bool batched : {false, true}) {
    Fixture f;
    f.build();
    f.scroll_y = 200.f;
    f.build();
    const auto pixels = f.render(batched);
    if (pixels.empty())
      return;
    // The second card starts 312px into the content, so it is 112px below
    // the viewport top; the first card's top and bottom are both outside.
    CHECK(!is(px(pixels, 300, 80), EDGE));
    CHECK(!is(px(pixels, 300, 81), EDGE));
    CHECK(is(px(pixels, 96, 120), EDGE));
    CHECK(is(px(pixels, 300, 192), EDGE));
    CHECK(is(px(pixels, 96, 300), EDGE));
  }
}

TEST(hit_testing_stops_at_the_card_edge) {
  ImmTestHarness h;
  auto pair = mk(h.root(), 0);
  VirtualRowRegion region;
  region.first = 0;
  region.last = 4;
  region.border_color = EDGE;
  region.left_inset = 40.f;
  region.right_inset = 40.f;
  set_virtual_row_regions(deref(pair).first, std::span{&region, 1});
  EntityID button_id = -1;
  virtual_list(
      h.context(), pair, 8, 30.f,
      [&](size_t i, Entity &row) {
        if (i == 1)
          button_id = button(h.context(), mk(row, 0),
                             ComponentConfig{}
                                 .with_size(ComponentSize{pixels(600), pixels(30)})
                                 .with_debug_name("wide"))
                          .id();
      },
      ComponentConfig{}
          .with_size(ComponentSize{pixels(400), pixels(240)})
          .with_absolute_position(0, 0)
          .with_skip_grid_snap(true));
  h.layout_only();
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  const auto hot_at = [&](float x) {
    h.context().mouse.pos = {x, 45.f};
    h.context().mouse.left_down = false;
    h.context().set_active(h.context().ROOT);
    resolver.resolve();
    return h.context().hot_id;
  };
  CHECK(hot_at(200.f) == button_id);
  CHECK(hot_at(20.f) != button_id);
  CHECK(hot_at(380.f) != button_id);
}

TEST(measured_rows_and_gap_place_the_card) {
  ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  auto pair = mk(h.root(), 0);
  VirtualRowRegion region;
  region.first = 2;
  region.last = 5;
  region.border_color = EDGE;
  region.border_thickness = 2.f;
  set_virtual_row_regions(deref(pair).first, std::span{&region, 1});
  virtual_list(
      h.context(), pair, 20, [](size_t i) { return i % 2 ? 40.f : 10.f; },
      [&](size_t, Entity &row) {
        div(h.context(), mk(row, 0),
            ComponentConfig{}
                .with_size(ComponentSize{percent(1.f), percent(1.f)})
                .with_custom_background(ADD));
      },
      ComponentConfig{}
          .with_size(ComponentSize{pixels(300), pixels(300)})
          .with_absolute_position(0, 0)
          .with_skip_grid_snap(true)
          .with_gap(pixels(4))
          .with_padding(Padding::Top(pixels(12))));
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  // Padding 12, rows 10+40, two gaps of 4: the card starts at 70 and covers
  // 10+4+40+4+10, so its bottom border is at 137.
  CHECK(is(px(capture->pixels, 150, 70), EDGE));
  CHECK(is(px(capture->pixels, 150, 137), EDGE));
  CHECK(!is(px(capture->pixels, 150, 66), EDGE));
}

TEST(showcase_png) {
  Fixture f;
  f.build();
  f.scroll_y = 200.f;
  f.build();
  div(f.h.context(), mk(f.h.root(), 5),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(560), pixels(30)})
          .with_absolute_position(80, 34)
          .with_skip_grid_snap(true)
          .with_label("200 diff cards, first one scrolled half away")
          .with_font_size(19.f)
          .with_custom_text_color(Color{235, 238, 245, 255})
          .with_custom_background(colors::transparent())
          .with_alignment(TextAlignment::Left));
  f.h.layout_only();
  const auto pixels = f.render(false);
  CHECK(!pixels.empty());
  if (pixels.empty())
    return;
  raylib::Image img{const_cast<uint8_t *>(pixels.data()), 800, 600, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, "/tmp/fh-155.png"));
  img.data = nullptr;
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("virtual row regions");
  graphics::shutdown();
  return result;
}
