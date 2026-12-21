// A quoted draft can be scoped, and an input lookup reads the copy the
// most recent build produced rather than the one retirement is holding.
//
// Every assertion here is a real .e2e script run through the runner and
// the registered handler pack, because the two halves of the bug lived
// in different places: the parser refused anything after quoted text,
// and the handlers resolved at Any visibility, so a pending-command
// test of either one alone would have passed while scripts still could
// not say the thing.
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <chrono>
#include <fstream>
#include <functional>

using namespace afterhours;
using namespace afterhours::testing;
using ui_test::ImmTestHarness;

namespace {

std::filesystem::path script_path(std::string_view text) {
  static int serial = 0;
  const auto path =
      std::filesystem::temp_directory_path() /
      ("afterhours-live-input-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()) +
       "-" + std::to_string(serial++) + ".e2e");
  std::ofstream(path) << text;
  return path;
}

// One host loop: dispatch, run the handlers, then a render boundary so
// a command waiting on a render checkpoint gets one.
bool run_script(std::string_view text, int max_frames = 300) {
  const auto path = script_path(text);
  reset_command_error_count();
  auto &coll = EntityHelper::get_default_collection();
  coll.merge_entity_arrays();
  for (auto &e : coll.get_entities())
    if (e && e->has<PendingE2ECommand>()) e->cleanup = true;
  coll.cleanup();

  SystemManager sm;
  register_builtin_handlers(sm);
  ui_commands::register_ui_commands<ui_test::TestInputAction>(sm);
  register_unknown_handler(sm);
  register_cleanup(sm);

  E2ERunner runner;
  runner.set_timeout(60.f);
  runner.load_script(path.string());
  for (int frame = 0; frame < max_frames && !runner.is_finished(); ++frame) {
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

Entity &field_in(ImmTestHarness &h, Entity &parent, int slot,
                 const char *name, const char *text) {
  auto field = ui::imm::div(h.context(), ui::imm::mk(parent, slot),
                            ui::imm::ComponentConfig{}
                                .with_size({ui::pixels(240), ui::pixels(40)})
                                .with_debug_name(name));
  if (!field.ent().has<text_input::HasTextAreaState>())
    field.ent().addComponent<text_input::HasTextAreaState>(text);
  return field.ent();
}

void build_two_panes(ImmTestHarness &h) {
  h.begin_frame();
  auto left = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                           ui::imm::ComponentConfig{}
                               .with_size({ui::pixels(300), ui::pixels(100)})
                               .with_debug_name("split_left"));
  Entity &left_field =
      field_in(h, left.ent(), 0, "composer", "left pane keeps this");
  auto &state = left_field.get<text_input::HasTextAreaState>();
  state.selection_anchor = 5;
  state.cursor_position = 9;
  auto right = ui::imm::div(h.context(), ui::imm::mk(h.root(), 1),
                            ui::imm::ComponentConfig{}
                                .with_size({ui::pixels(300), ui::pixels(100)})
                                .with_absolute_position(0, 120)
                                .with_debug_name("split_right"));
  field_in(h, right.ent(), 0, "composer", "right pane");
  h.layout_only();
}

} // namespace

TEST(quoted_input_text_takes_a_trailing_scope) {
  ImmTestHarness h;
  build_two_panes(h);
  CHECK(run_script(R"e2e(
expect_input_text composer "left pane keeps this" under=split_left
expect_selected_text composer "pane" under=split_left
expect_input_selection composer 5 9 under=split_left
expect_input_text composer "right pane" in=split_right
)e2e"));
  // Both copies are live, so the unscoped name is still ambiguous and
  // still fails rather than picking one.
  CHECK(!run_script(
      R"e2e(expect_input_text composer "left pane keeps this")e2e"));
  // A scope naming the wrong pane reads that pane's draft, not the
  // other one's.
  CHECK(!run_script(
      R"e2e(expect_input_text composer "left pane keeps this" under=split_right)e2e"));
}

TEST(a_retired_composer_does_not_answer_to_its_old_name) {
  ImmTestHarness h;
  // Frame one: the pane as it was. Frame two: the pane became a
  // surface somewhere else, built from another call site under the
  // same two names. The old entities keep their rects and names for
  // the 90-frame grace, and the harness marks everything rendered, so
  // only the build ledger can tell them apart.
  h.begin_frame();
  auto old_pane = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                               ui::imm::ComponentConfig{}
                                   .with_size({ui::pixels(300), ui::pixels(100)})
                                   .with_debug_name("pane"));
  field_in(h, old_pane.ent(), 0, "composer", "the ghost draft");
  h.layout_only();
  ui::imm::retire_unbuilt_ui_elements();

  h.begin_frame();
  auto live_pane = ui::imm::div(h.context(), ui::imm::mk(h.root(), 1),
                                ui::imm::ComponentConfig{}
                                    .with_size({ui::pixels(300), ui::pixels(100)})
                                    .with_absolute_position(0, 200)
                                    .with_debug_name("pane"));
  Entity &live = field_in(h, live_pane.ent(), 0, "composer", "the live draft");
  h.layout_only();
  CHECK(ui_commands::built_last_frame(live));
  CHECK(!ui_commands::built_last_frame(old_pane.ent()));

  CHECK(run_script(R"e2e(
expect_input_text composer "the live draft"
expect_input_text composer "the live draft" under=pane
)e2e"));
  CHECK(!run_script(R"e2e(expect_input_text composer "the ghost draft")e2e"));
}

TEST(a_hand_made_field_answers_with_the_rendered_flag) {
  ImmTestHarness h;
  h.begin_frame();
  ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
               ui::imm::ComponentConfig{}
                   .with_size({ui::pixels(100), ui::pixels(40)})
                   .with_debug_name("built"));
  h.layout_only();
  // Outside mk(), so no ledger record: a dropdown's options and their
  // kin. Rendered is the only thing anyone knows about it.
  Entity &raw = h.coll.createEntity();
  raw.addComponent<ui::UIComponent>(raw.id);
  raw.addComponent<ui::UIComponentDebug>("raw_field");
  raw.addComponent<text_input::HasTextAreaState>("made by hand");
  h.coll.merge_entity_arrays();
  CHECK(!run_script(R"e2e(expect_input_text raw_field "made by hand")e2e"));
  raw.get<ui::UIComponent>().was_rendered_to_screen = true;
  CHECK(run_script(R"e2e(expect_input_text raw_field "made by hand")e2e"));
}

TEST(the_parser_admits_a_scope_and_nothing_else) {
  const auto parse = [](std::string_view line) {
    const auto path = script_path(line);
    auto commands = parse_script(path.string());
    std::filesystem::remove(path);
    return commands;
  };
  auto scoped = parse(
      R"e2e(expect_input_text composer "a draft" under="my panel")e2e");
  CHECK(scoped.size() == 1 && scoped[0].parse_error.empty());
  CHECK(scoped[0].args ==
        std::vector<std::string>({"composer", "a draft", "under=my panel"}));
  // Unquoted text is the rest of the line, a scope-shaped word in it
  // included: somebody can type that draft.
  auto literal = parse("expect_input_text composer see under=split_left");
  CHECK(literal[0].args ==
        std::vector<std::string>({"composer", "see under=split_left"}));
  // Commands with no subtree to name keep refusing a trailing token,
  // and a fixed-arity command no longer drops one silently.
  for (const auto line :
       {R"e2e(expect_input_text composer "a draft" bogus)e2e",
        R"e2e(expect_input_text composer "a draft" under=)e2e",
        R"e2e(type "hello" under=panel)e2e",
        R"e2e(expect_text "hello" under=panel)e2e",
        "expect_input_selection composer 0 5 bogus",
        "expect_window_size 800 600 under=panel",
        "set_slider volume 0.5 extra"}) {
    const auto commands = parse(line);
    CHECK(commands.size() == 1 && !commands[0].parse_error.empty());
    CHECK(commands[0].args.empty());
  }
  auto slider = parse("set_slider volume 0.5 under=settings");
  CHECK(slider[0].args ==
        std::vector<std::string>({"volume", "0.5", "under=settings"}));
}

int main() { return ui_test::run_registered_tests("E2E live inputs"); }
