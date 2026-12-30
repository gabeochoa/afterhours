#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static void check_marks(bool batched) {
  ui_test::ImmTestHarness h;
  h.render_font()->load_font("custom", get_default_font());
  for (int phase = 0; phase < 5; ++phase) {
    h.begin_frame();
    std::array<EntityID, 3> ids{};
    for (int i = 0; i < 3; ++i) {
      const float size = 44.f * static_cast<float>(i + 1);
      auto parent = div(h.context(), mk(h.root(), i), ComponentConfig{}
          .with_size({pixels(160), pixels(160)}).with_absolute_position(i * 200.f, 0)
          .with_opacity(.5f));
      auto style = ComponentConfig{}.with_size({pixels(size), pixels(size)})
          .with_font("custom", pixels(12 + i * 30.f))
          .with_custom_text_color({200, 160, 120, 255}).with_text_inset(0)
          .with_disabled(i == 2).with_opacity(.5f);
      if (phase == 2) style.with_checkbox_indicators("yes", "no");
      if (phase == 3) style.with_checkbox_indicators("", "");
      auto pair = mk(parent.ent(), 0);
      auto &row = deref(pair).first;
      bool value = phase != 1;
      CHECK(!checkbox(h.context(), pair, value, style));
      CHECK(value == (phase != 1));
      auto &indicator = UICollectionHolder::getEntityForID(row.get<UIComponent>().children.back()).asE();
      ids[static_cast<size_t>(i)] = indicator.id;
      CHECK(indicator.has<HasCheckboxMark>() == (phase == 0 || phase == 4));
      CHECK(indicator.get<HasLabel>().label == (phase == 2 ? "yes" : ""));
      CHECK(indicator.has<HasClickListener>() == (i != 2));
    }
    if (batched) h.render_batched(); else h.render();
    auto lines = h.drawn("line");
    if (phase != 0 && phase != 4) {
      CHECK(lines.empty());
      continue;
    }
    CHECK(lines.size() == 6);
    for (size_t i = 0; i < ids.size(); ++i) {
      std::vector<DrawCall> strokes;
      for (const auto &line : lines) if (line.entity_id == ids[i]) strokes.push_back(line);
      CHECK(strokes.size() == 2);
      if (strokes.size() != 2) continue;
      const auto rect = UICollectionHolder::getEntityForID(ids[i]).asE().get<UIComponent>().rect();
      CHECK(std::abs(strokes[0].rect.x - (rect.x + rect.width * .35f)) < .01f);
      CHECK(std::abs(strokes[0].rect.y - (rect.y + rect.height * .5f)) < .01f);
      CHECK(strokes[0].rect.height > 0);
      CHECK(strokes[1].rect.height < 0);
      CHECK(strokes[0].color.r == (i == 2 ? 100 : 200));
      CHECK(strokes[0].color.a == 63);
    }
  }
}

// Kart hit a "Layout overflow" validation warning from inside a
// default checkbox: a child of the internal row extended past the
// row's bounds. Mirror the warning's own condition (child end beyond
// parent end + 4px tolerance) on the laid-out rects.
TEST(default_checkbox_children_stay_inside_the_row) {
  ui_test::ImmTestHarness h;
  bool value = false;
  auto pair = mk(h.root(), 0);
  auto &row = deref(pair).first;
  checkbox(h.context(), pair, value,
           ComponentConfig{}.with_label("Accept terms"));
  h.layout_only();
  const auto rr = row.get<UIComponent>().rect();
  for (EntityID cid : row.get<UIComponent>().children) {
    const auto cr =
        UICollectionHolder::getEntityForID(cid).asE().get<UIComponent>().rect();
    CHECK(cr.x + cr.width <= rr.x + rr.width + 4.f);
    CHECK(cr.y + cr.height <= rr.y + rr.height + 4.f);
  }
}

TEST(immediate_native_marks) { check_marks(false); }
TEST(batched_native_marks) { check_marks(true); }

TEST(click_updates_mark_and_custom_text_in_same_frame) {
  ui_test::ImmTestHarness h;
  bool value = false;
  Entity *previous = nullptr;
  for (int phase = 0; phase < 4; ++phase) {
    h.begin_frame();
    auto pair = mk(h.root(), 0);
    auto &row = deref(pair).first;
    if (phase != 0) {
      previous->get<HasClickListener>().down = true;
    }
    auto style = ComponentConfig{}.with_size({pixels(44), pixels(44)});
    if (phase >= 2) style.with_checkbox_indicators("yes", "no");
    checkbox(h.context(), pair, value, style);
    auto &indicator = UICollectionHolder::getEntityForID(row.get<UIComponent>().children.back()).asE();
    previous = &indicator;
    CHECK(value == (phase % 2 == 1));
    CHECK(indicator.has<HasCheckboxMark>() == (phase == 1));
    CHECK(indicator.get<HasLabel>().label == (phase == 2 ? "no" : phase == 3 ? "yes" : ""));
    h.layout_only();
  }
}

TEST(external_changes_precede_input_and_do_not_report_clicks) {
  for (bool label_click : {false, true}) {
    ui_test::ImmTestHarness h;
    Entity *input = nullptr;
    for (int phase = 0; phase < 6; ++phase) {
      h.begin_frame();
      bool value = phase == 1 || phase == 3;
      const bool click = phase == 2 || phase == 3 || phase == 4;
      const bool disabled = phase >= 4;
      if (input && input->has<HasClickListener>())
        input->get<HasClickListener>().down = click;
      auto result = checkbox(h.context(), mk(h.root(), 0), value,
          ComponentConfig{}.with_size({pixels(200), pixels(44)})
              .with_label("Enabled").with_checkbox_indicators("yes", "no")
              .with_disabled(disabled));
      const bool expected = phase == 1 || phase == 2;
      CHECK(value == expected);
      CHECK(static_cast<bool>(result) == (click && !disabled));
      CHECK(result.ent().get<HasCheckboxState>().on == expected);
      const auto &children = result.cmp().children;
      auto &indicator = UICollectionHolder::getEntityForID(children.back()).asE();
      CHECK(indicator.get<HasLabel>().label == (expected ? "yes" : "no"));
      input = &UICollectionHolder::getEntityForID(children[label_click ? 0 : 1]).asE();
      h.layout_only();
    }
  }
}

TEST(toggle_switch_follows_the_callers_value) {
  ui_test::ImmTestHarness h;
  Entity *track = nullptr;
  for (int phase = 0; phase < 4; ++phase) {
    h.begin_frame();
    bool value = phase == 1 || phase == 2;
    const bool click = phase == 2;
    if (track)
      track->get<HasClickListener>().down = click;
    auto result = toggle_switch(h.context(), mk(h.root(), 0), value,
                                ComponentConfig{});
    const bool expected = phase == 1;
    CHECK(value == expected);
    CHECK(static_cast<bool>(result) == click);
    CHECK(result.ent().get<HasToggleSwitchState>().on == expected);
    track = &UICollectionHolder::getEntityForID(result.cmp().children[0]).asE();
    h.layout_only();
  }
}

TEST(toggle_knob_speed_is_frame_rate_independent_and_snaps_instant) {
  auto time_to_90 = [](float dt) {
    ui_test::ImmTestHarness h;
    h.context().dt = dt;
    bool value = true;
    float progress = 0.f;
    int frames = 0;
    for (; frames < 1000; ++frames) {
      h.begin_frame();
      auto r = toggle_switch(h.context(), mk(h.root(), 0), value, ComponentConfig{});
      progress = r.ent().get<HasToggleSwitchState>().animation_progress;
      h.layout_only();
      if (progress >= 0.9f) break;
    }
    CHECK(progress >= 0.9f);
    return (frames + 1) * dt;
  };
  const float t60 = time_to_90(1.f / 60.f);
  const float t200 = time_to_90(1.f / 200.f);
  CHECK(std::fabs(t60 - t200) < 0.05f);
  ui_test::ImmTestHarness h;
  bool value = true;
  motion::set_instant(true);
  h.begin_frame();
  auto r = toggle_switch(h.context(), mk(h.root(), 0), value, ComponentConfig{});
  motion::set_instant(false);
  CHECK(std::fabs(r.ent().get<HasToggleSwitchState>().animation_progress - 1.f) < 1e-6f);
}

TEST(group_reset_updates_marks_and_selection_limits) {
  ui_test::ImmTestHarness h;
  std::bitset<3> values;
  for (int phase = 0; phase < 3; ++phase) {
    h.begin_frame();
    values = phase == 1 ? 0b110 : 0b001;
    const auto expected = values;
    auto result = checkbox_group(h.context(), mk(h.root(), 0), values,
        std::array<std::string_view, 3>{"A", "B", "C"}, {1, 2},
        ComponentConfig{}.with_size({pixels(200), pixels(44)}));
    CHECK(!result);
    CHECK(values == expected);
    const auto &rows = result.cmp().children;
    CHECK(rows.size() == 3);
    for (size_t i = 0; i < rows.size(); ++i) {
      auto &row = UICollectionHolder::getEntityForID(rows[i]).asE();
      auto &indicator = UICollectionHolder::getEntityForID(row.get<UIComponent>().children.back()).asE();
      CHECK(row.get<HasCheckboxState>().on == expected.test(i));
      CHECK(indicator.has<HasCheckboxMark>() == expected.test(i));
      const bool disabled = expected.count() == 1 ? expected.test(i) : !expected.test(i);
      CHECK(indicator.has<HasClickListener>() == !disabled);
    }
    h.layout_only();
  }
}


TEST(disabled_checkbox_group_disables_every_row) {
  ui_test::ImmTestHarness h;
  std::bitset<3> values = 0b001;
  auto result = checkbox_group(h.context(), mk(h.root(), 0), values,
      std::array<std::string_view, 3>{"A", "B", "C"}, {-1, -1},
      ComponentConfig{}.with_size({pixels(200), pixels(44)}).with_disabled(true));
  h.layout_only();
  for (size_t i = 0; i < result.cmp().children.size(); ++i) {
    auto &row = UICollectionHolder::getEntityForID(result.cmp().children[i]).asE();
    auto &indicator = UICollectionHolder::getEntityForID(row.get<UIComponent>().children.back()).asE();
    CHECK(indicator.has<IsDisabled>());
    CHECK(!indicator.has<HasClickListener>());
  }
}

int main() { return ui_test::run_registered_tests("native checkbox marks"); }
