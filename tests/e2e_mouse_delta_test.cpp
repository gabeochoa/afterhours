// `mouse_delta x y` is captured-cursor look, not pointer location. A
// reader records the delta and the position on every frame, so the test
// can say which frame the delta landed on, that the next frame reads
// zero, and that the pointer never moved to pay for it.
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/e2e_testing.h>
#include <afterhours/src/plugins/input_system.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::testing;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

struct Frame {
  float dx, dy, x, y;
};

int main() {
  printf("=== e2e mouse_delta ===\n\n");
  const auto dir = std::filesystem::temp_directory_path() /
                   ("ah-mouse-delta-" +
                    std::to_string(std::chrono::steady_clock::now()
                                       .time_since_epoch()
                                       .count()));
  std::filesystem::create_directories(dir);
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);

  const auto script = dir / "look.e2e";
  std::ofstream(script) << "mouse_move 100 80\n"
                           "mouse_delta 12 -5\n"
                           "wait_frames 3\n"
                           "mouse_delta -3.5 9.25\n"
                           "wait_frames 3\n";

  test_input::detail::test_mode = true;
  test_input::reset_all();
  E2ERunner runner;
  runner.load_script(script.string());
  SystemManager systems;
  register_all_handlers(systems);
  std::vector<Frame> frames;
  systems.register_update_system([&](float) {
    const auto d = input::get_mouse_delta();
    const auto p = input::get_mouse_position();
    // Every reader in the frame sees the same delta, like raylib's.
    const auto again = input::get_mouse_delta();
    const auto gfx = graphics::get_mouse_delta();
    if (again.x != d.x || again.y != d.y || gfx.x != d.x || gfx.y != d.y)
      check(false, "input:: and graphics:: agree within the frame");
    frames.push_back({d.x, d.y, p.x, p.y});
  });
  for (int i = 0; i < 120 && !runner.is_finished(); i++) {
    test_input::reset_frame();
    runner.tick(1.f / 60.f);
    systems.run(1.f / 60.f);
  }

  std::vector<size_t> landed;
  for (size_t i = 0; i < frames.size(); i++)
    if (frames[i].dx != 0.f || frames[i].dy != 0.f)
      landed.push_back(i);
  printf("  frames=%zu deltas=%zu", frames.size(), landed.size());
  for (size_t i : landed)
    printf(" [f%zu %.2f,%.2f @ %.0f,%.0f]", i, frames[i].dx, frames[i].dy,
           frames[i].x, frames[i].y);
  printf(" failed=%d\n", runner.has_failed() ? 1 : 0);

  check(runner.is_finished() && !runner.has_failed(), "the script passes");
  check(landed.size() == 2, "each command lands on exactly one frame");
  if (landed.size() == 2) {
    check(frames[landed[0]].dx == 12.f && frames[landed[0]].dy == -5.f,
          "the first frame reads 12,-5");
    check(frames[landed[1]].dx == -3.5f && frames[landed[1]].dy == 9.25f,
          "the second reads -3.5,9.25, fractions and signs intact");
    for (size_t i : landed) {
      check(i > 0 && frames[i - 1].dx == 0.f && frames[i - 1].dy == 0.f,
            "the frame before a delta reads zero");
      check(i + 1 < frames.size() && frames[i + 1].dx == 0.f &&
                frames[i + 1].dy == 0.f,
            "the frame after a delta reads zero");
    }
  }
  bool pointer_stayed = true;
  for (const auto &f : frames)
    if (f.x != 100.f || f.y != 80.f)
      pointer_stayed = false;
  check(pointer_stayed,
        "the pointer stays at 100,80 on every frame, deltas included");

  // Outside a script the doors still agree, and test mode never leaks
  // the real trackpad in at zero.
  test_input::reset_all();
  check(graphics::get_mouse_delta().x == 0.f &&
            graphics::get_mouse_delta().y == 0.f,
        "graphics:: reads the injector's zero, not the hardware");
  input_injector::add_mouse_delta(4.f, -2.f);
  check(!input_injector::detail::mouse.active,
        "a look delta invents no pointer position");
  check(graphics::get_mouse_delta().x == 4.f &&
            graphics::get_mouse_position().x == 0.f,
        "graphics:: sees the delta while the pointer stays put");
  test_input::reset_frame();
  check(graphics::get_mouse_delta().x == 0.f,
        "the next frame reads zero through graphics:: too");

  // Derived and scripted movement add up in a frame, because a real
  // frame's delta is the sum of everything that moved in it.
  test_input::reset_all();
  input_injector::set_mouse_position(10.f, 10.f);
  input_injector::set_mouse_position(15.f, 18.f);
  input_injector::add_mouse_delta(1.f, -3.f);
  check(input::get_mouse_delta().x == 6.f &&
            input::get_mouse_delta().y == 5.f,
        "scripted look adds to the delta a move derived");

  // Malformed commands fail in the handler rather than injecting a
  // partial parse.
  for (const auto &args : {std::vector<std::string>{"12"},
                           {"12", "nope"},
                           {"12px", "3"},
                           {"1", "2", "3"}}) {
    PendingE2ECommand cmd;
    cmd.name = "mouse_delta";
    cmd.args = args;
    Entity &e = collection.createEntity();
    HandleMouseDeltaCommand{}.for_each_with(e, cmd, 0.f);
    check(cmd.is_consumed() && !cmd.succeeded(),
          "mouse_delta refuses anything but two pixel arguments");
    e.cleanup = true;
  }
  collection.cleanup();

  std::filesystem::remove_all(dir);
  EntityHelper::set_default_collection(nullptr);
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
