#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
// Pharmasea mig-M09, repro-first: a settings column of fixed-size divs,
// labels of very different lengths, TextAlignment::Left, and deliberately
// no padding, justify, font-size, or inset overrides to lean on.
const std::vector<std::string> kLabels{
    "M",
    "Master",
    "Music volume",
    "Mouse sensitivity",
    "Monitor (restart required)",
    "Master volume for every speaker in the bar",
};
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
  for (size_t i = 0; i < kLabels.size(); ++i)
    rows.push_back(&div(h.context(), mk(panel.ent(), static_cast<int>(i)),
                        ComponentConfig{}.with_label(kLabels[i])
                            .with_size({pixels(420), pixels(44)})
                            .with_alignment(TextAlignment::Left)
                            .with_custom_background(Color{38, 46, 66, 255}))
                        .ent());
  h.layout_only();

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  std::vector<float> origins;
  for (size_t i = 0; i < rows.size(); ++i) {
    const auto rect = rows[i]->get<UIComponent>().rect();
    auto origin = resolved_text_origin(*rows[i], fonts, h.context().theme,
                                       h.context().screen_height);
    CHECK(origin.has_value());
    if (!origin) continue;
    origins.push_back(origin->origin.x);
    printf("  %-44s rect %.1f,%.1f %.1fx%.1f text x %.2f font %.1f\n",
           kLabels[i].c_str(), rect.x, rect.y, rect.width, rect.height,
           origin->origin.x, origin->font_size);
    CHECK_APPROX(rect.x, rows[0]->get<UIComponent>().rect().x);
    CHECK_APPROX(rect.width, 420.f);
    CHECK(rows[i]->get<HasLabel>().alignment == TextAlignment::Left);
  }
  CHECK(origins.size() == kLabels.size());
  for (float x : origins) CHECK_APPROX(x, origins[0]);

  graphics::begin_frame();
  graphics::clear_background(Color{24, 27, 36, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (!shot) return;

  // The pixels, not just the origin maths: every label starts with the same
  // M, so the first bright column in each row is the rendered left edge.
  // Autofit may shrink the long row, hence a glyph-bearing tolerance rather
  // than exact equality.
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
    printf("  rendered left edge %d\n", edge);
    CHECK(edge < shot->width);
  }
  const auto [lo, hi] = std::minmax_element(edges.begin(), edges.end());
  CHECK(*hi - *lo <= 3);

  if (const char *path = std::getenv("AH_GAPS2_SHOT")) {
    raylib::Image img{const_cast<unsigned char *>(shot->pixels.data()),
                      shot->width, shot->height, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    CHECK(raylib::ExportImage(img, path));
  }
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
  for (size_t i = 0; i < kLabels.size(); ++i) {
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
  h.layout_only(true); // grid snap, as shipped apps run it

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  std::vector<float> origins;
  for (Entity *label : labels) {
    auto origin = resolved_text_origin(*label, fonts, h.context().theme,
                                       h.context().screen_height);
    CHECK(origin.has_value());
    if (origin) origins.push_back(origin->origin.x);
    CHECK_APPROX(label->get<UIComponent>().rect().x,
                 labels[0]->get<UIComponent>().rect().x);
  }
  for (float x : origins) CHECK_APPROX(x, origins[0]);

  // Batched is the renderer an app flips to; its left edge must be the same
  // column the immediate one drew, not a glyph bearing away.
  graphics::begin_frame();
  graphics::clear_background(Color{24, 27, 36, 255});
  RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (!shot) return;
  std::vector<int> edges;
  for (Entity *label : labels) {
    const auto r = label->get<UIComponent>().rect();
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
    printf("  batched row rect %.1f edge %d\n", r.x, edge);
  }
  const auto [lo, hi] = std::minmax_element(edges.begin(), edges.end());
  CHECK(*hi - *lo <= 3);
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
