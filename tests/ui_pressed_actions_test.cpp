// ui_pressed_actions_test.cpp
// A frame can press more than one action, and the collector can carry
// actions the UI enum doesn't have.
//
// Mailboy hit both. ENTER bound to WidgetPress and to a higher-numbered
// game action meant the game action overwrote context.last_action every
// time, so keyboard navigation silently stopped working on modal screens.
// And a game that kept its gameplay ids out of the UI enum entirely got
// std::bad_optional_access out of inputs_as_bits the moment somebody
// pressed a gameplay key.
//
// The test avoids the new field on purpose, so it compiles on main and
// fails there for the real reasons.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

// Sparse on purpose: the game actions sit well past the UI ones, which is
// the shape that made the last entry always win.
enum struct Action {
  None,
  WidgetMod,
  WidgetNext,
  WidgetBack,
  WidgetPress,
  WidgetDown,
  MenuBack,
  TextCopy,
  Confirm = 40,
  NavDown = 41,
};

namespace {

input::InputCollector &collector() {
  if (!EntityHelper::has_singleton<input::InputCollector>()) {
    Entity &e = EntityHelper::createPermanentEntity();
    e.addComponent<input::InputCollector>();
    EntityHelper::registerSingleton<input::InputCollector>(e);
    EntityHelper::merge_entity_arrays();
  }
  return *EntityHelper::get_singleton_cmp<input::InputCollector>();
}

input::ActionDone done(int action, int key = keys::ENTER, uint8_t mods = 0) {
  return input::ActionDone(input::DeviceMedium::Keyboard, 0, action, 1.f,
                           0.f, key, mods, mods != 0);
}

// One frame through the real BeginUIContextManager, with the collector
// holding exactly what InputSystem would have put there: entries in
// action-id order, because the mapping is a std::map.
struct Frame {
  ImmTestHarness h;
  Entity &entity = EntityHelper::createPermanentEntity();
  UIContext<Action> &ctx = entity.addComponent<UIContext<Action>>();

  Frame() { clear(); }
  void clear() {
    collector().inputs.clear();
    collector().inputs_pressed.clear();
    collector().inputs_pressed_repeat.clear();
  }
  void press(std::vector<input::ActionDone> pressed) {
    collector().inputs = pressed;
    collector().inputs_pressed = pressed;
    collector().inputs_pressed_repeat = pressed;
  }
  void begin() {
    BeginUIContextManager<Action> system;
    system.for_each_with(entity, ctx, 1.f / 60.f);
  }
};

} // namespace

TEST(dual_bound_enter_presses_both_actions) {
  Frame f;
  f.press({done((int)Action::WidgetPress), done((int)Action::Confirm)});
  f.begin();

  // last_action still says what it always said -- the last entry the
  // collector handed over -- for whoever reads the scalar directly.
  CHECK(f.ctx.last_action == Action::Confirm);
  CHECK(f.ctx.pressed(Action::WidgetPress));
  CHECK(f.ctx.last_action == Action::Confirm);
  CHECK(f.ctx.pressed(Action::Confirm));
  CHECK(f.ctx.last_action == Action::None);
  // Each action consumes on its own, and only once.
  CHECK(!f.ctx.pressed(Action::WidgetPress));
  CHECK(!f.ctx.pressed(Action::Confirm));
}

TEST(actions_outside_the_ui_enum_are_ignored_not_fatal) {
  Frame f;
  // A gameplay id the UI enum never heard of, one below zero, and a real UI
  // action in front of them so an invalid entry can't be the one that wins.
  f.press({done((int)Action::WidgetNext, keys::TAB), done(900, keys::J),
           done(-3, keys::K)});
  f.begin();
  CHECK(f.ctx.last_action == Action::WidgetNext);
  CHECK(f.ctx.pressed(Action::WidgetNext));
  CHECK(f.ctx.is_held_down(Action::WidgetNext));
}

TEST(unconsumed_actions_expire_at_the_next_frame) {
  Frame f;
  f.press({done((int)Action::WidgetPress), done((int)Action::Confirm)});
  f.begin();
  f.clear();
  f.begin();
  CHECK(!f.ctx.pressed(Action::WidgetPress));
  CHECK(!f.ctx.pressed(Action::Confirm));
  CHECK(f.ctx.last_action == Action::None);
}

TEST(a_directly_poked_last_action_still_works) {
  Frame f;
  // Half the test suite and the E2E action command simulate a press this
  // way. Breaking them to fix the collector would be a poor trade.
  f.ctx.last_action = Action::MenuBack;
  CHECK(f.ctx.pressed(Action::MenuBack));
  CHECK(!f.ctx.pressed(Action::MenuBack));

  // And a deferred poke survives a collector that also has something to say,
  // where before the collector's entry overwrote it.
  f.ctx.defer([&] { f.ctx.last_action = Action::MenuBack; });
  f.press({done((int)Action::WidgetPress)});
  f.begin();
  CHECK(f.ctx.pressed(Action::MenuBack));
  CHECK(f.ctx.pressed(Action::WidgetPress));
}

TEST(pressed_exact_keeps_modifiers_per_action) {
  Frame f;
  // No keys are actually down on this backend, so the current modifiers
  // read 0: the bare press is exact, the chorded one isn't.
  f.press({done((int)Action::WidgetPress, keys::ENTER, 0),
           done((int)Action::TextCopy, keys::C, input::KeyChord::MOD_CTRL)});
  f.begin();
  CHECK(!f.ctx.pressed_exact(Action::TextCopy));
  CHECK(f.ctx.pressed_exact(Action::WidgetPress));
  // A mismatched exact check doesn't eat the press.
  CHECK(f.ctx.pressed(Action::TextCopy));
}

TEST(shortcuts_dispatch_for_every_pressed_action) {
  ImmTestHarness h;
  collector().inputs.clear();
  collector().inputs_pressed.clear();
  collector().inputs_pressed_repeat.clear();
  auto &ctx = h.context();
  using TestAction = ui_test::TestInputAction;
  std::vector<std::string> calls;
  h.begin_frame();
  auto control = button(
      ctx, mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(100), pixels(40)})
          .with_label("OK")
          .with_shortcut(TestAction::WidgetPress,
                         [&](Entity &) {
                           calls.push_back("press");
                           return true;
                         })
          .with_shortcut(TestAction::MenuBack, [&](Entity &) {
            calls.push_back("back");
            return true;
          }));
  h.layout_only();
  ctx.set_focus(control.id());

  // Enter and Escape on one frame. Only the second used to dispatch.
  collector().inputs_pressed = {done((int)TestAction::WidgetPress),
                                done((int)TestAction::MenuBack, keys::ESCAPE)};
  BeginUIContextManager<TestAction> begin;
  begin.for_each_with(h.context_entity(), ctx, 1.f / 60.f);
  ctx.set_focus(control.id());
  DispatchShortcuts<TestAction> dispatch;
  dispatch.for_each_with(h.context_entity(), ctx, 1.f / 60.f);
  CHECK(calls.size() == 2);
  // Consumed shortcuts don't leak through to the app either.
  CHECK(!ctx.pressed(TestAction::WidgetPress));
  CHECK(!ctx.pressed(TestAction::MenuBack));
  collector().inputs_pressed.clear();
}

int main() { return ui_test::run_registered_tests("UI pressed actions"); }
