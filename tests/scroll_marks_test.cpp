// Wordproc P11: a scrollbar painted track and thumb only, so search hits
// and errors had nowhere to live. Marks are stated in content pixels and
// the track -- including one shortened by FR11b's arrow buttons -- is the
// map they land on.
#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <filesystem>
#include <fstream>
#include <limits>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
const Color kHit{250, 200, 40, 255};
const Color kError{230, 50, 60, 255};

ComponentConfig view_config(ScrollbarStyle style, float w = 200,
                            float h = 200) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(10, 20)
      .with_skip_grid_snap(true)
      .disable_rounded_corners()
      .with_custom_background(Color{30, 34, 42, 255})
      .with_overflow(Overflow::Scroll, Axis::Y)
      .with_scrollbar(style);
}

void finish(Entity &e, float offset = 100) {
  auto &s = e.get<HasScrollView>();
  s.viewport_size = {200, 200};
  s.content_size = {200, 800};
  s.scroll_offset = s.scroll_target = {0, offset};
}

void render(ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  capture::enable();
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
}

std::vector<capture::DrawnCall> rects(Color c) {
  std::vector<capture::DrawnCall> out;
  for (auto &call : capture::calls())
    if (call.op == "rectangle" && call.color.r == c.r && call.color.g == c.g &&
        call.color.b == c.b)
      out.push_back(call);
  return out;
}
} // namespace

TEST(the_track_is_a_map_of_the_content) {
  HasScrollView s;
  s.content_size = {800, 800};
  s.viewport_size = {200, 200};
  const ScrollbarMetrics plain{.thickness = 14, .min_thumb = 24};
  const auto g = scrollbar_geometry(s, {10, 20, 200, 200}, true, plain);
  auto r = scroll_mark_rect({0, 0, kHit, Axis::Y}, s, true, g);
  CHECK(r && r->y == 20.f && r->height == 2.f); // the floor
  r = scroll_mark_rect({400, 80, kHit, Axis::Y}, s, true, g);
  CHECK(r.has_value());
  CHECK_APPROX(r->y, 120.f); // halfway down a 200px track
  CHECK_APPROX(r->height, 20.f);
  CHECK_APPROX(r->width, 14.f);
  r = scroll_mark_rect({800, 0, kHit, Axis::Y}, s, true, g);
  CHECK(r && r->y + r->height == 220.f);
  // Entirely past an end is dropped, never clamped into a mark that lies.
  CHECK(!scroll_mark_rect({900, 0, kHit, Axis::Y}, s, true, g));
  CHECK(!scroll_mark_rect({-50, 10, kHit, Axis::Y}, s, true, g));
  CHECK(!scroll_mark_rect(
      {std::numeric_limits<float>::quiet_NaN(), 0, kHit, Axis::Y}, s, true,
      g));
  CHECK(!scroll_mark_rect({400, 0, kHit, Axis::X}, s, true, g));
  // A minimum-size thumb does not bend the map.
  s.content_size.y = 100000;
  const auto huge = scrollbar_geometry(s, {10, 20, 200, 200}, true, plain);
  CHECK_APPROX(huge.thumb.height, 24.f);
  r = scroll_mark_rect({50000, 0, kHit, Axis::Y}, s, true, huge);
  CHECK(r.has_value());
  CHECK_APPROX(r->y, 120.f);
  // FR11b's buttons already shortened the track, so marks stay inside it.
  s.content_size.y = 800;
  const ScrollbarMetrics classic{.thickness = 16, .min_thumb = 24,
                                 .arrow_buttons = true};
  const auto cg = scrollbar_geometry(s, {10, 20, 200, 200}, true, classic);
  r = scroll_mark_rect({0, 0, kHit, Axis::Y}, s, true, cg);
  CHECK(r && r->y == cg.track.y);
  r = scroll_mark_rect({800, 0, kHit, Axis::Y}, s, true, cg);
  CHECK(r && r->y + r->height == cg.track.y + cg.track.height);
  // Horizontal, same story.
  const auto hg = scrollbar_geometry(s, {10, 20, 200, 200}, false, plain);
  r = scroll_mark_rect({400, 80, kHit, Axis::X}, s, false, hg);
  CHECK(r.has_value());
  CHECK_APPROX(r->x, 110.f);
  CHECK_APPROX(r->width, 20.f);
}

namespace {
void rendered(bool batched, bool classic) {
  ImmTestHarness h;
  h.begin_frame();
  ScrollbarStyle style{.thickness = pixels(16),
                       .track_color = Color{50, 55, 65, 255},
                       .thumb_color = Color{120, 128, 140, 255}};
  if (classic) {
    style.arrow_buttons = true;
    style.bevel = BevelBorder{Color{255, 255, 255, 255},
                              Color{40, 40, 40, 255}, 2.f,
                              BevelStyle::Raised};
  }
  auto view = div(h.context(), mk(h.root(), 0),
                  view_config(style).with_scroll_marks({
                      {80, 16, kHit, Axis::Y},
                      {400, 80, kHit, Axis::Y},
                      {400, 16, kError, Axis::Y}, // later wins the overlap
                      {760, 16, kError, Axis::Y},
                      {400, 16, kHit, Axis::X}, // wrong axis, not painted
                  }));
  div(h.context(), mk(view.ent(), 0),
      ComponentConfig{}.with_size({pixels(200), pixels(800)}));
  h.layout_only();
  finish(view.ent());
  render(h, batched);
  CHECK(rects(kHit).size() == 2);
  CHECK(rects(kError).size() == 2);
  // The error at 400 paints after the hit it sits on.
  int hit_at = -1, error_at = -1, i = 0;
  for (auto &c : capture::calls()) {
    if (c.op == "rectangle" && c.color.r == kHit.r && c.rect.height > 10)
      hit_at = i;
    if (c.op == "rectangle" && c.color.r == kError.r && error_at < 0)
      error_at = i;
    ++i;
  }
  CHECK(hit_at >= 0 && error_at > hit_at);
}
} // namespace
TEST(marks_render_immediate) { rendered(false, false); }
TEST(marks_render_batched) { rendered(true, false); }
TEST(marks_ride_classic_chrome_in_both) {
  rendered(false, true);
  rendered(true, true);
}

TEST(stating_marks_replaces_and_silence_keeps) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root(), 0),
                  view_config({}).with_scroll_marks({{10, 0, kHit, Axis::Y}}));
  CHECK(view.ent().get<HasScrollView>().scroll_marks.size() == 1);
  // The harness hands out a fresh entity per frame, so drive the apply
  // step a rebuild runs, on the entity that already has marks.
  imm::detail::apply_visuals(h.context(), view.ent(), view_config({}));
  CHECK(view.ent().get<HasScrollView>().scroll_marks.size() == 1);
  imm::detail::apply_visuals(h.context(), view.ent(),
                        view_config({}).with_scroll_marks({}));
  CHECK(view.ent().get<HasScrollView>().scroll_marks.empty());
  ComponentConfig merged = ComponentConfig{}.apply_overrides(
      ComponentConfig{}.with_scroll_marks({{5, 0, kError, Axis::Y}}));
  CHECK(merged.scroll_marks && merged.scroll_marks->size() == 1);
}

TEST(render_search_and_errors_to_png) {
  ImmTestHarness h;
  h.begin_frame();
  auto screen = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(800), pixels(600)})
                        .with_custom_background(Color{18, 20, 26, 255}));
  div(h.context(), mk(screen.ent(), 1),
      ComponentConfig{}
          .with_size({pixels(520), pixels(36)})
          .with_absolute_position(36, 30)
          .with_skip_grid_snap(true)
          .disable_rounded_corners()
          .with_label("notes.md      7 matches      3 errors")
          .with_custom_text_color(Color{225, 230, 240, 255})
          .with_font_size(pixels(20)));
  const std::vector<int> hits{2, 5, 9, 14, 19, 24, 28};
  const std::vector<int> errors{7, 16, 26};
  std::vector<ScrollMark> marks;
  for (int line : hits)
    marks.push_back({line * 34.f, 34, kHit, Axis::Y});
  for (int line : errors)
    marks.push_back({line * 34.f, 34, kError, Axis::Y});
  marks.push_back({11 * 34.f, 34, Color{80, 170, 255, 255}, Axis::Y});
  auto doc = div(h.context(), mk(screen.ent(), 2),
                 ComponentConfig{}
                     .with_size({pixels(520), pixels(470)})
                     .with_absolute_position(36, 78)
                     .with_skip_grid_snap(true)
                     .disable_rounded_corners()
                     .with_custom_background(Color{28, 31, 40, 255})
                     .with_overflow(Overflow::Scroll, Axis::Y)
                     .with_scrollbar(ScrollbarStyle{
                         .thickness = pixels(18),
                         .track_color = Color{42, 46, 58, 255},
                         .thumb_color = Color{105, 112, 130, 255}})
                     .with_scroll_marks(marks));
  for (int i = 0; i < 32; ++i) {
    const bool hit = std::find(hits.begin(), hits.end(), i) != hits.end();
    const bool err = std::find(errors.begin(), errors.end(), i) != errors.end();
    div(h.context(), mk(doc.ent(), i),
        ComponentConfig{}
            .with_size({pixels(500), pixels(34)})
            .with_skip_grid_snap(true)
            .disable_rounded_corners()
            .with_label(std::to_string(i + 1) +
                        (err ? "   this sentence has a misspeling in it"
                         : hit ? "   the harbor lights came on early"
                               : "   a quiet line of the document"))
            .with_custom_text_color(err ? Color{255, 150, 150, 255}
                                    : hit ? Color{255, 224, 130, 255}
                                          : Color{190, 196, 210, 255})
            .with_font_size(pixels(18)));
  }
  // Legend, then the same marks on classic chrome.
  const std::vector<std::pair<Color, const char *>> legend{
      {kHit, "search match"}, {kError, "spelling error"},
      {Color{80, 170, 255, 255}, "bookmark"}};
  for (size_t i = 0; i < legend.size(); ++i) {
    div(h.context(), mk(screen.ent(), 10 + (int)i * 2),
        ComponentConfig{}
            .with_size({pixels(26), pixels(8)})
            .with_absolute_position(592, 92 + (float)i * 38)
            .with_skip_grid_snap(true)
            .disable_rounded_corners()
            .with_custom_background(legend[i].first));
    div(h.context(), mk(screen.ent(), 11 + (int)i * 2),
        ComponentConfig{}
            .with_size({pixels(170), pixels(28)})
            .with_absolute_position(630, 82 + (float)i * 38)
            .with_skip_grid_snap(true)
            .with_label(legend[i].second)
            .with_custom_text_color(Color{220, 225, 235, 255})
            .with_font_size(pixels(18)));
  }
  div(h.context(), mk(screen.ent(), 20),
      ComponentConfig{}
          .with_size({pixels(180), pixels(30)})
          .with_absolute_position(592, 220)
          .with_skip_grid_snap(true)
          .with_label("On classic chrome")
          .with_custom_text_color(Color{220, 225, 235, 255})
          .with_font_size(pixels(18)));
  auto small = div(h.context(), mk(screen.ent(), 21),
                   ComponentConfig{}
                       .with_size({pixels(180), pixels(300)})
                       .with_absolute_position(592, 258)
                       .with_skip_grid_snap(true)
                       .disable_rounded_corners()
                       .with_custom_background(Color{245, 245, 245, 255})
                       .with_overflow(Overflow::Scroll, Axis::Y)
                       .with_scrollbar(ScrollbarStyle{
                           .thickness = pixels(22),
                           .track_color = Color{223, 223, 223, 255},
                           .thumb_color = Color{192, 192, 192, 255},
                           .bevel = BevelBorder{Color{255, 255, 255, 255},
                                                Color{64, 64, 64, 255}, 2.f,
                                                BevelStyle::Raised},
                           .arrow_buttons = true,
                           .arrow_color = Color{20, 20, 20, 255}})
                       .with_scroll_marks(marks));
  for (int i = 0; i < 32; ++i)
    div(h.context(), mk(small.ent(), i),
        ComponentConfig{}
            .with_size({pixels(160), pixels(34)})
            .with_skip_grid_snap(true)
            .with_label("  Line " + std::to_string(i + 1))
            .with_custom_text_color(Color{25, 25, 25, 255})
            .with_font_size(pixels(17)));
  h.layout_only();
  auto &ds = doc.ent().get<HasScrollView>();
  ds.viewport_size = {520, 470};
  ds.content_size = {520, 32 * 34};
  ds.scroll_offset = ds.scroll_target = {0, 200};
  auto &ss = small.ent().get<HasScrollView>();
  ss.viewport_size = {180, 300};
  ss.content_size = {180, 32 * 34};
  ss.scroll_offset = ss.scroll_target = {0, 200};
  render(h, false);
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::ofstream file("/tmp/wordproc-wp-p11-scroll-marks.png", std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size("/tmp/wordproc-wp-p11-scroll-marks.png") > 1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("scroll marks");
  graphics::shutdown();
  return result;
}
