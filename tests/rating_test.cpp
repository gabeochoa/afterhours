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

  void click_star(int i) {
    Entity &target = UICollectionHolder::getEntityForID(
                         root->get<UIComponent>().children[static_cast<size_t>(i)])
                         .asE();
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

int main() {
  return ui_test::run_registered_tests("rating");
}
