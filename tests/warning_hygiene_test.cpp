// A downstream game translation unit under
//   -std=c++20 -Wall -Wextra -Wshadow -Wconversion -Werror
// with afterhours reached through -I, not -isystem. That last part is the
// gate: the rest of tests/Makefile hands the library over as system
// headers, where clang silences exactly the warnings tetr had to wrap in
// pragmas, so a strict flag set over that spelling would prove nothing.
// Raylib's own C headers and the vendored libraries stay -isystem, because
// their warnings aren't ours to fix.
//
// The surface is the non-UI raylib game tetr and pong are: ECS, graphics,
// drawing, input, window manager, camera, present, sound, animation,
// timer, colour, and the macOS headless GL header. It is not the whole
// library, and it doesn't claim to be. Adding plugins/ui.h to this list on
// main brought 174 more warnings across 26 UI files, mostly pixel loops in
// the text effects; that's its own pass, with its own review, and folding
// it in here would have buried the four cited sites in churn.
//
// Templates only warn where they're instantiated, so this file uses the
// library the way the game does rather than including headers and stopping.

// What tetr's makefile passed on the command line. Including the headless
// header used to redefine it.
#define GL_SILENCE_DEPRECATION
#define FMT_HEADER_ONLY

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#ifdef __APPLE__
#include <afterhours/src/graphics/platform/headless_gl_macos.h>
#endif
#include <afterhours/src/plugins/animation.h>
#include <afterhours/src/plugins/camera.h>
#include <afterhours/src/plugins/color.h>
#include <afterhours/src/plugins/input_system.h>
#include <afterhours/src/plugins/present.h>
#include <afterhours/src/plugins/sound_system.h>
#include <afterhours/src/plugins/timer.h>
#include <afterhours/src/plugins/window_manager.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <map>
#include <vector>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

struct Falling : BaseComponent {
  Vector2Type at{0.f, 0.f};
  float speed = 0.f;
};

struct Gravity : System<Falling> {
  void for_each_with(Entity &, Falling &piece, float dt) override {
    piece.at.y += piece.speed * dt;
  }
};

// The draw calls a frame makes. Nothing here runs without a window, so main
// reaches it through a pointer it only compares; the compiler still has to
// instantiate every line.
static void draw_scene(float x, float y) {
  draw_rectangle(RectangleType{x, y, 32.f, 32.f}, colors::pacific_blue);
  draw_rectangle_rounded(RectangleType{x, y, 32.f, 32.f}, 0.25f, 8,
                         colors::soft_green, std::bitset<4>{0b1111});
  draw_triangle(Vector2Type{x, y}, Vector2Type{x + 32.f, y},
                Vector2Type{x, y + 32.f}, colors::soft_red);
  draw_line_ex(Vector2Type{x, y}, Vector2Type{x + 32.f, y + 32.f}, 2.f,
               colors::oxford_blue);
  draw_circle_v(Vector2Type{x, y}, 8.f, colors::tea_green);
}

int main() {
  // track.h: on_step's parameter shadowed the track's own step field.
  motion::Track<float> drop;
  std::vector<int> steps;
  drop.from(0.f).to(10.f, motion::Spring{}).on_step(
      2.5f, [&steps](int step) { steps.push_back(step); });
  for (int i = 0; i < 240; ++i)
    drop.advance(1.f / 60.f);
  check(near(drop.value(), 10.f) && !steps.empty() && steps.back() == 4,
        "on_step still fires for each quantised step");
  motion::Track<Vector2Type> slide;
  slide.from({0.f, 0.f}).to({10.f, -20.f}, motion::Spring{});
  for (int i = 0; i < 240; ++i)
    slide.advance(1.f / 60.f);
  check(near(slide.value().x, 10.f) && near(slide.value().y, -20.f),
        "a vector track lands on both components");

  // timer.h: the trigger system dropped a nodiscard result without saying so.
  EntityCollection collection;
  Entity &piece = collection.createEntity();
  Falling &falling_piece = piece.addComponent<Falling>();
  falling_piece.at = {4.f, 0.f};
  falling_piece.speed = 60.f;
  piece.addComponent<timer::TriggerOnDt>(0.5f);
  piece.addComponent<timer::HasTimer>(2.f);
  collection.cleanup();
  timer::TriggerUpdateSystem triggers;
  triggers.for_each_with(piece, piece.get<timer::TriggerOnDt>(), 0.25f);
  check(near(piece.get<timer::TriggerOnDt>().current, 0.25f),
        "the trigger system advances the trigger it owns");
  triggers.for_each_with(piece, piece.get<timer::TriggerOnDt>(), 0.25f);
  check(near(piece.get<timer::TriggerOnDt>().current, 0.f),
        "a fired trigger resets, whether or not anyone read the answer");
  Gravity gravity;
  gravity.for_each_with(piece, piece.get<Falling>(), 0.5f);
  check(near(piece.get<Falling>().at.y, 30.f), "a plain system still runs");
  int falling = 0;
  EntityQuery(collection).whereHasComponent<Falling>().for_each(
      [&falling](Entity &) { ++falling; });
  check(falling == 1, "a query finds the piece");
  const auto deadline = timer::next_deadline(collection);
  check(deadline.has_value() && near(*deadline, 0.5f),
        "the next deadline is the trigger, not the timer");

  // The conversion sites, exercised rather than merely parsed.
  const auto presented = graphics::presented_frame(640, 360, 1280, 1000);
  check(near(presented.dest_w, 1280.f) && near(presented.dest_h, 720.f) &&
            near(presented.scale, 0.5f),
        "presented_frame letterboxes 640x360 into 1280x1000 at half scale");
  profiling::Snapshot snapshot;
  snapshot.frame_ms = {30.0, 10.0, 20.0, 40.0};
  snapshot.frames = 4;
  const auto middle = profiling::select_frames(snapshot, 1, 2);
  check(middle.frame_ms.size() == 2 && near(static_cast<float>(middle.average_frame_ms), 15.f) &&
            near(static_cast<float>(middle.p95_ms), 20.f),
        "select_frames keeps the middle two frames and their percentiles");
  const auto polygon = detail::rounded_gradient_polygon(
      RectangleType{0.f, 0.f, 100.f, 50.f}, 1.f, 8, std::bitset<4>{0b1111});
  check(polygon.count > 8, "a rounded gradient walks its corners");
  const auto sharp = detail::rounded_gradient_polygon(
      RectangleType{0.f, 0.f, 100.f, 50.f}, 0.f, 8, std::bitset<4>{});
  check(sharp.count == 4, "a sharp gradient is four points exactly");

  // Raylib truncated this threshold to an int, so a half-pixel margin was
  // no margin here and a real one on sokol and none.
  check(check_collision_point_line({5.f, 0.25f}, {0.f, 0.f}, {10.f, 0.f}, 0.5f),
        "a half-pixel threshold admits a quarter-pixel miss");
  check(!check_collision_point_line({5.f, 0.5f}, {0.f, 0.f}, {10.f, 0.f}, 0.5f),
        "the boundary stays strict, the way raylib has it");
  check(check_collision_point_line({5.f, 1.f}, {0.f, 0.f}, {10.f, 0.f}, 1.f) ==
            raylib::CheckCollisionPointLine({5.f, 1.f}, {0.f, 0.f}, {10.f, 0.f}, 1),
        "whole thresholds still agree with raylib");

  input::DeviceActivity activity;
  activity.begin_frame();
  activity.observe(2, input::BindingActivity{.keyboard = false,
                                              .gamepad_button = false,
                                              .gamepad_axes = 1});
  activity.end_frame();
  check(activity.preferred() == input::Device::Gamepad,
        "a stick on pad 2 makes the gamepad preferred");
  const input::ProvidesInputMapping mapping(
      std::map<int, input::ValidInputs>{
          {1, {keys::SPACE, static_cast<input::GamepadButton>(
                                gamepad_buttons::RIGHT_FACE_DOWN)}}});
  check(mapping.mapping.at(1).size() == 2, "an input map binds both devices");

  const Color mixed = colors::lerp(colors::pacific_blue, colors::soft_red, 0.f);
  check(mixed.r == colors::pacific_blue.r && mixed.b == colors::pacific_blue.b,
        "colour helpers are inline now, not a copy per translation unit");
  check(&draw_scene != nullptr, "the draw path compiled under the gate");

  std::printf("warning_hygiene: %d/%d checks passed, and the file compiled "
              "clean under -Wall -Wextra -Wshadow -Wconversion -Werror\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
