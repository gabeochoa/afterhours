#include "ui_test_harness.h"
#include <afterhours/src/plugins/clipboard.h>
#include <afterhours/src/plugins/e2e_testing/runner.h>
#include <afterhours/src/plugins/ui/text_input/text_area_state.h>

#include <chrono>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;

struct ScriptFile {
  std::filesystem::path directory = std::filesystem::temp_directory_path() /
      ("afterhours-arguments-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::path path = directory / "arguments.e2e";

  explicit ScriptFile(std::string_view text) {
    std::filesystem::create_directory(directory);
    std::ofstream(path) << text;
  }
  ~ScriptFile() { std::filesystem::remove_all(directory); }
};

static void check_args(std::string_view line, std::vector<std::string> expected) {
  ScriptFile file(line);
  auto commands = parse_script(file.path.string());
  CHECK(commands.size() == 1);
  if (commands.size() != 1) return;
  CHECK(commands[0].args == expected);
  CHECK(commands[0].parse_error.empty());
}

TEST(quoted_properties_and_custom_arguments) {
  check_args(R"e2e(assert_ui file_header_label "text=a-small.cpp  +1  (new file)" x=10)e2e",
             {"file_header_label", "text=a-small.cpp  +1  (new file)", "x=10"});
  check_args(R"e2e(assert_ui "file header" text="a-small.cpp  +1  (new file)" hidden=false)e2e",
             {"file header", "text=a-small.cpp  +1  (new file)", "hidden=false"});
  check_args(R"e2e(custom "" text="" prefix"two words"suffix)e2e",
             {"", "text=", "prefixtwo wordssuffix"});
  check_args(R"e2e(custom "say \"hello\"" "C:\\Users\\test" "literal\n" C:\Users\test don't)e2e",
             {"say \"hello\"", "C:\\Users\\test", "literal\n", "C:\\Users\\test", "don't"});
  // \n and \t are escapes inside quotes (hanabi #259: a multi-line
  // expectation cannot be written without them); a literal backslash-n is
  // written \\n, like the Windows path above.
  check_args(R"e2e(expect_input_text composer "line one\nline two")e2e",
             {"composer", "line one\nline two"});
  check_args(R"e2e(custom "a\\nb" "a\tb")e2e", {"a\\nb", "a\tb"});
}

TEST(builtins_share_quoted_arguments) {
  check_args(R"e2e(assert_ui_text "say \"hello\"" x=10 "text=say \"hello\"")e2e",
             {"say \"hello\"", "x=10", "text=say \"hello\""});
  check_args(R"e2e(select_dropdown "menu name" "item name")e2e", {"menu name", "item name"});
  check_args(R"e2e(double_click_ui "field name" 10 20)e2e", {"field name", "10", "20"});
  check_args(R"e2e(mouse_down_ui "minimap rail" 4 30)e2e", {"minimap rail", "4", "30"});
  check_args(R"e2e(mouse_move_ui rail)e2e", {"rail", "center", "center"});
  check_args(R"e2e(expect_input_selection "field name" 0 5)e2e", {"field name", "0", "5"});
  check_args(R"e2e(expect_input_text "field name" "a \"quote\" and \\ path")e2e",
             {"field name", "a \"quote\" and \\ path"});
}

TEST(free_text_stays_literal_unless_quoted) {
  check_args(R"e2e(type echo  "hello" C:\new\test)e2e", {R"e2e(echo  "hello" C:\new\test)e2e"});
  check_args(R"e2e(type "echo  \"hello\" C:\\new\\test")e2e", {R"e2e(echo  "hello" C:\new\test)e2e"});
  check_args("expect_text plain  text", {"plain  text"});
  check_args("expect_input_text field plain  text", {"field", "plain  text"});
  check_args(R"e2e(type "")e2e", {""});
  check_args("click_text New  project", {"New  project"});
  check_args("click_text New  project under=dialog", {"New  project", "under=dialog"});
  check_args("custom value\r\n", {"value"});
}

TEST(quoted_property_reaches_the_assertion_handler) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  ui::imm::div(h.context(), ui::imm::mk(h.root(), 0), ui::imm::ComponentConfig{}
      .with_size({ui::pixels(300), ui::pixels(40)})
      .with_label("a-small.cpp  +1  (new file)").with_debug_name("file_header_label"));
  h.layout_only();
  ScriptFile file(R"e2e(assert_ui file_header_label "text=a-small.cpp  +1  (new file)" hidden=false)e2e");
  auto parsed = parse_script(file.path.string()).front();
  PendingE2ECommand pending;
  pending.name = parsed.name;
  pending.args = parsed.args;
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), pending, 0.f);
  CHECK(pending.is_consumed());
  CHECK(pending.error_message.empty());
}

TEST(full_visibility_command_preserves_quoted_and_unquoted_text) {
  check_args(R"e2e(expect_text_fully_visible "Clip probe")e2e", {"Clip probe"});
  check_args("expect_text_fully_visible Clip probe", {"Clip probe"});
}

TEST(validation_keeps_free_text_and_decodes_quoted_values) {
  check_args(R"e2e(validate title=plain  text)e2e", {"title", "plain  text"});
  check_args(R"e2e(validate title="quoted  text")e2e", {"title", "quoted  text"});
  check_args(R"e2e(validate "title=quoted  text")e2e", {"title", "quoted  text"});
  check_args(R"e2e(validate title="a \"quote\" and \\ path")e2e", {"title", "a \"quote\" and \\ path"});
  check_args(R"e2e(click_text "")e2e", {""});
}

TEST(malformed_quotes_fail_with_line_numbers_and_never_dispatch) {
  for (const auto line : {"custom text=\"unfinished", "type \"unfinished",
                          "expect_text \"closed\" unexpected", "type \"trailing\\",
                          "validate title=\"unfinished"}) {
    ScriptFile file(std::string("# heading\n\n") + line + "\n");
    const auto commands = parse_script(file.path.string());
    CHECK(commands.size() == 1);
    if (commands.size() != 1) continue;
    CHECK(!commands.front().parse_error.empty());
    CHECK(commands.front().line_number == 3);
    CHECK(commands.front().args.empty());
    ui_test::ImmTestHarness h;
    E2ERunner runner;
    runner.load_script(file.path.string());
    for (int frame = 0; frame < 20 && !runner.is_finished(); ++frame) {
      runner.tick(0.1f);
      h.coll.merge_entity_arrays();
    }
    CHECK(runner.has_failed());
    CHECK(runner.is_finished());
    CHECK(!runner.has_timed_out());
    CHECK(EntityQuery().whereHasComponent<PendingE2ECommand>().gen_count() == 0);
  }
}

TEST(malformed_script_does_not_fail_the_next_batch_script) {
  static std::string captured;
  captured.clear();
  const auto previous_sink = log_sink_fn;
  log_sink_fn = [](const char *, const char *message) { captured += message; };
  ScriptFile file("custom \"unfinished\n");
  std::ofstream(file.directory / "next.e2e") << "wait_frames 1\n";
  ui_test::ImmTestHarness h;
  E2ERunner runner;
  runner.load_scripts_from_directory(file.directory.string());
  // Runner commands land in the default collection, not the harness's UI
  // collection: merge and iterate that one, or the loop below is vacuous.
  auto &coll = EntityHelper::get_default_collection();
  E2ECommandCleanupSystem cleanup;
  for (int frame = 0; frame < 80 && !runner.is_finished(); ++frame) {
    runner.tick(0.1f);
    coll.merge_entity_arrays();
    for (auto &e : coll.get_entities()) {
      if (!e || !e->has<PendingE2ECommand>()) continue;
      auto &command = e->get<PendingE2ECommand>();
      if (command.name == "wait_frames") command.consume();
      cleanup.for_each_with(*e, command, 0.f);
    }
  }
  CHECK(runner.has_failed());
  CHECK(runner.is_finished());
  CHECK(!runner.has_timed_out());
  log_sink_fn = previous_sink;
  CHECK(captured.find("[FAIL] arguments") != std::string::npos);
  CHECK(captured.find("[PASS] next") != std::string::npos);
}

TEST(serial_dispatch_waits_for_pending_command) {
  // The runner must not dispatch the next command while one is pending,
  // or an assertion samples later script steps (overview 320 vs tab 462).
  ScriptFile file("custom_first_xyz\ncustom_second_xyz\n");
  ui_test::ImmTestHarness h;
  E2ERunner runner;
  runner.load_script(file.path.string());
  E2ECommandCleanupSystem cleanup;
  // Runner commands land in the default collection, not the harness's UI
  // collection: merge and iterate that one, or the loop below is vacuous.
  auto &coll = EntityHelper::get_default_collection();
  // Sweep leftovers: an unconsumed pending command would block dispatch,
  // and this test must not fail (or pollute) its neighbours.
  auto sweep_pending = [&coll]() {
    coll.merge_entity_arrays();
    for (auto &e : coll.get_entities()) {
      if (!e || !e->has<PendingE2ECommand>()) continue;
      e->get<PendingE2ECommand>().consume();
    }
  };
  sweep_pending();
  // Tick several frames, running cleanup but never consuming the first
  // command: the second command must never be dispatched while it pends.
  for (int frame = 0; frame < 5; ++frame) {
    runner.tick(0.1f);
    coll.merge_entity_arrays();
    bool saw_first = false;
    for (auto &e : coll.get_entities()) {
      if (!e || !e->has<PendingE2ECommand>()) continue;
      auto &command = e->get<PendingE2ECommand>();
      if (command.name == "custom_first_xyz") {
        saw_first = true;
        cleanup.for_each_with(*e, command, 0.f);
      }
      CHECK(command.name != "custom_second_xyz");
    }
    CHECK(saw_first);
  }
  // Consumption starts the post-command settle interval. The second command
  // can dispatch on the tick after that interval expires.
  for (auto &e : coll.get_entities()) {
    if (!e || !e->has<PendingE2ECommand>()) continue;
    e->get<PendingE2ECommand>().consume();
  }
  runner.tick(0.1f);
  coll.merge_entity_arrays();
  for (auto &e : coll.get_entities())
    if (e && e->has<PendingE2ECommand>())
      CHECK(e->get<PendingE2ECommand>().name != "custom_second_xyz");
  runner.tick(0.1f);
  coll.merge_entity_arrays();
  bool saw_second = false;
  for (auto &e : coll.get_entities()) {
    if (!e || !e->has<PendingE2ECommand>()) continue;
    if (e->get<PendingE2ECommand>().name == "custom_second_xyz")
      saw_second = true;
  }
  CHECK(saw_second);
  sweep_pending();
}

TEST(wait_until_dispatch_carries_the_retry_budget) {
  // A dispatched `wait_until` command arrives as the inner command with its
  // budget set, so the cleanup system rearms it instead of failing it.
  ScriptFile file("wait_until 2 custom_check_xyz a\n");
  ui_test::ImmTestHarness h;
  E2ERunner runner;
  runner.load_script(file.path.string());
  auto &coll = EntityHelper::get_default_collection();
  coll.merge_entity_arrays();
  for (auto &e : coll.get_entities())
    if (e && e->has<PendingE2ECommand>()) e->get<PendingE2ECommand>().consume();
  runner.tick(0.1f);
  coll.merge_entity_arrays();
  bool saw = false;
  for (auto &e : coll.get_entities()) {
    if (!e || !e->has<PendingE2ECommand>()) continue;
    auto &command = e->get<PendingE2ECommand>();
    if (command.name != "custom_check_xyz") continue;
    saw = true;
    CHECK(command.wait_until_seconds == 2.f);
    CHECK(command.retry_budget == 2.f);
    command.consume();
  }
  CHECK(saw);
}

template <typename OnPending>
static void pump(E2ERunner &runner, float dt, int max_frames,
                 OnPending on_pending) {
  auto &coll = EntityHelper::get_default_collection();
  E2ECommandCleanupSystem cleanup;
  HandleWaitCommand wait;
  HandleWaitWallCommand wait_wall;
  for (int frame = 0; frame < max_frames && !runner.is_finished(); ++frame) {
    runner.tick(dt);
    coll.merge_entity_arrays();
    for (auto &e : coll.get_entities()) {
      if (!e || !e->has<PendingE2ECommand>()) continue;
      auto &command = e->get<PendingE2ECommand>();
      if (command.is_consumed()) continue;
      wait.for_each_with(*e, command, dt);
      wait_wall.for_each_with(*e, command, dt);
      on_pending(command);
      cleanup.for_each_with(*e, command, dt);
    }
  }
}

TEST(wait_wall_counts_real_seconds_whatever_the_dt) {
  for (float dt : {0.25f, 1e-4f}) {
    ScriptFile file("wait_wall 0.2\ncustom_after_wall_xyz\n");
    ui_test::ImmTestHarness h;
    reset_command_error_count();
    E2ERunner runner;
    runner.set_timeout(1.f);
    runner.load_script(file.path.string());
    const auto start = std::chrono::steady_clock::now();
    std::chrono::duration<float> waited{};
    bool idle_during_wall = false;
    pump(runner, dt, 1000000, [&](PendingE2ECommand &command) {
      if (command.name == "wait_wall")
        idle_during_wall = idle_during_wall || runner.is_idle_waiting();
      if (command.name == "custom_after_wall_xyz") {
        waited = std::chrono::steady_clock::now() - start;
        command.consume();
      }
    });
    CHECK(runner.is_finished());
    CHECK(!runner.has_timed_out());
    CHECK(!runner.has_failed());
    CHECK(waited.count() >= 0.2f);
    CHECK(waited.count() < 2.f);
    CHECK(!idle_during_wall);
  }
}

TEST(wait_still_counts_scaled_dt) {
  ScriptFile file("wait 1\ncustom_after_wait_xyz\n");
  ui_test::ImmTestHarness h;
  E2ERunner runner;
  runner.load_script(file.path.string());
  auto &coll = EntityHelper::get_default_collection();
  int dispatched_at = -1;
  bool idle_during_wait = false;
  for (int frame = 0; frame < 8 && dispatched_at < 0; ++frame) {
    runner.tick(0.25f);
    idle_during_wait = idle_during_wait || runner.is_idle_waiting();
    coll.merge_entity_arrays();
    for (auto &e : coll.get_entities()) {
      if (!e || !e->has<PendingE2ECommand>()) continue;
      auto &command = e->get<PendingE2ECommand>();
      if (command.name == "custom_after_wait_xyz") dispatched_at = frame;
      command.consume();
    }
  }
  CHECK(idle_during_wait);
  CHECK(dispatched_at == 5);
}

TEST(wait_until_wall_holds_the_script_timeout_until_its_deadline) {
  ScriptFile file("wait_until_wall 0.2 custom_cond_xyz\n");
  ui_test::ImmTestHarness h;
  reset_command_error_count();
  E2ERunner runner;
  runner.set_timeout(0.5f);
  runner.load_script(file.path.string());
  const auto start = std::chrono::steady_clock::now();
  pump(runner, 0.25f, 1000000, [&](PendingE2ECommand &command) {
    if (command.name != "custom_cond_xyz") return;
    if (std::chrono::steady_clock::now() - start >
        std::chrono::milliseconds(100))
      command.consume();
    else
      command.retry_with("worker still busy");
  });
  CHECK(runner.is_finished());
  CHECK(!runner.has_timed_out());
  CHECK(!runner.has_failed());
}

TEST(wait_until_wall_fails_the_script_when_its_deadline_passes) {
  ScriptFile file("wait_until_wall 0.1 custom_cond_xyz\n");
  ui_test::ImmTestHarness h;
  reset_command_error_count();
  E2ERunner runner;
  runner.set_timeout(0.5f);
  runner.load_script(file.path.string());
  pump(runner, 0.25f, 1000000, [](PendingE2ECommand &command) {
    if (command.name == "custom_cond_xyz")
      command.retry_with("worker still busy");
  });
  CHECK(runner.is_finished());
  CHECK(!runner.has_timed_out());
  CHECK(runner.has_failed());
  reset_command_error_count();
}

// registerSingleton emplaces: a second registration is a no-op that keeps
// pointing at the first harness's (destroyed) entity, so get_singleton_cmp
// returns null even though has_singleton is true. Erase before re-registering.
static void reset_ui_context_singleton() {
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<ui::UIContext<ui_test::TestInputAction>>());
}

static PendingE2ECommand pending_for(std::string name, std::vector<std::string> args) {
  PendingE2ECommand pending;
  pending.name = std::move(name);
  pending.args = std::move(args);
  return pending;
}


TEST(assert_ui_fractional_geometry) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(100.6f), ui::pixels(25.6f)})
                   .with_absolute_position(10.40625f, 574.40625f)
                   .with_debug_name("subpixel_row"));
  h.layout_only();

  auto exact = pending_for("assert_ui", {"subpixel_row", "y=574.40625", "h=25.6"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), exact, 0.f);
  CHECK(exact.is_consumed() && exact.error_message.empty());
  auto off = pending_for("assert_ui", {"subpixel_row", "y=574.45"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), off, 0.f);
  CHECK(off.is_retry());
  auto legacy = pending_for("assert_ui", {"subpixel_row", "y=574", "x=10"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), legacy, 0.f);
  CHECK(legacy.is_consumed() && legacy.error_message.empty());
}

TEST(assert_ui_colour_properties) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(200), ui::pixels(40)})
                   .with_label("swatch")
                   .with_custom_background(Color{200, 30, 30, 255})
                   .with_custom_text_color(Color{30, 200, 30, 255})
                   .with_debug_name("swatch"));
  h.layout_only();
  auto good = pending_for("assert_ui", {"swatch", "bg=#c81e1e", "fg=#1ec81e"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), good, 0.f);
  CHECK(good.is_consumed() && good.error_message.empty());
  // A wrong value retries instead of failing on first evaluation, then
  // fails at the timeout carrying the last mismatch.
  auto bad = pending_for("assert_ui", {"swatch", "bg=#000000"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), bad, 0.f);
  CHECK(bad.is_retry());
  Entity &holder = h.coll.createEntity();
  h.coll.merge_entity_arrays();
  testing::E2ECommandCleanupSystem cleanup;
  for (int i = 0; i <= PendingE2ECommand::MAX_FRAMES && !bad.is_consumed(); i++) {
    cleanup.for_each_with(holder, bad, 0.f);
    if (!bad.is_consumed())
      ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), bad, 0.f);
  }
  CHECK(bad.is_consumed() && !bad.error_message.empty());
  CHECK(bad.error_message.find("bg=#000000") != std::string::npos);
  CHECK(bad.error_message.find("timed out after 30 frames") !=
        std::string::npos);
}

TEST(assert_ui_colour_applies_effective_opacity) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  // Own opacity: 255 * 0.5 -> 127 (0x7f).
  ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(200), ui::pixels(40)})
                   .with_label("faded")
                   .with_custom_background(Color{200, 30, 30, 255})
                   .with_custom_text_color(Color{30, 200, 30, 255})
                   .with_opacity(0.5f)
                   .with_debug_name("faded"));
  // Ancestor opacity: parent 0.5, child opaque -> child effective 0.5.
  auto parent = ui::imm::div(h.context(), ui::imm::mk(h.root(), 1),
                             ui::imm::ComponentConfig{}
                                 .with_size({ui::pixels(200), ui::pixels(40)})
                                 .with_opacity(0.5f)
                                 .with_debug_name("faded_parent"));
  ui::imm::div(h.context(), ui::imm::mk(parent.ent(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(100), ui::pixels(20)})
                   .with_custom_background(Color{200, 30, 30, 255})
                   .with_debug_name("nested"));
  h.layout_only();

  auto faded_bg = pending_for("assert_ui", {"faded", "bg=#c81e1e7f"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), faded_bg, 0.f);
  CHECK(faded_bg.is_consumed() && faded_bg.error_message.empty());
  auto faded_fg = pending_for("assert_ui", {"faded", "fg=#1ec81e7f"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), faded_fg, 0.f);
  CHECK(faded_fg.is_consumed() && faded_fg.error_message.empty());
  // The unfaded colour no longer passes: it retries instead of matching.
  auto unfaded = pending_for("assert_ui", {"faded", "bg=#c81e1e"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), unfaded, 0.f);
  CHECK(unfaded.is_retry());
  auto nested = pending_for("assert_ui", {"nested", "bg=#c81e1e7f"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), nested, 0.f);
  CHECK(nested.is_consumed() && nested.error_message.empty());
}

TEST(parse_hex_color_accepts_six_and_eight_digits) {
  Color c{};
  CHECK(ui_commands::parse_hex_color("#102030", c));
  CHECK(c.r == 0x10 && c.g == 0x20 && c.b == 0x30 && c.a == 255);
  CHECK(ui_commands::parse_hex_color("04050607", c));
  CHECK(c.r == 0x04 && c.g == 0x05 && c.b == 0x06 && c.a == 0x07);
  CHECK(ui_commands::parse_hex_color("#ABCDEF", c));
  CHECK(c.r == 0xab && c.g == 0xcd && c.b == 0xef && c.a == 255);
  CHECK(!ui_commands::parse_hex_color("", c));
  CHECK(!ui_commands::parse_hex_color("#abc", c));
  CHECK(!ui_commands::parse_hex_color("#gggggg", c));
  CHECK(!ui_commands::parse_hex_color("10203g", c));
  CHECK(!ui_commands::parse_hex_color("-10203", c));
  CHECK(!ui_commands::parse_hex_color("+10203", c));
  CHECK(!ui_commands::parse_hex_color("0x1020", c));
}

// hanabi #104 remainder: expect_no_ui landed, but a zero-height bar with a
// bottom border still painted a rule no script could name.
TEST(assert_ui_border_properties) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto box = [](const char *name) {
    return ui::imm::ComponentConfig{}
        .with_size({ui::pixels(200), ui::pixels(40)})
        .with_debug_name(name);
  };
  const Color accent{0, 122, 204, 255};
  const Color red{200, 30, 30, 255};
  Entity *uniform = &ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 0),
      box("uniform").with_label("field").with_border(accent, 2.0f)).ent();
  // h720(2.4) at the harness's 600px height resolves to 2px, not 2.4.
  Entity *scaled = &ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 1),
      box("scaled").with_border(accent, ui::h720(2.4f))).ent();
  Entity *fractional = &ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 2),
      box("fractional").with_border(accent, ui::h720(3.0f))).ent();
  Entity *bar = &ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 3),
      ui::imm::ComponentConfig{}
          .with_size({ui::pixels(300), ui::pixels(0)})
          .with_debug_name("language_bar")
          .with_border_bottom(Color{30, 30, 30, 255}, ui::pixels(1.0f))).ent();
  Entity *two_colours = &ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 4),
      box("two_colours").with_border(accent, 2.0f)
          .with_border_top(red, ui::pixels(2.0f))).ent();
  Entity *two_widths = &ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 5),
      box("two_widths").with_border(accent, 2.0f)
          .with_border_top(accent, ui::pixels(4.0f))).ent();
  Entity *faded = &ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 6),
      box("faded_edge").with_border(accent, 2.0f).with_opacity(0.5f)).ent();
  Entity *dotted = &ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 7),
      box("dotted").with_border_bottom(accent, ui::pixels(1.0f),
                                       ui::BorderStyle::Dotted)).ent();
  Entity *transparent = &ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 8),
      box("transparent").with_border_bottom(Color{0, 122, 204, 0},
                                            ui::pixels(2.0f))).ent();
  Entity *bare = &ui::imm::div(h.context(), ui::imm::mk(h.root(), 9),
                               box("bare")).ent();
  h.layout_only();
  auto prop = [](Entity *e, const char *p, const char *v) {
    return ui_commands::check_ui_property(*e, p, v);
  };

  CHECK(prop(uniform, "border", "2").empty());
  CHECK(prop(uniform, "border", "2.0").empty());
  CHECK(prop(uniform, "border_color", "#007acc").empty());
  CHECK(prop(uniform, "border_color", "#007accff").empty());
  CHECK(prop(uniform, "border_left", "2").empty());
  CHECK(prop(uniform, "border_right_color", "#007acc").empty());
  CHECK(prop(scaled, "border", "2.0").empty());
  CHECK(!prop(scaled, "border", "2.4").empty());
  CHECK(prop(fractional, "border", "2.5").empty());
  CHECK(!prop(fractional, "border", "2.4").empty());
  CHECK(prop(faded, "border_color", "#007acc7f").empty());
  CHECK(!prop(faded, "border_color", "#007acc").empty());

  // The entry's strip: no height, one painted side, three absent ones.
  CHECK(prop(bar, "h", "0").empty());
  CHECK(prop(bar, "border_bottom", "1").empty());
  CHECK(prop(bar, "border_bottom_color", "#1e1e1e").empty());
  CHECK(prop(bar, "border_top", "0").empty());
  CHECK(prop(bar, "border_top", "none").empty());
  const std::string refused = prop(bar, "border", "1");
  CHECK(refused.find("per-side (top none, right none, bottom "
                     "#1e1e1eff@1px, left none)") != std::string::npos);
  CHECK(prop(bar, "border_color", "#1e1e1e").find("per-side") !=
        std::string::npos);
  CHECK(prop(bar, "border", "0").find("bottom #1e1e1eff@1px") !=
        std::string::npos);
  CHECK(prop(bar, "border_bottom", "0").find("but got 1") !=
        std::string::npos);
  CHECK(prop(bar, "border_top", "1").find("but got none") !=
        std::string::npos);
  CHECK(prop(bar, "border_top_color", "#1e1e1e")
            .find("that side has no border") != std::string::npos);

  // Uniform is per property: two colours at one width still have a
  // thickness, one colour at two widths still has a colour.
  CHECK(prop(two_colours, "border", "2").empty());
  CHECK(prop(two_colours, "border_top_color", "#c81e1e").empty());
  CHECK(prop(two_colours, "border_color", "#007acc").find("top #c81e1eff@2px") !=
        std::string::npos);
  CHECK(prop(two_widths, "border_color", "#007acc").empty());
  CHECK(prop(two_widths, "border_top", "4").empty());
  CHECK(prop(two_widths, "border", "2").find("per-side") !=
        std::string::npos);

  CHECK(prop(bare, "border", "0").empty());
  CHECK(prop(bare, "border", "none").empty());
  CHECK(prop(transparent, "border", "0").empty());
  CHECK(prop(bare, "border", "1").find("has no border") !=
        std::string::npos);
  CHECK(prop(bare, "border_color", "#007acc").find("has no border") !=
        std::string::npos);
  CHECK(prop(dotted, "border", "1").find("bottom #007accff@1px dotted") !=
        std::string::npos);
  CHECK(prop(uniform, "border", "3").find("but got 2 (top #007accff@2px") !=
        std::string::npos);
  CHECK(prop(uniform, "border_color", "#000000")
            .find("but got #007accff") != std::string::npos);
  CHECK(prop(uniform, "border", "accent")
            .find("not a non-negative thickness") != std::string::npos);
  CHECK(prop(uniform, "border", "-1")
            .find("not a non-negative thickness") != std::string::npos);
  CHECK(prop(uniform, "border_bottom", "1px")
            .find("not a non-negative thickness") != std::string::npos);
  CHECK(prop(uniform, "border_color", "accent")
            .find("not a #rrggbb[aa] colour") != std::string::npos);
  CHECK(prop(uniform, "border_middle", "1")
            .find("unknown property 'border_middle'") != std::string::npos);
  CHECK(prop(uniform, "border_style", "solid")
            .find("unknown property 'border_style'") != std::string::npos);

  ScriptFile file(
      "assert_ui language_bar h=0 border_bottom=1 "
      "border_bottom_color=#1e1e1e border_top=none");
  auto parsed = parse_script(file.path.string()).front();
  PendingE2ECommand pending;
  pending.name = parsed.name;
  pending.args = parsed.args;
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), pending, 0.f);
  CHECK(pending.is_consumed() && pending.error_message.empty());
  // A border with no UIComponent has no scaling mode to resolve against.
  Entity &orphan = h.coll.createEntity();
  orphan.addComponent<ui::HasBorder>(ui::Border::all(accent, ui::pixels(2.0f)));
  CHECK(ui_commands::describe_border(
            ui_commands::resolved_border_sides(orphan)) ==
        "top none, right none, bottom none, left none");
  auto by_text = pending_for("assert_ui_text",
                             {"field", "border=2", "border_color=#007acc"});
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), by_text, 0.f);
  CHECK(by_text.is_consumed() && by_text.error_message.empty());
}

TEST(expect_input_text_reads_a_text_area) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto field = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                            ui::imm::ComponentConfig{}
                                .with_size({ui::pixels(200), ui::pixels(100)})
                                .with_debug_name("composer"));
  field.ent().addComponent<text_input::HasTextAreaState>("hello\nworld");
  h.layout_only();
  auto good = pending_for("expect_input_text", {"composer", "hello\nworld"});
  ui_commands::HandleExpectInputTextCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), good, 0.f);
  CHECK(good.is_consumed() && good.error_message.empty());
  auto bad = pending_for("expect_input_text", {"composer", "hello"});
  ui_commands::HandleExpectInputTextCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), bad, 0.f);
  CHECK(bad.is_retry());
  Entity &holder = h.coll.createEntity();
  h.coll.merge_entity_arrays();
  testing::E2ECommandCleanupSystem cleanup;
  for (int i = 0; i <= PendingE2ECommand::MAX_FRAMES && !bad.is_consumed(); i++) {
    cleanup.for_each_with(holder, bad, 0.f);
    if (!bad.is_consumed())
      ui_commands::HandleExpectInputTextCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), bad, 0.f);
  }
  CHECK(bad.is_consumed() && !bad.error_message.empty());
  CHECK(bad.error_message.find("expected \"hello\"") != std::string::npos);
  CHECK(bad.error_message.find("timed out after 30 frames") != std::string::npos);
}

TEST(expect_no_ui_waits_a_frame_then_judges_absence) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto present_div = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                                  ui::imm::ComponentConfig{}
                                      .with_size({ui::pixels(100), ui::pixels(40)})
                                      .with_label("here")
                                      .with_debug_name("present_label"));
  h.layout_only();
  auto absent = pending_for("expect_no_ui", {"missing_label"});
  ui_commands::HandleExpectNoUICommand{}.for_each_with(h.root(), absent, 0.f);
  CHECK(absent.is_retry());
  absent.reset_retry();
  absent.frames_alive = 1;
  ui_commands::HandleExpectNoUICommand{}.for_each_with(h.root(), absent, 0.f);
  CHECK(absent.is_consumed() && absent.error_message.empty());
  auto present = pending_for("expect_no_ui", {"present_label"});
  present.frames_alive = 1;
  ui_commands::HandleExpectNoUICommand{}.for_each_with(h.root(), present, 0.f);
  CHECK(present.is_retry());
  CHECK(present.last_mismatch.find("still present") != std::string::npos);
  // Removal: flipping the rendered flag simulates the widget leaving the tree.
  present_div.ent().get<ui::UIComponent>().was_rendered_to_screen = false;
  present.reset_retry();
  ui_commands::HandleExpectNoUICommand{}.for_each_with(h.root(), present, 0.f);
  CHECK(present.is_consumed() && present.error_message.empty());
  // Never removed: fails at the timeout carrying the last mismatch.
  present_div.ent().get<ui::UIComponent>().was_rendered_to_screen = true;
  auto stuck = pending_for("expect_no_ui", {"present_label"});
  stuck.frames_alive = 1;
  ui_commands::HandleExpectNoUICommand{}.for_each_with(h.root(), stuck, 0.f);
  CHECK(stuck.is_retry());
  Entity &holder = h.coll.createEntity();
  h.coll.merge_entity_arrays();
  testing::E2ECommandCleanupSystem cleanup;
  for (int i = 0; i <= PendingE2ECommand::MAX_FRAMES && !stuck.is_consumed(); i++) {
    cleanup.for_each_with(holder, stuck, 0.f);
    if (!stuck.is_consumed())
      ui_commands::HandleExpectNoUICommand{}.for_each_with(h.root(), stuck, 0.f);
  }
  CHECK(stuck.is_consumed() && !stuck.error_message.empty());
  CHECK(stuck.error_message.find("still present") != std::string::npos);
}

TEST(assert_ui_text_scoped_to_parent) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto scope_a = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                              ui::imm::ComponentConfig{}
                                  .with_size({ui::pixels(300), ui::pixels(100)})
                                  .with_debug_name("scope_a"));
  ui::imm::div(h.context(), ui::imm::mk(scope_a.ent(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(100), ui::pixels(40)})
                   .with_label("Same")
                   .with_debug_name("child_a"));
  auto scope_b = ui::imm::div(h.context(), ui::imm::mk(h.root(), 1),
                              ui::imm::ComponentConfig{}
                                  .with_size({ui::pixels(300), ui::pixels(100)})
                                  .with_absolute_position(0, 120)
                                  .with_debug_name("scope_b"));
  ui::imm::div(h.context(), ui::imm::mk(scope_b.ent(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(220), ui::pixels(40)})
                   .with_label("Same")
                   .with_debug_name("child_b"));
  h.layout_only();
  auto scoped = pending_for("assert_ui_text", {"Same", "in=scope_b", "w=220"});
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), scoped, 0.f);
  CHECK(scoped.is_consumed() && scoped.error_message.empty());
  auto wrong_scope = pending_for("assert_ui_text", {"Same", "in=scope_a", "w=220"});
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), wrong_scope, 0.f);
  CHECK(wrong_scope.is_retry());
  Entity &holder2 = h.coll.createEntity();
  h.coll.merge_entity_arrays();
  testing::E2ECommandCleanupSystem cleanup2;
  for (int i = 0; i <= PendingE2ECommand::MAX_FRAMES && !wrong_scope.is_consumed(); i++) {
    cleanup2.for_each_with(holder2, wrong_scope, 0.f);
    if (!wrong_scope.is_consumed())
      ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), wrong_scope, 0.f);
  }
  CHECK(wrong_scope.is_consumed() && !wrong_scope.error_message.empty());
  CHECK(wrong_scope.error_message.find("w=220") != std::string::npos);
  CHECK(wrong_scope.error_message.find("timed out after 30 frames") !=
        std::string::npos);
}

TEST(assert_ui_text_ambiguous_and_absent) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto scope_a = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                              ui::imm::ComponentConfig{}
                                  .with_size({ui::pixels(300), ui::pixels(100)})
                                  .with_debug_name("scope_a"));
  ui::imm::div(h.context(), ui::imm::mk(scope_a.ent(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(100), ui::pixels(40)})
                   .with_label("Same")
                   .with_debug_name("child_a"));
  auto scope_b = ui::imm::div(h.context(), ui::imm::mk(h.root(), 1),
                              ui::imm::ComponentConfig{}
                                  .with_size({ui::pixels(300), ui::pixels(100)})
                                  .with_absolute_position(0, 120)
                                  .with_debug_name("scope_b"));
  ui::imm::div(h.context(), ui::imm::mk(scope_b.ent(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(220), ui::pixels(40)})
                   .with_label("Same")
                   .with_debug_name("child_b"));
  ui::imm::div(h.context(), ui::imm::mk(scope_b.ent(), 1),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(100), ui::pixels(40)})
                   .with_label("OnlyB")
                   .with_debug_name("child_only"));
  h.layout_only();

  // Two "Same" labels, no scope: ambiguous, not a silent first-match check.
  auto ambiguous = pending_for("assert_ui_text", {"Same", "w=220"});
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), ambiguous, 0.f);
  CHECK(ambiguous.is_consumed() && !ambiguous.error_message.empty());
  CHECK(ambiguous.error_message.find("2 elements match") != std::string::npos);
  CHECK(ambiguous.error_message.find("in=<scope>") != std::string::npos);

  // Absence waits a frame, then passes when nothing carries the label.
  auto missing = pending_for("assert_ui_text", {"Missing", "absent"});
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), missing, 0.f);
  CHECK(missing.is_retry());
  missing.frames_alive = 1;
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), missing, 0.f);
  CHECK(missing.is_consumed() && missing.error_message.empty());

  // Absence is scoped: "OnlyB" is absent from scope_a, present in scope_b.
  auto scoped_absent = pending_for("assert_ui_text", {"OnlyB", "in=scope_a", "absent"});
  scoped_absent.frames_alive = 1;
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), scoped_absent, 0.f);
  CHECK(scoped_absent.is_consumed() && scoped_absent.error_message.empty());

  // Present labels fail absence at the timeout, carrying the last mismatch.
  auto present = pending_for("assert_ui_text", {"Same", "absent"});
  present.frames_alive = 1;
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), present, 0.f);
  CHECK(present.is_retry());
  Entity &holder = h.coll.createEntity();
  h.coll.merge_entity_arrays();
  testing::E2ECommandCleanupSystem cleanup;
  for (int i = 0; i <= PendingE2ECommand::MAX_FRAMES && !present.is_consumed(); i++) {
    cleanup.for_each_with(holder, present, 0.f);
    if (!present.is_consumed())
      ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), present, 0.f);
  }
  CHECK(present.is_consumed() && !present.error_message.empty());
  CHECK(present.error_message.find("still present") != std::string::npos);

  // `absent` cannot combine with property checks.
  auto combined = pending_for("assert_ui_text", {"Same", "absent", "w=220"});
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), combined, 0.f);
  CHECK(combined.is_consumed() && !combined.error_message.empty());
  CHECK(combined.error_message.find("cannot combine") != std::string::npos);
}

TEST(expect_state_assertions_retry_on_mismatch) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto box = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                          ui::imm::ComponentConfig{}
                              .with_size({ui::pixels(200), ui::pixels(40)})
                              .with_label("box")
                              .with_debug_name("box"));
  box.ent().addComponent<ui::HasCheckboxState>(true);
  box.ent().addComponent<ui::HasSliderState>(0.5f);
  box.ent().addComponent<ui::HasScrollView>();
  box.ent().get<ui::HasScrollView>().scroll_offset = {0.f, 42.f};
  auto field = ui::imm::div(h.context(), ui::imm::mk(h.root(), 1),
                            ui::imm::ComponentConfig{}
                                .with_size({ui::pixels(200), ui::pixels(100)})
                                .with_debug_name("composer"));
  field.ent().addComponent<text_input::HasTextAreaState>("hello world");
  h.layout_only();

  // Match directions still consume.
  auto cb_good = pending_for("expect_checkbox", {"box", "true"});
  ui_commands::HandleExpectCheckboxCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), cb_good, 0.f);
  CHECK(cb_good.is_consumed() && cb_good.error_message.empty());
  auto sl_good = pending_for("expect_slider", {"box", "0.5"});
  ui_commands::HandleExpectSliderCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), sl_good, 0.f);
  CHECK(sl_good.is_consumed() && sl_good.error_message.empty());
  // Cursor starts at end of text: selection is (11, 11) with no anchor.
  auto sel_good = pending_for("expect_input_selection", {"composer", "11", "11"});
  ui_commands::HandleExpectInputSelectionCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), sel_good, 0.f);
  CHECK(sel_good.is_consumed() && sel_good.error_message.empty());
  auto st_good = pending_for("expect_selected_text", {"composer", ""});
  ui_commands::HandleExpectSelectedTextCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), st_good, 0.f);
  CHECK(st_good.is_consumed() && st_good.error_message.empty());
  auto scroll_good = pending_for("assert_ui", {"box", "scroll_y=42"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), scroll_good, 0.f);
  CHECK(scroll_good.is_consumed() && scroll_good.error_message.empty());

  // Mismatch directions retry instead of failing on first evaluation.
  auto cb_bad = pending_for("expect_checkbox", {"box", "false"});
  ui_commands::HandleExpectCheckboxCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), cb_bad, 0.f);
  CHECK(cb_bad.is_retry());
  auto sl_bad = pending_for("expect_slider", {"box", "0.8"});
  ui_commands::HandleExpectSliderCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), sl_bad, 0.f);
  CHECK(sl_bad.is_retry());
  auto sel_bad = pending_for("expect_input_selection", {"composer", "1", "3"});
  ui_commands::HandleExpectInputSelectionCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), sel_bad, 0.f);
  CHECK(sel_bad.is_retry());
  auto st_bad = pending_for("expect_selected_text", {"composer", "hello"});
  ui_commands::HandleExpectSelectedTextCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), st_bad, 0.f);
  CHECK(st_bad.is_retry());
  auto scroll_bad = pending_for("assert_ui", {"box", "scroll_y=10"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), scroll_bad, 0.f);
  CHECK(scroll_bad.is_retry());
  auto scroll_missing = pending_for("assert_ui", {"composer", "scroll_y=0"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), scroll_missing, 0.f);
  CHECK(scroll_missing.is_retry());

  // Clipboard reads the installed provider.
  clipboard::MemoryProvider provider;
  provider.set_text("hello");
  {
    clipboard::ScopedProvider scope(provider);
    auto clip_good = pending_for("expect_clipboard", {"hello"});
    ui_commands::HandleExpectClipboardCommand{}.for_each_with(h.root(), clip_good, 0.f);
    CHECK(clip_good.is_consumed() && clip_good.error_message.empty());
    auto clip_bad = pending_for("expect_clipboard", {"other"});
    ui_commands::HandleExpectClipboardCommand{}.for_each_with(h.root(), clip_bad, 0.f);
    CHECK(clip_bad.is_retry());
  }
}

TEST(expect_no_focus_and_hovered) {
  ui_test::ImmTestHarness h;
  EntityHelper::registerSingleton<ui::UIContext<ui_test::TestInputAction>>(h.context_entity());
  h.begin_frame();
  auto box = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                          ui::imm::ComponentConfig{}
                              .with_size({ui::pixels(200), ui::pixels(40)})
                              .with_label("box")
                              .with_debug_name("box"));
  h.layout_only();

  auto none = pending_for("expect_no_focus", {});
  ui_commands::HandleExpectNoFocusCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), none, 0.f);
  CHECK(none.is_consumed() && none.error_message.empty());
  h.context().focus_id = box.ent().id;
  auto held = pending_for("expect_no_focus", {});
  ui_commands::HandleExpectNoFocusCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), held, 0.f);
  CHECK(held.is_retry());
  CHECK(held.last_mismatch.find("'box'") != std::string::npos);

  auto not_hot = pending_for("expect_hovered", {"box"});
  ui_commands::HandleExpectHoveredCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), not_hot, 0.f);
  CHECK(not_hot.is_retry());
  h.context().set_hot(box.ent().id);
  auto hot = pending_for("expect_hovered", {"box"});
  ui_commands::HandleExpectHoveredCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), hot, 0.f);
  CHECK(hot.is_consumed() && hot.error_message.empty());
  auto missing = pending_for("expect_hovered", {"nope"});
  ui_commands::HandleExpectHoveredCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), missing, 0.f);
  CHECK(missing.is_retry());
  reset_ui_context_singleton();
}

TEST(click_label_hit_test) {
  // Covered: retry, naming the cover.
  {
    ui_test::ImmTestHarness h;
    reset_ui_context_singleton();
    EntityHelper::registerSingleton<ui::UIContext<ui_test::TestInputAction>>(h.context_entity());
    h.begin_frame();
    auto target = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                               ui::imm::ComponentConfig{}
                                   .with_absolute_position(100, 100)
                                   .with_size({ui::pixels(100), ui::pixels(40)})
                                   .with_label("Target")
                                   .with_debug_name("target"));
    target.ent().addComponent<ui::HasClickListener>([](Entity &) {});
    auto cover = ui::imm::div(h.context(), ui::imm::mk(h.root(), 1),
                              ui::imm::ComponentConfig{}
                                  .with_absolute_position(120, 100)
                                  .with_size({ui::pixels(100), ui::pixels(40)})
                                  .with_label("Cover")
                                  .with_debug_name("cover"));
    cover.ent().addComponent<ui::HasClickListener>([](Entity &) {});
    h.layout_only();
    auto covered = pending_for("click_label", {"Target"});
    ui_commands::HandleClickLabelCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), covered, 0.f);
    CHECK(covered.is_retry());
    CHECK(covered.last_mismatch.find("covered by 'cover'") != std::string::npos);
  }
  // Uncovered: consume.
  {
    ui_test::ImmTestHarness h;
    reset_ui_context_singleton();
    EntityHelper::registerSingleton<ui::UIContext<ui_test::TestInputAction>>(h.context_entity());
    h.begin_frame();
    auto target = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                               ui::imm::ComponentConfig{}
                                   .with_absolute_position(100, 100)
                                   .with_size({ui::pixels(100), ui::pixels(40)})
                                   .with_label("Target")
                                   .with_debug_name("target"));
    target.ent().addComponent<ui::HasClickListener>([](Entity &) {});
    h.layout_only();
    auto go = pending_for("click_label", {"Target"});
    ui_commands::HandleClickLabelCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), go, 0.f);
    CHECK(go.is_consumed() && go.error_message.empty());
  }
  // Ambiguous: fail, like assert_ui_text.
  {
    ui_test::ImmTestHarness h;
    reset_ui_context_singleton();
    EntityHelper::registerSingleton<ui::UIContext<ui_test::TestInputAction>>(h.context_entity());
    h.begin_frame();
    ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                 ui::imm::ComponentConfig{}
                     .with_absolute_position(100, 100)
                     .with_size({ui::pixels(100), ui::pixels(40)})
                     .with_label("Dupe"));
    ui::imm::div(h.context(), ui::imm::mk(h.root(), 1),
                 ui::imm::ComponentConfig{}
                     .with_absolute_position(300, 100)
                     .with_size({ui::pixels(100), ui::pixels(40)})
                     .with_label("Dupe"));
    h.layout_only();
    auto amb = pending_for("click_label", {"Dupe"});
    ui_commands::HandleClickLabelCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), amb, 0.f);
    CHECK(amb.is_consumed() && !amb.error_message.empty());
    CHECK(amb.error_message.find("2 elements match") != std::string::npos);
    CHECK(amb.error_message.find("candidates") != std::string::npos);
  }
  // Composed contract: extra arguments fail (main), scope resolves through
  // the unified resolver with under=/in= anywhere after the text (PR).
  {
    ui_test::ImmTestHarness h;
    reset_ui_context_singleton();
    EntityHelper::registerSingleton<ui::UIContext<ui_test::TestInputAction>>(h.context_entity());
    h.begin_frame();
    auto left = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                             ui::imm::ComponentConfig{}
                                 .with_size({ui::pixels(300), ui::pixels(100)})
                                 .with_debug_name("left_panel"));
    auto left_row = ui::imm::div(h.context(), ui::imm::mk(left.ent(), 0),
                                 ui::imm::ComponentConfig{}
                                     .with_size({ui::pixels(100), ui::pixels(40)})
                                     .with_label("Same"));
    left_row.ent().addComponent<ui::HasClickListener>([](Entity &) {});
    auto right = ui::imm::div(h.context(), ui::imm::mk(h.root(), 1),
                              ui::imm::ComponentConfig{}
                                  .with_size({ui::pixels(300), ui::pixels(100)})
                                  .with_absolute_position(0, 120)
                                  .with_debug_name("right_panel"));
    auto right_row = ui::imm::div(h.context(), ui::imm::mk(right.ent(), 0),
                                  ui::imm::ComponentConfig{}
                                      .with_size({ui::pixels(100), ui::pixels(40)})
                                      .with_label("Same"));
    right_row.ent().addComponent<ui::HasClickListener>([](Entity &) {});
    h.layout_only();
    auto extra = pending_for("click_label", {"Same", "bogus"});
    ui_commands::HandleClickLabelCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), extra, 0.f);
    CHECK(extra.is_consumed() && !extra.error_message.empty());
    CHECK(extra.error_message.find("unexpected argument 'bogus'") != std::string::npos);
    auto scoped = pending_for("click_label", {"Same", "under=right_panel"});
    ui_commands::HandleClickLabelCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), scoped, 0.f);
    CHECK(scoped.is_consumed() && scoped.error_message.empty());
    auto aliased = pending_for("click_label", {"Same", "in=left_panel"});
    ui_commands::HandleClickLabelCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), aliased, 0.f);
    CHECK(aliased.is_consumed() && aliased.error_message.empty());
    auto missing_scope = pending_for("click_label", {"Same", "under=nope"});
    ui_commands::HandleClickLabelCommand<ui_test::TestInputAction>{}.for_each_with(h.root(), missing_scope, 0.f);
    CHECK(missing_scope.is_retry());
  }
  reset_ui_context_singleton();
}

TEST(expect_no_text_retries_until_absent) {
  ui_test::ImmTestHarness h;
  auto &registry = testing::VisibleTextRegistry::instance();
  registry.clear();
  registry.register_text("hello");
  auto present = pending_for("expect_no_text", {"hello"});
  // First call records the generation; second waits for a fresh render.
  HandleExpectNoTextCommand{}.for_each_with(h.root(), present, 0.f);
  CHECK(present.is_retry());
  HandleExpectNoTextCommand{}.for_each_with(h.root(), present, 0.f);
  CHECK(present.is_retry());
  // A render ticks the generation; still visible, so it retries with the hit.
  registry.clear();
  HandleExpectNoTextCommand{}.for_each_with(h.root(), present, 0.f);
  CHECK(present.is_retry());
  registry.register_text("hello");
  HandleExpectNoTextCommand{}.for_each_with(h.root(), present, 0.f);
  CHECK(present.is_retry());
  CHECK(present.last_mismatch.find("still visible") != std::string::npos);
  // Disappearance passes once fresh data arrives: one render to advance the
  // generation past the empty snapshot, one more to judge it.
  registry.clear();
  HandleExpectNoTextCommand{}.for_each_with(h.root(), present, 0.f);
  CHECK(present.is_retry());
  registry.register_text("other");
  HandleExpectNoTextCommand{}.for_each_with(h.root(), present, 0.f);
  CHECK(present.is_consumed() && present.error_message.empty());
  registry.clear();
}

TEST(assert_ui_text_quoted_value_with_spaces) {
  ScriptFile file("assert_ui_text \"Hello world\" text=\"Hello world\"");
  auto commands = parse_script(file.path.string());
  CHECK(commands.size() == 1);
  const std::vector<std::string> expected_args{"Hello world", "text=Hello world"};
  CHECK(commands[0].args == expected_args);
  ui_test::ImmTestHarness h;
  h.begin_frame();
  ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(200), ui::pixels(40)})
                   .with_label("Hello world"));
  h.layout_only();
  PendingE2ECommand cmd;
  cmd.name = commands[0].name;
  cmd.args = commands[0].args;
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), cmd, 0.f);
  CHECK(cmd.is_consumed() && cmd.error_message.empty());
}

TEST(assert_ui_text_skips_clipped_but_assert_ui_sees_it) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto clip_parent = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                                  ui::imm::ComponentConfig{}
                                      .with_size({ui::pixels(100), ui::pixels(40)})
                                      .with_absolute_position(0, 0)
                                      .with_overflow(ui::Overflow::Hidden)
                                      .with_debug_name("clip_parent"));
  ui::imm::div(h.context(), ui::imm::mk(clip_parent.ent(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(100), ui::pixels(40)})
                   .with_absolute_position(0, 100)
                   .with_label("Clipped")
                   .with_debug_name("clipped_label"));
  h.layout_only();
  // Geometry by debug name sees the clipped element: clip behaviour itself
  // is asserted this way (242_scroll_clip_design).
  auto by_name = pending_for("assert_ui", {"clipped_label", "y=100"});
  ui_commands::HandleAssertUICommand{}.for_each_with(h.root(), by_name, 0.f);
  CHECK(by_name.is_consumed() && by_name.error_message.empty());
  // Text matching does not: the label is clipped out of view.
  auto by_text = pending_for("assert_ui_text", {"Clipped", "y=100"});
  ui_commands::HandleAssertUITextCommand{}.for_each_with(h.root(), by_text, 0.f);
  CHECK(by_text.is_retry());
}

TEST(click_ui_clicks_the_visible_centre_of_a_clipped_element) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  auto clip_parent = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                                  ui::imm::ComponentConfig{}
                                      .with_size({ui::pixels(100), ui::pixels(40)})
                                      .with_absolute_position(0, 0)
                                      .with_overflow(ui::Overflow::Hidden)
                                      .with_debug_name("clip_parent"));
  ui::imm::div(h.context(), ui::imm::mk(clip_parent.ent(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(100), ui::pixels(40)})
                   .with_absolute_position(0, 30)
                   .with_label("PartlyClipped")
                   .with_debug_name("partly_clipped"));
  ui::imm::div(h.context(), ui::imm::mk(clip_parent.ent(), 1),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(100), ui::pixels(40)})
                   .with_absolute_position(0, 100)
                   .with_label("FullyClipped")
                   .with_debug_name("fully_clipped"));
  h.layout_only();
  // Partly clipped: full-rect centre (50, 50) is outside the parent clip
  // (0-40); the visible strip is 30-40, so the click lands at (50, 35).
  auto partly = ui_commands::find_component_center<ui_test::TestInputAction>(
      "partly_clipped");
  CHECK(partly.has_value());
  if (partly.has_value()) {
    CHECK(partly->x == 50.f);
    CHECK(partly->y == 35.f);
  }
  // Fully clipped: no visible point, so no click target.
  auto fully = ui_commands::find_component_center<ui_test::TestInputAction>(
      "fully_clipped");
  CHECK(!fully.has_value());
}

int main() { return ui_test::run_registered_tests("E2E arguments"); }
