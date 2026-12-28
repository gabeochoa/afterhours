// Hanabi #327: a strip of marks as one entity. The rig runs real hit
// resolution and HandleStrips after layout, so hover and click are answered
// where the strip is drawn -- scrolled and rotated included -- and the
// render cases go through both renderers against the recording backend.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

struct Rig {
  ImmTestHarness h;
  UIContext<TestInputAction> &ctx() { return h.context(); }

  template <typename Build>
  void frame(Build &&build, float x, float y, bool down = false) {
    h.begin_frame();
    ctx().set_hot(ctx().ROOT);
    build();
    h.layout_only();
    auto &m = ctx().mouse;
    const bool was_down = m.left_down;
    m.pos = {x, y};
    m.left_down = down;
    m.just_pressed = !was_down && down;
    m.just_released = was_down && !down;
    if (m.just_pressed)
      m.press_pos = m.pos;
    ResolveHitTarget<TestInputAction> resolve;
    resolve.context = &ctx();
    resolve.resolve();
    HandleStrips<TestInputAction> strips;
    strips.context = &ctx();
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponent>() && e->has<HasStrip>())
        strips.for_each_with(*e, e->get<UIComponent>(), e->get<HasStrip>(),
                             0.f);
    EndUIContextManager<TestInputAction> end;
    end.for_each_with(h.context_entity(), ctx(), 0.f);
  }
};

int ui_entities(ImmTestHarness &h) {
  int n = 0;
  h.coll.merge_entity_arrays();
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>())
      ++n;
  return n;
}

ComponentConfig rail() {
  return ComponentConfig{}
      .with_size({pixels(24), pixels(300)})
      .with_absolute_position(100, 50)
      .with_debug_name("strip");
}

} // namespace

TEST(two_thousand_marks_are_one_entity_in_both_renderers) {
  for (int batched = 0; batched < 2; ++batched) {
    ImmTestHarness h;
    std::vector<StripItem<int>> marks;
    for (int i = 0; i < 2263; ++i)
      marks.push_back({static_cast<float>(i) * 5.f, 5.f, i});
    int drawn = 0;
    auto result = strip(
        h.context(), mk(h.root(), 0), Axis::Y, marks,
        [&](const StripDraw &d, const StripItem<int> &, size_t) {
          ++drawn;
          draw_rectangle(d.rect, colors::red);
        },
        StripOptions{.total = 2263.f * 5.f}, rail());
    CHECK(ui_entities(h) == 2); // the root and the strip
    CHECK(result.ent().get<HasStrip>().slots.size() == 2263);
    if (batched)
      h.render_batched();
    else
      h.render();
    CHECK(drawn == 2263);
    CHECK(ui_entities(h) == 2);
  }
}

TEST(hover_press_held_click_gaps_and_overlaps) {
  Rig r;
  std::vector<StripItem<int>> marks{{0, 50, 10}, {60, 50, 11}, {100, 80, 12}};
  std::optional<StripHit<int>> hovered, pressed, held, clicked;
  const auto build = [&] {
    auto s = strip(r.ctx(), mk(r.h.root(), 0), Axis::Y, marks,
                   [](const StripDraw &, const StripItem<int> &, size_t) {},
                   {}, rail());
    hovered = s.hovered;
    pressed = s.pressed;
    held = s.held;
    clicked = s.clicked;
  };

  r.frame(build, 112, 75); // first mark
  r.frame(build, 112, 75);
  CHECK(hovered && hovered->index == 0 && hovered->payload == 10);

  r.frame(build, 112, 105); // the 10px gap
  r.frame(build, 112, 105);
  CHECK(!hovered);

  r.frame(build, 112, 155); // marks 1 and 2 overlap here; last drawn wins
  r.frame(build, 112, 155);
  CHECK(hovered && hovered->payload == 12);

  r.frame(build, 112, 75, true);
  r.frame(build, 112, 75, true);
  CHECK(pressed && pressed->payload == 10);
  CHECK(held && held->payload == 10);
  CHECK(!clicked);
  r.frame(build, 112, 75, true);
  CHECK(!pressed); // one pass only
  CHECK(held && held->payload == 10);
  r.frame(build, 112, 75, false);
  r.frame(build, 112, 75, false);
  CHECK(clicked && clicked->payload == 10);
  CHECK(!held);

  // Released on another mark, and released off the strip: neither clicks.
  r.frame(build, 112, 75, true);
  r.frame(build, 112, 200, true);
  r.frame(build, 112, 200, false);
  r.frame(build, 112, 200, false);
  CHECK(!clicked);
  r.frame(build, 112, 75, true);
  r.frame(build, 400, 75, true);
  r.frame(build, 400, 75, false);
  r.frame(build, 400, 75, false);
  CHECK(!clicked);
  CHECK(!hovered);
}

TEST(total_scales_content_units_onto_the_final_rect) {
  Rig r;
  std::vector<StripItem<int>> marks{{0, 6000, 1}, {6000, 600, 2}, {6600, 5400, 3}};
  std::optional<StripHit<int>> hovered;
  RectangleType drawn_second{};
  const auto build = [&] {
    auto s = strip(r.ctx(), mk(r.h.root(), 0), Axis::Y, marks,
                   [&](const StripDraw &d, const StripItem<int> &, size_t i) {
                     if (i == 1)
                       drawn_second = d.rect;
                   },
                   StripOptions{.total = 12000.f}, rail());
    hovered = s.hovered;
    // What the renderer will hand the callback, at the laid-out size.
    s.ent().get<HasStrip>().draw_items(RectangleType{100, 50, 24, 300}, 1.f);
  };
  r.frame(build, 112, 205); // 6000/12000 of the way down a 300px rail at 50
  r.frame(build, 112, 205);
  CHECK(hovered && hovered->payload == 2);
  CHECK_APPROX(drawn_second.y, 200.f);
  CHECK_APPROX(drawn_second.height, 15.f);
  CHECK_APPROX(drawn_second.width, 24.f);
}

TEST(horizontal_strip_and_a_payload_that_is_not_an_index) {
  Rig r;
  struct Sample {
    std::string name;
    float value = 0.f;
  };
  std::vector<StripItem<Sample>> bars{{0, 40, {"a", 1.f}},
                                      {40, 40, {"b", 2.f}},
                                      {80, 40, {"c", 3.f}}};
  std::optional<StripHit<Sample>> clicked;
  const auto build = [&] {
    auto s = strip(r.ctx(), mk(r.h.root(), 0), Axis::X, bars,
                   [](const StripDraw &, const StripItem<Sample> &, size_t) {},
                   {},
                   ComponentConfig{}
                       .with_size({pixels(120), pixels(32)})
                       .with_absolute_position(10, 10));
    clicked = s.clicked;
  };
  r.frame(build, 100, 20, true);
  r.frame(build, 100, 20, false);
  r.frame(build, 100, 20, false);
  CHECK(clicked && clicked->index == 2 && clicked->payload.name == "c");
}

TEST(a_click_is_not_renumbered_by_the_next_build) {
  Rig r;
  std::vector<StripItem<int>> marks{{0, 100, 42}, {100, 100, 43}};
  std::optional<StripHit<int>> clicked;
  const auto build = [&] {
    auto s = strip(r.ctx(), mk(r.h.root(), 0), Axis::Y, marks,
                   [](const StripDraw &, const StripItem<int> &, size_t) {},
                   {}, rail());
    clicked = s.clicked;
  };
  r.frame(build, 112, 75, true);
  r.frame(build, 112, 75, false);
  marks = {{0, 100, 99}, {100, 100, 100}, {200, 100, 101}};
  r.frame(build, 112, 75, false);
  CHECK(clicked && clicked->payload == 42);
}

TEST(scrolled_and_rotated_strips_hit_where_they_are_drawn) {
  {
    Rig r;
    std::vector<StripItem<int>> marks{{0, 100, 0}, {100, 100, 1}, {200, 100, 2}};
    std::optional<StripHit<int>> hovered;
    Entity *view = nullptr;
    const auto build = [&] {
      auto viewport = div(r.ctx(), mk(r.h.root(), 0),
                          ComponentConfig{}
                              .with_size({pixels(200), pixels(100)})
                              .with_absolute_position(0, 0)
                              .with_overflow(Overflow::Scroll));
      view = &viewport.ent();
      auto s = strip(r.ctx(), mk(viewport.ent(), 0), Axis::Y, marks,
                     [](const StripDraw &, const StripItem<int> &, size_t) {},
                     {},
                     ComponentConfig{}.with_size({pixels(24), pixels(300)}));
      hovered = s.hovered;
    };
    r.frame(build, 12, 25);
    view->get<HasScrollView>().scroll_offset = {0, 100};
    view->get<HasScrollView>().scroll_target = {0, 100};
    r.frame(build, 12, 25); // mark 1 is drawn here now, not mark 0
    r.frame(build, 12, 25);
    CHECK(hovered && hovered->payload == 1);
  }
  {
    Rig r;
    std::vector<StripItem<int>> marks{{0, 40, 0}, {40, 40, 1}, {80, 40, 2}};
    std::optional<StripHit<int>> hovered;
    const auto build = [&] {
      auto s = strip(r.ctx(), mk(r.h.root(), 0), Axis::X, marks,
                     [](const StripDraw &, const StripItem<int> &, size_t) {},
                     {},
                     ComponentConfig{}
                         .with_size({pixels(120), pixels(24)})
                         .with_absolute_position(100, 100)
                         .with_rotation(90.f));
      hovered = s.hovered;
    };
    // Centre (160,112); a quarter turn puts the first mark above it and
    // the last below.
    r.frame(build, 160, 72);
    r.frame(build, 160, 72);
    CHECK(hovered && hovered->payload == 0);
    r.frame(build, 160, 152);
    r.frame(build, 160, 152);
    CHECK(hovered && hovered->payload == 2);
  }
}

TEST(overlay_wins_invalid_items_are_skipped_and_no_focus_is_taken) {
  Rig r;
  const float nan = std::numeric_limits<float>::quiet_NaN();
  std::vector<StripItem<int>> marks{
      {0, 0, 0}, {nan, 50, 1}, {50, -10, 2}, {60, 60, 3}};
  std::optional<StripHit<int>> hovered;
  bool overlay = false;
  int drawn = 0;
  EntityID strip_id = -1;
  const auto build = [&] {
    drawn = 0;
    auto s = strip(r.ctx(), mk(r.h.root(), 0), Axis::Y, marks,
                   [&](const StripDraw &, const StripItem<int> &, size_t) {
                     ++drawn;
                   },
                   {}, rail());
    strip_id = s.id();
    hovered = s.hovered;
    s.ent().get<HasStrip>().draw_items(RectangleType{100, 50, 24, 300}, 1.f);
    if (overlay)
      div(r.ctx(), mk(r.h.root(), 1),
          ComponentConfig{}
              .with_size({pixels(200), pixels(300)})
              .with_absolute_position(50, 50)
              .with_hoverable());
  };
  r.frame(build, 112, 140, true);
  CHECK(drawn == 1); // only the fourth mark exists, and it keeps index 3
  r.frame(build, 112, 140, true);
  CHECK(hovered && hovered->index == 3 && hovered->payload == 3);
  CHECK(!r.ctx().has_focus(strip_id));
  const auto order = r.ctx().build_tab_order();
  CHECK(std::find(order.begin(), order.end(), strip_id) == order.end());
  r.frame(build, 112, 140, false);
  overlay = true;
  r.frame(build, 112, 140);
  r.frame(build, 112, 140);
  CHECK(!hovered);
}

TEST(decorative_strip_and_the_callers_own_foreground) {
  Rig r;
  std::vector<StripItem<int>> marks{{0, 300, 1}};
  std::optional<StripHit<int>> hovered;
  std::vector<std::string> order;
  const auto build = [&] {
    ComponentConfig cfg = rail().with_draw_only();
    cfg.with_on_draw_fg([&](RectangleType) { order.push_back("caller"); });
    auto s = strip(r.ctx(), mk(r.h.root(), 0), Axis::Y, marks,
                   [&](const StripDraw &, const StripItem<int> &, size_t) {
                     order.push_back("items");
                   },
                   {}, cfg);
    hovered = s.hovered;
    if (order.empty())
      s.ent().get<HasOnDraw>().fg(RectangleType{100, 50, 24, 300});
  };
  r.frame(build, 112, 100);
  r.frame(build, 112, 100);
  CHECK(!hovered);
  CHECK(order == std::vector<std::string>({"items", "caller"}));
}

TEST(hover_is_painted_in_the_frame_it_was_resolved) {
  ImmTestHarness h;
  std::vector<StripItem<int>> marks{{0, 100, 0}, {100, 100, 1}};
  std::vector<bool> painted_hover;
  auto s = strip(h.context(), mk(h.root(), 0), Axis::Y, marks,
                 [&](const StripDraw &d, const StripItem<int> &, size_t) {
                   painted_hover.push_back(d.hovered);
                   draw_rectangle(d.rect, colors::red);
                 },
                 {}, rail());
  // What HandleStrips writes after layout, before the render pass.
  s.ent().get<HasStrip>().hovered = 1;
  h.render();
  CHECK(painted_hover == std::vector<bool>({false, true}));
}

TEST(a_second_strip_can_be_pressed_after_the_first) {
  // The capture found this: EndUIContextManager returned early with no
  // focus, so a released strip stayed active and no later press could be
  // claimed by anything.
  Rig r;
  std::vector<StripItem<int>> marks{{0, 300, 1}};
  int presses = 0;
  const auto build = [&] {
    for (int i = 0; i < 2; ++i) {
      auto s = strip(r.ctx(), mk(r.h.root(), i), Axis::Y, marks,
                     [](const StripDraw &, const StripItem<int> &, size_t) {},
                     {},
                     ComponentConfig{}
                         .with_size({pixels(24), pixels(300)})
                         .with_absolute_position(100.f + i * 200.f, 50));
      if (s.pressed)
        ++presses;
    }
  };
  r.frame(build, 112, 100, true);
  r.frame(build, 112, 100, false);
  r.frame(build, 312, 100, true);
  r.frame(build, 312, 100, false);
  r.frame(build, 312, 100, false);
  CHECK(presses == 2);
}

int main() { return ui_test::run_registered_tests("strip"); }
