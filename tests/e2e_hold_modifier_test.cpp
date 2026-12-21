// e2e_hold_modifier_test.cpp
// Hanabi #610: a scripted click couldn't carry a modifier. `key` holds a
// chord's modifiers for two frames, the click commands take none, and
// `hold_key CTRL` emits a press -- so an app mapping the modifier to an
// action fires it, a `key` chord in between releases it, and nothing let go
// when a single script simply ran out of lines.
//
// These run real scripts through the runner and the registered handlers,
// with a click listener that records what the modifier state was at the
// moment the click landed. That's the upstream acceptance test the gap
// asked for, plus the leak cases.

#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/e2e_testing.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace afterhours;
using namespace afterhours::testing;
namespace inj = afterhours::testing::input_injector;

constexpr std::array<int, 4> kModifiers = {keys::LEFT_CONTROL,
                                           keys::LEFT_SHIFT, keys::LEFT_ALT,
                                           keys::LEFT_SUPER};

// The app side of Cmd+click: it doesn't poll modifiers on a schedule, it
// reads them when its click listener fires. It also reads A, so a script
// that taps a chord in the middle isn't failed for an unread press.
struct ClickListener : System<> {
  std::vector<std::array<bool, 4>> clicks;
  bool should_iterate() const override { return false; }
  void once(float) override {
    inj::consume_press(keys::A);
    if (!inj::is_mouse_button_pressed())
      return;
    std::array<bool, 4> down{};
    for (size_t i = 0; i < kModifiers.size(); i++)
      down[i] = inj::is_key_down(kModifiers[i]);
    clicks.push_back(down);
  }
};

struct RunnerFixture {
  EntityCollection collection;
  SystemManager sm;
  E2ERunner runner;
  ClickListener *listener = new ClickListener;
  std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("afterhours-hold-modifier-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  int scripts = 0;

  RunnerFixture() {
    EntityHelper::set_default_collection(&collection);
    reset_command_error_count();
    test_input::reset_all();
    key_release_detail::reset();
    register_all_handlers(sm);
    sm.register_update_system(std::unique_ptr<SystemBase>(listener));
    std::filesystem::create_directory(directory);
  }
  ~RunnerFixture() {
    test_input::reset_all();
    key_release_detail::reset();
    EntityHelper::set_default_collection(nullptr);
    std::filesystem::remove_all(directory);
  }

  void load(const std::string &script) {
    const auto path =
        directory / ("case" + std::to_string(scripts++) + ".e2e");
    std::ofstream(path) << script;
    runner.load_script(path.string());
  }
  void load_batch(const std::vector<std::string> &bodies) {
    const auto batch = directory / "batch";
    std::filesystem::create_directory(batch);
    for (size_t i = 0; i < bodies.size(); i++)
      std::ofstream(batch / (std::to_string(i) + ".e2e")) << bodies[i];
    runner.load_scripts_from_directory(batch.string());
  }
  void frames(int n = 240) {
    const float dt = 1.f / 60.f;
    for (int i = 0; i < n && !runner.is_finished(); ++i) {
      runner.tick(dt);
      sm.run(dt);
      test_input::reset_frame();
    }
  }
  bool all_up() const {
    for (int key : kModifiers)
      if (inj::peek_key_down(key) || inj::modifier_is_script_held(key))
        return false;
    return true;
  }
};

// The gap's acceptance test, in script form.
TEST(modified_click_sees_the_modifier_and_a_bare_one_does_not) {
  RunnerFixture f;
  f.load("hold_modifier ctrl\n"
         "click 10 10\n"
         "release_modifier ctrl\n"
         "click 10 10\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.runner.has_failed());
  CHECK(f.listener->clicks.size() == 2);
  if (f.listener->clicks.size() == 2) {
    CHECK(f.listener->clicks[0] ==
          (std::array<bool, 4>{true, false, false, false}));
    CHECK(f.listener->clicks[1] ==
          (std::array<bool, 4>{false, false, false, false}));
  }
  CHECK(f.all_up());
}

// Every modifier, the chord aliases, and several named at once.
TEST(all_four_modifiers_and_their_aliases) {
  RunnerFixture f;
  f.load("hold_modifier shift alt\n"
         "click 10 10\n"
         "release_modifier shift\n"
         "hold_modifier CMD\n"
         "click 10 10\n"
         "release_modifier option super\n"
         "click 10 10\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.runner.has_failed());
  CHECK(f.listener->clicks.size() == 3);
  if (f.listener->clicks.size() == 3) {
    CHECK(f.listener->clicks[0] ==
          (std::array<bool, 4>{false, true, true, false}));
    CHECK(f.listener->clicks[1] ==
          (std::array<bool, 4>{false, false, true, true}));
    CHECK(f.listener->clicks[2] ==
          (std::array<bool, 4>{false, false, false, false}));
  }
}

// Holding isn't pressing. This is what hold_key CTRL couldn't offer: an
// app that maps LEFT_SHIFT to an action would see it fire, and a script
// where nothing reads the press would be failed for leaving it unread.
TEST(a_held_modifier_is_not_a_press) {
  RunnerFixture f;
  f.load("hold_modifier shift\n"
         "wait_frames 6\n"
         "click 10 10\n"
         "release_modifier shift\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.runner.has_failed()); // no unread press to report
  CHECK(f.listener->clicks.size() == 1);

  // And directly, since the script above only shows it by absence.
  test_input::reset_all();
  EntityCollection coll;
  Entity &e = coll.createEntity();
  PendingE2ECommand cmd;
  cmd.name = "hold_modifier";
  cmd.args = {"shift"};
  HandleHoldModifierCommand{}.for_each_with(e, cmd, 0.f);
  CHECK(cmd.succeeded());
  for (int i = 0; i < 4; i++) {
    test_input::reset_frame();
    CHECK(!inj::consume_press(keys::LEFT_SHIFT));
    CHECK(inj::is_key_down(keys::LEFT_SHIFT));
  }
  test_input::reset_all();
}

// A chord borrows the modifier; it doesn't own it. Before this, the release
// two frames after `key CTRL+A` ended any hold around it.
TEST(a_key_chord_inside_a_hold_does_not_end_it) {
  RunnerFixture f;
  f.load("hold_modifier ctrl\n"
         "key CTRL+A\n"
         "wait_frames 6\n"
         "click 10 10\n"
         "release_modifier ctrl\n"
         "click 10 10\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.runner.has_failed());
  CHECK(f.listener->clicks.size() == 2);
  if (f.listener->clicks.size() == 2) {
    CHECK(f.listener->clicks[0][0]);
    CHECK(!f.listener->clicks[1][0]);
  }
}

TEST(shift_tab_inside_a_shift_hold_does_not_end_it) {
  test_input::reset_all();
  shift_tab_detail::reset();
  EntityCollection coll;
  Entity &e = coll.createEntity();
  inj::hold_modifier(keys::LEFT_SHIFT);
  PendingE2ECommand cmd;
  cmd.name = "shift_tab";
  ui_commands::HandleShiftTabCommand{}.for_each_with(e, cmd, 0.f);
  for (int i = 0; i < 6; i++)
    ui_commands::HandleShiftTabRelease{}.once(1.f / 60.f);
  CHECK(inj::is_key_down(keys::LEFT_SHIFT));
  inj::release_held_modifiers();
  CHECK(!inj::is_key_down(keys::LEFT_SHIFT));
  test_input::reset_all();
  shift_tab_detail::reset();
}

// The leak case. A batch boundary, a skip and a timeout all wipe input; a
// single script running out of lines didn't, so a forgotten release left
// Ctrl down for whatever the host did next.
TEST(a_forgotten_release_does_not_outlive_the_script) {
  RunnerFixture f;
  f.load("hold_modifier ctrl shift\n"
         "click 10 10\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.runner.has_failed());
  CHECK(f.all_up());

  // The next script gets a bare click, which is the part a user would see.
  f.load("click 10 10\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(f.listener->clicks.size() == 2);
  if (f.listener->clicks.size() == 2) {
    CHECK(f.listener->clicks[0][0] && f.listener->clicks[0][1]);
    CHECK(f.listener->clicks[1] ==
          (std::array<bool, 4>{false, false, false, false}));
  }
}

TEST(a_forgotten_release_does_not_cross_a_batch_boundary) {
  RunnerFixture f;
  f.load_batch({"hold_modifier alt\nclick 10 10\n", "click 10 10\n"});
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.runner.has_failed());
  CHECK(f.listener->clicks.size() == 2);
  if (f.listener->clicks.size() == 2) {
    CHECK(f.listener->clicks[0][2]);
    CHECK(f.listener->clicks[1] ==
          (std::array<bool, 4>{false, false, false, false}));
  }
  CHECK(f.all_up());
}

TEST(reset_skip_and_reset_test_state_let_go) {
  for (int action = 0; action < 3; ++action) {
    RunnerFixture f;
    f.load("hold_modifier super\nwait_frames 30\nclick 10 10\n");
    // Run until the hold has landed, then interrupt the script.
    const float dt = 1.f / 60.f;
    for (int i = 0; i < 20 && !inj::peek_key_down(keys::LEFT_SUPER); ++i) {
      f.runner.tick(dt);
      f.sm.run(dt);
      test_input::reset_frame();
    }
    CHECK(inj::peek_key_down(keys::LEFT_SUPER));
    if (action == 0)
      f.runner.reset();
    else if (action == 1)
      f.runner.skip_current_script();
    else {
      EntityCollection coll;
      Entity &e = coll.createEntity();
      PendingE2ECommand cmd;
      cmd.name = "reset_test_state";
      HandleResetTestStateCommand{}.for_each_with(e, cmd, 0.f);
    }
    CHECK(f.all_up());
  }
}

TEST(bad_names_fail_without_holding_anything) {
  test_input::reset_all();
  EntityCollection coll;
  Entity &e = coll.createEntity();
  auto run = [&](const char *name, std::vector<std::string> args) {
    PendingE2ECommand cmd;
    cmd.name = name;
    cmd.args = std::move(args);
    HandleHoldModifierCommand{}.for_each_with(e, cmd, 0.f);
    return cmd;
  };
  CHECK(!run("hold_modifier", {}).succeeded());
  const auto ordinary = run("hold_modifier", {"w"});
  CHECK(!ordinary.succeeded());
  CHECK(ordinary.error_message.find("hold_key") != std::string::npos);
  // Atomic: a typo in the second name shouldn't strand the first.
  CHECK(!run("hold_modifier", {"ctrl", "nope"}).succeeded());
  CHECK(!inj::peek_key_down(keys::LEFT_CONTROL));
  // Releasing something nobody held is not an error.
  CHECK(run("release_modifier", {"ctrl"}).succeeded());
  CHECK(run("hold_modifier", {"Control"}).succeeded());
  CHECK(inj::peek_key_down(keys::LEFT_CONTROL));
  test_input::reset_all();
}

int main() {
  return ui_test::run_registered_tests("E2E hold_modifier (#610)");
}
