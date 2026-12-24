// input_accessors_test.cpp
// Frame-by-frame answers for amount/medium/per-player accessors, the raw
// stick under a radial deadzone, and set_actions_enabled. Everything runs
// through the e2e injector, because an injected pad that can't answer
// these questions is a pad games can't test local multiplayer with.
//
// Timing note, true on main and pinned below: an injected key or pad
// button press matures at the next reset_frame(), while an axis level and
// its collector edge show in the first collection after it's set. Each
// frame() here is reset-then-collect, the order E2EApp runs in.

#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/input_system.h>

#include <cmath>
#include <cstdio>
#include <string>

using namespace afterhours;
namespace inj = testing::input_injector;
using Medium = input::DeviceMedium;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }
static float magnitude(Vector2Type v) { return std::sqrt(v.x * v.x + v.y * v.y); }

enum class Action { Move = 1, Jump = 2 };

int main() {
  std::printf("=== input accessors ===\n\n");
  testing::test_input::detail::test_mode = true;
  inj::reset_all();

  Entity &entity = EntityHelper::createPermanentEntity();
  input::add_singleton_components(
      entity, std::map<Action, input::ValidInputs>{
                  {Action::Move,
                   {input::KeyChord{keys::D},
                    input::GamepadAxisWithDir{
                        static_cast<input::GamepadAxis>(gamepad_axes::LEFT_X),
                        1}}},
                  {Action::Jump,
                   {input::KeyChord{keys::SPACE},
                    static_cast<input::GamepadButton>(
                        gamepad_buttons::RIGHT_FACE_DOWN)}}});
  auto &collector = entity.get<input::InputCollector>();
  input::InputSystem system;
  auto frame = [&](const char *label) {
    testing::test_input::reset_frame();
    system.for_each_with(entity, collector,
                         entity.get<input::ProvidesMaxGamepadID>(),
                         entity.get<input::ProvidesInputMapping>(), 1.f / 60.f);
    std::printf(
        "  %-22s move amount %.2f held(p0,p1)=(%d,%d) pressed(p0,p1)=(%d,%d) "
        " jump held(p0,p1)=(%d,%d) pressed(kb,btn,p1)=(%d,%d,%d)\n",
        label, input::amount(Action::Move), input::is_held(Action::Move, 0),
        input::is_held(Action::Move, 1), input::is_pressed(Action::Move, 0),
        input::is_pressed(Action::Move, 1), input::is_held(Action::Jump, 0),
        input::is_held(Action::Jump, 1),
        input::is_pressed(Action::Jump, Medium::Keyboard),
        input::is_pressed(Action::Jump, Medium::GamepadButton),
        input::is_pressed(Action::Jump, 1));
  };

  inj::set_gamepad_available(0, true);
  inj::set_gamepad_available(1, true);

  // Frame table, part one: a stick on pad 1 alone.
  frame("idle");
  check(input::amount(Action::Move) == 0.f && !input::is_held(Action::Move, 1),
        "idle: no amount, nobody holds Move");

  inj::set_gamepad_axis(1, gamepad_axes::LEFT_X, 0.8f);
  frame("pad1 stick .8");
  check(near(input::amount(Action::Move), 0.8f),
        "amount is the axis amount the collector recorded");
  check(input::is_held(Action::Move, 1) && !input::is_held(Action::Move, 0),
        "only pad 1 holds Move");
  check(input::is_pressed(Action::Move, 1) && !input::is_pressed(Action::Move, 0),
        "the axis edge belongs to pad 1");
  check(input::is_pressed(Action::Move, Medium::GamepadAxis) &&
            !input::is_pressed(Action::Move, Medium::Keyboard),
        "the medium is the axis, not the keyboard");

  frame("stick still .8");
  check(input::is_held(Action::Move, 1) && !input::is_pressed(Action::Move, 1),
        "the level stays and the edge doesn't");

  // Keyboard on top of the held stick: full strength, keyboard edge, and
  // pad 0 still isn't holding anything.
  inj::set_key_down(keys::D);
  frame("D over held stick");
  check(near(input::amount(Action::Move), 1.f),
        "amount takes the strongest binding");
  check(input::is_pressed(Action::Move, Medium::Keyboard) &&
            !input::is_pressed(Action::Move, Medium::GamepadAxis),
        "this press came from the keyboard");
  check(input::is_held(Action::Move, 1) && !input::is_held(Action::Move, 0),
        "the key doesn't hold Move for either player");
  inj::set_key_up(keys::D);
  inj::set_gamepad_axis(1, gamepad_axes::LEFT_X, 0.f);
  frame("all released");
  check(input::amount(Action::Move) == 0.f, "released: amount back to 0");

  // The tie the old collector lost: Space and pad 1's button in one frame
  // are both full strength, and both answers have to survive.
  inj::set_key_down(keys::SPACE);
  inj::set_gamepad_button_down(1, gamepad_buttons::RIGHT_FACE_DOWN);
  frame("space + pad1 button");
  check(input::is_pressed(Action::Jump, Medium::Keyboard) &&
            input::is_pressed(Action::Jump, Medium::GamepadButton),
        "a tied key and pad button both keep their press");
  check(input::is_pressed(Action::Jump, 1) && !input::is_pressed(Action::Jump, 0),
        "the button press is pad 1's alone");
  check(input::is_held(Action::Jump, 1) && !input::is_held(Action::Jump, 0),
        "pad 0 doesn't inherit the keyboard's hold");
  check(near(input::amount(Action::Jump), 1.f), "Jump is fully held");

  frame("both still held");
  check(input::is_held(Action::Jump, 1) &&
            !input::is_pressed(Action::Jump, 1) &&
            !input::is_pressed(Action::Jump, Medium::Keyboard),
        "one edge each, then levels");

  // set_actions_enabled while everything is held, with a fresh stick push
  // arriving during the suspension.
  input::set_actions_enabled(false);
  check(!input::actions_enabled(), "the gate reports itself shut");
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.9f);
  frame("disabled, new stick");
  check(collector.inputs.empty() && collector.inputs_pressed.empty(),
        "a disabled collector delivers nothing");
  check(input::amount(Action::Move) == 0.f && !input::is_held(Action::Jump, 1),
        "accessors read the empty collection");
  check(input::is_key_down(keys::SPACE),
        "direct reads still work, or the console couldn't read typing");
  check(near(input::stick_raw(0, input::StickSide::Left).x, 0.9f),
        "the stick isn't gated either");
  frame("disabled again");
  check(collector.inputs.empty(), "still nothing on the second frame");

  input::set_actions_enabled(true);
  frame("re-enabled, held");
  check(input::is_held(Action::Jump, 1) && input::is_held(Action::Move, 0),
        "held levels resume when the gate opens");
  check(!input::is_pressed(Action::Move, 0) &&
            !input::is_pressed(Action::Jump, 1) &&
            !input::is_pressed(Action::Jump, Medium::Keyboard),
        "nothing held through the suspension arrives as a fresh press");

  inj::set_key_up(keys::SPACE);
  inj::set_gamepad_button_up(1, gamepad_buttons::RIGHT_FACE_DOWN);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.f);

  // The same gate on the layered system, over the same collector.
  {
    enum class Layer { Main };
    ProvidesLayeredInputMapping<Layer> layered;
    layered.set_binding(Layer::Main, static_cast<int>(Action::Move),
                        {input::KeyChord{keys::D}});
    layered.set_active_layer(Layer::Main);
    LayeredInputSystem<Layer> layered_system;
    auto layered_frame = [&] {
      testing::test_input::reset_frame();
      layered_system.for_each_with(
          entity, collector, entity.get<input::ProvidesMaxGamepadID>(),
          layered, 1.f / 60.f);
    };
    inj::set_key_down(keys::D);
    layered_frame();
    check(input::is_held(Action::Move), "layered: D collects while enabled");
    input::set_actions_enabled(false);
    layered_frame();
    check(collector.inputs.empty() && collector.inputs_pressed.empty(),
          "layered: the gate empties this collector too");
    input::set_actions_enabled(true);
    layered_frame();
    check(input::is_held(Action::Move) && !input::is_pressed(Action::Move),
          "layered: the level resumes, the edge doesn't replay");
    inj::set_key_up(keys::D);
  }

  // Stick maths through the injector. The config deadzone is the default
  // 0.25 unless a line says otherwise.
  std::printf("\n");
  auto show = [](const char *label, Vector2Type v) {
    std::printf("  %-26s (% .4f, % .4f) magnitude %.4f\n", label, v.x, v.y,
                magnitude(v));
  };
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.3f);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_Y, 0.4f);
  Vector2Type v = input::stick(0, input::StickSide::Left);
  show("stick (.3,.4) dz .25", v);
  check(near(v.x, 0.2f) && near(v.y, 0.2666667f),
        "magnitude .5 rescales to 1/3 with direction kept");
  check(near(magnitude(v), 1.f / 3.f), "rescaled magnitude is exact");

  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.2f);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_Y, 0.2f);
  v = input::stick(0, input::StickSide::Left);
  show("stick (.2,.2) dz .25", v);
  check(v.x > 0.f && near(v.x, v.y) && near(magnitude(v), 0.0437893f),
        "a diagonal inside each axis deadzone still reads, radially");

  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 1.f);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_Y, 1.f);
  v = input::stick(0, input::StickSide::Left);
  show("stick (1,1) dz .25", v);
  check(near(magnitude(v), 1.f) && near(v.x, 0.7071068f),
        "a corner is full tilt, not 1.41 of it");

  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.1f);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_Y, -0.1f);
  check(near(input::stick_raw(0, input::StickSide::Left).x, 0.1f) &&
            near(input::stick_raw(0, input::StickSide::Left).y, -0.1f),
        "raw travel below the deadzone survives for flick detection");
  check(magnitude(input::stick(0, input::StickSide::Left)) == 0.f,
        "while the gameplay stick is centred there");

  inj::set_gamepad_axis(0, gamepad_axes::RIGHT_X, -0.6f);
  inj::set_gamepad_axis(0, gamepad_axes::RIGHT_Y, 0.8f);
  v = input::stick(0, input::StickSide::Right);
  show("right (-.6,.8) dz .25", v);
  check(near(v.x, -0.6f) && near(v.y, 0.8f),
        "full magnitude on the right stick comes back unchanged");
  check(magnitude(input::stick(2, input::StickSide::Left)) == 0.f,
        "a pad that isn't connected is centred");

  // Boundaries on the pure function.
  check(magnitude(input::apply_radial_deadzone({0.25f, 0.f}, 0.25f)) == 0.f,
        "exactly on the deadzone is still centred");
  v = input::apply_radial_deadzone({0.26f, 0.f}, 0.25f);
  show("radial (.26,0) dz .25", v);
  check(near(v.x, 0.0133333f), "just outside, the remaining travel rescales");
  check(near(input::apply_radial_deadzone({0.3f, 0.f}, 0.f).x, 0.3f),
        "deadzone 0 is identity inside the unit circle");
  check(near(input::apply_radial_deadzone({0.3f, 0.f}, -1.f).x, 0.3f),
        "a negative deadzone counts as 0");
  check(magnitude(input::apply_radial_deadzone({1.f, 0.f}, 1.f)) == 0.f,
        "a deadzone at 1 leaves nothing usable");
  check(magnitude(input::apply_radial_deadzone({0.f, 0.f}, 0.25f)) == 0.f,
        "the centre stays the centre");
  check(near(input::apply_radial_deadzone({0.75f, 0.f}, 0.5f).x, 0.5f),
        "an explicit deadzone rescales its own travel");

  // The configured deadzone is what the two-argument stick reads.
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.4f);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_Y, 0.f);
  check(input::stick(0, input::StickSide::Left).x > 0.f,
        ".4 reads under the default .25");
  entity.get<input::ProvidesInputConfig>().gamepad_deadzone = 0.5f;
  check(input::stick(0, input::StickSide::Left).x == 0.f,
        "and centres once the config asks for .5");
  check(input::stick(0, input::StickSide::Left, 0.1f).x > 0.f,
        "an explicit deadzone still wins over the config");
  entity.get<input::ProvidesInputConfig>().gamepad_deadzone = input::DEADZONE;

  inj::reset_all();
  testing::test_input::detail::test_mode = false;
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
