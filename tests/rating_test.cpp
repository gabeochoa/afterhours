// rating_test.cpp
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

struct RatingBuild {
  ImmTestHarness &h;
  Entity *root = nullptr;
  int value = 0;
  int max_value = 5;
  ComponentConfig config = ComponentConfig();
  bool allow_clear = true;
  bool last_changed = false;

  explicit RatingBuild(ImmTestHarness &hh) : h(hh) {
    config.with_size(ComponentSize{pixels(220), pixels(44)})
        .with_debug_name("rating");
  }

  void build() {
    h.begin_frame();
    auto result =
        rating(h.context(), mk(h.root(), 0), value, max_value, config,
               allow_clear);
    root = &result.ent();
    last_changed = static_cast<bool>(result);
  }

  Entity &star_entity(int i) {
    return UICollectionHolder::getEntityForID(
               root->get<UIComponent>().children[static_cast<size_t>(i)])
        .asE();
  }

  void click_star(int i) {
    Entity &target = star_entity(i);
    target.get<HasClickListener>().down = true;
    build();
    target.get<HasClickListener>().down = false;
  }
};

TEST(rating_star_entities_and_initial_value) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 3;
  b.build();
  h.layout_only();
  CHECK(b.value == 3);
  CHECK(!b.last_changed);
  CHECK(h.find("rating_star_0") != nullptr);
  CHECK(h.find("rating_star_4") != nullptr);
  CHECK(h.find("rating_star_5") == nullptr);
}

TEST(rating_click_sets_value) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 0;
  b.build();
  b.click_star(2);
  CHECK(b.value == 3);
  CHECK(b.last_changed);
}

TEST(rating_click_top_star_clears_when_allowed) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 3;
  b.allow_clear = true;
  b.build();
  b.click_star(2);
  CHECK(b.value == 0);
  CHECK(b.last_changed);
}

TEST(rating_click_top_star_keeps_when_no_clear) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 3;
  b.allow_clear = false;
  b.build();
  b.click_star(2);
  CHECK(b.value == 3);
}

TEST(rating_external_value_syncs) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 1;
  b.build();
  b.value = 4;
  b.build();
  CHECK(b.value == 4);
  CHECK(!b.last_changed);
  auto root_cmp = b.root->get<HasAccessibility>().value;
  CHECK(root_cmp == "4 of 5");
}

TEST(rating_clamps_max_and_value_high) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 99;
  b.max_value = 99;
  b.config.with_size(ComponentSize{children(480), pixels(44)});
  b.build();
  CHECK(b.value == 10);
  h.layout_only();
  CHECK(h.find("rating_star_9") != nullptr);
  CHECK(h.find("rating_star_10") == nullptr);
}

TEST(rating_clamps_max_and_value_low) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = -3;
  b.max_value = 0;
  b.build();
  CHECK(b.value == 0);
  h.layout_only();
  CHECK(h.find("rating_star_0") != nullptr);
  CHECK(h.find("rating_star_1") == nullptr);
}

TEST(rating_disabled_blocks_changes) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 1;
  b.config.with_disabled(true);
  b.build();
  b.click_star(3);
  CHECK(b.value == 1);
}

TEST(rating_default_star_size_and_geometry) {
  ImmTestHarness h;
  RatingBuild b(h);
  int value = 2;
  h.begin_frame();
  auto result = rating(h.context(), mk(h.root(), 0), value, 5,
                       ComponentConfig{}.with_debug_name("rating"));
  Entity &root = result.ent();
  h.layout_only();
  auto root_rect = root.get<UIComponent>().rect();
  float first_width = 0.f;
  for (int i = 0; i < 5; ++i) {
    UIComponent *star = h.find(fmt::format("rating_star_{}", i));
    CHECK(star != nullptr);
    if (!star)
      continue;
    CHECK_APPROX(star->rect().width, 36.f);
    CHECK_APPROX(star->rect().height, 36.f);
    if (i == 0)
      first_width = star->rect().width;
    else
      CHECK_APPROX(star->rect().width, first_width);
    CHECK(star->rect().x >= root_rect.x - 1.f);
    CHECK(star->rect().y >= root_rect.y - 1.f);
    CHECK(star->rect().x + star->rect().width <=
          root_rect.x + root_rect.width + 1.f);
    CHECK(star->rect().y + star->rect().height <=
          root_rect.y + root_rect.height + 1.f);
  }
}

TEST(rating_config_height_respected) {
  ImmTestHarness h;
  int value = 1;
  h.begin_frame();
  rating(h.context(), mk(h.root(), 0), value, 5,
         ComponentConfig{}
             .with_size(ComponentSize{pixels(260), pixels(48)})
             .with_debug_name("rating"));
  h.layout_only();
  UIComponent *star = h.find("rating_star_0");
  CHECK(star != nullptr);
  if (star) {
    CHECK_APPROX(star->rect().width, 48.f);
    CHECK_APPROX(star->rect().height, 48.f);
  }
}

TEST(rating_star_clamps_to_pixel_width) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 3;
  b.build();
  h.layout_only();
  auto root_rect = b.root->get<UIComponent>().rect();
  for (int i = 0; i < 5; ++i) {
    UIComponent *star = h.find(fmt::format("rating_star_{}", i));
    CHECK(star != nullptr);
    if (!star)
      continue;
    CHECK_APPROX(star->rect().width, 40.8f);
    CHECK_APPROX(star->rect().height, 40.8f);
    CHECK(star->rect().x + star->rect().width <=
          root_rect.x + root_rect.width + 1.f);
  }
}

TEST(rating_star_clamps_on_narrow_root) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.config.with_size(ComponentSize{pixels(100), pixels(44)});
  b.build();
  h.layout_only();
  auto root_rect = b.root->get<UIComponent>().rect();
  for (int i = 0; i < 5; ++i) {
    UIComponent *star = h.find(fmt::format("rating_star_{}", i));
    CHECK(star != nullptr);
    if (!star)
      continue;
    CHECK_APPROX(star->rect().width, 16.8f);
    CHECK(star->rect().x + star->rect().width <=
          root_rect.x + root_rect.width + 1.f);
  }
}

TEST(rating_star_clamp_uses_config_gap) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.config.with_gap(pixels(10.f));
  b.build();
  h.layout_only();
  UIComponent *first = h.find("rating_star_0");
  UIComponent *second = h.find("rating_star_1");
  CHECK(first != nullptr);
  CHECK(second != nullptr);
  if (first && second) {
    CHECK_APPROX(first->rect().width, 36.f);
    CHECK_APPROX(second->rect().x - (first->rect().x + first->rect().width),
                 10.f);
  }
}

TEST(rating_star_clamp_accounts_for_padding) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.config.with_padding(Padding::all(pixels(10.f)));
  b.build();
  h.layout_only();
  auto root_rect = b.root->get<UIComponent>().rect();
  UIComponent *last = h.find("rating_star_4");
  CHECK(last != nullptr);
  if (last) {
    CHECK_APPROX(last->rect().width, 24.f);
    CHECK_APPROX(last->rect().height, 24.f);
    CHECK(last->rect().x + last->rect().width <=
          root_rect.x + root_rect.width - 10.f + 1.f);
    CHECK(last->rect().y >= root_rect.y + 10.f - 1.f);
    CHECK(last->rect().y + last->rect().height <=
          root_rect.y + root_rect.height - 10.f + 1.f);
  }
}

TEST(rating_stars_join_tray_with_names) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 3;
  b.build();
  h.layout_only();
  CHECK(b.root->has<HasTray>());
  CHECK(b.root->has<HasAccessibility>());
  if (b.root->has<HasAccessibility>()) {
    CHECK(b.root->get<HasAccessibility>().role == AccessibleRole::Slider);
    CHECK(b.root->get<HasAccessibility>().value == "3 of 5");
  }
  for (int i = 0; i < 5; ++i) {
    Entity &star = b.star_entity(i);
    CHECK(!star.has<SkipWhenTabbing>());
    CHECK(!h.context().is_tab_focusable(star));
    CHECK(h.context().is_pointer_focusable(star));
    CHECK(star.has<HasAccessibility>());
    if (star.has<HasAccessibility>()) {
      CHECK(star.get<HasAccessibility>().role == AccessibleRole::Button);
      CHECK(star.get<HasAccessibility>().name ==
            fmt::format("Rate {} of 5", i + 1));
    }
  }
}

#ifdef AFTER_HOURS_BACKEND_NONE
static void check_empty_star_edges(bool batched) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 2;
  b.build();
  auto &calls = batched ? h.render_batched() : h.render();
  CHECK(!calls.empty());
  auto lines = h.drawn("line");
  auto tris = h.drawn("triangle");
  for (int i = 0; i < 5; ++i) {
    Entity &star = b.star_entity(i);
    auto r = star.get<UIComponent>().rect();
    const float cx = r.x + r.width * 0.5f;
    const float cy = r.y + r.height * 0.5f;
    std::vector<DrawCall> edges;
    int star_tris = 0;
    for (const auto &line : lines)
      if (line.entity_id == star.id)
        edges.push_back(line);
    for (const auto &tri : tris)
      if (tri.entity_id == star.id)
        ++star_tris;
    if (i < 2) {
      CHECK(star_tris == 10);
      CHECK(edges.empty());
      continue;
    }
    CHECK(star_tris == 0);
    CHECK(edges.size() == 10);
    for (const auto &edge : edges) {
      const float ex = edge.rect.x + edge.rect.width;
      const float ey = edge.rect.y + edge.rect.height;
      CHECK((edge.rect.x - cx) * (edge.rect.x - cx) +
                (edge.rect.y - cy) * (edge.rect.y - cy) >
            4.f);
      CHECK((ex - cx) * (ex - cx) + (ey - cy) * (ey - cy) > 4.f);
    }
    for (size_t k = 1; k < edges.size(); ++k) {
      CHECK_APPROX(edges[k].rect.x,
                   edges[k - 1].rect.x + edges[k - 1].rect.width);
      CHECK_APPROX(edges[k].rect.y,
                   edges[k - 1].rect.y + edges[k - 1].rect.height);
    }
    if (edges.size() == 10) {
      CHECK_APPROX(edges.back().rect.x + edges.back().rect.width,
                   edges.front().rect.x);
      CHECK_APPROX(edges.back().rect.y + edges.back().rect.height,
                   edges.front().rect.y);
    }
  }
}
#endif

TEST(rating_empty_stars_draw_outer_edges_only) {
#ifdef AFTER_HOURS_BACKEND_NONE
  check_empty_star_edges(false);
#endif
}

TEST(rating_empty_stars_draw_outer_edges_only_batched) {
#ifdef AFTER_HOURS_BACKEND_NONE
  check_empty_star_edges(true);
#endif
}

TEST(rating_render_emits_triangle_calls) {
#ifdef AFTER_HOURS_BACKEND_NONE
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 3;
  b.build();
  auto &calls = h.render();
  CHECK(!calls.empty());
  auto tris = h.drawn("triangle");
  CHECK(!tris.empty());
#endif
}

TEST(rating_is_one_tray_stop_and_arrows_change_the_value) {
  ImmTestHarness h;
  RatingBuild b(h);
  b.value = 0;
  b.build();
  h.layout_only();
  CHECK(b.root->has<HasTray>());
  CHECK(!b.root->has<FocusClusterRoot>());
  for (int i = 0; i < 5; ++i)
    CHECK(!h.context().is_tab_focusable(b.star_entity(i)));
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  h.context().set_focus(b.root->id, FocusSource::Explicit);
  HandleTrayNavigation<ui_test::TestInputAction> nav;
  nav.once(0.f);
  h.context().last_action = ui_test::TestInputAction::WidgetRight;
  nav.for_each_with(*b.root, b.root->get<UIComponent>(),
                    b.root->get<HasTray>(), 0.016f);
  ComputeVisualFocusId<ui_test::TestInputAction> derive;
  derive.for_each_with(h.context_entity(), h.context(), 0.f);
  CHECK(h.context().visual_focus_id != b.root->id);
  b.build();
  CHECK(b.value == 1);
  CHECK(b.last_changed);
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

TEST(rating_hover_preview_read_only_and_colour) {
  ImmTestHarness h;
  int value = 1;
  RatingOptions options;
  options.filled_color = Color{1, 2, 3, 255};
  const auto emit = [&] {
    h.begin_frame();
    auto result = rating(
        h.context(), mk(h.root(), 0), value, 5,
        ComponentConfig{}.with_debug_name("rating"), options);
    h.layout_only();
    return result;
  };
  auto result = emit();
  Entity &root = result.ent();
  h.context().hot_id = root.get<HasRatingState>().star_ids[3];
  emit();
  CHECK(root.get<HasRatingState>().hover_value == 4);
  CHECK(value == 1);
#ifdef AFTER_HOURS_BACKEND_NONE
  auto &calls = h.render();
  (void)calls;
  bool custom = false;
  for (const auto &call : h.drawn("triangle"))
    custom = custom || (call.color.r == 1 && call.color.g == 2);
  CHECK(custom);
#endif
  options.read_only = true;
  emit();
  CHECK(root.has<SkipWhenTabbing>());
  for (EntityID id : root.get<HasRatingState>().star_ids)
    CHECK(!UICollectionHolder::getEntityForID(id)
               .asE()
               .has<HasClickListener>());
}

int main() {
  return ui_test::run_registered_tests("rating");
}
