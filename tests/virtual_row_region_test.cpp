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
          div(h.context(), mk(row, 0),
              ComponentConfig{}
                  .with_size(ComponentSize{percent(1.f), percent(1.f)})
                  .with_custom_background(bg)
                  .with_skip_tabbing(true));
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
  CHECK(state.regions.size() == 200);
  CHECK(state.built.size() <= 3);
  CHECK(f.built_rows <= 32);
  int children = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponent>() &&
        e->get<UIComponent>().parent == f.list->id)
      children++;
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
    // Card x 96..692, y 80..368; escaping row y 200..224.
    CHECK(is(px(pixels, 96, 210), EDGE));
    CHECK(is(px(pixels, 689, 210), ESCAPE));
    CHECK(is(px(pixels, 691, 210), EDGE));
    CHECK(is(px(pixels, 84, 210), BACKDROP));
    CHECK(is(px(pixels, 700, 210), BACKDROP));
    CHECK(is(px(pixels, 300, 80), EDGE));
    CHECK(is(px(pixels, 300, 367), EDGE));
    CHECK(is(px(pixels, 300, 380), BACKDROP));
    CHECK(count_color(pixels, EDGE) > 1000);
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
  // Padding 12 + rows 10+40 + two 4px gaps puts the card at y 70..137.
  CHECK(is(px(capture->pixels, 150, 70), EDGE));
  CHECK(is(px(capture->pixels, 150, 137), EDGE));
  CHECK(!is(px(capture->pixels, 150, 66), EDGE));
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
