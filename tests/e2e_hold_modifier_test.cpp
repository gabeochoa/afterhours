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

TEST(a_forgotten_release_does_not_outlive_the_script) {
  RunnerFixture f;
  f.load("hold_modifier ctrl shift\n"
         "click 10 10\n");
  f.frames();
  CHECK(f.runner.is_finished());
  CHECK(!f.runner.has_failed());
  CHECK(f.all_up());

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
  CHECK(!run("hold_modifier", {"ctrl", "nope"}).succeeded());
  CHECK(!inj::peek_key_down(keys::LEFT_CONTROL));
  CHECK(run("release_modifier", {"ctrl"}).succeeded());
  CHECK(run("hold_modifier", {"Control"}).succeeded());
  CHECK(inj::peek_key_down(keys::LEFT_CONTROL));
  test_input::reset_all();
}

int main() {
  return ui_test::run_registered_tests("E2E hold_modifier (#610)");
}
