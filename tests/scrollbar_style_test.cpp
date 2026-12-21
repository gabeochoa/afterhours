// Hanabi gap #639: a scrollbar's track and thumb were not configuration, and
// their geometry had one shape -- the track flush with the view's edge for
// its whole extent, the thumb the track's own thickness.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
HasScrollView scrolled(float offset = 0.f) {
  HasScrollView s;
  s.content_size = {800, 800};
  s.viewport_size = {200, 200};
  s.scroll_offset = {offset, offset};
  return s;
}
ScrollbarMetrics overlay_bar() {
  return ScrollbarMetrics{.thickness = 14, .min_thumb = 30,
                          .track_inset_begin = 44, .track_inset_end = 8,
                          .track_inset_edge = 3, .thumb_inset = 4};
}
} // namespace

TEST(the_default_bar_is_where_it_always_was) {
  auto s = scrolled();
  const auto g = scrollbar_geometry(s, {10, 20, 200, 200}, true, 6.f, 24.f);
  CHECK(g.visible);
  CHECK_APPROX(g.track.x, 204.f);
  CHECK_APPROX(g.track.y, 20.f);
  CHECK_APPROX(g.track.height, 200.f);
  CHECK_APPROX(g.thumb.width, 6.f);
  CHECK_APPROX(g.thumb.height, 50.f);
}

TEST(a_track_can_start_past_a_header) {
  const RectangleType view{10, 20, 200, 200};
  auto s = scrolled();
  auto g = scrollbar_geometry(s, view, true, overlay_bar());
  CHECK(g.visible);
  CHECK_APPROX(g.track.y, 64.f);          // 20 + the 44px header
  CHECK_APPROX(g.track.height, 148.f);    // and 8 short of the foot
  CHECK_APPROX(g.track.x, 193.f);         // 3 in from the edge, 14 wide
  CHECK_APPROX(g.thumb.x, 197.f);         // a 6px thumb in a 14px slot
  CHECK_APPROX(g.thumb.width, 6.f);
  CHECK_APPROX(g.thumb.height, 37.f);     // a quarter of the TRACK
  CHECK_APPROX(g.thumb.y, 64.f);
  // At the end of the content the thumb is at the end of the track, which is
  // the arithmetic a shortened track breaks if travel reads the view.
  s.scroll_offset.y = 600;
  g = scrollbar_geometry(s, view, true, overlay_bar());
  CHECK_APPROX(g.thumb.y + g.thumb.height, g.track.y + g.track.height);
  s.scroll_offset.y = 300;
  g = scrollbar_geometry(s, view, true, overlay_bar());
  CHECK_APPROX(g.thumb.y, 64.f + (148.f - 37.f) * 0.5f);
  // The same insets on the other axis, begin and end along the bar.
  s.scroll_offset.x = 600;
  g = scrollbar_geometry(s, view, false, overlay_bar());
  CHECK_APPROX(g.track.x, 54.f);
  CHECK_APPROX(g.track.width, 148.f);
  CHECK_APPROX(g.track.y, 203.f);
  CHECK_APPROX(g.thumb.height, 6.f);
  CHECK_APPROX(g.thumb.x + g.thumb.width, g.track.x + g.track.width);
  // A minimum thumb longer than a short track, and insets with no track left.
  auto m = overlay_bar();
  m.min_thumb = 400;
  CHECK_APPROX(scrollbar_geometry(s, view, true, m).thumb.height, 148.f);
  m = overlay_bar();
  m.track_inset_begin = 195;
  CHECK(!scrollbar_geometry(s, view, true, m).visible);
  m = overlay_bar();
  m.thumb_inset = 40; // past the middle of its own track
  CHECK(scrollbar_geometry(s, view, true, m).thumb.width >= 1.f);
}

namespace {
void rendered(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(200), pixels(200)})
                      .with_absolute_position(10, 20)
                      .with_skip_grid_snap(true)
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_scrollbar(ScrollbarStyle{
                          .thickness = pixels(14), .min_thumb = pixels(30),
                          .track_color = Color{20, 30, 40, 255},
                          .thumb_color = Color{231, 17, 53, 255},
                          .track_inset_begin = pixels(44),
                          .track_inset_end = pixels(8),
                          .track_inset_edge = pixels(3),
                          .thumb_inset = pixels(4)}));
  div(h.context(), mk(view.ent(), 0),
      ComponentConfig{}.with_size({pixels(200), pixels(800)}));
  h.layout_only();
  auto &scroll = view.ent().get<HasScrollView>();
  scroll.viewport_size = {200, 200};
  scroll.content_size = {200, 800};
  const auto &calls = batched ? h.render_batched() : h.render();
  int tracks = 0, thumbs = 0;
  for (const auto &call : calls) {
    if (call.color.r == 20 && call.color.g == 30) {
      ++tracks;
      CHECK_APPROX(call.rect.y, 64.f);
      CHECK_APPROX(call.rect.height, 148.f);
      CHECK_APPROX(call.rect.width, 14.f);
    }
    if (call.color.r == 231 && call.color.g == 17) {
      ++thumbs;
      CHECK_APPROX(call.rect.width, 6.f);
      CHECK_APPROX(call.rect.height, 37.f);
    }
  }
  CHECK(tracks == 1 && thumbs == 1);
}
} // namespace
TEST(a_stated_bar_renders_immediate) { rendered(false); }
TEST(a_stated_bar_renders_batched) { rendered(true); }

TEST(the_drag_inverts_the_track_it_drew) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size({pixels(200), pixels(200)})
                      .with_absolute_position(10, 20)
                      .with_skip_grid_snap(true)
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_scrollbar(ScrollbarStyle{
                          .thickness = pixels(14), .min_thumb = pixels(30),
                          .track_inset_begin = pixels(44),
                          .track_inset_end = pixels(8),
                          .track_inset_edge = pixels(3),
                          .thumb_inset = pixels(4)}));
  h.layout_only();
  auto &entity = view.ent();
  auto &cmp = entity.get<UIComponent>();
  auto &scroll = entity.get<HasScrollView>();
  scroll.viewport_size = {200, 200};
  scroll.content_size = {200, 800};
  HandleScrollbarDrag<ui_test::TestInputAction> drag;
  drag.context = &h.context();
  // A press in the header the track now starts below grabs nothing.
  h.context().mouse.pos = {200, 40};
  h.context().mouse.just_pressed = true;
  h.context().mouse.left_down = true;
  drag.for_each_with(entity, cmp, scroll, 0);
  CHECK(!scroll.dragging_scrollbar);
  // Grab the thumb where it is drawn and take it to the end of the track:
  // the content ends exactly, not an inset short of it.
  h.context().mouse.pos = {200, 64};
  drag.for_each_with(entity, cmp, scroll, 0);
  CHECK(scroll.dragging_scrollbar);
  h.context().mouse.just_pressed = false;
  h.context().mouse.pos = {200, 64 + 111};
  drag.for_each_with(entity, cmp, scroll, 0);
  CHECK_APPROX(scroll.scroll_offset.y, 600.f);
  // And halfway back is halfway.
  h.context().mouse.pos = {200, 64 + 55.5f};
  drag.for_each_with(entity, cmp, scroll, 0);
  CHECK_APPROX(scroll.scroll_offset.y, 300.f);
}

TEST(a_preset_states_it_and_a_rebuild_does_not_reset_it) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_scrollbar(ScrollbarStyle{
                          .thickness = pixels(9),
                          .thumb_color = Color{1, 2, 3, 255},
                          .show = false}));
  CHECK(!view.ent().get<HasScrollView>().show_scrollbar);
  CHECK_APPROX(view.ent().get<HasScrollView>().scrollbar_thickness.value, 9.f);
  // The same widget rebuilt with no opinion about the bar.
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}.with_overflow(Overflow::Scroll, Axis::Y));
  CHECK_APPROX(view.ent().get<HasScrollView>().scrollbar_thickness.value, 9.f);
  ComponentConfig merged = ComponentConfig{}.apply_overrides(
      ComponentConfig{}.with_scrollbar(
          ScrollbarStyle{.thickness = pixels(12)}));
  CHECK(merged.scrollbar_style &&
        merged.scrollbar_style->thickness.value == 12.f);
}

int main() { return ui_test::run_registered_tests("scrollbar style"); }
