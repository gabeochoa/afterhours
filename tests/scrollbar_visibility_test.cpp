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

HasScrollView view(ScrollbarVisibility visibility = ScrollbarVisibility::WhileActive) {
  HasScrollView sv;
  sv.set_scrollbar_visibility(visibility);
  sv.viewport_size = {200.f, 100.f};
  sv.content_size = {200.f, 600.f};
  return sv;
}

bool near(float a, float b) { return std::fabs(a - b) < 0.001f; }
float bar_alpha(const HasScrollView &sv) { return scrollbar_alpha(sv, theme()); }

void advance(HasScrollView &sv, float seconds) {
  constexpr float kFrame = 1.f / 120.f;
  float left = seconds;
  while (left > 0.f) {
    const float dt = std::min(kFrame, left);
    sv.ease_scroll(dt);
    left -= dt;
  }
}

HasScrollView scrolled(float y = 200.f) {
  HasScrollView sv = view();
  sv.scroll_to({0.f, y});
  return sv;
}
template <typename Fn> HasScrollView after_frame(Fn &&mutate) {
  HasScrollView sv = view();
  mutate(sv);
  advance(sv, 1.f / 60.f);
  return sv;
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

  template <typename System> void run(float dt) {
    System system;
    system.context = &h.context();
    system.for_each_with(view_ent(), view_ent().get<UIComponent>(), scroll(), dt);
  }
  HasScrollView &measured() {
    h.layout_only();
    auto &sv = scroll();
    sv.content_size = {200.f, 600.f};
    sv.viewport_size = {200.f, 100.f};
    return sv;
  }
  std::vector<DrawCall> frame(bool batched, float dt,
                              Vector2Type pointer = {-100.f, -100.f}) {
    h.layout_only();
    h.context().mouse.pos = pointer;
    run<HandleScrollbarDrag<TestInputAction>>(dt);
    run<HandleScrollInput<TestInputAction>>(dt);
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
  CHECK(near(bar_alpha(sv), 0.f));

  sv.set_scrollbar_visibility(ScrollbarVisibility::WhileActive);
  CHECK(sv.show_scrollbar);
  sv.show_scrollbar = false;
  CHECK(sv.scrollbar_visibility() == ScrollbarVisibility::Never);
  sv.show_scrollbar = true;
  CHECK(sv.scrollbar_visibility() == ScrollbarVisibility::WhileActive);

  sv.set_scrollbar_visibility(ScrollbarVisibility::Never);
  CHECK(!sv.show_scrollbar);
  sv.show_scrollbar = true;
  CHECK(sv.scrollbar_visibility() == ScrollbarVisibility::Always);
  CHECK(near(bar_alpha(sv), 1.f));
}

TEST(always_and_never_ignore_the_clock) {
  for (auto visibility : {ScrollbarVisibility::Always,
                          ScrollbarVisibility::Never}) {
    HasScrollView sv = view(visibility);
    const float expected = visibility == ScrollbarVisibility::Always ? 1.f : 0.f;
    CHECK(near(bar_alpha(sv), expected));
    sv.scroll_to({0.f, 200.f});
    advance(sv, 0.1f);
    CHECK(near(bar_alpha(sv), expected));
    advance(sv, 30.f);
    CHECK(near(bar_alpha(sv), expected));
    sv.activity.pointer_over = true;
    CHECK(near(bar_alpha(sv), expected));
    sv.dragging_scrollbar = true;
    CHECK(near(bar_alpha(sv), expected));
  }
  HasScrollView off = view(ScrollbarVisibility::Never);
  CHECK(!scrollbar_geometry(off, {0, 0, 200, 100}, true, 10.f, 24.f).visible);
  HasScrollView resting = view();
  const auto g = scrollbar_geometry(resting, {0, 0, 200, 100}, true, 10.f, 24.f);
  CHECK(g.visible);
  CHECK_APPROX(g.track.x, 190.f);
}

TEST(the_bar_appears_holds_fades_and_leaves) {
  HasScrollView sv = view();
  CHECK(near(bar_alpha(sv), 0.f));
  CHECK(!sv.activity.ever_active());

  sv.scroll_to({0.f, 200.f});
  advance(sv, 1.f / 60.f);
  CHECK(near(bar_alpha(sv), 1.f));

  advance(sv, kHold * 0.5f);
  CHECK(near(bar_alpha(sv), 1.f));
  advance(sv, kHold * 0.4f);
  CHECK(near(bar_alpha(sv), 1.f));

  HasScrollView fading = scrolled();
  advance(fading, kHold + kFade * 0.5f);
  const float halfway = bar_alpha(fading);
  CHECK(halfway > 0.4f && halfway < 0.6f);
  advance(fading, kFade * 0.25f);
  const float later = bar_alpha(fading);
  CHECK(later > 0.f && later < halfway);
  advance(fading, kFade);
  CHECK(near(bar_alpha(fading), 0.f));
  advance(fading, 60.f);
  CHECK(near(bar_alpha(fading), 0.f));

  HasScrollView again = scrolled();
  advance(again, kHold + kFade * 0.8f);
  CHECK(bar_alpha(again) < 0.3f);
  again.scroll_to({0.f, 300.f});
  advance(again, 1.f / 60.f);
  CHECK(near(bar_alpha(again), 1.f));
  advance(again, kHold * 0.9f);
  CHECK(near(bar_alpha(again), 1.f));
}

TEST(every_kind_of_scrolling_counts) {
  // Direct offset write: no system sees it, movement does.
  CHECK(near(bar_alpha(after_frame([](HasScrollView &sv) { sv.scroll_offset.y = 180.f; })), 1.f));
  {
    HasScrollView sv = view();
    sv.scroll_to_bottom();
    advance(sv, 1.f / 60.f);
    CHECK(near(bar_alpha(sv), 1.f));
    advance(sv, kHold + kFade + 1.f);
    CHECK(near(bar_alpha(sv), 0.f));
    sv.scroll_to_top();
    advance(sv, 1.f / 60.f);
    CHECK(near(bar_alpha(sv), 1.f));
  }
  {
    HasScrollView sv = view();
    sv.scroll_smoothing = 0.05f;
    sv.scroll_target.y = 500.f;
    float elapsed = 0.f;
    while (sv.scroll_offset.y != sv.scroll_target.y && elapsed < 20.f) {
      sv.ease_scroll(1.f / 60.f);
      elapsed += 1.f / 60.f;
      if (sv.scroll_offset.y != sv.scroll_target.y)
        CHECK(near(bar_alpha(sv), 1.f));
    }
    CHECK(elapsed > kHold + kFade); // it really did outlast the fade
    CHECK(near(sv.scroll_offset.y, 500.f));
    advance(sv, kHold + kFade + 0.1f);
    CHECK(near(bar_alpha(sv), 0.f));
  }
  CHECK(near(bar_alpha(after_frame([](HasScrollView &sv) {
               sv.horizontal_enabled = true;
               sv.content_size = {900.f, 600.f};
               sv.scroll_offset.x = 120.f;
             })), 1.f));
  // Clamp, anchor, and a jump to the same place are not scrolling.
  const auto clamped = after_frame([](HasScrollView &sv) {
    sv.scroll_offset.y = sv.scroll_target.y = sv.last_eased_offset.y = 500.f;
    sv.content_size = {200.f, 300.f};
    sv.clamp_scroll();
  });
  CHECK_APPROX(clamped.scroll_offset.y, 200.f);
  CHECK(near(bar_alpha(clamped), 0.f));
  CHECK(near(bar_alpha(after_frame([](HasScrollView &sv) {
               sv.scroll_offset.y += 80.f;
               sv.scroll_target.y += 80.f;
               sv.last_eased_offset = sv.scroll_offset;
             })), 0.f));
  CHECK(near(bar_alpha(after_frame(
                 [](HasScrollView &sv) { sv.scroll_to({0.f, 0.f}); })), 0.f));
}

TEST(instant_motion_keeps_the_hold_and_drops_the_fade) {
  HasScrollView sv = view();
  sv.scroll_smoothing = 0.05f;
  sv.scroll_target.y = 400.f;
  motion::set_instant(true);
  advance(sv, 1.f / 60.f);
  CHECK_APPROX(sv.scroll_offset.y, 400.f);
  CHECK(near(bar_alpha(sv), 1.f));
  advance(sv, kHold * 0.9f);
  CHECK(near(bar_alpha(sv), 1.f));
  advance(sv, kHold * 0.2f);
  CHECK(near(bar_alpha(sv), 0.f));
  motion::set_instant(false);

  HasScrollView fading = scrolled(400.f);
  advance(fading, kHold + 0.05f);
  const float alpha = bar_alpha(fading);
  CHECK(alpha > 0.f && alpha < 1.f);

  Theme abrupt = theme();
  abrupt.scrollbar_fade_seconds = 0.f;
  CHECK(near(scrollbar_alpha(fading, abrupt), 0.f));
  Theme negative = theme();
  negative.scrollbar_hold_seconds = -5.f;
  negative.scrollbar_fade_seconds = -5.f;
  CHECK(near(scrollbar_alpha(fading, negative), 0.f));
  HasScrollView broken = view();
  broken.activity.seconds_since_activity =
      std::numeric_limits<float>::quiet_NaN();
  CHECK(near(bar_alpha(broken), 0.f));
}

TEST(hover_and_a_held_thumb_show_the_bar) {
  HasScrollView sv = view();
  CHECK(near(bar_alpha(sv), 0.f));
  sv.activity.pointer_over = true;
  CHECK(near(bar_alpha(sv), 1.f));
  sv.activity.pointer_over = false;
  CHECK(near(bar_alpha(sv), 0.f));
  sv.dragging_scrollbar = true;
  CHECK(near(bar_alpha(sv), 1.f));
  sv.dragging_scrollbar = false;
  CHECK(near(bar_alpha(sv), 0.f));
}

namespace {

void check_rendered_alpha(bool batched) {
  Scene s;
  s.build(ScrollbarVisibility::WhileActive);
  auto calls = s.frame(batched, 1.f / 60.f);
  CHECK(bars(calls, kThumb).empty());
  CHECK(bars(calls, kTrack).empty());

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

  s.build(ScrollbarVisibility::WhileActive);
  calls = s.frame(batched, kFade);
  CHECK(bars(calls, kThumb).empty());

  s.build(ScrollbarVisibility::WhileActive);
  calls = s.frame(batched, 1.f / 60.f, {60.f, 60.f});
  CHECK(s.scroll().activity.pointer_over);
  thumbs = bars(calls, kThumb);
  CHECK(thumbs.size() == size_t{1});
  if (thumbs.size() == 1)
    CHECK(thumbs[0].color.a == 255);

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
    s.build(visibility);
    s.scroll().scroll_to({0.f, 200.f});
    CHECK(bars(s.frame(batched, 30.f), kThumb).size() == expected);
  }
  {
    Scene s;
    s.build(ScrollbarVisibility::WhileActive, false, true);
    CHECK(bars(s.frame(batched, 1.f / 60.f), kThumb).empty());
    s.build(ScrollbarVisibility::WhileActive, false, true);
    s.scroll().scroll_offset.x = 150.f;
    const auto thumbs = bars(s.frame(batched, 1.f / 60.f), kThumb);
    CHECK(thumbs.size() == size_t{2});
    if (thumbs.size() == 2) {
      CHECK(thumbs[0].color.a == thumbs[1].color.a);
      CHECK(thumbs[0].rect.height > thumbs[0].rect.width);
      CHECK(thumbs[1].rect.width > thumbs[1].rect.height);
    }
  }
}

void check_no_reflow(bool batched) {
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
  CHECK_APPROX(rects[0].width, 190.f);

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

TEST(rendered_alpha_both_renderers) {
  for (bool batched : {false, true}) check_rendered_alpha(batched);
}
TEST(always_never_and_both_axes_both_renderers) {
  for (bool batched : {false, true}) check_always_never_and_both_axes(batched);
}
TEST(no_reflow_as_the_bar_fades_both_renderers) {
  for (bool batched : {false, true}) check_no_reflow(batched);
}

TEST(a_resting_track_still_takes_the_press) {
  Scene s;
  s.build(ScrollbarVisibility::WhileActive);
  auto &scroll = s.measured();
  CHECK(near(bar_alpha(scroll), 0.f));
  const auto g = scrollbar_geometry(scroll, s.view_ent().get<UIComponent>().rect(),
                                    true, 10.f, 24.f);
  CHECK(g.visible);
  s.h.context().mouse.pos = {g.thumb.x + g.thumb.width / 2.f,
                             g.thumb.y + g.thumb.height / 2.f};
  s.h.context().mouse.just_pressed = true;
  s.h.context().mouse.left_down = true;
  s.run<HandleScrollbarDrag<TestInputAction>>(0.f);
  CHECK(scroll.dragging_scrollbar);
  CHECK(near(bar_alpha(scroll), 1.f));
  advance(scroll, kHold + kFade + 5.f);
  CHECK(near(bar_alpha(scroll), 1.f));

  s.h.context().mouse.just_pressed = false;
  s.h.context().mouse.left_down = false;
  s.run<HandleScrollbarDrag<TestInputAction>>(0.f);
  CHECK(!scroll.dragging_scrollbar);
  CHECK(near(bar_alpha(scroll), 1.f));
  advance(scroll, kHold + kFade + 0.1f);
  CHECK(near(bar_alpha(scroll), 0.f));

  {
    Scene off;
    off.build(ScrollbarVisibility::Never);
    auto &sv = off.measured();
    off.h.context().mouse.pos = {215.f, 40.f};
    off.h.context().mouse.just_pressed = true;
    off.h.context().mouse.left_down = true;
    off.run<HandleScrollbarDrag<TestInputAction>>(0.f);
    CHECK(!sv.dragging_scrollbar);
  }
}

TEST(keyboard_focus_and_synced_panes_count) {
  Scene s;
  s.build(ScrollbarVisibility::WhileActive);
  auto &scroll = s.measured();
  scroll_to_entity(s.view_ent());
  CHECK(near(bar_alpha(scroll), 0.f));

  {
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
    CHECK(near(bar_alpha(sv), 0.f));
    scroll_to_entity(
        UICollectionHolder::getEntityForID(rows[0]).asE());
    CHECK_APPROX(sv.scroll_offset.y, 0.f);
    CHECK(near(bar_alpha(sv), 0.f));
    scroll_to_entity(
        UICollectionHolder::getEntityForID(rows[12]).asE());
    CHECK(sv.scroll_offset.y > 0.f);
    CHECK(near(bar_alpha(sv), 1.f));
  }

  HasScrollView driver = view();
  HasScrollView follower = view();
  driver.sync_group = follower.sync_group = 7;
  driver.scroll_target.y = driver.scroll_offset.y = 240.f;
  SyncScrollViews sync;
  sync.once(0.f);
  Entity unused;
  sync.for_each_with(unused, driver, 0.f);
  sync.for_each_with(unused, follower, 0.f);
  sync.after(0.f);
  CHECK_APPROX(follower.scroll_offset.y, 240.f);
  CHECK(near(bar_alpha(follower), 1.f));
}

TEST(the_config_carries_it) {
  ComponentConfig config;
  CHECK(!config.scrollbar_visibility.has_value());
  config.with_scrollbar_visibility(ScrollbarVisibility::WhileActive);
  CHECK(config.scrollbar_visibility == ScrollbarVisibility::WhileActive);
  const ComponentConfig merged = ComponentConfig{}.apply_overrides(config);
  CHECK(merged.scrollbar_visibility == ScrollbarVisibility::WhileActive);
  const ComponentConfig kept = config.apply_overrides(ComponentConfig{});
  CHECK(kept.scrollbar_visibility == ScrollbarVisibility::WhileActive);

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
