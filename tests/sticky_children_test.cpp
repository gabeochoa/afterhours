#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
static void measure_and_stick(Entity &view) {
  MeasureScrollViews m;
  m.for_each_with(view, view.get<HasScrollView>(), view.get<UIComponent>(), 0.f);
  ApplyStickyChildren s;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<HasSticky>())
      s.for_each_with(*e, e->get<HasSticky>(), e->get<UIComponent>(), 0.f);
}

static float screen_y(ImmTestHarness &h, const char *name, Entity &view) {
  UIComponent *c = h.find(name);
  return c ? c->rect().y - view.get<HasScrollView>().scroll_offset.y : -9999.f;
}

static float screen_x(ImmTestHarness &h, const char *name, Entity &view) {
  UIComponent *c = h.find(name);
  return c ? c->rect().x - view.get<HasScrollView>().scroll_offset.x : -9999.f;
}

static void apply_sticky_only() {
  ApplyStickyChildren s;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<HasSticky>())
      s.for_each_with(*e, e->get<HasSticky>(), e->get<UIComponent>(), 0.f);
}

static auto make_col_view(ImmTestHarness &h) {
  return div(h.context(), mk(h.root()),
             ComponentConfig{}.with_size(ComponentSize{pixels(200.f), pixels(100.f)})
                 .with_overflow(Overflow::Scroll, Axis::Y)
                 .with_flex_direction(FlexDirection::Column).with_debug_name("view"));
}

static auto make_row_view(ImmTestHarness &h, float width = 200.f) {
  return div(h.context(), mk(h.root()),
             ComponentConfig{}.with_size(ComponentSize{pixels(width), pixels(100.f)})
                 .with_overflow(Overflow::Scroll, Axis::X)
                 .with_flex_direction(FlexDirection::Row).with_debug_name("view"));
}

static void add_rows(ImmTestHarness &h, Entity &parent, int start_id, int n) {
  for (int i = 0; i < n; i++)
    div(h.context(), mk(parent, start_id + i),
        ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
            .with_debug_name("row" + std::to_string(start_id + i)));
}

static void add_cols(ImmTestHarness &h, Entity &parent, int start_id, int n) {
  for (int i = 0; i < n; i++)
    div(h.context(), mk(parent, start_id + i),
        ComponentConfig{}.with_size(ComponentSize{pixels(20.f), percent(1.f)})
            .with_debug_name("col" + std::to_string(start_id + i)));
}

TEST(sticky_top_pins_and_child_moves_with_it) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root()),
                  ComponentConfig{}.with_size(ComponentSize{pixels(200.f), pixels(100.f)})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_flex_direction(FlexDirection::Column).with_debug_name("view"));
  auto header = div(h.context(), mk(view.ent(), 1),
                    ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
                        .with_sticky_top().with_debug_name("header"));
  div(h.context(), mk(header.ent(), 2),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)}).with_debug_name("header_child"));
  for (int i = 0; i < 10; i++)
    div(h.context(), mk(view.ent(), 10 + i),
        ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)}).with_debug_name("row" + std::to_string(i)));
  h.layout_only();
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.y = sv.scroll_target.y = 60.f;
  measure_and_stick(view.ent());
  UIComponent *v = h.find("view");
  CHECK_APPROX(screen_y(h, "header", view.ent()), v->rect().y);
  CHECK_APPROX(screen_y(h, "header_child", view.ent()), v->rect().y);
  CHECK_APPROX(screen_y(h, "row5", view.ent()), v->rect().y + 60.f);
}

TEST(sticky_releases_at_parent_end) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root()),
                  ComponentConfig{}.with_size(ComponentSize{pixels(200.f), pixels(100.f)})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_flex_direction(FlexDirection::Column).with_debug_name("view"));
  auto section = div(h.context(), mk(view.ent(), 1),
                     ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(100.f)})
                         .with_flex_direction(FlexDirection::Column).with_debug_name("section"));
  div(h.context(), mk(section.ent(), 2),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
          .with_sticky_top().with_debug_name("header"));
  div(h.context(), mk(section.ent(), 3),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(80.f)}).with_debug_name("filler"));
  for (int i = 0; i < 10; i++)
    div(h.context(), mk(view.ent(), 10 + i),
        ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)}).with_debug_name("row" + std::to_string(i)));
  h.layout_only();
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.y = sv.scroll_target.y = 150.f;
  measure_and_stick(view.ent());
  UIComponent *v = h.find("view");
  CHECK_APPROX(screen_y(h, "header", view.ent()), v->rect().y - 70.f);
}

TEST(sticky_bottom_pins) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root()),
                  ComponentConfig{}.with_size(ComponentSize{pixels(200.f), pixels(100.f)})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_flex_direction(FlexDirection::Column).with_debug_name("view"));
  for (int i = 0; i < 10; i++)
    div(h.context(), mk(view.ent(), i),
        ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)}).with_debug_name("row" + std::to_string(i)));
  div(h.context(), mk(view.ent(), 99),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
          .with_sticky_bottom().with_debug_name("footer"));
  h.layout_only();
  measure_and_stick(view.ent());
  UIComponent *v = h.find("view");
  CHECK_APPROX(screen_y(h, "footer", view.ent()) + 20.f, v->rect().y + v->rect().height);
}

TEST(sticky_left_pins) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root()),
                  ComponentConfig{}.with_size(ComponentSize{pixels(200.f), pixels(100.f)})
                      .with_overflow(Overflow::Scroll, Axis::X)
                      .with_flex_direction(FlexDirection::Row).with_debug_name("view"));
  div(h.context(), mk(view.ent(), 1),
      ComponentConfig{}.with_size(ComponentSize{pixels(20.f), percent(1.f)})
          .with_sticky_left().with_debug_name("header"));
  for (int i = 0; i < 10; i++)
    div(h.context(), mk(view.ent(), 10 + i),
        ComponentConfig{}.with_size(ComponentSize{pixels(20.f), percent(1.f)}).with_debug_name("col" + std::to_string(i)));
  h.layout_only();
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.x = sv.scroll_target.x = 60.f;
  measure_and_stick(view.ent());
  UIComponent *v = h.find("view");
  UIComponent *hd = h.find("header");
  CHECK_APPROX(hd->rect().x - sv.scroll_offset.x, v->rect().x);
}

TEST(non_sticky_unchanged) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root()),
                  ComponentConfig{}.with_size(ComponentSize{pixels(200.f), pixels(100.f)})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_flex_direction(FlexDirection::Column).with_debug_name("view"));
  div(h.context(), mk(view.ent(), 1),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)}).with_debug_name("plain"));
  h.layout_only();
  const float before = h.find("plain")->rect().y;
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.y = sv.scroll_target.y = 40.f;
  measure_and_stick(view.ent());
  CHECK_APPROX(h.find("plain")->rect().y, before);
}

TEST(sticky_right_pins_with_offset) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = make_row_view(h);
  add_cols(h, view.ent(), 10, 10);
  div(h.context(), mk(view.ent(), 99),
      ComponentConfig{}.with_size(ComponentSize{pixels(20.f), percent(1.f)})
          .with_sticky_right(10.f).with_debug_name("tail"));
  h.layout_only();
  measure_and_stick(view.ent());
  UIComponent *v = h.find("view");
  CHECK_APPROX(screen_x(h, "tail", view.ent()) + 20.f,
               v->rect().x + v->rect().width - 10.f);
}

TEST(sticky_top_and_bottom_nonzero_offsets) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = make_col_view(h);
  div(h.context(), mk(view.ent(), 1),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
          .with_sticky_top(15.f).with_debug_name("header"));
  add_rows(h, view.ent(), 10, 10);
  div(h.context(), mk(view.ent(), 99),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
          .with_sticky_bottom(10.f).with_debug_name("footer"));
  h.layout_only();
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.y = sv.scroll_target.y = 60.f;
  measure_and_stick(view.ent());
  UIComponent *v = h.find("view");
  CHECK_APPROX(screen_y(h, "header", view.ent()), v->rect().y + 15.f);
  CHECK_APPROX(screen_y(h, "footer", view.ent()) + 20.f,
               v->rect().y + v->rect().height - 10.f);
}

TEST(sticky_left_nonzero_offset) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = make_row_view(h);
  div(h.context(), mk(view.ent(), 1),
      ComponentConfig{}.with_size(ComponentSize{pixels(20.f), percent(1.f)})
          .with_sticky_left(8.f).with_debug_name("header"));
  add_cols(h, view.ent(), 10, 20);
  h.layout_only();
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.x = sv.scroll_target.x = 60.f;
  measure_and_stick(view.ent());
  UIComponent *v = h.find("view");
  CHECK_APPROX(screen_x(h, "header", view.ent()), v->rect().x + 8.f);
}

TEST(sticky_nested_sticky_in_sticky) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = make_col_view(h);
  auto outer = div(h.context(), mk(view.ent(), 1),
                   ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(40.f)})
                       .with_flex_direction(FlexDirection::Column)
                       .with_sticky_top().with_debug_name("outer"));
  div(h.context(), mk(outer.ent(), 2),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(25.f)})
          .with_debug_name("outer_filler"));
  auto inner = div(h.context(), mk(outer.ent(), 3),
                   ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(10.f)})
                       .with_sticky_top(30.f).with_debug_name("inner"));
  div(h.context(), mk(inner.ent(), 4),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(10.f)})
          .with_debug_name("inner_child"));
  add_rows(h, view.ent(), 10, 10);
  h.layout_only();
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.y = sv.scroll_target.y = 100.f;
  measure_and_stick(view.ent());
  UIComponent *v = h.find("view");
  CHECK_APPROX(screen_y(h, "outer", view.ent()), v->rect().y);
  CHECK_APPROX(screen_y(h, "inner", view.ent()), v->rect().y + 30.f);
  CHECK_APPROX(screen_y(h, "inner_child", view.ent()), v->rect().y + 30.f);
}

TEST(sticky_taller_than_parent_never_sticks) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = make_col_view(h);
  auto section = div(h.context(), mk(view.ent(), 1),
                     ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(30.f)})
                         .with_flex_direction(FlexDirection::Column)
                         .with_debug_name("section"));
  div(h.context(), mk(section.ent(), 2),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(40.f)})
          .with_absolute_position(0.f, 0.f)
          .with_sticky_top().with_debug_name("big"));
  add_rows(h, view.ent(), 10, 10);
  h.layout_only();
  CHECK(h.find("big")->rect().height > h.find("section")->rect().height);
  const float natural_y = h.find("big")->rect().y;
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.y = sv.scroll_target.y = 60.f;
  measure_and_stick(view.ent());
  CHECK_APPROX(h.find("big")->rect().y, natural_y);
  CHECK_APPROX(screen_y(h, "big", view.ent()), natural_y - 60.f);
}

TEST(sticky_wider_than_parent_never_sticks) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = make_row_view(h);
  auto section = div(h.context(), mk(view.ent(), 1),
                     ComponentConfig{}.with_size(ComponentSize{pixels(30.f), percent(1.f)})
                         .with_flex_direction(FlexDirection::Row)
                         .with_debug_name("section"));
  div(h.context(), mk(section.ent(), 2),
      ComponentConfig{}.with_size(ComponentSize{pixels(40.f), percent(1.f)})
          .with_absolute_position(0.f, 0.f)
          .with_sticky_left().with_debug_name("big"));
  add_cols(h, view.ent(), 10, 20);
  h.layout_only();
  CHECK(h.find("big")->rect().width > h.find("section")->rect().width);
  const float natural_x = h.find("big")->rect().x;
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.x = sv.scroll_target.x = 60.f;
  measure_and_stick(view.ent());
  CHECK_APPROX(h.find("big")->rect().x, natural_x);
  CHECK_APPROX(screen_x(h, "big", view.ent()), natural_x - 60.f);
}

TEST(sticky_top_and_bottom_both_apply) {
  {
    ImmTestHarness h;
    h.begin_frame();
    auto view = make_col_view(h);
    add_rows(h, view.ent(), 10, 10);
    div(h.context(), mk(view.ent(), 30),
        ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
            .with_sticky_top(5.f).with_sticky_bottom(5.f)
            .with_debug_name("dual"));
    add_rows(h, view.ent(), 40, 10);
    h.layout_only();
    measure_and_stick(view.ent());
    UIComponent *v = h.find("view");
    CHECK_APPROX(screen_y(h, "dual", view.ent()) + 20.f,
                 v->rect().y + v->rect().height - 5.f);
  }
  {
    ImmTestHarness h;
    h.begin_frame();
    auto view = make_col_view(h);
    add_rows(h, view.ent(), 10, 10);
    div(h.context(), mk(view.ent(), 30),
        ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
            .with_sticky_top(5.f).with_sticky_bottom(5.f)
            .with_debug_name("dual"));
    add_rows(h, view.ent(), 40, 10);
    h.layout_only();
    auto &sv = view.ent().get<HasScrollView>();
    sv.scroll_offset.y = sv.scroll_target.y = 250.f;
    measure_and_stick(view.ent());
    UIComponent *v = h.find("view");
    CHECK_APPROX(screen_y(h, "dual", view.ent()), v->rect().y + 5.f);
  }
}

TEST(sticky_left_and_right_both_apply) {
  {
    ImmTestHarness h;
    h.begin_frame();
    auto view = make_row_view(h);
    add_cols(h, view.ent(), 10, 10);
    div(h.context(), mk(view.ent(), 30),
        ComponentConfig{}.with_size(ComponentSize{pixels(20.f), percent(1.f)})
            .with_sticky_left(5.f).with_sticky_right(5.f)
            .with_debug_name("dual"));
    add_cols(h, view.ent(), 40, 10);
    h.layout_only();
    measure_and_stick(view.ent());
    UIComponent *v = h.find("view");
    CHECK_APPROX(screen_x(h, "dual", view.ent()) + 20.f,
                 v->rect().x + v->rect().width - 5.f);
  }
  {
    ImmTestHarness h;
    h.begin_frame();
    auto view = make_row_view(h);
    add_cols(h, view.ent(), 10, 10);
    div(h.context(), mk(view.ent(), 30),
        ComponentConfig{}.with_size(ComponentSize{pixels(20.f), percent(1.f)})
            .with_sticky_left(5.f).with_sticky_right(5.f)
            .with_debug_name("dual"));
    add_cols(h, view.ent(), 40, 10);
    h.layout_only();
    auto &sv = view.ent().get<HasScrollView>();
    sv.scroll_offset.x = sv.scroll_target.x = 200.f;
    measure_and_stick(view.ent());
    UIComponent *v = h.find("view");
    CHECK_APPROX(screen_x(h, "dual", view.ent()), v->rect().x + 5.f);
  }
}

TEST(sticky_dual_near_edge_wins_when_both_cannot_hold) {
  {
    ImmTestHarness h;
    h.begin_frame();
    auto view = make_col_view(h);
    div(h.context(), mk(view.ent(), 1),
        ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(90.f)})
            .with_sticky_top(20.f).with_sticky_bottom(20.f)
            .with_debug_name("dual"));
    add_rows(h, view.ent(), 10, 10);
    h.layout_only();
    measure_and_stick(view.ent());
    UIComponent *v = h.find("view");
    CHECK_APPROX(screen_y(h, "dual", view.ent()), v->rect().y + 20.f);
  }
  {
    ImmTestHarness h;
    h.begin_frame();
    auto view = make_row_view(h, 100.f);
    div(h.context(), mk(view.ent(), 1),
        ComponentConfig{}.with_size(ComponentSize{pixels(80.f), percent(1.f)})
            .with_sticky_left(20.f).with_sticky_right(20.f)
            .with_debug_name("dual"));
    add_cols(h, view.ent(), 10, 10);
    h.layout_only();
    measure_and_stick(view.ent());
    UIComponent *v = h.find("view");
    CHECK_APPROX(screen_x(h, "dual", view.ent()), v->rect().x + 20.f);
  }
}

TEST(sticky_reapply_is_idempotent) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = make_col_view(h);
  auto header = div(h.context(), mk(view.ent(), 1),
                    ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
                        .with_sticky_top().with_debug_name("header"));
  div(h.context(), mk(header.ent(), 2),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
          .with_debug_name("header_child"));
  add_rows(h, view.ent(), 10, 10);
  h.layout_only();
  auto &sv = view.ent().get<HasScrollView>();
  sv.scroll_offset.y = sv.scroll_target.y = 60.f;
  measure_and_stick(view.ent());
  const float header_y = h.find("header")->rect().y;
  const float child_y = h.find("header_child")->rect().y;
  apply_sticky_only();
  CHECK_APPROX(h.find("header")->rect().y, header_y);
  CHECK_APPROX(h.find("header_child")->rect().y, child_y);
}

TEST(sticky_restyle_preserves_sticky_plain_reapply_removes) {
  ImmTestHarness h;
  auto item = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}.with_size(ComponentSize{pixels(50.f), pixels(20.f)})
                      .with_sticky_top(7.f).with_sticky_bottom(3.f));
  CHECK(item.ent().has<HasSticky>());
  CHECK_APPROX(item.ent().get<HasSticky>().top_offset, 7.f);
  imm::detail::apply_restyle(h.context(), item.ent(),
                             ComponentConfig{}.with_color_usage(Theme::Usage::None));
  CHECK(item.ent().has<HasSticky>());
  CHECK(item.ent().get<HasSticky>().top);
  CHECK_APPROX(item.ent().get<HasSticky>().top_offset, 7.f);
  CHECK_APPROX(item.ent().get<HasSticky>().bottom_offset, 3.f);
  imm::detail::apply_restyle(h.context(), item.ent(),
                             ComponentConfig{}.with_sticky_left(9.f));
  CHECK(item.ent().has<HasSticky>());
  CHECK(item.ent().get<HasSticky>().left);
  CHECK(!item.ent().get<HasSticky>().top);
  CHECK_APPROX(item.ent().get<HasSticky>().left_offset, 9.f);
  imm::detail::apply_visuals(h.context(), item.ent(), ComponentConfig{}, false);
  CHECK(!item.ent().has<HasSticky>());
}

TEST(sticky_paints_above_scroll_siblings) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = make_col_view(h);
  auto header = div(h.context(), mk(view.ent(), 1),
                    ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
                        .with_sticky_top().with_debug_name("header"));
  div(h.context(), mk(header.ent(), 2),
      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
          .with_debug_name("header_child"));
  add_rows(h, view.ent(), 10, 3);
  h.layout_only();
  const int header_layer = h.find("header")->render_layer;
  const int row_layer = h.find("row10")->render_layer;
  CHECK(header_layer > row_layer);
  CHECK(h.find("header_child")->render_layer >= header_layer);
  const auto queued_layer = [&](const char *name) {
    const UIComponent *cmp = h.find(name);
    for (const auto &cmd : h.context().render_cmds)
      if (cmp && cmd.id == cmp->id) return cmd.layer;
    return -9999;
  };
  CHECK(queued_layer("header") > queued_layer("row10"));
}

// Real bridges: glide after layout must repin same frame.
TEST(sticky_pipeline_repins_after_scroll_input) {
  ImmTestHarness h;
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  h.root().addComponent<UIEntityMappingCache>();
  EntityHelper::registerSingleton<UIEntityMappingCache>(h.root());
  testing::test_input::detail::test_mode = true;
  testing::input_injector::reset_all();

  const auto build = [&]() {
    h.begin_frame();
    auto view = make_col_view(h);
    auto header = div(h.context(), mk(view.ent(), 1),
                      ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
                          .with_sticky_top().with_debug_name("header"));
    div(h.context(), mk(header.ent(), 2),
        ComponentConfig{}.with_size(ComponentSize{percent(1.f), pixels(20.f)})
            .with_debug_name("header_child"));
    add_rows(h, view.ent(), 10, 10);
    return view.ent().id;
  };

  UIPluginLayoutBridge<ui_test::TestInputAction> layout;
  UIPluginPostLayoutBridge<ui_test::TestInputAction> post_layout;
  const float dt = 1.f / 60.f;

  const EntityID view_id = build();
  auto &sv = UICollectionHolder::getEntityForID(view_id).asE().get<HasScrollView>();
  sv.scroll_smoothing = 0.5f; // glide: ease moves offset halfway each frame
  sv.scroll_target.y = 120.f;

  layout.once(dt);
  post_layout.once(dt);
  CHECK_APPROX(sv.scroll_offset.y, 60.f);
  UIComponent *v = h.find("view");
  CHECK(v != nullptr);
  if (v) {
    auto &view_ent = UICollectionHolder::getEntityForID(view_id).asE();
    CHECK_APPROX(screen_y(h, "row15", view_ent), v->rect().y + 60.f);
    CHECK_APPROX(screen_y(h, "header", view_ent), v->rect().y);
    CHECK_APPROX(screen_y(h, "header_child", view_ent), v->rect().y);
  }

  build();
  layout.once(dt);
  post_layout.once(dt);
  CHECK_APPROX(sv.scroll_offset.y, 90.f);
  v = h.find("view");
  CHECK(v != nullptr);
  if (v) {
    auto &view_ent = UICollectionHolder::getEntityForID(view_id).asE();
    CHECK_APPROX(screen_y(h, "header", view_ent), v->rect().y);
    CHECK_APPROX(screen_y(h, "header_child", view_ent), v->rect().y);
  }

  build();
  layout.once(dt);
  UIComponent *last_row = h.find("row19");
  CHECK(last_row != nullptr);
  if (last_row) {
    auto &row_ent = UICollectionHolder::getEntityForID(last_row->id).asE();
    row_ent.addComponentIfMissing<HasClickListener>([](Entity &) {});
    h.context().set_focus(row_ent.id, FocusSource::Explicit);
  }
  post_layout.once(dt);
  CHECK_APPROX(sv.scroll_offset.y, 120.f);
  v = h.find("view");
  CHECK(v != nullptr);
  if (v) {
    auto &view_ent = UICollectionHolder::getEntityForID(view_id).asE();
    CHECK_APPROX(screen_y(h, "header", view_ent), v->rect().y);
    CHECK_APPROX(screen_y(h, "row19", view_ent) + 20.f,
                 v->rect().y + v->rect().height);
  }

  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = false;
  // Drop singleton registrations owned by harness.
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIEntityMappingCache>());
  UICollectionHolder::get().collection.singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
  UICollectionHolder::get().collection.singletonMap.erase(
      components::get_type_id<UIEntityMappingCache>());
}

int main() { return ui_test::run_registered_tests("sticky_children_test"); }
