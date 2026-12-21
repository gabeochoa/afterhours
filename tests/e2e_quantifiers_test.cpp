// A name that names a kind can be asserted about: the props pick the
// widget, the quantifiers speak for every one or some one, and #n
// picks by screen order.
//
// Real .e2e scripts through the runner and the registered pack,
// because that is where a kind name was unusable: the handler failed
// on ambiguity before reading a single prop.
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <chrono>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;
using ui_test::ImmTestHarness;

namespace {

std::filesystem::path script_path(std::string_view text) {
  static int serial = 0;
  const auto path =
      std::filesystem::temp_directory_path() /
      ("afterhours-quantifiers-" +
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

void box(ImmTestHarness &h, Entity &parent, int slot, const char *name,
         float x, float y, float w, float height, const char *label = "") {
  auto config = ui::imm::ComponentConfig{}
                    .with_size({ui::pixels(w), ui::pixels(height)})
                    .with_absolute_position(x, y)
                    .with_debug_name(name);
  if (*label) config.with_label(label);
  ui::imm::div(h.context(), ui::imm::mk(parent, slot), config);
}

void build(ImmTestHarness &h) {
  h.begin_frame();
  box(h, h.root(), 0, "md_table_cell", 0, 0, 100, 52, "Check box");
  box(h, h.root(), 1, "md_table_cell", 120, 0, 100, 52, "Name");
  box(h, h.root(), 2, "md_table_cell", 240, 0, 100, 52, "State");
  auto digest = ui::imm::div(h.context(), ui::imm::mk(h.root(), 3),
                             ui::imm::ComponentConfig{}
                                 .with_size({ui::pixels(400), ui::pixels(300)})
                                 .with_absolute_position(0, 80)
                                 .with_debug_name("digest"));
  box(h, digest.ent(), 0, "digest_card", 23, 20, 300, 52);
  box(h, digest.ent(), 1, "digest_card", 23, 80, 300, 52);
  box(h, digest.ent(), 2, "digest_card", 23, 140, 300, 52);
  auto side = ui::imm::div(h.context(), ui::imm::mk(h.root(), 4),
                           ui::imm::ComponentConfig{}
                               .with_size({ui::pixels(300), ui::pixels(300)})
                               .with_absolute_position(450, 80)
                               .with_debug_name("sidebar"));
  box(h, side.ent(), 0, "digest_card", 10, 20, 200, 30);
  h.layout_only();
}

} // namespace

TEST(props_pick_the_widget_and_quantifiers_speak_for_the_kind) {
  ImmTestHarness h;
  build(h);
  CHECK(run_script(R"e2e(
assert_ui md_table_cell "text=Check box"
assert_ui md_table_cell text=State x=240
assert_all_ui md_table_cell count=3 h=52
assert_all_ui digest_card count=3 h=52 x=23 under=digest
assert_any_ui digest_card h=30
assert_any_ui digest_card count=4 y=220
assert_ui digest_card#2 y=160 under=digest
assert_ui md_table_cell#3 text=State
assert_ui md_table_cell#1 x=0
assert_all_ui no_such_card count=0
)e2e"));
}

TEST(the_failures_are_the_ones_a_kind_name_needs) {
  ImmTestHarness h;
  build(h);
  // A short card in the sidebar: every card is not 52 tall, and a
  // count that drifted fails even where the survivors agree.
  CHECK(!run_script("assert_all_ui digest_card h=52\n"));
  CHECK(!run_script("assert_all_ui digest_card count=2 h=52 under=digest\n"));
  CHECK(!run_script("assert_any_ui digest_card y=999\n"));
  CHECK(!run_script("assert_any_ui no_such_card h=52\n"));
  // Three satisfy it, so assert_ui still refuses to choose.
  CHECK(!run_script("assert_ui digest_card h=52\n"));
  CHECK(!run_script("assert_ui digest_card#9 h=52\n"));
  CHECK(!run_script("assert_ui digest_card#2 y=100 under=digest\n"));
  // Spellings that can never pass fail as themselves, not as a
  // thirty-frame timeout or a throw out of std::stol.
  for (const auto *script : {"assert_ui digest_card#0 h=52\n",
                             "assert_all_ui digest_card#1 h=52\n",
                             "assert_ui digest_card count=4\n",
                             "assert_all_ui digest_card w=wide\n",
                             "assert_all_ui digest_card bogus=1\n",
                             "assert_all_ui digest_card count=many\n",
                             "assert_all_ui digest_card notaprop\n"})
    CHECK(!run_script(script));
}

TEST(index_order_is_screen_order_not_creation_order) {
  ImmTestHarness h;
  h.begin_frame();
  // Built right to left, and the second pane's row before the first
  // pane's: #n must not care.
  box(h, h.root(), 0, "pane_row", 400, 100, 100, 20);
  box(h, h.root(), 1, "pane_row", 0, 160, 100, 20);
  box(h, h.root(), 2, "pane_row", 0, 100, 100, 20);
  h.layout_only();
  CHECK(run_script(R"e2e(
assert_ui pane_row#1 x=0 y=100
assert_ui pane_row#2 x=0 y=160
assert_ui pane_row#3 x=400 y=100
)e2e"));
  const auto spec = ui_commands::parse_indexed_name("row#draft");
  CHECK(spec.name == "row#draft" && !spec.nth && spec.error.empty());
}

int main() { return ui_test::run_registered_tests("E2E quantifiers"); }
