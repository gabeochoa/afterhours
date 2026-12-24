#include "ui_test_harness.h"

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

int CONFLICT_LINE = 0;
std::string CAPTURED_WARNINGS;

ComponentConfig named(const std::string &name, float w, float h, float x = 0,
                      float y = 0) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_debug_name(name);
}

ComponentConfig row_config(const std::string &name, float y) {
  return named(fmt::format("row_{}", name), 240, 40, 0, y).with_label(name);
}

// One call site, one parent, no key: three rows, one identity.
void build_conflicting_rows(ui_test::ImmTestHarness &h, Entity &column) {
  const char *names[] = {"Audio", "Video", "Display"};
  for (int i = 0; i < 3; ++i) {
    CONFLICT_LINE = __LINE__ + 1;
    auto pair = mk(column);
    div(h.context(), pair, row_config(names[i], 44.f + 48.f * i));
  }
}

void build_journal(ui_test::ImmTestHarness &h) {
  h.begin_frame();
  auto journal =
      div(h.context(), mk(h.root(), 0),
          named("settings_journal", 340, 230, 60, 46));
  div(h.context(), mk(journal.ent(), 1), named("journal_title", 200, 34, 24, 12));
  auto column =
      div(h.context(), mk(journal.ent(), 0),
          named("tab_column", 280, 170, 24, 46));
  div(h.context(), mk(column.ent(), 99), named("tab_header", 270, 28));
  build_conflicting_rows(h, column.ent());
  h.layout_only();
}

bool contains(const std::string &text, const std::string &needle) {
  return text.find(needle) != std::string::npos;
}

} // namespace

TEST(conflict_names_the_call_the_tree_and_the_fix) {
  ui_test::ImmTestHarness h;
  CAPTURED_WARNINGS.clear();
  const auto previous_sink = log_sink_fn;
  log_sink_fn = [](const char *level, const char *message) {
    if (std::string_view(level).find("WARN") != std::string_view::npos)
      CAPTURED_WARNINGS += message;
  };
  build_journal(h);
  log_sink_fn = previous_sink;

  CHECK(mk_conflict_count() == 2);
  CHECK(h.find("tab_column")->children.size() == 2);
  CHECK(h.find("row_Display") != nullptr &&
        h.find("row_Display")->rect().height == 40.f);
  const auto diag = last_mk_conflict();
  CHECK(diag.has_value());
  if (!diag)
    return;
  CHECK(diag->has_call_site());
  CHECK(contains(diag->file, "mk_conflict_test.cpp"));
  CHECK(diag->line == static_cast<unsigned>(CONFLICT_LINE));
  CHECK(contains(diag->function, "build_conflicting_rows"));
  CHECK(diag->entity_id >= 0);
  CHECK(diag->other_id == -1);
  CHECK(diag->existing_debug_name == "row_Video");
  CHECK(diag->incoming_debug_name == "row_Display");
  CHECK(diag->parent_chain.size() >= 2);
  CHECK(diag->parent_chain[0].debug_name == "tab_column");
  CHECK(diag->parent_chain[1].debug_name == "settings_journal");
  CHECK(!diag->siblings.empty());
  CHECK(diag->siblings[0].debug_name == "tab_header");
  CHECK(contains(diag->suggested_fix, "mk_instance(parent, item.id)"));
  CHECK(contains(diag->suggested_fix, "mk(parent, i)"));
  // Once per call site, so the printed warning is the first conflict's.
  CHECK(contains(CAPTURED_WARNINGS, "mk() ID conflict"));
  CHECK(contains(CAPTURED_WARNINGS, "row_Video"));
  CHECK(contains(CAPTURED_WARNINGS, "tab_column"));
  CHECK(contains(CAPTURED_WARNINGS, "mk_conflict_test.cpp"));
}

TEST(ordinary_rebuilds_and_keyed_rows_stay_quiet) {
  ui_test::ImmTestHarness h;
  for (int frame = 0; frame < 3; ++frame) {
    h.begin_frame();
    auto column = div(h.context(), mk(h.root(), 0), named("column", 280, 200));
    for (int i = 0; i < 4; ++i) {
      div(h.context(), mk(column.ent(), i),
          row_config(fmt::format("Row {}", i), 44.f * i));
      div(h.context(), mk_instance(column.ent(), 100 + i),
          named(fmt::format("badge_{}", i), 20, 20, 250, 44.f * i));
    }
    h.layout_only();
  }
  CHECK(mk_conflict_count() == 0);
  CHECK(!last_mk_conflict().has_value());
}

TEST(the_fix_depends_on_the_spelling_that_conflicted) {
  {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    for (int i = 0; i < 2; ++i)
      div(h.context(), mk(h.root(), 7), row_config("Indexed", 48.f * i));
    const auto diag = last_mk_conflict();
    CHECK(diag.has_value());
    CHECK(diag && diag->other_id == 7);
    CHECK(diag && contains(diag->suggested_fix, "mk(parent, 7)"));
  }
  {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    for (int i = 0; i < 2; ++i) {
      ImmScope scope(42); // the same key for both subtrees
      div(h.context(), mk(h.root()), row_config("Scoped", 48.f * i));
    }
    const auto diag = last_mk_conflict();
    CHECK(diag.has_value());
    CHECK(diag && diag->instance_keys == std::vector<EntityID>{42});
    CHECK(diag && contains(diag->suggested_fix, "same for both subtrees"));
  }
  {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    for (int i = 0; i < 2; ++i)
      div(h.context(), mk_keyed(h.root(), 3, static_cast<size_t>(100 + i)),
          row_config("Recycled", 48.f * i));
    const auto diag = last_mk_conflict();
    CHECK(diag.has_value());
    CHECK(diag && contains(diag->suggested_fix, "mk_keyed(parent, position"));
  }
}

int main() { return ui_test::run_registered_tests("mk conflict"); }
