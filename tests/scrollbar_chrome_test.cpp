// Wordproc FR11b: #703 let a preset state a scrollbar's shape, but the bar
// itself stayed two flat capsules -- no bevel on the thumb or track, and no
// arrow buttons at the ends for a classic preset to ask for.
#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
const Color kGray{192, 192, 192, 255};
const Color kTrack{223, 223, 223, 255};
const Color kDark{64, 64, 64, 255};

ScrollbarStyle classic(float thickness = 16.f) {
  return ScrollbarStyle{
      .thickness = pixels(thickness),
      .min_thumb = pixels(24),
      .track_color = kTrack,
      .thumb_color = kGray,
      .bevel = BevelBorder{Color{255, 255, 255, 255}, kDark, 2.f,
                           BevelStyle::Raised},
      .track_bevel = BevelBorder{Color{255, 255, 255, 255},
                                 Color{128, 128, 128, 255}, 1.f,
                                 BevelStyle::Sunken},
      .arrow_buttons = true,
      .arrow_step = pixels(40),
      .arrow_color = Color{7, 19, 31, 255}};
}

struct Built {
  Entity *view;
};

Built build(ImmTestHarness &h, ScrollbarStyle style, float offset = 100.f,
            bool both_axes = false) {
  h.begin_frame();
  auto cfg = ComponentConfig{}
                 .with_size({pixels(200), pixels(200)})
                 .with_absolute_position(10, 20)
                 .with_skip_grid_snap(true)
                 .with_custom_background(Color{90, 100, 110, 255})
                 .with_scrollbar(style);
  if (both_axes)
    cfg.with_overflow(Overflow::Scroll);
  else
    cfg.with_overflow(Overflow::Scroll, Axis::Y);
  auto view = div(h.context(), mk(h.root(), 0), cfg);
  div(h.context(), mk(view.ent(), 0),
      ComponentConfig{}.with_size({pixels(800), pixels(800)}));
  h.layout_only();
  auto &scroll = view.ent().get<HasScrollView>();
  scroll.viewport_size = {200, 200};
  scroll.content_size = {800, 800};
  scroll.scroll_offset = {offset, offset};
  scroll.scroll_target = scroll.scroll_offset;
  return {&view.ent()};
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

int count_color(Color c, const char *op = nullptr) {
  int n = 0;
  for (const auto &call : capture::calls())
    if (call.color.r == c.r && call.color.g == c.g && call.color.b == c.b &&
        call.color.a == c.a && (!op || call.op == op))
      ++n;
  return n;
}
} // namespace

TEST(buttons_shorten_the_one_track_everyone_reads) {
  HasScrollView s;
  s.content_size = {800, 800};
  s.viewport_size = {200, 200};
  ScrollbarMetrics m{.thickness = 16, .min_thumb = 24, .arrow_buttons = true};
  auto g = scrollbar_geometry(s, {10, 20, 200, 200}, true, m);
  CHECK(g.has_arrow_buttons());
  CHECK_APPROX(g.begin_button.y, 20.f);
  CHECK_APPROX(g.begin_button.height, 16.f);
  CHECK_APPROX(g.track.y, 36.f);
  CHECK_APPROX(g.track.height, 168.f);
  CHECK_APPROX(g.end_button.y, 204.f);
  CHECK_APPROX(g.thumb.height, 42.f); // a quarter of the shortened track
  s.scroll_offset.y = 600;
  g = scrollbar_geometry(s, {10, 20, 200, 200}, true, m);
  CHECK_APPROX(g.thumb.y + g.thumb.height, g.track.y + g.track.height);
  // Horizontal is the same arithmetic on the other axis.
  g = scrollbar_geometry(s, {10, 20, 200, 200}, false, m);
  CHECK_APPROX(g.begin_button.x, 10.f);
  CHECK_APPROX(g.track.x, 26.f);
  CHECK_APPROX(g.end_button.x, 194.f);
  // Too short for both buttons and a track: the buttons go, the bar stays.
  g = scrollbar_geometry(s, {10, 20, 200, 36}, true, m);
  CHECK(g.visible && !g.has_arrow_buttons());
  // Insets still apply outside the buttons.
  m.track_inset_begin = 44;
  g = scrollbar_geometry(s, {10, 20, 200, 200}, true, m);
  CHECK_APPROX(g.begin_button.y, 64.f);
  CHECK_APPROX(g.track.y, 80.f);
  // The wider hit target follows the insets and the buttons, and hover
  // widening the drawn bar moves neither the track nor the buttons.
  m.track_inset_edge = 4;
  m.hit_thickness = 24;
  m.arrow_length = 16;
  g = scrollbar_geometry(s, {10, 20, 200, 200}, true, m);
  CHECK_APPROX(g.track.x + g.track.width, 206.f);
  CHECK_APPROX(g.hit_track.x, 182.f);
  CHECK_APPROX(g.hit_track.y, g.track.y);
  CHECK_APPROX(g.hit_begin_button.y, 64.f);
  CHECK_APPROX(g.hit_begin_button.width, 24.f);
  const float track_y = g.track.y, track_h = g.track.height;
  m.thickness = 22; // what the renderer does on hover
  g = scrollbar_geometry(s, {10, 20, 200, 200}, true, m);
  CHECK_APPROX(g.track.y, track_y);
  CHECK_APPROX(g.track.height, track_h);
  CHECK_APPROX(g.begin_button.height, 16.f);
}

namespace {
void rendered(bool batched) {
  ImmTestHarness h;
  build(h, classic());
  render(h, batched);
  // Square track and thumb, no capsules; bevel light on the raised parts,
  // and 4 strips per arrow at 16px.
  // The batched buffer spells a square rect as a rounded one with no
  // roundness and the backend records both, so count the rectangles.
  CHECK(count_color(kTrack, "rectangle") >= 1);
  CHECK(count_color(kGray, "rectangle") >= 3); // thumb + two buttons
  CHECK(count_color(Color{255, 255, 255, 255}) >= 4);
  CHECK(count_color(Color{7, 19, 31, 255}, "rectangle") == 8);
}
} // namespace
TEST(classic_chrome_renders_immediate) { rendered(false); }
TEST(classic_chrome_renders_batched) { rendered(true); }

TEST(the_default_bar_is_still_two_capsules) {
  ImmTestHarness h;
  build(h, ScrollbarStyle{.track_color = kTrack, .thumb_color = kGray});
  render(h, false);
  CHECK(count_color(kTrack, "rectangle_rounded") == 1);
  CHECK(count_color(kGray, "rectangle_rounded") == 1);
  CHECK(count_color(kGray, "rectangle") == 0);
}

TEST(an_arrow_steps_repeats_pauses_and_clamps) {
  ImmTestHarness h;
  Entity &entity = *build(h, classic()).view;
  auto &cmp = entity.get<UIComponent>();
  auto &scroll = entity.get<HasScrollView>();
  HandleScrollbarDrag<ui_test::TestInputAction> drag;
  drag.context = &h.context();
  auto &mouse = h.context().mouse;
  // Press the end button where it is drawn: one stated step at once.
  mouse.pos = {202, 212};
  mouse.just_pressed = true;
  mouse.left_down = true;
  drag.for_each_with(entity, cmp, scroll, 0.f);
  CHECK_APPROX(scroll.scroll_offset.y, 140.f);
  CHECK_APPROX(scroll.scroll_target.y, 140.f);
  CHECK(scroll.scrollbar_arrow_held == 1);
  // An arrow step is scrolling, so a WhileActive classic bar shows for it.
  CHECK(scroll.activity.seconds_since_activity == 0.f);
  // Inside the initial delay nothing repeats; past it, 0.12s is two steps.
  mouse.just_pressed = false;
  drag.for_each_with(entity, cmp, scroll, 0.34f);
  CHECK_APPROX(scroll.scroll_offset.y, 140.f);
  drag.for_each_with(entity, cmp, scroll, 0.13f);
  CHECK_APPROX(scroll.scroll_offset.y, 220.f);
  // Dragging off pauses the repeat without surrendering the press.
  mouse.pos = {100, 100};
  drag.for_each_with(entity, cmp, scroll, 1.f);
  CHECK_APPROX(scroll.scroll_offset.y, 220.f);
  CHECK(scroll.scrollbar_arrow_held == 1);
  mouse.left_down = false;
  drag.for_each_with(entity, cmp, scroll, 0.f);
  CHECK(scroll.scrollbar_arrow_held == 0);
  // The begin arrow clamps at the top instead of going negative.
  scroll.scroll_offset.y = scroll.scroll_target.y = 10.f;
  mouse.pos = {202, 28};
  mouse.just_pressed = true;
  mouse.left_down = true;
  drag.for_each_with(entity, cmp, scroll, 0.f);
  CHECK_APPROX(scroll.scroll_offset.y, 0.f);
  mouse.left_down = false;
  mouse.just_pressed = false;
  drag.for_each_with(entity, cmp, scroll, 0.f);
  // The drag still inverts the shortened track exactly.
  mouse.pos = {202, 36};
  mouse.just_pressed = true;
  mouse.left_down = true;
  drag.for_each_with(entity, cmp, scroll, 0.f);
  CHECK(scroll.dragging_scrollbar);
  mouse.just_pressed = false;
  mouse.pos = {202, 36 + 126}; // full travel: 168 - 42
  drag.for_each_with(entity, cmp, scroll, 0.f);
  CHECK_APPROX(scroll.scroll_offset.y, 600.f);
}

TEST(a_horizontal_arrow_moves_its_own_axis) {
  ImmTestHarness h;
  Entity &entity = *build(h, classic(), 100.f, true).view;
  auto &scroll = entity.get<HasScrollView>();
  HandleScrollbarDrag<ui_test::TestInputAction> drag;
  drag.context = &h.context();
  h.context().mouse.pos = {202, 212}; // corner: vertical end wins
  h.context().mouse.just_pressed = true;
  h.context().mouse.left_down = true;
  // Move the vertical bar away by asking only for X through a fresh view is
  // not possible here, so press the horizontal begin button instead.
  h.context().mouse.pos = {18, 212};
  drag.for_each_with(entity, entity.get<UIComponent>(), scroll, 0.f);
  CHECK_APPROX(scroll.scroll_offset.x, 60.f);
  CHECK_APPROX(scroll.scroll_offset.y, 100.f);
}

TEST(render_a_classic_document_to_png) {
  ImmTestHarness h;
  h.begin_frame();
  auto screen = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(800), pixels(600)})
                        .with_custom_background(Color{0, 128, 128, 255}));
  div(h.context(), mk(screen.ent(), 1),
                    ComponentConfig{}
                        .with_size({pixels(720), pixels(520)})
                        .with_absolute_position(40, 40)
                        .with_skip_grid_snap(true)
                        .disable_rounded_corners()
                        .with_custom_background(kGray)
                        .with_bevel(BevelBorder{Color{255, 255, 255, 255},
                                                kDark, 2.f,
                                                BevelStyle::Raised}));
  div(h.context(), mk(screen.ent(), 10),
      ComponentConfig{}
          .with_size({pixels(700), pixels(34)})
          .with_absolute_position(50, 50)
          .with_skip_grid_snap(true)
                        .disable_rounded_corners()
          .with_custom_background(Color{0, 0, 128, 255})
          .with_label("  Document - Wordproc")
          .with_custom_text_color(Color{255, 255, 255, 255})
          .with_font_size(pixels(20)));
  div(h.context(), mk(screen.ent(), 11),
      ComponentConfig{}
          .with_size({pixels(700), pixels(28)})
          .with_absolute_position(50, 90)
          .with_skip_grid_snap(true)
                        .disable_rounded_corners()
          .with_label("  File    Edit    View    Insert    Format")
          .with_custom_text_color(Color{0, 0, 0, 255})
          .with_font_size(pixels(18)));
  auto doc = div(h.context(), mk(screen.ent(), 12),
                 ComponentConfig{}
                     .with_size({pixels(500), pixels(400)})
                     .with_absolute_position(56, 128)
                     .with_skip_grid_snap(true)
                        .disable_rounded_corners()
                     .with_custom_background(Color{255, 255, 255, 255})
                     .with_overflow(Overflow::Scroll)
                     .with_scrollbar(classic(22.f)));
  for (int i = 0; i < 30; ++i)
    div(h.context(), mk(doc.ent(), i),
        ComponentConfig{}
            .with_size({pixels(900), pixels(34)})
            .with_skip_grid_snap(true)
                        .disable_rounded_corners()
            .with_label("   The quick brown fox jumps over the lazy dog " +
                        std::to_string(i + 1) +
                        ", and the line keeps going past the edge.")
            .with_custom_text_color(Color{20, 20, 20, 255})
            .with_font_size(pixels(18)));
  // A smaller view with its end arrow held, so the pressed state is visible.
  div(h.context(), mk(screen.ent(), 13),
      ComponentConfig{}
          .with_size({pixels(160), pixels(28)})
          .with_absolute_position(582, 128)
          .with_skip_grid_snap(true)
                        .disable_rounded_corners()
          .with_label("Arrow held")
          .with_custom_text_color(Color{0, 0, 0, 255})
          .with_font_size(pixels(18)));
  auto small = div(h.context(), mk(screen.ent(), 14),
                   ComponentConfig{}
                       .with_size({pixels(160), pixels(300)})
                       .with_absolute_position(582, 164)
                       .with_skip_grid_snap(true)
                        .disable_rounded_corners()
                       .with_custom_background(Color{255, 255, 255, 255})
                       .with_overflow(Overflow::Scroll, Axis::Y)
                       .with_scrollbar(classic(22.f)));
  for (int i = 0; i < 20; ++i)
    div(h.context(), mk(small.ent(), i),
        ComponentConfig{}
            .with_size({pixels(140), pixels(30)})
            .with_skip_grid_snap(true)
                        .disable_rounded_corners()
            .with_label("  Row " + std::to_string(i + 1))
            .with_custom_text_color(Color{20, 20, 20, 255})
            .with_font_size(pixels(17)));
  h.layout_only();
  auto &ds = doc.ent().get<HasScrollView>();
  ds.viewport_size = {500, 400};
  ds.content_size = {900, 1020};
  ds.scroll_offset = ds.scroll_target = {120, 240};
  auto &ss = small.ent().get<HasScrollView>();
  ss.viewport_size = {160, 300};
  ss.content_size = {160, 600};
  ss.scroll_offset = ss.scroll_target = {0, 90};
  ss.scrollbar_arrow_held = 1;
  ss.scrollbar_arrow_vertical = true;
  // Pointer on the small view's end button: x 582+160-11, y 164+300-11.
  h.context().mouse.pos = {731, 453};
  render(h, false);
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::ofstream file("/tmp/wordproc-wp-fr11b-scrollbar-bevel.png",
                     std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size("/tmp/wordproc-wp-fr11b-scrollbar-bevel.png") > 1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("scrollbar chrome");
  graphics::shutdown();
  return result;
}
