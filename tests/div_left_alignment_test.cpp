#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <algorithm>
#include <iterator>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
// Same first glyph, very different lengths: the bright edge is comparable.
const char *kLabels[] = {
    "M",
    "Master",
    "Music volume",
    "Mouse sensitivity",
    "Monitor (restart required)",
    "Master volume for every speaker in the bar",
};

FontManager load_fonts() {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  return fonts;
}

void check_origins(ImmTestHarness &h, FontManager &fonts,
                   const std::vector<Entity *> &rows) {
  std::vector<float> origins;
  for (Entity *row : rows) {
    auto origin = resolved_text_origin(*row, fonts, h.context().theme,
                                       h.context().screen_height);
    CHECK(origin.has_value());
    if (origin) origins.push_back(origin->origin.x);
    CHECK_APPROX(row->get<UIComponent>().rect().x,
                 rows[0]->get<UIComponent>().rect().x);
  }
  CHECK(origins.size() == rows.size());
  for (float x : origins) CHECK_APPROX(x, origins[0]);
}

template <typename Renderer>
void check_rendered_edges(ImmTestHarness &h, FontManager &fonts,
                          const std::vector<Entity *> &rows) {
  graphics::begin_frame();
  graphics::clear_background(Color{24, 27, 36, 255});
  Renderer{}.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (!shot) return;

  std::vector<int> edges;
  for (Entity *row : rows) {
    const auto r = row->get<UIComponent>().rect();
    int edge = shot->width;
    for (int y = static_cast<int>(r.y); y < static_cast<int>(r.y + r.height);
         ++y)
      for (int x = static_cast<int>(r.x); x < static_cast<int>(r.x + r.width);
           ++x) {
        const size_t i = (static_cast<size_t>(y) * shot->width + x) * 4;
        if (shot->pixels[i] > 150 && shot->pixels[i + 1] > 150)
          edge = std::min(edge, x);
      }
    edges.push_back(edge);
    CHECK(edge < shot->width);
  }
  const auto [lo, hi] = std::minmax_element(edges.begin(), edges.end());
  CHECK(*hi - *lo <= 3); // autofit can move a glyph bearing
}
} // namespace

TEST(left_aligned_divs_share_one_edge) {
  ImmTestHarness h;
  std::vector<Entity *> rows;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}.with_size({pixels(520), pixels(420)})
                       .with_absolute_position(80, 60)
                       .with_flex_direction(FlexDirection::Column)
                       .with_transparent_bg());
  for (size_t i = 0; i < std::size(kLabels); ++i)
    rows.push_back(&div(h.context(), mk(panel.ent(), static_cast<int>(i)),
                        ComponentConfig{}.with_label(kLabels[i])
                            .with_size({pixels(420), pixels(44)})
                            .with_alignment(TextAlignment::Left)
                            .with_custom_background(Color{38, 46, 66, 255}))
                        .ent());
  h.layout_only();

  FontManager fonts = load_fonts();
  for (Entity *row : rows) {
    CHECK_APPROX(row->get<UIComponent>().rect().width, 420.f);
    CHECK(row->get<HasLabel>().alignment == TextAlignment::Left);
  }
  check_origins(h, fonts, rows);
  check_rendered_edges<RenderImm<ui_test::TestInputAction>>(h, fonts, rows);
}

TEST(settings_rows_under_grid_snap_share_the_edge_in_both_renderers) {
  ImmTestHarness h;
  std::vector<Entity *> labels;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}.with_size({pixels(560), pixels(360)})
                       .with_absolute_position(73, 57)
                       .with_flex_direction(FlexDirection::Column)
                       .with_transparent_bg());
  for (size_t i = 0; i < std::size(kLabels); ++i) {
    auto row = div(h.context(), mk(panel.ent(), static_cast<int>(i)),
                   ComponentConfig{}.with_size({pixels(520), pixels(44)})
                       .with_flex_direction(FlexDirection::Row)
                       .with_transparent_bg());
    labels.push_back(&div(h.context(), mk(row.ent(), 0),
                          ComponentConfig{}.with_label(kLabels[i])
                              .with_size({pixels(300), pixels(44)})
                              .with_alignment(TextAlignment::Left)
                              .with_custom_background(Color{38, 46, 66, 255}))
                          .ent());
    div(h.context(), mk(row.ent(), 1),
        ComponentConfig{}.with_label("value")
            .with_size({pixels(180), pixels(44)})
            .with_custom_background(Color{30, 36, 52, 255}));
  }
  h.layout_only(true);

  FontManager fonts = load_fonts();
  check_origins(h, fonts, labels);
  check_rendered_edges<RenderBatched<ui_test::TestInputAction>>(h, fonts,
                                                                 labels);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("div left alignment");
  graphics::shutdown();
  return result;
}
