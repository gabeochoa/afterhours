// text_input_on_submit_test.cpp -- R-031: with_on_submit fires synchronously
// during the widget call with this frame's captures, and is never stored.
#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
Entity *find_by_name(const char *name) {
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}

void two_frames(ImmTestHarness &h, const std::function<void()> &emit) {
  for (int i = 0; i < 2; i++) {
    h.begin_frame();
    emit();
    h.layout_only();
  }
}

void one_frame(ImmTestHarness &h, const std::function<void()> &emit) {
  h.begin_frame();
  emit();
  h.layout_only();
}

// pressed() reads last_action; Shift is a held key, so that half goes
// through the injector the way text_area_test does it.
void press_enter(ImmTestHarness &h, const std::function<void()> &emit,
                 bool shift = false) {
  testing::input_injector::reset_all();
  if (shift)
    testing::input_injector::set_key_held(keys::LEFT_SHIFT);
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  one_frame(h, emit);
  testing::input_injector::reset_all();
  h.context().last_action = ui_test::TestInputAction::None;
}

struct Facts {
  bool as_bool = false;
  bool changed = false;
  bool submitted = false;
};

Facts facts_of(const ElementResult &r) {
  return {static_cast<bool>(r), r.changed(), r.submitted()};
}
} // namespace

TEST(on_submit_sees_this_frames_captures_not_the_first_frames) {
  ImmTestHarness h;
  std::string text = "hello";
  bool kickoff = true; // the stale first-frame value from the hanabi bug
  bool saw_kickoff = true;
  std::string saw_text;
  int calls = 0;
  auto emit = [&] {
    auto r = imm::text_input(
        h.context(), mk(h.root(), 0), text,
        ComponentConfig{}
            .with_size({pixels(220), pixels(40)})
            .with_on_submit([&](std::string_view t) {
              calls++;
              saw_kickoff = kickoff;
              saw_text = std::string(t);
            }));
    CHECK(!r.ent().template get<text_input::IsSubmittable>().submitted ||
          calls > 0);
  };
  two_frames(h, emit);
  Entity *field = find_by_name("text_input_field");
  CHECK(field != nullptr);
  if (!field) return;
  kickoff = false; // thread opened since the field was created
  h.context().set_focus(field->id);
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(calls == 1);
  CHECK(!saw_kickoff);
  CHECK(saw_text == "hello");
}

TEST(submitted_flag_and_no_fire_without_enter) {
  ImmTestHarness h;
  std::string text = "hi";
  int calls = 0;
  bool submitted = true;
  auto emit = [&] {
    auto r = imm::text_input(
        h.context(), mk(h.root(), 0), text,
        ComponentConfig{}
            .with_size({pixels(220), pixels(40)})
            .with_on_submit([&](std::string_view) { calls++; }));
    submitted = r.ent().template get<text_input::IsSubmittable>().submitted;
  };
  two_frames(h, emit);
  CHECK(!submitted);
  CHECK(calls == 0);
  // Nothing was stored on the entity that a later frame could fire.
  Entity *field = find_by_name("text_input_field");
  CHECK(field != nullptr);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(calls == 0);
}

TEST(text_area_on_submit_fires_without_newline) {
  ImmTestHarness h;
  std::string text = "ab";
  std::string saw_text;
  bool submitted = false;
  auto emit = [&] {
    auto r = text_input::text_area(
        h.context(), mk(h.root(), 0), text,
        ComponentConfig{}
            .with_size({pixels(200), pixels(100)})
            .with_submit_on_enter()
            .with_on_submit(
                [&](std::string_view t) { saw_text = std::string(t); }));
    submitted = r.ent().template get<text_input::IsSubmittable>().submitted;
  };
  two_frames(h, emit);
  Entity *field = find_by_name("text_area_field");
  CHECK(field != nullptr);
  if (!field) return;
  h.context().set_focus(field->id);
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(submitted);
  CHECK(saw_text == "ab");
  CHECK(text == "ab");
  // Frame-scoped: the next call without Enter clears it, it does not stick.
  h.context().last_action = ui_test::TestInputAction::None;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(!submitted);
}


// hanabi #45 remainder: with_on_submit landed, but the result-style read
// didn't, so Enter was only visible to a callback or to whoever dug
// IsSubmittable off the entity.
TEST(text_input_result_keeps_changed_and_submitted_apart) {
  ImmTestHarness h;
  std::string text = "hi";
  int calls = 0;
  Facts last;
  auto emit = [&] {
    last = facts_of(imm::text_input(
        h.context(), mk(h.root(), 0), text,
        ComponentConfig{}
            .with_size({pixels(220), pixels(40)})
            .with_on_submit([&](std::string_view) { calls++; })));
  };
  two_frames(h, emit);
  CHECK(!last.as_bool && !last.changed && !last.submitted);
  Entity *field = find_by_name("text_input_field");
  CHECK(field != nullptr);
  if (!field) return;
  h.context().set_focus(field->id);

  // Enter on its own submits and changes nothing. The bool has to stay
  // false here: existing callers read it as "the text changed".
  press_enter(h, emit);
  CHECK(last.submitted);
  CHECK(!last.changed);
  CHECK(!last.as_bool);
  CHECK(calls == 1);
  one_frame(h, emit);
  CHECK(!last.submitted && !last.changed && !last.as_bool);

  // A typed character is the mirror image.
  testing::test_input::detail::test_mode = true;
  testing::test_input::reset_all();
  testing::test_input::push_text("!");
  one_frame(h, emit);
  testing::test_input::reset_all();
  testing::test_input::detail::test_mode = false;
  CHECK(last.changed && last.as_bool && !last.submitted);
  CHECK(calls == 1);
  one_frame(h, emit);
  CHECK(!last.changed && !last.as_bool && !last.submitted);

  // Both in one frame, because a fast typist really does that.
  testing::test_input::detail::test_mode = true;
  testing::test_input::push_text("?");
  press_enter(h, emit);
  testing::test_input::reset_all();
  testing::test_input::detail::test_mode = false;
  CHECK(last.changed && last.as_bool && last.submitted);
  CHECK(calls == 2);
  one_frame(h, emit);
  CHECK(!last.changed && !last.submitted);
}

namespace {
// One focused text area, driven frame by frame by the caller.
struct AreaProbe {
  ImmTestHarness h;
  std::string text = "ab";
  int calls = 0;
  Facts last;
  ComponentConfig cfg;

  explicit AreaProbe(ComponentConfig config) : cfg(std::move(config)) {
    cfg.with_size({pixels(200), pixels(100)})
        .with_on_submit([this](std::string_view) { calls++; });
    two_frames(h, [this] { emit(); });
    if (Entity *field = find_by_name("text_area_field"))
      h.context().set_focus(field->id);
  }
  void emit() {
    last = facts_of(
        text_input::text_area(h.context(), mk(h.root(), 0), text, cfg));
  }
  void enter(bool shift = false) {
    press_enter(h, [this] { emit(); }, shift);
  }
  void idle() { one_frame(h, [this] { emit(); }); }
};
} // namespace

// submitted() mirrors on_submit, so it inherits the area's Enter rules
// instead of inventing a Cmd/Ctrl+Enter the callback doesn't have.
TEST(text_area_result_follows_its_enter_rules) {
  {
    AreaProbe plain{ComponentConfig{}};
    plain.enter();
    CHECK(!plain.last.submitted);
    CHECK(plain.last.changed && plain.last.as_bool);
    CHECK(plain.calls == 0);
    CHECK(plain.text.find('\n') != std::string::npos);
    plain.idle();
    CHECK(!plain.last.changed && !plain.last.submitted);
  }
  {
    AreaProbe composer{ComponentConfig{}.with_submit_on_enter()};
    composer.enter();
    CHECK(composer.last.submitted);
    CHECK(!composer.last.changed && !composer.last.as_bool);
    CHECK(composer.calls == 1);
    CHECK(composer.text == "ab");
    composer.idle();
    CHECK(!composer.last.submitted);
    composer.enter(true); // Shift+Enter still breaks the line
    CHECK(!composer.last.submitted);
    CHECK(composer.last.changed && composer.last.as_bool);
    CHECK(composer.calls == 1);
    CHECK(composer.text.find('\n') != std::string::npos);
  }
  {
    AreaProbe single{ComponentConfig{}.with_single_line()};
    single.enter();
    CHECK(single.last.submitted && !single.last.changed);
    single.idle();
    single.enter(true); // one row: Shift+Enter submits too
    CHECK(single.last.submitted && !single.last.changed);
    CHECK(single.calls == 2);
    CHECK(single.text == "ab");
  }
}

TEST(other_widgets_report_neither_text_fact) {
  ImmTestHarness h;
  h.begin_frame();
  auto box = imm::div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}.with_size({pixels(100), pixels(40)}));
  // A div's bool is true and still means whatever it always meant. It
  // hasn't changed text, and it certainly hasn't submitted any.
  CHECK(static_cast<bool>(box));
  CHECK(!box.changed());
  CHECK(!box.submitted());
  h.layout_only();
}

int main() { return ui_test::run_registered_tests("text_input_on_submit"); }
