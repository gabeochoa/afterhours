// segmented_control_test.cpp
// Regression tests for the imm::segmented_control widget.

#include "ui_test_harness.h"

#include <array>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

struct SegmentedFixture {
  ImmTestHarness h;
  std::array<std::string_view, 3> labels{"Day", "Week", "Month"};
  size_t selected = 1;
  Entity *control = nullptr;
  ComponentConfig last_config{};

  ElementResult build(ComponentConfig config = ComponentConfig{}) {
    last_config = config;
    h.begin_frame();
    auto result = segmented_control(h.context(), mk(h.root(), 0), labels,
                                    selected,
                                    config.with_size(
                                        ComponentSize{pixels(600), pixels(40)})
                                        .with_debug_name("segmented_control"));
    h.layout_only();
    control = &result.ent();
    return result;
  }

  Entity *segment(size_t i) {
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() ==
              fmt::format("segmented_control_segment_{}", i))
        return e.get();
    return nullptr;
  }

  bool click_segment(size_t i) {
    Entity *target = segment(i);
    CHECK(target != nullptr);
    if (!target)
      return false;
    target->get<HasClickListener>().down = true;
    bool changed = static_cast<bool>(build(last_config));
    target->get<HasClickListener>().down = false;
    return changed;
  }
};

} // namespace

TEST(segmented_control_initial_selection_unchanged) {
  SegmentedFixture s;
  auto result = s.build();
  CHECK(!result);
  CHECK(s.selected == 1);
  CHECK(result.as<int>() == 1);
  CHECK(s.control->template has<HasColor>());
  CHECK(s.control->template has<FocusClusterRoot>());
}

TEST(segmented_control_click_another_segment_selects_it) {
  SegmentedFixture s;
  CHECK(!s.build());
  CHECK(s.click_segment(2));
  CHECK(s.selected == 2);
  CHECK(!s.build());
}

TEST(segmented_control_click_selected_segment_is_noop) {
  SegmentedFixture s;
  CHECK(!s.build());
  CHECK(s.selected == 1);
  CHECK(!s.click_segment(1));
  CHECK(s.selected == 1);
}

TEST(segmented_control_empty_labels_safe) {
  ImmTestHarness h;
  std::vector<std::string> empty;
  size_t selected = 0;
  h.begin_frame();
  auto result = segmented_control(
      h.context(), mk(h.root(), 0), empty, selected,
      ComponentConfig{}
          .with_size(ComponentSize{pixels(600), pixels(40)})
          .with_debug_name("segmented_control"));
  h.layout_only();
  CHECK(!result);
  CHECK(selected == 0);
}

TEST(segmented_control_stale_index_clamped) {
  SegmentedFixture s;
  s.selected = 9;
  auto result = s.build();
  CHECK(s.selected == 2);
  CHECK(result.as<int>() == 2);
}

TEST(segmented_control_disabled_never_changes) {
  SegmentedFixture s;
  auto disabled = ComponentConfig{}.with_disabled(true);
  CHECK(!s.build(disabled));
  CHECK(!s.click_segment(0));
  CHECK(s.selected == 1);
  CHECK(!s.build(disabled));
}

TEST(segmented_control_equal_widths_inside_root) {
  SegmentedFixture s;
  CHECK(!s.build());
  UIComponent *root = s.h.find("segmented_control");
  UIComponent *s0 = s.h.find("segmented_control_segment_0");
  UIComponent *s1 = s.h.find("segmented_control_segment_1");
  UIComponent *s2 = s.h.find("segmented_control_segment_2");
  CHECK(root && s0 && s1 && s2);
  if (!root || !s0 || !s1 || !s2)
    return;
  CHECK_APPROX(s0->rect().width, s1->rect().width);
  CHECK_APPROX(s1->rect().width, s2->rect().width);
  const float right = root->rect().x + root->rect().width;
  for (UIComponent *seg : {s0, s1, s2}) {
    CHECK(seg->rect().x >= root->rect().x - 0.5f);
    CHECK(seg->rect().x + seg->rect().width <= right + 0.5f);
    CHECK(seg->rect().y >= root->rect().y - 0.5f);
    CHECK(seg->rect().y + seg->rect().height <=
          root->rect().y + root->rect().height + 0.5f);
  }
}

int main() { return ui_test::run_registered_tests("segmented_control tests"); }
