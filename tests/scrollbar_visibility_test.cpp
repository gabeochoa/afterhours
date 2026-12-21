// ScrollbarVisibility::WhileActive: macOS overlay scrollers, instead of an
// app driving show_scrollbar from its own hover test every frame.
//
// The clock advances by dt, so these cases walk the whole timeline exactly
// rather than sleeping. The renderer cases go through both render paths,
// because "the bar fades" is only true if the alpha reaches the colours
// someone actually paints.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

constexpr float kHold = 0.8f;
constexpr float kFade = 0.35f;

Theme theme() {
  Theme t;
  t.scrollbar_hold_seconds = kHold;
  t.scrollbar_fade_seconds = kFade;
  return t;
}

HasScrollView view(ScrollbarVisibility visibility) {
  HasScrollView sv;
  sv.set_scrollbar_visibility(visibility);
  sv.viewport_size = {200.f, 100.f};
  sv.content_size = {200.f, 600.f};
  return sv;
}

bool near(float a, float b) { return std::fabs(a - b) < 0.001f; }

void advance(HasScrollView &sv, float seconds) {
  // One call per frame's worth, the way the input system does it, so a
  // smoothing glide gets the same number of steps a real app would give it.
  constexpr float kFrame = 1.f / 120.f;
  float left = seconds;
  while (left > 0.f) {
    const float dt = std::min(kFrame, left);
    sv.ease_scroll(dt);
    left -= dt;
  }
}

const ColorType kThumb{231, 17, 53, 255};
const ColorType kTrack{11, 199, 90, 255};

std::vector<DrawCall> bars(const std::vector<DrawCall> &calls, ColorType base) {
  std::vector<DrawCall> out;
  for (const auto &call : calls)
    if (call.color.r == base.r && call.color.g == base.g &&
        call.color.b == base.b)
      out.push_back(call);
  return out;
}

struct Scene {
  ImmTestHarness h;
  EntityID view_id = -1;
  EntityID child_id = -1;

  Entity &view_ent() { return UICollectionHolder::getEntityForID(view_id).asE(); }
  HasScrollView &scroll() { return view_ent().get<HasScrollView>(); }
  UIComponent &child() {
    return UICollectionHolder::getEntityForID(child_id).asE().get<UIComponent>();
  }

  // Built fresh each frame, the way an app does it. The entities are reused,
  // so the activity clock has to survive a rebuild for any of this to work.
  void build(ScrollbarVisibility visibility, bool gutter = false,
             bool horizontal = false) {
    h.begin_frame();
    h.context().theme = theme();
    ComponentConfig config = ComponentConfig{}
        .with_size({pixels(200), pixels(100)})
        .with_absolute_position(20, 20)
        .with_scrollbar_visibility(visibility)
        .with_scrollbar_gutter(gutter)
        .with_custom_background(ColorType{30, 34, 44, 255})
        .with_debug_name("list");
    if (horizontal)
      config.with_overflow(Overflow::Scroll);
    else
      config.with_overflow(Overflow::Scroll, Axis::Y);
    auto list = div(h.context(), mk(h.root(), 0), config);
    view_id = list.ent().id;
    auto &sv = list.ent().get<HasScrollView>();
    sv.scrollbar_thumb_color = kThumb;
    sv.scrollbar_track_color = kTrack;
    sv.scrollbar_thickness = pixels(10.f);
    auto rows = div(h.context(), mk(list.ent(), 0),
                    ComponentConfig{}
                        .with_size({horizontal ? pixels(700) : percent(1.f),
                                    pixels(600)})
                        .with_custom_background(ColorType{50, 58, 74, 255}));
    child_id = rows.ent().id;
  }

  // Layout, then the systems a real frame runs between layout and render,
  // then the renderer. Pointer and wheel come from the caller.
  std::vector<DrawCall> frame(bool batched, float dt,
                              Vector2Type pointer = {-100.f, -100.f}) {
    h.layout_only();
    h.context().mouse.pos = pointer;
    HandleScrollbarDrag<TestInputAction> drag;
    drag.context = &h.context();
    drag.for_each_with(view_ent(), view_ent().get<UIComponent>(), scroll(), dt);
    HandleScrollInput<TestInputAction> input;
    input.context = &h.context();
    input.for_each_with(view_ent(), view_ent().get<UIComponent>(), scroll(), dt);
    return batched ? h.render_batched() : h.render();
  }
};

} // namespace

TEST(the_bool_keeps_its_old_meaning) {
  HasScrollView sv;
  CHECK(sv.show_scrollbar);
  CHECK(sv.scrollbar_visibility() == ScrollbarVisibility::Always);

  sv.show_scrollbar = false;
  CHECK(sv.scrollbar_visibility() == ScrollbarVisibility::Never);
  CHECK(near(scrollbar_alpha(sv, theme()), 0.f));

  // An app still driving the bool from a hover test gets exactly what it got
  // before, even if something else set a timing.
  sv.set_scrollbar_visibility(ScrollbarVisibility::WhileActive);
  CHECK(sv.show_scrollbar);
  sv.show_scrollbar = false;
  CHECK(sv.scrollbar_visibility() == ScrollbarVisibility::Never);
  sv.show_scrollbar = true;
  CHECK(sv.scrollbar_visibility() == ScrollbarVisibility::WhileActive);

  sv.set_scrollbar_visibility(ScrollbarVisibility::Never);
  CHECK(!sv.show_scrollbar);
  // Turning it back on with the bool gives the old bar, not a surprise.
  sv.show_scrollbar = true;
  CHECK(sv.scrollbar_visibility() == ScrollbarVisibility::Always);
  CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
}

TEST(always_and_never_ignore_the_clock) {
  for (auto visibility : {ScrollbarVisibility::Always,
                          ScrollbarVisibility::Never}) {
    HasScrollView sv = view(visibility);
    const float expected = visibility == ScrollbarVisibility::Always ? 1.f : 0.f;
    CHECK(near(scrollbar_alpha(sv, theme()), expected));
    sv.scroll_to({0.f, 200.f});
    advance(sv, 0.1f);
    CHECK(near(scrollbar_alpha(sv, theme()), expected));
    advance(sv, 30.f);
    CHECK(near(scrollbar_alpha(sv, theme()), expected));
    sv.activity.pointer_over = true;
    CHECK(near(scrollbar_alpha(sv, theme()), expected));
    sv.dragging_scrollbar = true;
    CHECK(near(scrollbar_alpha(sv, theme()), expected));
  }
  // Never has no geometry either, so nothing grabs a press on its behalf.
  HasScrollView off = view(ScrollbarVisibility::Never);
  CHECK(!scrollbar_geometry(off, {0, 0, 200, 100}, true, 10.f, 24.f).visible);
  // WhileActive does, even at rest: the drag needs to know where the track
  // is, and the gutter reserved that space regardless.
  HasScrollView resting = view(ScrollbarVisibility::WhileActive);
  const auto g = scrollbar_geometry(resting, {0, 0, 200, 100}, true, 10.f, 24.f);
  CHECK(g.visible);
  CHECK_APPROX(g.track.x, 190.f);
}

TEST(the_bar_appears_holds_fades_and_leaves) {
  HasScrollView sv = view(ScrollbarVisibility::WhileActive);
  // At rest is the state a screenshot is taken in, and it's where a new view
  // starts rather than flashing a bar on its first frame.
  CHECK(near(scrollbar_alpha(sv, theme()), 0.f));
  CHECK(!sv.activity.ever_active());

  sv.scroll_to({0.f, 200.f});
  advance(sv, 1.f / 60.f);
  // Immediate, not faded in: a bar that eased in would lag the scroll it's
  // reporting.
  CHECK(near(scrollbar_alpha(sv, theme()), 1.f));

  advance(sv, kHold * 0.5f);
  CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
  advance(sv, kHold * 0.4f);
  CHECK(near(scrollbar_alpha(sv, theme()), 1.f));

  // Past the hold it leaves gradually, and the alpha follows the clock
  // rather than a curve nobody can predict.
  HasScrollView fading = view(ScrollbarVisibility::WhileActive);
  fading.scroll_to({0.f, 200.f});
  advance(fading, kHold + kFade * 0.5f);
  const float halfway = scrollbar_alpha(fading, theme());
  CHECK(halfway > 0.4f && halfway < 0.6f);
  advance(fading, kFade * 0.25f);
  const float later = scrollbar_alpha(fading, theme());
  CHECK(later > 0.f && later < halfway);
  advance(fading, kFade);
  CHECK(near(scrollbar_alpha(fading, theme()), 0.f));
  advance(fading, 60.f);
  CHECK(near(scrollbar_alpha(fading, theme()), 0.f));

  // Scrolling again mid-fade brings it straight back, and restarts the hold
  // rather than resuming where the fade left off.
  HasScrollView again = view(ScrollbarVisibility::WhileActive);
  again.scroll_to({0.f, 200.f});
  advance(again, kHold + kFade * 0.8f);
  CHECK(scrollbar_alpha(again, theme()) < 0.3f);
  again.scroll_to({0.f, 300.f});
  advance(again, 1.f / 60.f);
  CHECK(near(scrollbar_alpha(again, theme()), 1.f));
  advance(again, kHold * 0.9f);
  CHECK(near(scrollbar_alpha(again, theme()), 1.f));
}

TEST(every_kind_of_scrolling_counts) {
  {
    // A caller assigning scroll_offset, which is how the command picker and
    // the terminal reveal a row. No system sees that write.
    HasScrollView sv = view(ScrollbarVisibility::WhileActive);
    sv.scroll_offset.y = 180.f;
    advance(sv, 1.f / 60.f);
    CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
  }
  {
    // The ends, and scroll_to.
    HasScrollView sv = view(ScrollbarVisibility::WhileActive);
    sv.scroll_to_bottom();
    advance(sv, 1.f / 60.f);
    CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
    advance(sv, kHold + kFade + 1.f);
    CHECK(near(scrollbar_alpha(sv, theme()), 0.f));
    sv.scroll_to_top();
    advance(sv, 1.f / 60.f);
    CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
  }
  {
    // A target the wheel wrote, with smoothing: the bar has to stay for as
    // long as the list is travelling. This is the flick whose momentum
    // carries on after the pointer leaves, and the hover workaround left it
    // with no bar at all.
    HasScrollView sv = view(ScrollbarVisibility::WhileActive);
    sv.scroll_smoothing = 0.05f;
    sv.scroll_target.y = 500.f;
    float elapsed = 0.f;
    while (sv.scroll_offset.y != sv.scroll_target.y && elapsed < 20.f) {
      sv.ease_scroll(1.f / 60.f);
      elapsed += 1.f / 60.f;
      if (sv.scroll_offset.y != sv.scroll_target.y)
        CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
    }
    CHECK(elapsed > kHold + kFade); // it really did outlast the fade
    CHECK(near(sv.scroll_offset.y, 500.f));
    advance(sv, kHold + kFade + 0.1f);
    CHECK(near(scrollbar_alpha(sv, theme()), 0.f));
  }
  {
    // Horizontal is the same clock, and one bar's activity shows both.
    HasScrollView sv = view(ScrollbarVisibility::WhileActive);
    sv.horizontal_enabled = true;
    sv.content_size = {900.f, 600.f};
    sv.scroll_offset.x = 120.f;
    advance(sv, 1.f / 60.f);
    CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
  }
  {
    // Things that aren't scrolling. Clamping moves a view nobody touched
    // when its content shrinks, and anchoring moves it to hold the reader's
    // place; a bar appearing for either would be noise.
    HasScrollView sv = view(ScrollbarVisibility::WhileActive);
    sv.scroll_offset.y = sv.scroll_target.y = sv.last_eased_offset.y = 500.f;
    sv.content_size = {200.f, 300.f};
    sv.clamp_scroll();
    CHECK_APPROX(sv.scroll_offset.y, 200.f);
    advance(sv, 1.f / 60.f);
    CHECK(near(scrollbar_alpha(sv, theme()), 0.f));

    HasScrollView anchored = view(ScrollbarVisibility::WhileActive);
    anchored.scroll_offset.y += 80.f;
    anchored.scroll_target.y += 80.f;
    anchored.last_eased_offset = anchored.scroll_offset;
    advance(anchored, 1.f / 60.f);
    CHECK(near(scrollbar_alpha(anchored, theme()), 0.f));

    // A scroll_to where the view already is.
    HasScrollView same = view(ScrollbarVisibility::WhileActive);
    same.scroll_to({0.f, 0.f});
    advance(same, 1.f / 60.f);
    CHECK(near(scrollbar_alpha(same, theme()), 0.f));
  }
}

TEST(instant_motion_keeps_the_hold_and_drops_the_fade) {
  HasScrollView sv = view(ScrollbarVisibility::WhileActive);
  sv.scroll_smoothing = 0.05f;
  sv.scroll_target.y = 400.f;
  motion::set_instant(true);
  advance(sv, 1.f / 60.f);
  // The glide snapped, as it always has, and the bar is there.
  CHECK_APPROX(sv.scroll_offset.y, 400.f);
  CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
  advance(sv, kHold * 0.9f);
  // The hold isn't motion. Someone who asked for less animation still needs
  // time to read where they landed.
  CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
  advance(sv, kHold * 0.2f);
  // Gone, with no values in between.
  CHECK(near(scrollbar_alpha(sv, theme()), 0.f));
  motion::set_instant(false);

  // The same elapsed time without instant motion is mid-fade, so the case
  // above isn't passing by accident.
  HasScrollView fading = view(ScrollbarVisibility::WhileActive);
  fading.scroll_to({0.f, 400.f});
  advance(fading, kHold + 0.05f);
  const float alpha = scrollbar_alpha(fading, theme());
  CHECK(alpha > 0.f && alpha < 1.f);

  // A theme can ask for the same thing on its own, and odd values don't
  // produce odd alphas.
  Theme abrupt = theme();
  abrupt.scrollbar_fade_seconds = 0.f;
  CHECK(near(scrollbar_alpha(fading, abrupt), 0.f));
  Theme negative = theme();
  negative.scrollbar_hold_seconds = -5.f;
  negative.scrollbar_fade_seconds = -5.f;
  CHECK(near(scrollbar_alpha(fading, negative), 0.f));
  HasScrollView broken = view(ScrollbarVisibility::WhileActive);
  broken.activity.seconds_since_activity =
      std::numeric_limits<float>::quiet_NaN();
  CHECK(near(scrollbar_alpha(broken, theme()), 0.f));
}

TEST(hover_and_a_held_thumb_show_the_bar) {
  HasScrollView sv = view(ScrollbarVisibility::WhileActive);
  CHECK(near(scrollbar_alpha(sv, theme()), 0.f));
  sv.activity.pointer_over = true;
  CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
  sv.activity.pointer_over = false;
  CHECK(near(scrollbar_alpha(sv, theme()), 0.f));
  sv.dragging_scrollbar = true;
  CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
  sv.dragging_scrollbar = false;
  CHECK(near(scrollbar_alpha(sv, theme()), 0.f));
}

namespace {

void check_rendered_alpha(bool batched) {
  Scene s;
  // Resting: no draws at all, not transparent ones.
  s.build(ScrollbarVisibility::WhileActive);
  auto calls = s.frame(batched, 1.f / 60.f);
  CHECK(bars(calls, kThumb).empty());
  CHECK(bars(calls, kTrack).empty());

  // Scrolled programmatically, pointer nowhere near it.
  s.build(ScrollbarVisibility::WhileActive);
  s.scroll().scroll_to({0.f, 200.f});
  calls = s.frame(batched, 1.f / 60.f);
  auto thumbs = bars(calls, kThumb);
  CHECK(thumbs.size() == size_t{1});
  CHECK(bars(calls, kTrack).size() == size_t{1});
  if (thumbs.size() == 1) {
    CHECK(thumbs[0].color.a == 255);
    CHECK_APPROX(thumbs[0].rect.x, 210.f);
  }

  // Mid-fade, the alpha is in the painted colour and the track matches it.
  s.build(ScrollbarVisibility::WhileActive);
  s.scroll().activity.seconds_since_activity = kHold + kFade * 0.5f;
  calls = s.frame(batched, 0.f);
  thumbs = bars(calls, kThumb);
  const auto tracks = bars(calls, kTrack);
  CHECK(thumbs.size() == size_t{1} && tracks.size() == size_t{1});
  if (thumbs.size() == 1 && tracks.size() == 1) {
    CHECK(thumbs[0].color.a > 100 && thumbs[0].color.a < 155);
    CHECK(thumbs[0].color.a == tracks[0].color.a);
  }

  // Gone again.
  s.build(ScrollbarVisibility::WhileActive);
  calls = s.frame(batched, kFade);
  CHECK(bars(calls, kThumb).empty());

  // Hover alone brings it back, through the real hit test.
  s.build(ScrollbarVisibility::WhileActive);
  calls = s.frame(batched, 1.f / 60.f, {60.f, 60.f});
  CHECK(s.scroll().activity.pointer_over);
  thumbs = bars(calls, kThumb);
  CHECK(thumbs.size() == size_t{1});
  if (thumbs.size() == 1)
    CHECK(thumbs[0].color.a == 255);

  // And leaving lets it go, rather than holding it open.
  s.build(ScrollbarVisibility::WhileActive);
  calls = s.frame(batched, 1.f / 60.f, {500.f, 500.f});
  CHECK(!s.scroll().activity.pointer_over);
  CHECK(bars(calls, kThumb).empty());
}

void check_always_never_and_both_axes(bool batched) {
  for (auto visibility : {ScrollbarVisibility::Always,
                          ScrollbarVisibility::Never}) {
    Scene s;
    s.build(visibility);
    const auto calls = s.frame(batched, 1.f / 60.f);
    const size_t expected = visibility == ScrollbarVisibility::Always ? 1 : 0;
    CHECK(bars(calls, kThumb).size() == expected);
    if (expected == 1)
      CHECK(bars(calls, kThumb)[0].color.a == 255);
    // Scrolled and long past any fade, still the same.
    s.build(visibility);
    s.scroll().scroll_to({0.f, 200.f});
    CHECK(bars(s.frame(batched, 30.f), kThumb).size() == expected);
  }
  {
    // Both axes share one clock: scrolling sideways shows the vertical bar
    // too, which is what a person expects from one view.
    Scene s;
    s.build(ScrollbarVisibility::WhileActive, false, true);
    CHECK(bars(s.frame(batched, 1.f / 60.f), kThumb).empty());
    s.build(ScrollbarVisibility::WhileActive, false, true);
    s.scroll().scroll_offset.x = 150.f;
    const auto thumbs = bars(s.frame(batched, 1.f / 60.f), kThumb);
    CHECK(thumbs.size() == size_t{2});
    if (thumbs.size() == 2) {
      CHECK(thumbs[0].color.a == thumbs[1].color.a);
      // One tall and thin, one wide and short.
      CHECK(thumbs[0].rect.height > thumbs[0].rect.width);
      CHECK(thumbs[1].rect.width > thumbs[1].rect.height);
    }
  }
}

void check_no_reflow(bool batched) {
  // The point of the gutter. A bar that comes and goes must not move the
  // content it's reporting on, or a list would jitter sideways every time
  // someone scrolled it.
  Scene s;
  std::vector<RectangleType> rects;
  std::vector<size_t> painted;
  const auto snapshot = [&](const std::vector<DrawCall> &calls) {
    rects.push_back(s.child().rect());
    painted.push_back(bars(calls, kThumb).size());
  };

  s.build(ScrollbarVisibility::WhileActive, true);
  snapshot(s.frame(batched, 1.f / 60.f));
  s.build(ScrollbarVisibility::WhileActive, true);
  s.scroll().scroll_to({0.f, 200.f});
  snapshot(s.frame(batched, 1.f / 60.f));
  s.build(ScrollbarVisibility::WhileActive, true);
  s.scroll().activity.seconds_since_activity = kHold + kFade * 0.5f;
  snapshot(s.frame(batched, 0.f));
  s.build(ScrollbarVisibility::WhileActive, true);
  snapshot(s.frame(batched, kFade + 1.f));
  s.build(ScrollbarVisibility::WhileActive, true);
  snapshot(s.frame(batched, 1.f / 60.f, {60.f, 60.f}));

  CHECK(painted == std::vector<size_t>({0, 1, 1, 0, 1}));
  for (const auto &rect : rects) {
    CHECK_APPROX(rect.x, rects[0].x);
    CHECK_APPROX(rect.width, rects[0].width);
    CHECK_APPROX(rect.height, rects[0].height);
  }
  // And the width really is the gutter-shortened one, so this isn't passing
  // because the gutter quietly stopped applying.
  CHECK_APPROX(rects[0].width, 190.f);

  // Without a gutter the bar overlays, which is still allowed, and the
  // content doesn't move then either.
  Scene overlay;
  overlay.build(ScrollbarVisibility::WhileActive, false);
  overlay.frame(batched, 1.f / 60.f);
  const float resting_w = overlay.child().rect().width;
  overlay.build(ScrollbarVisibility::WhileActive, false);
  overlay.scroll().scroll_to({0.f, 200.f});
  overlay.frame(batched, 1.f / 60.f);
  CHECK_APPROX(overlay.child().rect().width, resting_w);
  CHECK_APPROX(resting_w, 200.f);
}

} // namespace

TEST(immediate_rendered_alpha) { check_rendered_alpha(false); }
TEST(batched_rendered_alpha) { check_rendered_alpha(true); }
TEST(immediate_always_never_and_both_axes) {
  check_always_never_and_both_axes(false);
}
TEST(batched_always_never_and_both_axes) {
  check_always_never_and_both_axes(true);
}
TEST(immediate_no_reflow_as_the_bar_fades) { check_no_reflow(false); }
TEST(batched_no_reflow_as_the_bar_fades) { check_no_reflow(true); }

TEST(a_resting_track_still_takes_the_press) {
  // The deliberate choice, so it's pinned. Hover shows the bar, so anyone who
  // can press near the edge has had a frame of seeing it; a pointer that
  // teleports is the only way to press a bar that isn't painted, and taking
  // that press beats letting it fall through to the row underneath.
  Scene s;
  s.build(ScrollbarVisibility::WhileActive);
  s.h.layout_only();
  auto &scroll = s.scroll();
  scroll.content_size = {200.f, 600.f};
  scroll.viewport_size = {200.f, 100.f};
  CHECK(near(scrollbar_alpha(scroll, theme()), 0.f));
  const auto g = scrollbar_geometry(scroll, s.view_ent().get<UIComponent>().rect(),
                                    true, 10.f, 24.f);
  CHECK(g.visible);
  s.h.context().mouse.pos = {g.thumb.x + g.thumb.width / 2.f,
                             g.thumb.y + g.thumb.height / 2.f};
  s.h.context().mouse.just_pressed = true;
  s.h.context().mouse.left_down = true;
  HandleScrollbarDrag<TestInputAction> drag;
  drag.context = &s.h.context();
  drag.for_each_with(s.view_ent(), s.view_ent().get<UIComponent>(), scroll, 0.f);
  CHECK(scroll.dragging_scrollbar);
  // Grabbing it shows it, and holding it still keeps it there.
  CHECK(near(scrollbar_alpha(scroll, theme()), 1.f));
  advance(scroll, kHold + kFade + 5.f);
  CHECK(near(scrollbar_alpha(scroll, theme()), 1.f));

  // The hold runs from the release, not from the last movement.
  s.h.context().mouse.just_pressed = false;
  s.h.context().mouse.left_down = false;
  drag.for_each_with(s.view_ent(), s.view_ent().get<UIComponent>(), scroll, 0.f);
  CHECK(!scroll.dragging_scrollbar);
  CHECK(near(scrollbar_alpha(scroll, theme()), 1.f));
  advance(scroll, kHold + kFade + 0.1f);
  CHECK(near(scrollbar_alpha(scroll, theme()), 0.f));

  {
    // Never is the other answer: no track, so the content gets the press.
    Scene off;
    off.build(ScrollbarVisibility::Never);
    off.h.layout_only();
    auto &sv = off.scroll();
    sv.content_size = {200.f, 600.f};
    sv.viewport_size = {200.f, 100.f};
    off.h.context().mouse.pos = {215.f, 40.f};
    off.h.context().mouse.just_pressed = true;
    off.h.context().mouse.left_down = true;
    HandleScrollbarDrag<TestInputAction> drag_off;
    drag_off.context = &off.h.context();
    drag_off.for_each_with(off.view_ent(), off.view_ent().get<UIComponent>(), sv,
                           0.f);
    CHECK(!sv.dragging_scrollbar);
  }
}

TEST(keyboard_focus_and_synced_panes_count) {
  Scene s;
  s.build(ScrollbarVisibility::WhileActive);
  s.h.layout_only();
  auto &scroll = s.scroll();
  scroll.content_size = {200.f, 600.f};
  scroll.viewport_size = {200.f, 100.f};
  // Revealing something already in view shouldn't flash a bar. The view's
  // own ancestors don't scroll, so this also covers the no-op walk.
  scroll_to_entity(s.view_ent());
  CHECK(near(scrollbar_alpha(scroll, theme()), 0.f));

  {
    // The real thing: a row below the fold, revealed the way keyboard focus
    // does it, with the pointer nowhere near the list. This is the case an
    // app-side hover test can't see at all.
    ImmTestHarness h;
    h.begin_frame();
    auto list = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(200), pixels(100)})
                        .with_absolute_position(20, 20)
                        .with_overflow(Overflow::Scroll, Axis::Y)
                        .with_scrollbar_visibility(
                            ScrollbarVisibility::WhileActive));
    std::vector<EntityID> rows;
    for (int i = 0; i < 20; ++i)
      rows.push_back(div(h.context(), mk(list.ent(), i),
                         ComponentConfig{}.with_size({pixels(200), pixels(40)}))
                         .ent()
                         .id);
    h.layout_only();
    auto &sv = list.ent().get<HasScrollView>();
    sv.content_size = {200.f, 800.f};
    sv.viewport_size = {200.f, 100.f};
    CHECK(near(scrollbar_alpha(sv, theme()), 0.f));
    scroll_to_entity(
        UICollectionHolder::getEntityForID(rows[0]).asE());
    CHECK_APPROX(sv.scroll_offset.y, 0.f);
    CHECK(near(scrollbar_alpha(sv, theme()), 0.f));
    scroll_to_entity(
        UICollectionHolder::getEntityForID(rows[12]).asE());
    CHECK(sv.scroll_offset.y > 0.f);
    CHECK(near(scrollbar_alpha(sv, theme()), 1.f));
  }

  // A follower that a synced pane dragged along was scrolled, whoever drove.
  HasScrollView driver = view(ScrollbarVisibility::WhileActive);
  HasScrollView follower = view(ScrollbarVisibility::WhileActive);
  driver.sync_group = follower.sync_group = 7;
  driver.scroll_target.y = driver.scroll_offset.y = 240.f;
  SyncScrollViews sync;
  sync.once(0.f);
  Entity unused;
  sync.for_each_with(unused, driver, 0.f);
  sync.for_each_with(unused, follower, 0.f);
  sync.after(0.f);
  CHECK_APPROX(follower.scroll_offset.y, 240.f);
  CHECK(near(scrollbar_alpha(follower, theme()), 1.f));
}

TEST(the_config_carries_it) {
  ComponentConfig config;
  CHECK(!config.scrollbar_visibility.has_value());
  config.with_scrollbar_visibility(ScrollbarVisibility::WhileActive);
  CHECK(config.scrollbar_visibility == ScrollbarVisibility::WhileActive);
  const ComponentConfig merged = ComponentConfig{}.apply_overrides(config);
  CHECK(merged.scrollbar_visibility == ScrollbarVisibility::WhileActive);
  // An override with no opinion doesn't erase one.
  const ComponentConfig kept = config.apply_overrides(ComponentConfig{});
  CHECK(kept.scrollbar_visibility == ScrollbarVisibility::WhileActive);

  // And a rebuild with no opinion leaves a timing the app set itself.
  Scene s;
  s.build(ScrollbarVisibility::WhileActive);
  CHECK(s.scroll().scrollbar_visibility() == ScrollbarVisibility::WhileActive);
  s.h.begin_frame();
  div(s.h.context(), mk(s.h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(200), pixels(100)})
          .with_absolute_position(20, 20)
          .with_overflow(Overflow::Scroll, Axis::Y));
  CHECK(s.scroll().scrollbar_visibility() == ScrollbarVisibility::WhileActive);
}

int main() { return ui_test::run_registered_tests("scrollbar visibility"); }
