// external_input_test.cpp
// A native tracker (an NSMenu) owns the pointer AND the keyboard.
//
// pointer_owner_test covers hover and clicks. This one covers the half that
// was missing: the arrows, Return and Escape that drive a native menu must
// not reach the UI underneath, and they must not replay when the menu
// closes. Queues outlive frames, so suppression on its own would pass the
// first half and fail the second -- every case here checks both, and each
// has a control showing the same input does land when nothing owns it.
//
// The keyboard arrives through the e2e injector, which is a real queue with
// the same shape as sokol's, and the readers are the real ones: the
// InputCollector the UI actions come from, and a text field, which reads
// input:: directly and never sees a UI context.

#define AFTERHOURS_NO_IMM_TEXT_INPUT

#include <cstdio>
#include <string>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/e2e_testing/input_injector.h>
#include <afterhours/src/plugins/e2e_testing/test_input.h>
#include <afterhours/src/plugins/ui.h>
#include <afterhours/src/plugins/ui/text_input/raw_text_edit.h>

using namespace afterhours;
using Action = ui::DefaultAction;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

namespace {

// A context plus the collector singleton BeginUIContextManager reads, and
// the resolution singleton it needs for screen size.
struct Fixture {
  Entity *ctx_entity = nullptr;
  ui::UIContext<Action> *ctx = nullptr;
  input::InputCollector *collector = nullptr;

  Fixture() {
    if (!EntityHelper::has_singleton<window_manager::ProvidesCurrentResolution>()) {
      Entity &res = EntityHelper::createPermanentEntity();
      res.addComponent<window_manager::ProvidesCurrentResolution>(
          window_manager::Resolution{800, 600});
      EntityHelper::registerSingleton<window_manager::ProvidesCurrentResolution>(res);
    }
    if (!EntityHelper::has_singleton<input::InputCollector>()) {
      Entity &e = EntityHelper::createPermanentEntity();
      e.addComponent<input::InputCollector>();
      EntityHelper::registerSingleton<input::InputCollector>(e);
    }
    collector = EntityHelper::get_singleton_cmp<input::InputCollector>();
    ctx_entity = &EntityHelper::createEntity();
    ctx = &ctx_entity->addComponent<ui::UIContext<Action>>();
    reset_input();
  }
  ~Fixture() {
    ctx->release_pointer_ownership();
    reset_input();
  }
  void reset_input() {
    testing::test_input::reset_all();
    testing::test_input::detail::test_mode = true;
    collector->inputs.clear();
    collector->inputs_pressed.clear();
    collector->inputs_pressed_repeat.clear();
  }
  // One frame's worth of the real begin system.
  void begin_frame() {
    ui::BeginUIContextManager<Action> sys;
    sys.for_each_with(*ctx_entity, *ctx, 0.016f);
  }
  // What InputSystem would have collected for a pressed Down arrow. The
  // collector is filled by a system that runs before the UI, which is why
  // a tracker opening mid-frame finds actions already sitting there.
  void collect_widget_down() {
    collector->inputs.push_back(input::ActionDone{
        input::DeviceMedium::Keyboard, 0, static_cast<int>(Action::WidgetDown),
        1.f, 0.f});
    collector->inputs_pressed = collector->inputs;
    collector->inputs_pressed_repeat = collector->inputs;
  }
};

void press_key(int key) {
  testing::input_injector::set_key_down(key);
  testing::input_injector::reset_frame(); // the press lands next frame
}

} // namespace

int main() {
  // --- control: a field really does take this input ---------------------
  {
    Fixture f;
    text_input::RawTextEdit field{"ab"};
    testing::test_input::push_text("xy");
    text_input::update_raw_text_edit(field, 0.016f);
    check(field.text() == "abxy", "control: typing lands when nothing owns input");
    press_key(keys::BACKSPACE);
    text_input::update_raw_text_edit(field, 0.016f);
    check(field.text() == "abx", "control: backspace lands when nothing owns input");
  }

  // --- the keyboard doesn't reach a field, and doesn't replay -----------
  {
    Fixture f;
    text_input::RawTextEdit field{"ab"};
    f.ctx->claim_pointer_ownership();
    check(external_input::owned(), "claiming the pointer claims input");

    // The menu's own keys, echoed to the toolkit exactly as an app that
    // also has a drawn menu would see them.
    testing::test_input::push_text("xy");
    press_key(keys::BACKSPACE);
    check(input::get_char_pressed() == 0, "typed chars are suppressed while owned");
    check(!input::is_key_pressed(keys::BACKSPACE), "presses are suppressed while owned");
    check(!input::is_key_pressed_repeat(keys::BACKSPACE),
          "repeats are suppressed while owned");
    check(!input::is_key_down(keys::BACKSPACE), "held keys are suppressed while owned");
    check(!input::peek_key_down(keys::BACKSPACE),
          "the layered collector's peek is suppressed too");
    text_input::update_raw_text_edit(field, 0.016f);
    check(field.text() == "ab", "a field underneath the tracker doesn't change");

    // Frames keep running underneath, and more keys arrive.
    f.begin_frame();
    testing::test_input::push_text("zz");
    press_key(keys::ENTER);
    f.begin_frame();
    text_input::update_raw_text_edit(field, 0.016f);
    check(field.text() == "ab", "still nothing after owned frames");

    f.ctx->release_pointer_ownership();
    check(!external_input::owned(), "releasing hands input back");
    check(input::get_char_pressed() == 0,
          "chars queued under the tracker don't replay on close");
    check(!input::is_key_pressed(keys::ENTER),
          "presses queued under the tracker don't replay on close");
    text_input::update_raw_text_edit(field, 0.016f);
    check(field.text() == "ab", "the field is untouched the frame the menu closed");

    // And the next real key works.
    testing::test_input::push_text("c");
    text_input::update_raw_text_edit(field, 0.016f);
    check(field.text() == "abc", "typing works again after the tracker closes");
  }

  // --- actions already collected don't survive either -------------------
  {
    Fixture f;
    f.collect_widget_down();
    f.begin_frame();
    check(f.ctx->last_action == Action::WidgetDown,
          "control: a collected action reaches the context");

    f.reset_input();
    f.ctx->claim_pointer_ownership();
    f.collect_widget_down(); // collected before the UI ran this frame
    f.begin_frame();
    check(f.ctx->last_action == Action::None,
          "an owned frame takes no action from the collector");
    check(f.ctx->all_actions.none() && f.ctx->all_actions_repeat.none(),
          "an owned frame holds no actions at all");
    check(f.collector->inputs.empty() && f.collector->inputs_pressed.empty(),
          "the collector is emptied, so the next frame can't re-read it");

    f.ctx->release_pointer_ownership();
    f.begin_frame();
    check(f.ctx->last_action == Action::None,
          "the action under the tracker doesn't replay on close");

    f.collect_widget_down();
    f.begin_frame();
    check(f.ctx->last_action == Action::WidgetDown, "actions work again after close");
  }

  // --- a release the tracker consumed ------------------------------------
  {
    Fixture f;
    auto &m = testing::input_injector::detail::mouse;
    // The right-down that opened the menu; AppKit ate the matching up.
    m.active = true;
    m.right_down = true;
    m.right_just_pressed = true;
    f.ctx->mouse.right_down = true;
    f.ctx->claim_pointer_ownership();
    check(f.ctx->report_externally_consumed_release(1),
          "reporting a consumed release says the button was down");
    check(!m.right_down, "the button is no longer stuck down");
    check(m.right_just_released, "whoever polls the backend sees one release edge");
    check(!f.ctx->mouse.right_down && !f.ctx->mouse.right_just_released,
          "the context doesn't read it as a click underneath the menu");
    check(!f.ctx->report_externally_consumed_release(1),
          "reporting it twice doesn't invent a second release");
    check(!f.ctx->report_externally_consumed_release(0),
          "a button that was never down reports nothing");
    f.ctx->release_pointer_ownership();

    // The next press is an edge again, which is the whole point: a stuck
    // button made the second right-click open nothing.
    m.right_down = true;
    const bool prev = f.ctx->mouse.right_down;
    f.ctx->mouse.right_down = input::is_mouse_button_down(1);
    check(!prev && f.ctx->mouse.right_down, "the next right-down is a press edge");
  }

  // --- counting ----------------------------------------------------------
  {
    Fixture f;
    Entity &other_entity = EntityHelper::createEntity();
    auto &other = other_entity.addComponent<ui::UIContext<Action>>();
    f.ctx->claim_pointer_ownership();
    f.ctx->claim_pointer_ownership(); // same context, still one claim
    other.claim_pointer_ownership();
    f.ctx->release_pointer_ownership();
    check(external_input::owned(), "one tracker closing doesn't hand back another's input");
    other.release_pointer_ownership();
    check(!external_input::owned(), "the last tracker closing hands input back");
    other.release_pointer_ownership();
    check(!external_input::owned(), "an unbalanced release doesn't go negative");
    f.ctx->claim_pointer_ownership();
    check(external_input::owned(), "a claim after an unbalanced release still works");
    f.ctx->reset();
    check(!external_input::owned(), "reset() doesn't leave input claimed");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
