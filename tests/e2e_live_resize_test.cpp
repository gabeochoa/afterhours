// e2e_live_resize_test.cpp
// live_resize_drag's parsing, refusals and accounting -- everything that
// doesn't need a window. The drag itself needs AppKit and a screen, so it
// lives in sokol_live_resize_test behind AFTERHOURS_WINDOWED_TEST; what CI
// can hold is that the command refuses by name instead of quietly doing
// setFrame:, and that sizes_skipped() actually counts a size nobody drew.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <cstdio>
#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;

namespace {

PendingE2ECommand make_cmd(const char *name, std::vector<std::string> args) {
  PendingE2ECommand cmd;
  cmd.name = name;
  cmd.args = std::move(args);
  return cmd;
}

// A drag like the one this Mac produced: 24 sizes, a draw for each.
void seed_record(int steps, int draws_per_step) {
  live_resize::reset();
  auto &r = live_resize::last();
  r.started = r.ended = true;
  r.start_width = 640;
  r.start_height = 420;
  r.draws_at_start = 100;
  for (int i = 1; i <= steps; ++i)
    r.steps.push_back({640 + i * 10, 420 + i * 6,
                       100 + i * draws_per_step});
  r.draws_at_end = r.steps.empty() ? 100 : r.steps.back().draws;
  r.end_width = r.steps.empty() ? 640 : r.steps.back().width;
  r.end_height = r.steps.empty() ? 420 : r.steps.back().height;
  live_resize::has_record() = true;
}

struct Fixture {
  EntityCollection coll;
  Entity &entity = coll.createEntity();
  Fixture() { live_resize::reset(); }
  ~Fixture() { live_resize::reset(); }
};

} // namespace

TEST(script_parses_the_three_commands) {
  const auto path = std::filesystem::temp_directory_path() /
                    "afterhours-live-resize.e2e";
  {
    std::ofstream out(path);
    out << "live_resize_drag 240 140 24\n"
           "live_resize_drag -120 -60 12 20\n"
           "expect_live_resize_steps >= 12\n"
           "expect_sizes_skipped 0\n";
  }
  const auto cmds = parse_script(path.string());
  CHECK(cmds.size() == 4);
  CHECK(cmds[0].name == "live_resize_drag" && cmds[0].args.size() == 3);
  CHECK(cmds[0].args[0] == "240" && cmds[0].args[2] == "24");
  CHECK(cmds[1].args.size() == 4 && cmds[1].args[0] == "-120" &&
        cmds[1].args[3] == "20");
  CHECK(cmds[2].args.size() == 2 && cmds[2].args[0] == ">=");
  CHECK(cmds[3].args.size() == 1 && cmds[3].args[0] == "0");
  std::filesystem::remove(path);
}

TEST(a_drag_that_cant_happen_refuses_by_name) {
  Fixture f;
  HandleLiveResizeDragCommand handler;
  // No window in this build, whatever backend it is: the none backend has
  // no tracking loop, and a headless sokol run has no window to drag.
  auto cmd = make_cmd("live_resize_drag", {"240", "140", "24"});
  handler.for_each_with(f.entity, cmd, 0.f);
  CHECK(cmd.is_consumed() && !cmd.succeeded());
  CHECK(cmd.error_message.find("live_resize_drag:") != std::string::npos);
  CHECK(!live_resize::has_record());

  // Malformed drags fail before anything is posted.
  for (auto args : {std::vector<std::string>{"0", "0", "24"},
                    {"240", "140", "0"},
                    {"240", "140", "-3"},
                    {"240", "140", "24", "0"},
                    {"240", "140"}}) {
    auto bad = make_cmd("live_resize_drag", args);
    handler.for_each_with(f.entity, bad, 0.f);
    CHECK(bad.is_consumed() && !bad.succeeded());
  }
}

TEST(sizes_skipped_counts_sizes_nobody_drew) {
  Fixture f;
  seed_record(24, 1);
  CHECK(live_resize::last().sizes_skipped() == 0);
  CHECK(live_resize::last().draws() == 24);

  // The planted control, and not hypothetical: the first real run of this
  // command applied 23 sizes and drew none, because the resize draw sat
  // behind a macro the build didn't define.
  seed_record(23, 0);
  CHECK(live_resize::last().sizes_skipped() == 23);
  CHECK(live_resize::last().draws() == 0);

  // One size overtaken by the next.
  seed_record(4, 1);
  live_resize::last().steps[2].draws = live_resize::last().steps[1].draws;
  CHECK(live_resize::last().sizes_skipped() == 1);

  // A draw count that started somewhere other than zero still reads right.
  live_resize::reset();
  auto &r = live_resize::last();
  r.draws_at_start = 500;
  r.steps = {{650, 426, 501}, {660, 432, 502}};
  r.draws_at_end = 502;
  CHECK(r.sizes_skipped() == 0 && r.draws() == 2);
}

TEST(expectations_read_the_last_drag_and_fail_without_one) {
  Fixture f;
  HandleExpectLiveResizeCommand handler;

  auto no_drag = make_cmd("expect_sizes_skipped", {"0"});
  handler.for_each_with(f.entity, no_drag, 0.f);
  CHECK(no_drag.is_consumed() && !no_drag.succeeded());
  CHECK(no_drag.error_message.find("no live_resize_drag") != std::string::npos);

  seed_record(24, 1);
  for (auto [name, args, ok] :
       {std::tuple{"expect_live_resize_steps",
                   std::vector<std::string>{">=", "12"}, true},
        {"expect_live_resize_steps", {">=", "25"}, false},
        {"expect_live_resize_steps", {"12"}, true},   // bare means >=
        {"expect_live_resize_steps", {"==", "24"}, true},
        {"expect_live_resize_steps", {"<=", "24"}, true},
        {"expect_sizes_skipped", {"0"}, true},
        {"expect_sizes_skipped", {"1"}, false},
        {"expect_live_resize_steps", {"!=", "3"}, false},
        {"expect_sizes_skipped", {}, false}}) {
    auto cmd = make_cmd(name, args);
    handler.for_each_with(f.entity, cmd, 0.f);
    CHECK(cmd.is_consumed() && cmd.succeeded() == ok);
    if (!ok && !args.empty())
      CHECK(!cmd.error_message.empty());
  }

  // A failing expectation quotes the drag, so the log says what happened
  // instead of only that a number was wrong.
  seed_record(23, 0);
  auto skipped = make_cmd("expect_sizes_skipped", {"0"});
  handler.for_each_with(f.entity, skipped, 0.f);
  CHECK(!skipped.succeeded());
  CHECK(skipped.error_message.find("23 steps") != std::string::npos);
  CHECK(skipped.error_message.find("0 live draws") != std::string::npos);
}

int main() {
  return ui_test::run_registered_tests("E2E live resize");
}
