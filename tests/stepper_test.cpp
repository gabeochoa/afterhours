// stepper_test.cpp
// Regression tests for the imm::stepper widget.
//
// Build (from the afterhours repo root):
//   clang++ -std=c++23 -I.. -Ivendor examples/stepper_test.cpp -o /tmp/t && /tmp/t
//
// Covers the multi-visible label separation bug: a stepper showing
// prev/current/next placed its labels in a children()-sized container with
// SpaceAround; with no free space the labels butt together ("Healer" +
// "Warrior" + "Mage" -> "HealerWarriorMage"). The fix adds a gap when
// num_visible > 1; this also exercised the Dim::Children + flex_gap sizing fix
// (a children()-sized container must include gaps in its width).

#include "ui_test_harness.h"

#if !defined(_WIN32) && !defined(NDEBUG)
#include <csignal>
#include <cstdio>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

// With num_visible == 3 the label container is wider than the sum of its
// labels (i.e. there is real separation between them).
TEST(stepper_multi_visible_labels_separated) {
  ImmTestHarness h;
  std::vector<std::string> opts = {"Healer", "Warrior", "Mage"};
  size_t idx = 1;

  stepper(h.context(), mk(h.root(), 0), opts, idx,
          ComponentConfig{}
              .with_size(ComponentSize{pixels(400), pixels(56)})
              // ComponentConfig defaults to a 50px font; three labels at that
              // size do not fit in 400px and the stepper legitimately reports
              // an overflow. Pick a size a real caller would use.
              .with_font(UIComponent::DEFAULT_FONT, pixels(18))
              .with_debug_name("st"),
          /*num_visible=*/3);
  h.layout_only();

  UIComponent *labels = h.find("stepper_labels");
  CHECK(labels != nullptr);
  if (labels) {
    float sum_children = 0.f;
    for (EntityID cid : labels->children) {
      auto &c = AutoLayout::to_cmp_static(cid);
      sum_children += c.rect().width;
    }
    // Container is wider than the labels by the inter-label gaps.
    CHECK(labels->rect().width > sum_children + 1.f);
    // Three labels are visible (prev/current/next).
    CHECK(labels->children.size() == 3);
  }
}

// Default single-visible stepper shows exactly one value and adds no gap.
TEST(stepper_single_visible_no_gap) {
  ImmTestHarness h;
  std::vector<std::string> opts = {"Low", "Medium", "High"};
  size_t idx = 1;

  stepper(h.context(), mk(h.root(), 0), opts, idx,
          ComponentConfig{}
              .with_size(ComponentSize{pixels(300), pixels(48)})
              .with_debug_name("st"));
  h.layout_only();

  UIComponent *labels = h.find("stepper_labels");
  CHECK(labels != nullptr);
  if (labels) {
    CHECK(labels->children.size() == 1); // only the current value
    float sum_children = 0.f;
    for (EntityID cid : labels->children) {
      auto &c = AutoLayout::to_cmp_static(cid);
      sum_children += c.rect().width;
    }
    // No gap for a single label: container width == the one label's width.
    CHECK_APPROX(labels->rect().width, sum_children);
  }
}

TEST(stepper_frame_border_is_not_repeated_on_values_or_arrows) {
  ImmTestHarness h;
  std::vector<std::string> options{"Low", "Medium", "High"};
  size_t index = 1;
  auto result = stepper(h.context(), mk(h.root(), 0), options, index,
      ComponentConfig{}.with_size({pixels(360), pixels(48)})
          .with_font(UIComponent::DEFAULT_FONT, pixels(18))
          .with_border(Color{220, 170, 70, 255}, 2), 3);
  h.layout_only();
  CHECK(result.ent().has<HasBorder>());
  CHECK(result.ent().get<HasBorder>().border.has_border());
  const auto check_children = [&](auto &&self, Entity &parent) -> void {
    for (const auto id : parent.get<UIComponent>().children) {
      auto &child = AutoLayout::to_ent_static(id);
      CHECK(!child.has<HasBorder>() || !child.get<HasBorder>().border.has_border());
      self(self, child);
    }
  };
  check_children(check_children, result.ent());
}

TEST(stepper_keyboard_changes_survive_the_next_build_and_are_consumed_once) {
  ImmTestHarness h;
  std::vector<std::string> options{"Top left", "Top right", "Bottom left",
                                   "Bottom right", "Bottom center"};
  size_t index = 4;
  const auto build = [&] {
    h.begin_frame();
    auto result = stepper(h.context(), mk(h.root(), 0), options, index,
        ComponentConfig{}.with_size({pixels(360), pixels(48)})
            .with_font(UIComponent::DEFAULT_FONT, pixels(18)));
    h.layout_only();
    return result;
  };
  auto first = build();
  CHECK(!first);
  auto &entity = first.ent();
  CHECK(can_be_focused(h.context(), entity));
  auto &listener = entity.get<HasLeftRightListener>();
  listener.cb(entity, 1);
  CHECK(index == 4);
  CHECK(entity.get<HasStepperState>().index == 0);
  auto right = build();
  CHECK(right);
  CHECK(index == 0);
  CHECK(!entity.get<HasStepperState>().changed_since);
  auto *value = h.find("stepper_value");
  CHECK(value != nullptr);
  if (value)
    CHECK(AutoLayout::to_ent_static(value->id).get<HasLabel>().label == "Top left");
  CHECK(!build());
  CHECK(index == 0);
  listener.cb(entity, -1);
  CHECK(build());
  CHECK(index == 4);
  CHECK(!build());
  index = 2;
  CHECK(!build());
  CHECK(entity.get<HasStepperState>().index == 2);
  listener.cb(entity, 1);
  listener.cb(entity, 1);
  CHECK(build());
  CHECK(index == 4);
  listener.cb(entity, -1);
  options.resize(2);
  CHECK(build());
  CHECK(index == 1);
  CHECK(entity.get<HasStepperState>().num_options == 2);
}

TEST(stepper_system_uses_press_and_configured_repeat_instead_of_every_held_frame) {
  ImmTestHarness h;
  using Action = ui_test::TestInputAction;
  std::vector<std::string> options{"Top left", "Top right", "Bottom left",
                                   "Bottom right", "Bottom center"};
  size_t index = 4;
  const auto build = [&] {
    h.begin_frame();
    auto result = stepper(h.context(), mk(h.root(), 0), options, index,
        ComponentConfig{}.with_size({pixels(360), pixels(48)})
            .with_font(UIComponent::DEFAULT_FONT, pixels(18)));
    h.layout_only();
    return result;
  };
  auto &entity = build().ent();
  auto &context = h.context();
  context.set_focus(entity.id);
  HandleLeftRight<Action> system;
  system.context = &context;
  const auto frame = [&](Action action, bool pressed, bool held, bool repeat) {
    const auto bit = magic_enum::enum_index(action).value();
    context.last_action = pressed ? action : Action::None;
    context.all_actions.reset();
    context.all_actions_repeat.reset();
    context.all_actions[bit] = held;
    context.all_actions_repeat[bit] = repeat;
    entity.get<UIComponent>().was_rendered_to_screen = true;
    system.for_each_with(entity, entity.get<UIComponent>(),
                         entity.get<HasLeftRightListener>(), 1.f / 60);
    const bool changed = build();
    CHECK(context.has_focus(entity.id));
    return changed;
  };
  CHECK(frame(Action::WidgetRight, true, true, false));
  CHECK(index == 0);
  for (int i = 0; i < 4; ++i) {
    CHECK(!frame(Action::WidgetRight, false, true, false));
    CHECK(index == 0);
  }
  CHECK(frame(Action::WidgetRight, false, true, true));
  CHECK(index == 1);
  CHECK(!context.all_actions_repeat[magic_enum::enum_index(Action::WidgetRight).value()]);
  CHECK(!frame(Action::WidgetRight, false, true, false));
  CHECK(index == 1);
  CHECK(!frame(Action::WidgetRight, false, false, false));
  CHECK(frame(Action::WidgetLeft, true, true, false));
  CHECK(index == 0);
  CHECK(!frame(Action::WidgetLeft, false, true, false));
  CHECK(frame(Action::WidgetLeft, false, true, true));
  CHECK(index == 4);
}

TEST(slider_held_key_paces_by_repeat_not_frames) {
  ImmTestHarness h;
  using Action = ui_test::TestInputAction;
  float value = .5f;
  slider(h.context(), mk(h.root(), 0), value,
      ComponentConfig{}.with_size({pixels(300), pixels(40)}));
  h.layout_only();
  Entity *control = nullptr;
  for (const auto &entity : h.coll.get_entities()) {
    if (entity && entity->has<HasSliderState>() && entity->has<HasLeftRightListener>()) {
      control = entity.get();
      break;
    }
  }
  CHECK(control != nullptr);
  if (!control) return;
  auto &context = h.context();
  context.set_focus(control->id);
  HandleLeftRight<Action> system;
  system.context = &context;
  control->get<UIComponent>().was_rendered_to_screen = true;
  const auto bit = magic_enum::enum_index(Action::WidgetRight).value();
  const auto frame = [&](bool pressed, bool repeat) {
    context.last_action = pressed ? Action::WidgetRight : Action::None;
    context.all_actions.reset();
    context.all_actions_repeat.reset();
    context.all_actions[bit] = true;
    context.all_actions_repeat[bit] = repeat;
    system.for_each_with(*control, control->get<UIComponent>(),
                         control->get<HasLeftRightListener>(), 1.f / 60);
  };
  frame(true, false);
  CHECK(std::abs(control->get<HasSliderState>().value - .51f) < .0001f);
  // Held with no repeat tick: value must not move, whatever the frame rate.
  for (int i = 0; i < 5; ++i) {
    frame(false, false);
    CHECK(std::abs(control->get<HasSliderState>().value - .51f) < .0001f);
  }
  frame(false, true);
  CHECK(std::abs(control->get<HasSliderState>().value - .52f) < .0001f);
}

// A held slider key must advance the value about the same per second at low
// and high frame rates: the count comes from the same input::Repeat pacing
// the input system feeds into pressed_or_repeat.
TEST(slider_repeat_rate_is_frame_rate_independent) {
  const auto steps_per_second = [](int fps) {
    input::Repeat repeat{.delay = 0.25f, .rate = 0.05f};
    const float dt = 1.f / static_cast<float>(fps);
    int fires = 0;
    for (int frame = 0; frame < fps; ++frame) fires += repeat.tick(true, dt);
    return fires;
  };
  const int at30 = steps_per_second(30);
  const int at120 = steps_per_second(120);
  CHECK(std::abs(at30 - at120) <= 1);
  CHECK(at30 >= 16 && at30 <= 17);
}

// Empty containers must not divide by zero (GAPS: empty containers).
TEST(button_group_with_no_labels_is_a_noop) {
  ImmTestHarness h;
  const std::array<std::string_view, 0> empty{};
  h.begin_frame();
  auto result = button_group(h.context(), mk(h.root(), 0), empty,
                             ComponentConfig{}
                                 .with_size({pixels(300), pixels(40)})
                                 .with_flex_direction(FlexDirection::Row));
  h.layout_only();
  CHECK(!result);
  CHECK(result.as<int>() == -1);

  const std::array<std::string_view, 2> labels{"a", "b"};
  h.begin_frame();
  auto filled = button_group(h.context(), mk(h.root(), 1), labels,
                             ComponentConfig{}
                                 .with_size({pixels(300), pixels(40)})
                                 .with_flex_direction(FlexDirection::Row));
  h.layout_only();
  CHECK(!filled);
  CHECK(filled.as<int>() == -1);
  CHECK(filled.ent().get<UIComponent>().children.size() == 2);
}

TEST(stepper_with_no_options_is_inert) {
  ImmTestHarness h;
  std::vector<std::string> options{"Low", "Medium", "High"};
  size_t index = 1;
  const auto build = [&] {
    h.begin_frame();
    auto result = stepper(h.context(), mk(h.root(), 0), options, index,
                          ComponentConfig{}
                              .with_size({pixels(360), pixels(48)})
                              .with_font(UIComponent::DEFAULT_FONT,
                                         pixels(18)));
    h.layout_only();
    return result;
  };
  auto first = build();
  auto &entity = first.ent();
  auto &listener = entity.get<HasLeftRightListener>();

  options.clear();
  CHECK(!build());
  CHECK(index == 1);
  CHECK(entity.get<HasStepperState>().num_options == 0);
  listener.cb(entity, 1);
  CHECK(entity.get<HasStepperState>().index == 1);
  CHECK(!entity.get<HasStepperState>().changed_since);

  options = {"Only"};
  CHECK(!build());
  CHECK(index == 0);
  CHECK(entity.get<HasStepperState>().num_options == 1);
}

TEST(stepper_index_helpers_wrap_around) {
  CHECK(imm::detail::prev_index(0, 3) == 2);
  CHECK(imm::detail::prev_index(2, 3) == 1);
  CHECK(imm::detail::next_index(1, 3) == 2);
  CHECK(imm::detail::next_index(2, 3) == 0);
}

#if !defined(_WIN32) && !defined(NDEBUG)
TEST(stepper_index_helpers_assert_on_empty_total) {
  std::fflush(nullptr);
  const pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    (void)imm::detail::next_index(0, 0);
    _exit(0);
  }
  if (pid > 0) {
    int status = 0;
    CHECK(waitpid(pid, &status, 0) == pid);
    CHECK(WIFSIGNALED(status));
    if (WIFSIGNALED(status))
      CHECK(WTERMSIG(status) == SIGABRT);
  }
}
#endif

namespace {
bool arrow_disabled(ImmTestHarness &h, const char *name) {
  auto *cmp = h.find(name);
  return cmp && ui::is_disabled(AutoLayout::to_ent_static(cmp->id));
}
} // namespace

TEST(clamped_stepper_stops_at_both_ends) {
  ImmTestHarness h;
  std::vector<std::string> options{"Page 1", "Page 2", "Page 3"};
  size_t index = 0;
  const auto build = [&] {
    h.begin_frame();
    auto result = stepper(h.context(), mk(h.root(), 0), options, index,
                          ComponentConfig{}
                              .with_size({pixels(360), pixels(48)})
                              .with_font(UIComponent::DEFAULT_FONT, pixels(18)),
                          1, StepperEnds::Clamp);
    h.layout_only();
    return result;
  };
  auto &entity = build().ent();
  auto &listener = entity.get<HasLeftRightListener>();

  CHECK(arrow_disabled(h, "stepper_left"));
  CHECK(!arrow_disabled(h, "stepper_right"));
  listener.cb(entity, -1);
  CHECK(!build());
  CHECK(index == 0);

  listener.cb(entity, 1);
  CHECK(build());
  CHECK(index == 1);
  CHECK(!arrow_disabled(h, "stepper_left"));
  CHECK(!arrow_disabled(h, "stepper_right"));

  listener.cb(entity, 1);
  CHECK(build());
  CHECK(index == 2);
  CHECK(!arrow_disabled(h, "stepper_left"));
  CHECK(arrow_disabled(h, "stepper_right"));
  listener.cb(entity, 1);
  listener.cb(entity, 1);
  CHECK(!build());
  CHECK(index == 2);

  // A stale index past the end lands on the end, where a wrapping stepper
  // would fold 7 back to 1.
  index = 7;
  CHECK(!build());
  CHECK(index == 2);
}

TEST(wrapping_stepper_keeps_both_arrows_and_its_modulo) {
  ImmTestHarness h;
  std::vector<std::string> options{"Low", "Medium", "High"};
  size_t index = 7;
  h.begin_frame();
  stepper(h.context(), mk(h.root(), 0), options, index,
          ComponentConfig{}
              .with_size({pixels(360), pixels(48)})
              .with_font(UIComponent::DEFAULT_FONT, pixels(18)));
  h.layout_only();
  CHECK(index == 1);
  index = 0;
  h.begin_frame();
  stepper(h.context(), mk(h.root(), 0), options, index,
          ComponentConfig{}
              .with_size({pixels(360), pixels(48)})
              .with_font(UIComponent::DEFAULT_FONT, pixels(18)));
  h.layout_only();
  CHECK(!arrow_disabled(h, "stepper_left"));
  CHECK(!arrow_disabled(h, "stepper_right"));
}

TEST(clamped_stepper_shows_no_neighbour_past_the_end) {
  ImmTestHarness h;
  std::vector<std::string> options{"One", "Two", "Three"};
  size_t index = 0;
  const auto labels = [&] {
    std::vector<std::string> out;
    auto *container = h.find("stepper_labels");
    if (!container) return out;
    for (EntityID cid : container->children) {
      Entity &slot = AutoLayout::to_ent_static(cid);
      out.push_back(slot.has<HasLabel>() ? slot.get<HasLabel>().label : "");
    }
    return out;
  };
  const auto build = [&] {
    h.begin_frame();
    stepper(h.context(), mk(h.root(), 0), options, index,
            ComponentConfig{}
                .with_size({pixels(420), pixels(48)})
                .with_font(UIComponent::DEFAULT_FONT, pixels(18)),
            3, StepperEnds::Clamp);
    h.layout_only();
  };
  build();
  CHECK(labels() == (std::vector<std::string>{"", "One", "Two"}));
  index = 2;
  build();
  CHECK(labels() == (std::vector<std::string>{"Two", "Three", ""}));
}

TEST(clamped_integer_stepper_stops_at_its_range) {
  ImmTestHarness h;
  int page = 400;
  const auto build = [&] {
    h.begin_frame();
    auto result = integer_stepper(
        h.context(), mk(h.root(), 0), page, 1, 400,
        ComponentConfig{}
            .with_size({pixels(300), pixels(48)})
            .with_font(UIComponent::DEFAULT_FONT, pixels(18)),
        StepperEnds::Clamp);
    h.layout_only();
    return result;
  };
  auto &entity = build().ent();
  CHECK(arrow_disabled(h, "stepper_right"));
  entity.get<HasLeftRightListener>().cb(entity, 1);
  CHECK(!build());
  CHECK(page == 400);
  page = 1;
  build();
  CHECK(arrow_disabled(h, "stepper_left"));
  entity.get<HasLeftRightListener>().cb(entity, -1);
  CHECK(!build());
  CHECK(page == 1);
}

TEST(single_clamped_option_disables_both_arrows) {
  ImmTestHarness h;
  std::vector<std::string> options{"Only"};
  size_t index = 0;
  h.begin_frame();
  stepper(h.context(), mk(h.root(), 0), options, index,
          ComponentConfig{}
              .with_size({pixels(300), pixels(48)})
              .with_font(UIComponent::DEFAULT_FONT, pixels(18)),
          1, StepperEnds::Clamp);
  h.layout_only();
  CHECK(arrow_disabled(h, "stepper_left"));
  CHECK(arrow_disabled(h, "stepper_right"));
}

namespace {
bool same_color(const std::optional<Color> &a, Color b) {
  return a && a->r == b.r && a->g == b.g && a->b == b.b && a->a == b.a;
}
} // namespace
TEST(stepper_neighbor_style_reaches_only_the_neighbors) {
  ImmTestHarness h;
  std::vector<std::string> opts = {"Healer", "Warrior", "Mage"};
  size_t idx = 1;
  const Color neighbor_color{40, 180, 220, 255};
  auto build = [&](StepperNeighborStyle style) {
    h.begin_frame();
    stepper(h.context(), mk(h.root(), 0), opts, idx,
            ComponentConfig{}
                .with_size(ComponentSize{pixels(420), pixels(56)})
                .with_font(UIComponent::DEFAULT_FONT, pixels(20))
                .with_debug_name("st"),
            /*num_visible=*/3, style);
    h.layout_only();
    UIComponent *labels = h.find("stepper_labels");
    CHECK(labels != nullptr && labels->children.size() == 3);
    std::vector<Entity *> out;
    for (EntityID cid : labels->children)
      out.push_back(&AutoLayout::to_ent_static(cid));
    return out; // prev, current, next
  };

  auto styled = build({.text_color = neighbor_color,
                       .font_size = pixels(12),
                       .opacity = 0.5f});
  for (size_t i : {0u, 2u}) {
    CHECK(same_color(styled[i]->get<HasLabel>().explicit_text_color, neighbor_color));
    CHECK_APPROX(styled[i]->get<UIComponent>().font_size.value, 12.f);
    CHECK(styled[i]->has<HasOpacity>());
    CHECK_APPROX(styled[i]->get<HasOpacity>().value, 0.5f);
  }
  // The current value keeps the stepper's own size and full opacity.
  CHECK_APPROX(styled[1]->get<UIComponent>().font_size.value, 20.f);
  CHECK(!same_color(styled[1]->get<HasLabel>().explicit_text_color, neighbor_color));
  CHECK(!styled[1]->has<HasOpacity>() ||
        styled[1]->get<HasOpacity>().value == 1.f);
  // Neighbors are measurably smaller, not just recoloured.
  CHECK(styled[0]->get<UIComponent>().rect().width <
        styled[1]->get<UIComponent>().rect().width);

  // An empty style is the old behaviour, field for field.
  auto plain = build({});
  CHECK_APPROX(plain[0]->get<UIComponent>().font_size.value, 20.f);
  CHECK(same_color(plain[0]->get<HasLabel>().explicit_text_color,
                   h.context().theme.font_muted));
  CHECK(!plain[0]->has<HasOpacity>() ||
        plain[0]->get<HasOpacity>().value == 1.f);

  // Out-of-range opacity clamps instead of wrapping the alpha.
  auto over = build({.opacity = 4.f});
  CHECK(!over[0]->has<HasOpacity>() || over[0]->get<HasOpacity>().value <= 1.f);
}

TEST(ref_components_collect_then_apply_and_tag_stream) {
  // WMT:382 plus the two rows that turned out to be done already: the bool
  // tag setter and for_each_stream as the tag gen_for_each. This pins all
  // three through the query a system would actually write.
  EntityCollection ec;
  struct Health : BaseComponent { int hp = 10; };
  enum class Mark : TagId { Hurt = 3 };
  for (int i = 0; i < 4; ++i) {
    Entity &e = ec.createEntity();
    e.addComponent<Health>().hp = 10 + i;
    e.setTag(Mark::Hurt, i % 2 == 0);
  }
  ec.merge_entity_arrays();

  RefComponents<Health> hurt =
      EntityQuery(ec).whereHasTag(Mark::Hurt).gen_as<Health>();
  CHECK(hurt.size() == 2);
  for (RefComponent<Health> health : hurt)
    health.get().hp -= 5;

  int total = 0;
  EntityQuery(ec).whereHasTag(Mark::Hurt).for_each_stream(
      [&](Entity &e) { total += e.get<Health>().hp; });
  CHECK(total == 5 + 7);
  // Untouched entities kept their health.
  CHECK(EntityQuery(ec).gen_count() == 4);
}

int main() { return ui_test::run_registered_tests("stepper tests"); }
