// plant G3(b): action bindings with no SystemManager.
//
// There's no Entity, no singleton and no UI context below, just a table the
// test owns and the same injector the plugin's tests use. That second part
// is the one worth proving. Collection reads the backend functions injected
// input already lands in, so a scripted key reaches a plain table by the
// door that exists rather than through a test hook this PR invented.
#include <afterhours/src/plugins/input_system.h>

#include <cmath>
#include <cstdio>

namespace {
int checks = 0, failures = 0;
void check(bool ok, const char *what) {
  ++checks;
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }
} // namespace

enum class Action { Left, Right, Jump, BareLeft, SelectLeft, Look, Unbound };

int main() {
  using namespace afterhours;
  namespace inj = testing::input_injector;
  testing::test_input::detail::test_mode = true;
  inj::reset_all();

  input::Polled<Action> actions{{
      {Action::Left,
       {input::KeyChord{keys::A},
        input::GamepadAxisWithDir{
            static_cast<input::GamepadAxis>(gamepad_axes::LEFT_X), -1}}},
      {Action::Right,
       {input::KeyChord{keys::D},
        input::GamepadAxisWithDir{
            static_cast<input::GamepadAxis>(gamepad_axes::LEFT_X), 1}}},
      {Action::Jump,
       {input::KeyChord{keys::SPACE},
        static_cast<input::GamepadButton>(gamepad_buttons::RIGHT_FACE_DOWN)}},
      {Action::BareLeft, {input::KeyChord{keys::LEFT}}},
      {Action::SelectLeft,
       {input::KeyChord{keys::LEFT, input::KeyChord::MOD_SHIFT}}},
      {Action::Look,
       {input::MouseAxisWithDir{input::MouseAxis::X, 1}}},
  }};
  auto frame = [&] {
    inj::reset_frame();
    actions.update(1.f / 60.f);
  };

  frame();
  check(!actions.held(Action::Jump) && !actions.pressed(Action::Jump),
        "quiet frame, nothing held");
  check(actions.amount(Action::Unbound) == 0.f &&
            !actions.pressed(Action::Unbound),
        "an unbound action reads 0 instead of throwing");
  check(actions.since_last_input() > 0.f, "idle time accrues");

  // A key through the existing injector: press once, held after.
  inj::set_key_down(keys::SPACE);
  frame();
  check(actions.pressed(Action::Jump), "injected space presses Jump");
  check(actions.held(Action::Jump) && near(actions.amount(Action::Jump), 1.f),
        "a key is worth exactly 1");
  check(actions.pressed(Action::Jump),
        "asking twice in one frame doesn't advance anything");
  check(actions.since_last_input() == 0.f, "input resets the idle clock");
  frame();
  check(actions.held(Action::Jump) && !actions.pressed(Action::Jump),
        "still down next frame, no second press");
  inj::set_key_up(keys::SPACE);
  frame();
  check(!actions.held(Action::Jump), "letting go ends it");

  // Chord specificity came along for free, because it's the same collection.
  inj::set_key_held(keys::LEFT_SHIFT);
  inj::set_key_down(keys::LEFT);
  frame();
  check(actions.held(Action::SelectLeft), "Shift+Left fires the chord");
  check(!actions.held(Action::BareLeft),
        "and the bare Left it claimed stays quiet");
  inj::set_key_up(keys::LEFT);
  inj::set_key_up(keys::LEFT_SHIFT);
  frame();
  check(!actions.held(Action::SelectLeft), "chord released");

  // A pad, also through the injector. Axis edges are why update() is a call
  // you make rather than something a question does behind your back.
  inj::set_gamepad_available(0, true);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.2f);
  frame();
  check(!actions.held(Action::Right),
        "0.2 is inside the 0.25 deadzone, so it isn't input");
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.9f);
  frame();
  check(actions.held(Action::Right) && near(actions.amount(Action::Right), .9f),
        "stick reports its magnitude");
  check(actions.pressed(Action::Right) &&
            near(actions.pressed_amount(Action::Right), .9f),
        "crossing the deadzone is a press");
  check(!actions.held(Action::Left), "the other direction stays quiet");
  frame();
  check(actions.held(Action::Right) && !actions.pressed(Action::Right),
        "a held stick presses once");
  check(actions.preferred_device() == input::Device::Gamepad,
        "device activity tracked the pad");
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, -0.6f);
  frame();
  check(near(actions.amount(Action::Left), .6f) && !actions.held(Action::Right),
        "swinging the other way moves the amount");
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.f);

  inj::set_gamepad_button_down(0, gamepad_buttons::RIGHT_FACE_DOWN);
  frame();
  check(actions.pressed(Action::Jump) && actions.held(Action::Jump),
        "injected pad button presses the same action the key does");
  inj::set_gamepad_button_up(0, gamepad_buttons::RIGHT_FACE_DOWN);
  frame();
  check(!actions.held(Action::Jump), "pad button released");

  // Mouse axis, normalised by the table's own scale.
  testing::test_input::set_mouse_position(100.f, 100.f);
  frame();
  check(actions.amount(Action::Look) == 0.f, "a first position has no delta");
  testing::test_input::set_mouse_position(120.f, 100.f);
  actions.update(1.f / 60.f); // no reset_frame: the delta is this frame's
  check(near(actions.amount(Action::Look), .5f),
        "20px over a 40px scale is half strength");

  // Tuning belongs to the table. Two tables disagreeing about the deadzone
  // is exactly what a singleton couldn't express.
  input::Polled<Action> twitchy{actions.table(),
                                input::Tuning{0.05f, 10.f}};
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.2f);
  frame();
  twitchy.update(1.f / 60.f);
  check(!actions.held(Action::Right) && near(twitchy.amount(Action::Right), .2f),
        "same stick, two deadzones, both honoured");
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.f);

  // Rebinding is the caller's map, so it's just a call.
  actions.set_binding(Action::Jump, {input::KeyChord{keys::W}});
  check(actions.bindings(Action::Jump).size() == 1, "table shows the rebind");
  inj::set_key_down(keys::SPACE);
  frame();
  check(!actions.held(Action::Jump), "the old key no longer jumps");
  inj::set_key_up(keys::SPACE);
  inj::set_key_down(keys::W);
  frame();
  check(actions.held(Action::Jump), "the new one does");
  inj::set_key_up(keys::W);
  actions.clear_binding(Action::Jump);
  frame();
  check(actions.bindings(Action::Jump).empty() && !actions.held(Action::Jump),
        "cleared binding is simply gone");

  // Ints work too, for a game whose actions aren't an enum.
  input::Polled<> by_int{{{7, {input::KeyChord{keys::A}}}}};
  inj::set_key_down(keys::A);
  inj::reset_frame();
  by_int.update(1.f / 60.f);
  check(by_int.pressed(7) && by_int.amount(7) == 1.f, "int actions collect");
  inj::set_key_up(keys::A);

  inj::reset_all();
  testing::test_input::detail::test_mode = false;
  std::printf("polled_input_test %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}
