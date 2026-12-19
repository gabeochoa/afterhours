#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/input_prompts.h>
#include "input_raylib_unused_stubs.h"
#include <algorithm>
#include <array>
#include <cassert>

// A temporary input overlay (a held drawing mode, a map, an inventory)
// borrows particular controls from the active layer instead of replacing
// it. Movement keeps working underneath, the cursor stick can't turn the
// camera, and a stroke that's cut short by closing the overlay, unplugging
// the pad, or losing window focus is reported as cancelled rather than
// looking like a release.

namespace {
struct Pad {
  bool available = false;
  std::array<float, 6> axes{};
  std::array<bool, 32> down{};
  std::array<bool, 32> pressed{};
};
std::array<Pad, 8> pads;
std::array<bool, 512> key_down{};
std::array<bool, 512> key_pressed{};
float mouse_dx = 0.f;

void reset_script() {
  pads = {};
  pads[0].available = true;
  key_down.fill(false);
  key_pressed.fill(false);
  mouse_dx = 0.f;
  input_test_window_focused() = false;
}
bool pad_ok(int id) { return id >= 0 && id < 8 && pads[id].available; }
}  // namespace

namespace raylib {
Vector2 GetMouseDelta() { return {mouse_dx, 0.f}; }
bool IsGamepadAvailable(int id) { return pad_ok(id); }
bool IsKeyPressed(int key) {
  return key >= 0 && key < 512 && key_pressed[key];
}
bool IsKeyPressedRepeat(int key) { return IsKeyPressed(key); }
bool IsKeyDown(int key) { return key >= 0 && key < 512 && key_down[key]; }
bool IsMouseButtonDown(int) { return false; }
// A disconnected pad reads as released and centred, the way raylib does.
// The script keeps its held flags, so reconnecting with a button still
// down is expressible.
bool IsGamepadButtonPressed(int id, int button) {
  return pad_ok(id) && button >= 0 && button < 32 && pads[id].pressed[button];
}
bool IsGamepadButtonDown(int id, int button) {
  return pad_ok(id) && button >= 0 && button < 32 && pads[id].down[button];
}
float GetGamepadAxisMovement(int id, int axis) {
  return pad_ok(id) && axis >= 0 && axis < 6 ? pads[id].axes[axis] : 0.f;
}
}  // namespace raylib

using namespace afterhours;

namespace {
constexpr int kLeftX = 0, kRightX = 2;
constexpr int kButtonA = 7, kButtonLB = 9, kButtonStart = 15;

enum class Layer { Walking, Drawing, Menu, Picker, Unused };
enum class Action {
  MoveRight, MoveForward, CameraRight, CameraLeft, Interact, HoldDrawing,
  Pause, CursorRight, CursorLeft, Mark, Confirm
};
constexpr int id(Action action) { return static_cast<int>(action); }

input::AnyInput axis(int a, int dir) {
  return input::GamepadAxisWithDir{static_cast<input::GamepadAxis>(a), dir};
}
input::AnyInput button(int b) { return static_cast<input::GamepadButton>(b); }
input::AnyInput key(int k) { return input::KeyChord{k}; }
input::AnyInput mouse_x(int dir) {
  return input::MouseAxisWithDir{input::MouseAxis::X, dir};
}

using Layers = std::map<Layer, std::map<int, input::ValidInputs>>;

Layers default_layers() {
  Layers layers;
  layers[Layer::Walking] = {
      {id(Action::MoveRight), {axis(kLeftX, 1)}},
      {id(Action::MoveForward), {key(keys::W)}},
      {id(Action::CameraRight), {axis(kRightX, 1), mouse_x(1)}},
      {id(Action::CameraLeft), {axis(kRightX, -1), mouse_x(-1)}},
      // The interact button is the drawing overlay's mark button, and E
      // is an alternate the overlay doesn't borrow.
      {id(Action::Interact), {button(kButtonA), key(keys::E)}},
      {id(Action::HoldDrawing), {button(kButtonLB)}},
      {id(Action::Pause), {button(kButtonStart), key(keys::ESCAPE)}}};
  layers[Layer::Drawing] = {
      {id(Action::CursorRight), {axis(kRightX, 1), mouse_x(1)}},
      {id(Action::CursorLeft), {axis(kRightX, -1), mouse_x(-1)}},
      {id(Action::Mark), {button(kButtonA)}},
      // Pause exists in both layers; Escape only exists underneath.
      {id(Action::Pause), {button(kButtonStart)}}};
  layers[Layer::Menu] = {{id(Action::Confirm), {key(keys::ENTER)}}};
  layers[Layer::Picker] = {{id(Action::Confirm), {button(kButtonA)}}};
  return layers;
}

struct Rig {
  input::InputCollector collector;
  input::ProvidesMaxGamepadID gamepads;
  ProvidesLayeredInputMapping<Layer> mapper;
  LayeredInputSystem<Layer> system;
  Entity entity;

  explicit Rig(Layers layers = default_layers())
      : mapper(layers, Layer::Walking) {}

  void frame() {
    system.for_each_with(entity, collector, gamepads, mapper, 1.f / 60.f);
    // Press edges and mouse motion last one frame on a real backend.
    for (auto &pad : pads) pad.pressed.fill(false);
    key_pressed.fill(false);
    mouse_dx = 0.f;
  }
};

int count(const std::vector<input::ActionDone> &actions, Action action,
          int gamepad = -1) {
  return static_cast<int>(std::count_if(
      actions.begin(), actions.end(), [&](const input::ActionDone &done) {
        return done.action == id(action) &&
               (gamepad < 0 || done.id == gamepad);
      }));
}
bool has(const std::vector<input::ActionDone> &actions, Action action,
         int gamepad = -1) {
  return count(actions, action, gamepad) > 0;
}
bool held(const Rig &rig, Action action, int gamepad = -1) {
  return has(rig.collector.inputs, action, gamepad);
}
bool pressed(const Rig &rig, Action action, int gamepad = -1) {
  return has(rig.collector.inputs_pressed, action, gamepad);
}
bool cancelled(const Rig &rig, Action action, int gamepad = -1) {
  return has(rig.collector.inputs_cancelled, action, gamepad);
}

void press_button(int button, int pad = 0) {
  pads[pad].down[button] = true;
  pads[pad].pressed[button] = true;
}
void release_button(int button, int pad = 0) { pads[pad].down[button] = false; }
void press_key(int k) { key_down[k] = key_pressed[k] = true; }
void release_key(int k) { key_down[k] = false; }

// The library-level stand-in for Cartographer's drawing code. A stroke
// commits a mark when the held mark action goes away, which is exactly
// why a cut stroke has to arrive as a cancellation: without one, closing
// the overlay is indistinguishable from letting go. Interaction is
// derived from the held list too, so a phantom held entry would count.
struct Stroke {
  bool stroking = false;
  bool was_interacting = false;
  int marks = 0;
  int interactions = 0;

  void update(const input::InputCollector &collector) {
    if (has(collector.inputs_cancelled, Action::Mark)) {
      stroking = false;
    } else if (stroking && !has(collector.inputs, Action::Mark)) {
      ++marks;
      stroking = false;
    }
    if (has(collector.inputs_pressed, Action::Mark)) stroking = true;
    const bool interacting = has(collector.inputs, Action::Interact);
    if (interacting && !was_interacting) ++interactions;
    was_interacting = interacting;
  }
};
}  // namespace

namespace {
// The held drawing overlay from the gap list: movement continues, the
// cursor axis can't turn the camera, and releasing the overlay mid-stroke
// neither adds a mark nor triggers an interaction.
void test_held_drawing_overlay() {
  reset_script();
  Rig rig;
  Stroke stroke;
  auto frame = [&] {
    rig.frame();
    stroke.update(rig.collector);
  };

  pads[0].axes[kLeftX] = .8f;
  pads[0].axes[kRightX] = .8f;
  frame();
  assert(held(rig, Action::MoveRight) && held(rig, Action::CameraRight));
  pads[0].axes[kRightX] = 0.f;
  frame();

  // Hold LB to draw. The overlay doesn't bind LB, so the game keeps
  // seeing the button it's holding the mode open with.
  press_button(kButtonLB);
  frame();
  assert(pressed(rig, Action::HoldDrawing));
  assert(rig.mapper.open_overlay(Layer::Drawing));
  assert(rig.mapper.is_overlay_open());
  assert(rig.mapper.get_overlay_layer() == Layer::Drawing);
  assert(rig.mapper.get_active_layer() == Layer::Walking);

  pads[0].axes[kRightX] = .8f;
  frame();
  assert(held(rig, Action::MoveRight));       // walking continues
  assert(held(rig, Action::HoldDrawing));     // unborrowed button passes
  assert(held(rig, Action::CursorRight) && pressed(rig, Action::CursorRight));
  assert(!held(rig, Action::CameraRight) && !pressed(rig, Action::CameraRight));
  assert(!has(rig.collector.inputs_pressed_repeat, Action::CameraRight));

  pads[0].axes[kRightX] = -.8f;
  frame();
  assert(held(rig, Action::CursorLeft) && !held(rig, Action::CameraLeft));
  pads[0].axes[kRightX] = .8f;
  frame();

  // A normal stroke still commits: press, hold, let go.
  press_button(kButtonA);
  frame();
  assert(pressed(rig, Action::Mark) && !held(rig, Action::Interact));
  frame();
  assert(held(rig, Action::Mark) && !pressed(rig, Action::Mark));
  release_button(kButtonA);
  frame();
  assert(stroke.marks == 1 && stroke.interactions == 0);
  assert(rig.collector.inputs_cancelled.empty());

  // Second stroke, cut short by letting go of LB while A and the cursor
  // stick are still held.
  press_button(kButtonA);
  frame();
  frame();
  assert(stroke.stroking);
  release_button(kButtonLB);
  frame();
  assert(!held(rig, Action::HoldDrawing) && held(rig, Action::Mark));
  rig.mapper.close_overlay();
  frame();
  assert(cancelled(rig, Action::Mark));
  assert(!held(rig, Action::Mark));
  // The still-held A and stick don't fall through to the layer
  // underneath, so there's no interaction and no camera jump.
  assert(!held(rig, Action::Interact) && !pressed(rig, Action::Interact));
  assert(!held(rig, Action::CameraRight) && !pressed(rig, Action::CameraRight));
  assert(held(rig, Action::MoveRight));
  assert(stroke.marks == 1 && stroke.interactions == 0 && !stroke.stroking);

  // Cancellation lasts one frame; suppression lasts until the player
  // lets go and recentres.
  frame();
  assert(rig.collector.inputs_cancelled.empty());
  assert(!held(rig, Action::Interact) && !held(rig, Action::CameraRight));
  release_button(kButtonA);
  pads[0].axes[kRightX] = 0.f;
  frame();
  press_button(kButtonA);
  pads[0].axes[kRightX] = .8f;
  frame();
  assert(pressed(rig, Action::Interact) && held(rig, Action::CameraRight));
  assert(stroke.interactions == 1 && stroke.marks == 1);
}

// Opening flushes borrowed controls that were already held, so an
// interact press can't become the start of a stroke.
void test_opening_flushes_held_borrowed_controls() {
  reset_script();
  Rig rig;
  pads[0].axes[kLeftX] = .8f;
  pads[0].axes[kRightX] = .8f;
  press_button(kButtonA);
  rig.frame();
  assert(held(rig, Action::Interact) && held(rig, Action::CameraRight));

  assert(rig.mapper.open_overlay(Layer::Drawing));
  rig.frame();
  assert(held(rig, Action::MoveRight));
  assert(!held(rig, Action::Mark) && !held(rig, Action::CursorRight));
  assert(!held(rig, Action::Interact) && !held(rig, Action::CameraRight));
  assert(cancelled(rig, Action::Interact) && cancelled(rig, Action::CameraRight));
  assert(!cancelled(rig, Action::MoveRight));

  // A genuine press after letting go works, and so does a press that
  // begins after the overlay opened.
  release_button(kButtonA);
  pads[0].axes[kRightX] = 0.f;
  rig.frame();
  press_button(kButtonA);
  pads[0].axes[kRightX] = .8f;
  rig.frame();
  assert(pressed(rig, Action::Mark) && held(rig, Action::CursorRight));
}

void test_unborrowed_bindings_pass_through() {
  reset_script();
  Rig rig;
  rig.frame();
  assert(rig.mapper.open_overlay(Layer::Drawing));
  rig.frame();

  // E is Interact's other binding and the overlay didn't borrow it.
  press_key(keys::E);
  rig.frame();
  assert(pressed(rig, Action::Interact) && held(rig, Action::Interact));
  release_key(keys::E);
  rig.frame();

  // Pause is in both layers. Escape only exists underneath and still
  // works, and Start produces one action rather than one per layer.
  press_key(keys::ESCAPE);
  rig.frame();
  assert(pressed(rig, Action::Pause));
  release_key(keys::ESCAPE);
  rig.frame();
  press_button(kButtonStart);
  rig.frame();
  assert(count(rig.collector.inputs, Action::Pause) == 1);
  assert(count(rig.collector.inputs_pressed, Action::Pause) == 1);
  release_button(kButtonStart);
  rig.frame();

  // Mouse motion is new input each frame rather than a held level, so
  // the overlay consumes it while open and doesn't latch it afterwards.
  mouse_dx = 20.f;
  rig.frame();
  assert(held(rig, Action::CursorRight) && !held(rig, Action::CameraRight));
  rig.mapper.close_overlay();
  mouse_dx = 20.f;
  rig.frame();
  assert(held(rig, Action::CameraRight));
  assert(rig.collector.inputs_cancelled.empty());
}

// Borrowing is by physical control. An overlay that binds one direction
// of a stick or a bare key still keeps the opposite direction and the
// chorded version from reaching the layer underneath.
void test_borrowing_is_by_physical_control() {
  reset_script();
  Layers layers;
  layers[Layer::Walking] = {
      {id(Action::CameraRight), {axis(kRightX, 1)}},
      {id(Action::CameraLeft), {axis(kRightX, -1)}},
      {id(Action::Interact),
       {input::KeyChord{keys::E, input::KeyChord::MOD_SHIFT}}}};
  layers[Layer::Drawing] = {{id(Action::CursorRight), {axis(kRightX, 1)}},
                             {id(Action::Mark), {key(keys::E)}}};
  Rig rig(layers);
  rig.frame();
  assert(rig.mapper.open_overlay(Layer::Drawing));
  pads[0].axes[kRightX] = -.8f;
  rig.frame();
  assert(!held(rig, Action::CameraLeft) && !held(rig, Action::CursorRight));
  pads[0].axes[kRightX] = 0.f;
  key_down[keys::LEFT_SHIFT] = true;
  press_key(keys::E);
  rig.frame();
  assert(pressed(rig, Action::Mark) && !held(rig, Action::Interact));
}

void test_disconnect_cancels_and_reconnect_does_not_inherit() {
  reset_script();
  Rig rig;
  rig.frame();
  assert(rig.mapper.open_overlay(Layer::Drawing));
  pads[0].axes[kLeftX] = .8f;
  press_button(kButtonA);
  rig.frame();
  assert(held(rig, Action::Mark) && held(rig, Action::MoveRight));

  // The pad goes away mid-stroke. Its held actions are cancelled, while
  // the keyboard keeps working in the same frame.
  pads[0].available = false;
  press_key(keys::E);
  rig.frame();
  assert(cancelled(rig, Action::Mark) && cancelled(rig, Action::MoveRight));
  assert(!held(rig, Action::Mark) && !held(rig, Action::MoveRight));
  assert(pressed(rig, Action::Interact));
  assert(rig.mapper.is_overlay_open());
  release_key(keys::E);
  rig.frame();
  assert(rig.collector.inputs_cancelled.empty());

  // Reconnecting with A still down and the stick still tilted doesn't
  // resume the stroke or the walk.
  pads[0].available = true;
  rig.frame();
  assert(!held(rig, Action::Mark) && !held(rig, Action::MoveRight));
  release_button(kButtonA);
  pads[0].axes[kLeftX] = 0.f;
  rig.frame();
  press_button(kButtonA);
  pads[0].axes[kLeftX] = .8f;
  rig.frame();
  assert(pressed(rig, Action::Mark) && held(rig, Action::MoveRight));

  // One pad disconnecting doesn't cancel another pad's held input.
  reset_script();
  pads[1].available = true;
  Rig two;
  two.frame();
  assert(two.mapper.open_overlay(Layer::Drawing));
  pads[0].axes[kLeftX] = .8f;
  press_button(kButtonA, 1);
  two.frame();
  assert(held(two, Action::MoveRight, 0) && held(two, Action::Mark, 1));
  pads[1].available = false;
  two.frame();
  assert(cancelled(two, Action::Mark, 1));
  assert(held(two, Action::MoveRight, 0) && !cancelled(two, Action::MoveRight));
}

void test_focus_loss_cancels_and_regain_does_not_inherit() {
  reset_script();
  input_test_window_focused() = true;
  Rig rig;
  rig.frame();
  assert(rig.mapper.open_overlay(Layer::Drawing));
  pads[0].axes[kLeftX] = .8f;
  press_button(kButtonA);
  rig.frame();
  assert(held(rig, Action::Mark) && held(rig, Action::MoveRight));

  input_test_window_focused() = false;
  rig.frame();
  assert(cancelled(rig, Action::Mark) && cancelled(rig, Action::MoveRight));
  assert(rig.collector.inputs.empty() && rig.collector.inputs_pressed.empty());
  assert(rig.mapper.is_overlay_open());

  // New input while the window is unfocused doesn't collect either.
  press_button(kButtonStart);
  pads[0].axes[kRightX] = .8f;
  rig.frame();
  assert(rig.collector.inputs.empty() && rig.collector.inputs_cancelled.empty());

  // Everything still held when focus comes back stays suppressed. On
  // sokol this includes keys the backend never saw released.
  input_test_window_focused() = true;
  rig.frame();
  assert(rig.collector.inputs.empty());
  release_button(kButtonA);
  release_button(kButtonStart);
  pads[0].axes[kLeftX] = pads[0].axes[kRightX] = 0.f;
  rig.frame();
  press_button(kButtonA);
  pads[0].axes[kLeftX] = .8f;
  rig.frame();
  assert(pressed(rig, Action::Mark) && held(rig, Action::MoveRight));
}

void test_replacing_and_missing_overlays() {
  reset_script();
  Rig rig;
  rig.frame();
  assert(!rig.mapper.open_overlay(Layer::Unused));
  assert(!rig.mapper.is_overlay_open());
  rig.mapper.close_overlay();  // no overlay: nothing happens
  rig.frame();
  assert(rig.collector.inputs_cancelled.empty());

  // Opening a second overlay replaces the first and cuts its stroke.
  assert(rig.mapper.open_overlay(Layer::Drawing));
  press_button(kButtonA);
  rig.frame();
  assert(held(rig, Action::Mark));
  assert(rig.mapper.open_overlay(Layer::Picker));
  rig.frame();
  assert(cancelled(rig, Action::Mark) && !held(rig, Action::Confirm));
  assert(rig.mapper.get_overlay_layer() == Layer::Picker);
  release_button(kButtonA);
  rig.frame();
  press_button(kButtonA);
  rig.frame();
  assert(pressed(rig, Action::Confirm) && !held(rig, Action::Interact));
  release_button(kButtonA);
  rig.mapper.close_overlay();
  rig.frame();

  // An overlay still collects when the active layer has no mapping.
  rig.mapper.set_active_layer(Layer::Unused);
  rig.frame();
  assert(rig.collector.inputs.empty());
  assert(rig.mapper.open_overlay(Layer::Drawing));
  press_button(kButtonA);
  rig.frame();
  assert(pressed(rig, Action::Mark));
}

void test_effective_bindings_and_prompts() {
  reset_script();
  Rig rig;
  assert(rig.mapper.effective_bindings(id(Action::Interact)).size() == 2);
  assert(rig.mapper.open_overlay(Layer::Drawing));
  // Interact keeps only E, Pause keeps both layers' bindings, and the
  // camera has nothing left while the cursor owns the stick and mouse.
  const auto interact = rig.mapper.effective_bindings(id(Action::Interact));
  assert(interact.size() == 1 && interact[0] == key(keys::E));
  assert(rig.mapper.effective_bindings(id(Action::Pause)).size() == 2);
  assert(rig.mapper.effective_bindings(id(Action::CameraRight)).empty());
  assert(rig.mapper.effective_bindings(id(Action::Mark)).size() == 1);
  // get_bindings still means the active layer on its own.
  assert(rig.mapper.get_bindings(id(Action::Interact)).size() == 2);
  assert(rig.mapper.get_bindings(id(Action::Mark)).empty());

  input_prompts::DevicePreference gamepad;
  gamepad.pinned = input::Device::Gamepad;
  const auto prompt = input_prompts::prompt_for(rig.mapper, id(Action::Mark),
                                                rig.collector, gamepad);
  assert(prompt && !prompt->label.empty());
  assert(!input_prompts::prompt_for(rig.mapper, id(Action::CameraRight),
                                    rig.collector, gamepad));
}

// Callers that never open an overlay keep the old behavior, including a
// held key carrying across a plain layer switch.
void test_plain_layered_input_is_unchanged() {
  reset_script();
  Rig rig;
  rig.mapper.set_active_layer(Layer::Menu);
  key_down[keys::W] = true;
  rig.frame();
  assert(!held(rig, Action::MoveForward));
  rig.mapper.set_active_layer(Layer::Walking);
  rig.frame();
  assert(held(rig, Action::MoveForward));
  assert(rig.collector.inputs_cancelled.empty());
  key_down[keys::W] = false;
  rig.frame();

  press_key(keys::ENTER);
  rig.frame();
  assert(!held(rig, Action::Confirm));  // Menu isn't the active layer
  release_key(keys::ENTER);
  rig.mapper.set_active_layer(Layer::Menu);
  rig.frame();
  press_key(keys::ENTER);
  rig.frame();
  assert(pressed(rig, Action::Confirm));

  // Runtime remapping still works, and a missing layer still collects
  // nothing while time since the last input accumulates.
  release_key(keys::ENTER);
  rig.mapper.set_binding(Layer::Menu, id(Action::Confirm), {key(keys::SPACE)});
  rig.frame();
  press_key(keys::SPACE);
  rig.frame();
  assert(pressed(rig, Action::Confirm));
  release_key(keys::SPACE);
  rig.mapper.set_active_layer(Layer::Unused);
  const float before = rig.collector.since_last_input;
  rig.frame();
  assert(rig.collector.inputs.empty());
  assert(rig.collector.since_last_input > before);
  assert(!rig.mapper.is_overlay_open());
  assert(rig.mapper.get_overlay_layer() == std::nullopt);
}

// A release that happens between frames is still a release, an action
// kept alive by an unborrowed alternate isn't cancelled, and a control
// only the overlay binds is flushed like any other.
void test_releases_alternates_and_overlay_only_controls() {
  reset_script();
  Rig rig;
  rig.frame();
  assert(rig.mapper.open_overlay(Layer::Drawing));
  press_button(kButtonA);
  rig.frame();
  assert(held(rig, Action::Mark));
  release_button(kButtonA);
  rig.mapper.close_overlay();
  rig.frame();
  assert(rig.collector.inputs_cancelled.empty());
  press_button(kButtonA);
  rig.frame();
  assert(pressed(rig, Action::Interact));

  // A and E both hold Interact. Borrowing A cuts the button, but the
  // action itself was never interrupted.
  key_down[keys::E] = true;
  rig.frame();
  assert(rig.mapper.open_overlay(Layer::Drawing));
  rig.frame();
  assert(held(rig, Action::Interact) && !cancelled(rig, Action::Interact));
  assert(!held(rig, Action::Mark));
  release_button(kButtonA);
  key_down[keys::E] = false;
  rig.mapper.close_overlay();
  rig.frame();

  // Nothing underneath binds the trigger, so holding it before the
  // overlay opens still can't start a stroke.
  reset_script();
  Layers layers;
  layers[Layer::Walking] = {{id(Action::MoveRight), {axis(kLeftX, 1)}}};
  layers[Layer::Drawing] = {{id(Action::Mark), {axis(5, 1)}}};
  Rig trigger(layers);
  pads[0].axes[5] = .9f;
  pads[0].axes[kLeftX] = .8f;
  trigger.frame();
  assert(trigger.mapper.open_overlay(Layer::Drawing));
  trigger.frame();
  assert(held(trigger, Action::MoveRight) && !held(trigger, Action::Mark));
  pads[0].axes[5] = 0.f;
  trigger.frame();
  pads[0].axes[5] = .9f;
  trigger.frame();
  assert(pressed(trigger, Action::Mark));
}

// Remapping the overlay while it's open and switching the layer
// underneath it both go through the same borrowing rules.
void test_remap_and_layer_switch_under_overlay() {
  reset_script();
  Rig rig;
  rig.frame();
  assert(rig.mapper.open_overlay(Layer::Drawing));
  press_button(kButtonA);
  rig.frame();
  assert(held(rig, Action::Mark));
  rig.mapper.set_binding(Layer::Drawing, id(Action::Mark),
                         {button(kButtonStart)});
  rig.frame();
  assert(cancelled(rig, Action::Mark) && !held(rig, Action::Interact));
  release_button(kButtonA);
  rig.frame();

  rig.mapper.set_active_layer(Layer::Menu);
  pads[0].axes[kRightX] = .8f;
  press_key(keys::ENTER);
  rig.frame();
  assert(held(rig, Action::CursorRight) && !held(rig, Action::CameraRight));
  assert(pressed(rig, Action::Confirm));
}

// Held-state cleanup isn't overlay-only. A plain layered caller that
// loses a pad or the window gets the cancellation too.
void test_disconnect_and_focus_without_overlay() {
  reset_script();
  Rig rig;
  pads[0].axes[kLeftX] = .8f;
  rig.frame();
  pads[0].available = false;
  rig.frame();
  assert(cancelled(rig, Action::MoveRight) && !held(rig, Action::MoveRight));

  reset_script();
  input_test_window_focused() = true;
  Rig focused;
  pads[0].axes[kLeftX] = .8f;
  focused.frame();
  input_test_window_focused() = false;
  focused.frame();
  assert(cancelled(focused, Action::MoveRight));
  assert(focused.collector.inputs.empty());
}

// Every pad present used to read as no pads at all, which the disconnect
// tracking can't afford.
void test_every_pad_present() {
  reset_script();
  for (auto &pad : pads) pad.available = true;
  Rig rig;
  pads[7].axes[kLeftX] = .8f;
  rig.frame();
  assert(held(rig, Action::MoveRight, 7));
  assert(rig.gamepads.max_gamepad_available == 7);
  pads[7].available = false;
  rig.frame();
  assert(cancelled(rig, Action::MoveRight, 7));
}

void test_singleton_helpers() {
  reset_script();
  Entity &entity = EntityHelper::createPermanentEntity();
  layered_input<Layer>::add_singleton_components(entity, default_layers(),
                                                 Layer::Walking);
  LayeredInputSystem<Layer> system;
  auto &mapper = entity.get<ProvidesLayeredInputMapping<Layer>>();
  auto frame = [&] {
    system.for_each_with(entity, entity.get<input::InputCollector>(),
                         entity.get<input::ProvidesMaxGamepadID>(), mapper,
                         1.f / 60.f);
    for (auto &pad : pads) pad.pressed.fill(false);
    key_pressed.fill(false);
  };
  frame();
  assert(mapper.open_overlay(Layer::Drawing));
  press_button(kButtonA);
  frame();
  assert(input::is_held(Action::Mark) && !input::is_cancelled(Action::Mark));
  assert(input::get_input_collector().inputs_cancelled().empty());
  mapper.close_overlay();
  frame();
  assert(input::is_cancelled(Action::Mark));
  assert(!input::is_held(Action::Interact));
}
}  // namespace

int main() {
  test_held_drawing_overlay();
  test_opening_flushes_held_borrowed_controls();
  test_unborrowed_bindings_pass_through();
  test_borrowing_is_by_physical_control();
  test_disconnect_cancels_and_reconnect_does_not_inherit();
  test_focus_loss_cancels_and_regain_does_not_inherit();
  test_replacing_and_missing_overlays();
  test_effective_bindings_and_prompts();
  test_plain_layered_input_is_unchanged();
  test_releases_alternates_and_overlay_only_controls();
  test_remap_and_layer_switch_under_overlay();
  test_disconnect_and_focus_without_overlay();
  test_every_pad_present();
  test_singleton_helpers();
}
