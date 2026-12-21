// Geometry across time: a one-frame jump cannot pass an assertion
// written after a wait, because the mark read the frame it was asked
// about and the trace sampled every one in between.
//
// Real scripts against a scene rebuilt every frame, with the
// animation driven from the script. The negative cases are the
// defects themselves -- a transcript two frames late, a glide that
// is one jump -- not malformed spellings of them.
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <chrono>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;
using ui_test::ImmTestHarness;

namespace {

struct Scene {
  ImmTestHarness h;
  float dock_extra = 0.f;
  std::string mode;
  int anim = 0;
  float scroll = 0.f;

  void build() {
    float dock = dock_extra;
    float transcript = 0.f;
    if (!mode.empty()) {
      ++anim;
      // The first character in a narrow composer: the dock grows,
      // and the transcript either follows in that frame or two later.
      if (mode == "together") dock = transcript = anim >= 6 ? 50.f : 0.f;
      if (mode == "late") {
        dock = anim >= 6 ? 50.f : 0.f;
        transcript = anim >= 8 ? 50.f : 0.f;
      }
      if (mode == "glide") scroll = std::min(80.f, anim * 4.f);
      if (mode == "jump") scroll = anim >= 10 ? 80.f : 0.f;
    }
    h.begin_frame();
    const auto box = [this](Entity &parent, int slot, const char *name,
                            float x, float y, float w, float height) {
      return ui::imm::div(h.context(), ui::imm::mk(parent, slot),
                          ui::imm::ComponentConfig{}
                              .with_size({ui::pixels(w), ui::pixels(height)})
                              .with_absolute_position(x, y)
                              .with_debug_name(name));
    };
    box(h.root(), 0, "row", 0, 0, 100, 20);
    box(h.root(), 1, "row", 400, 0, 100, 20);
    auto view = box(h.root(), 2, "transcript", 0, 100 + transcript, 400, 200);
    box(h.root(), 3, "dock", 0, 320 + dock, 400, 60);
    auto panel = box(h.root(), 4, "panel", 0, 480, 300, 80);
    box(panel.ent(), 0, "card", 10, 10, 100, 40);
    box(h.root(), 5, "card", 400, 480, 100, 40);
    if (!view.ent().has<ui::HasScrollView>())
      view.ent().addComponent<ui::HasScrollView>();
    h.layout_only();
    view.ent().get<ui::HasScrollView>().scroll_offset = {0.f, scroll};
    ui::imm::retire_unbuilt_ui_elements();
  }

  bool run(std::string_view script, int max_frames = 400) {
    static int serial = 0;
    const auto path =
        std::filesystem::temp_directory_path() /
        ("afterhours-ui-marks-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()) +
         "-" + std::to_string(serial++) + ".e2e");
    std::ofstream(path) << script;
    reset_command_error_count();
    auto &coll = EntityHelper::get_default_collection();
    coll.merge_entity_arrays();
    for (auto &e : coll.get_entities())
      if (e && e->has<PendingE2ECommand>()) e->cleanup = true;
    coll.cleanup();

    SystemManager sm;
    register_command(sm, "move_dock", [this](PendingE2ECommand &cmd) {
      dock_extra = 60.f;
      cmd.consume();
    });
    register_command(sm, "animate", [this](PendingE2ECommand &cmd) {
      mode = cmd.arg(0);
      anim = 0;
      cmd.consume();
    });
    register_builtin_handlers(sm);
    ui_commands::register_ui_commands<ui_test::TestInputAction>(sm);
    register_unknown_handler(sm);
    register_cleanup(sm);

    E2ERunner runner;
    runner.set_timeout(60.f);
    runner.load_script(path.string());
    for (int frame = 0; frame < max_frames && !runner.is_finished(); ++frame) {
      build();
      runner.tick(1.f / 60.f);
      coll.merge_entity_arrays();
      sm.tick(EntityHelper::get_entities_for_mod(), 1.f / 60.f);
      coll.cleanup();
      VisibleTextRegistry::instance().clear();
    }
    const bool passed = runner.is_finished() && !runner.has_failed();
    std::filesystem::remove(path);
    reset_command_error_count();
    return passed;
  }
};

PendingE2ECommand pending(std::string name, std::vector<std::string> args) {
  PendingE2ECommand cmd;
  cmd.name = std::move(name);
  cmd.args = std::move(args);
  return cmd;
}

} // namespace

TEST(a_mark_holds_widgets_still_and_measures_a_move) {
  Scene scene;
  CHECK(scene.run(R"e2e(
mark_ui before dock transcript row#2
wait_frames 3
expect_ui_mark before same
move_dock
expect_ui_mark before dock y 55 65
expect_ui_mark before transcript y -1 1
expect_ui_mark before same tol=70
mark_ui scoped card under=panel
expect_ui_mark scoped same
)e2e"));
}

TEST(a_jump_after_the_mark_fails_the_same_assertion) {
  {
    Scene scene;
    CHECK(!scene.run("mark_ui before dock\nmove_dock\nexpect_ui_mark before "
                     "same\n"));
  }
  {
    Scene delta;
    CHECK(!delta.run("mark_ui before dock\nmove_dock\nexpect_ui_mark before "
                     "dock y 0 10\n"));
  }
}

TEST(two_widgets_moving_in_the_same_frame_keep_their_gap) {
  {
    Scene together;
    CHECK(together.run("animate together\ntrace_ui_gap 12 transcript dock\n"));
  }
  // Both destinations are the same as above. Only the trip is wrong,
  // and an assertion after a wait would pass it.
  {
    Scene late;
    CHECK(!late.run("animate late\ntrace_ui_gap 12 transcript dock\n"));
  }
  {
    Scene settled;
    CHECK(settled.run("animate late\nwait_frames 30\nassert_ui dock "
                      "y=370\n"));
  }
}

TEST(a_glide_is_counted_by_its_moving_frames) {
  {
    Scene glide;
    CHECK(glide.run("animate glide\ntrace_scroll 16 transcript 10\n"));
  }
  {
    Scene jump;
    CHECK(!jump.run("animate jump\ntrace_scroll 16 transcript 10\n"));
  }
  {
    Scene still;
    CHECK(!still.run("trace_scroll 16 transcript 2\n"));
  }
}

TEST(names_are_scoped_indexed_and_never_guessed) {
  Scene scene;
  CHECK(!scene.run("mark_ui x row\n"));
  CHECK(!scene.run("mark_ui x card\n"));
  CHECK(scene.run("mark_ui x row#2\nexpect_ui_mark x same\n"));
  CHECK(!scene.run("mark_ui x no_such_widget\n"));
  CHECK(!scene.run("expect_ui_mark nope same\n"));
  CHECK(!scene.run("mark_ui x dock\nexpect_ui_mark x transcript y 0 1\n"));
  CHECK(!scene.run("mark_ui x dock tol=2\n"));
  CHECK(!scene.run("trace_scroll 1 transcript 1\n"));
  CHECK(!scene.run("trace_scroll 10 dock 3\n"));
  CHECK(!scene.run("trace_ui_gap 10 transcript dock axis=z\n"));
}

TEST(a_mark_reads_once_and_does_not_leak_across_scripts) {
  Scene scene;
  scene.build();
  ui_commands::HandleUiMarkCommands handler;
  auto mark = pending("mark_ui", {"before", "dock"});
  handler.for_each_with(scene.h.root(), mark, 0.f);
  CHECK(mark.is_consumed() && mark.succeeded());

  scene.dock_extra = 60.f;
  scene.build();
  auto expect = pending("expect_ui_mark", {"before", "same"});
  handler.for_each_with(scene.h.root(), expect, 0.f);
  // Failed on the frame it was asked about, not retried into a later
  // one where the dock might have come back.
  CHECK(expect.is_consumed() && !expect.succeeded());
  CHECK(expect.error_message.find("moved") != std::string::npos);
  CHECK(expect.error_message.find("320") != std::string::npos);

  auto boundary = pending("__end_of_script", {});
  boundary.consume(); // the runner consumes it itself
  handler.for_each_with(scene.h.root(), boundary, 0.f);
  auto leaked = pending("expect_ui_mark", {"before", "same"});
  handler.for_each_with(scene.h.root(), leaked, 0.f);
  CHECK(leaked.is_consumed() && !leaked.succeeded());
  CHECK(leaked.error_message.find("no mark") != std::string::npos);
}

int main() { return ui_test::run_registered_tests("E2E UI marks"); }
