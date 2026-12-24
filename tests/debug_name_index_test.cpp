#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
ComponentConfig named(const char *name) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(80), pixels(24)})
      .with_debug_name(name);
}
} // namespace

TEST(lookup_finds_every_entity_with_the_name) {
  ImmTestHarness h;
  h.begin_frame();
  for (int i = 0; i < 500; i++)
    div(h.context(), mk(h.root(), i),
        ComponentConfig{}.with_size(ComponentSize{pixels(80), pixels(1)}).with_debug_name("row_" + std::to_string(i)));
  auto first = div(h.context(), mk(h.root(), 1000), named("scroll_view"));
  auto second = div(h.context(), mk(h.root(), 1001), named("scroll_view"));
  h.layout_only();

  const auto found = entities_by_debug_name("scroll_view");
  CHECK(found.size() == 2);
  if (found.size() == 2) {
    CHECK(found[0].get().id == first.ent().id);
    CHECK(found[1].get().id == second.ent().id);
  }
  CHECK(find_by_debug_name("scroll_view") == &first.ent());
  CHECK(find_by_debug_name("row_499") != nullptr);
  CHECK(find_by_debug_name("no_such_widget") == nullptr);
  CHECK(entities_by_debug_name("no_such_widget").empty());
  CHECK(h.context().entity_by_debug_name("scroll_view") == first.ent().id);
  h.context().hot_id = first.ent().id;
  CHECK(h.context().is_hovered("scroll_view"));
}

TEST(rename_draw_only_and_unknown_move_the_bucket) {
  ImmTestHarness h;
  const char *name = "before";
  bool draw_only = false;
  // One call site, since mk() hashes the location too.
  auto emit = [&] {
    h.begin_frame();
    auto widget = div(h.context(), mk(h.root(), 0),
                      named(name).with_draw_only(draw_only));
    h.layout_only();
    return widget;
  };
  auto widget = emit();
  CHECK(find_by_debug_name("before") == &widget.ent());

  name = "after";
  emit();
  CHECK(find_by_debug_name("before") == nullptr);
  CHECK(find_by_debug_name("after") == &widget.ent());

  for (int i = 0; i < 5; i++)
    emit();
  CHECK(entities_by_debug_name("after").size() == 1);

  draw_only = true;
  emit();
  CHECK(find_by_debug_name("after") == nullptr);

  Entity &raw = h.coll.createEntity();
  raw.addComponent<UIComponent>(raw.id);
  raw.addComponent<UIComponentDebug>("raw_widget");
  h.coll.merge_entity_arrays();
  CHECK(find_by_debug_name("raw_widget") == &raw);
  raw.get<UIComponentDebug>().set("");
  CHECK(find_by_debug_name("raw_widget") == nullptr);
  CHECK(find_by_debug_name("unknown") == &raw);
}

TEST(auto_derived_names_and_a_recycled_id) {
  ImmTestHarness h;
  h.begin_frame();
  auto labelled = div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(80), pixels(24)})
                          .with_label("Save draft"));
  auto doomed = div(h.context(), mk(h.root(), 1), named("doomed"));
  h.layout_only();
  const std::string derived =
      labelled.ent().get<UIComponentDebug>().name();
  CHECK(derived.find("Save draft") != std::string::npos);
  CHECK(find_by_debug_name(derived) == &labelled.ent());

  const EntityID doomed_id = doomed.ent().id;
  doomed.ent().cleanup = true;
  h.coll.cleanup();
  CHECK(find_by_debug_name("doomed") == nullptr);

  h.begin_frame();
  Entity &fresh = h.coll.createEntity();
  fresh.addComponent<UIComponent>(fresh.id);
  fresh.addComponent<UIComponentDebug>("fresh");
  h.coll.merge_entity_arrays();
  CHECK(find_by_debug_name("doomed") == nullptr);
  CHECK(find_by_debug_name("fresh") == &fresh);
  if (fresh.id == doomed_id)
    CHECK(entities_by_debug_name("fresh").size() == 1);
}

TEST(a_pooled_shell_does_not_duplicate_a_live_name) {
  ImmTestHarness h;
  h.begin_frame();
  auto a = div(h.context(), mk(h.root(), 0), named("row"));
  auto b = div(h.context(), mk(h.root(), 1), named("row"));
  h.layout_only();
  CHECK(entities_by_debug_name("row").size() == 2);
  a.ent().cleanup = true;
  b.ent().cleanup = true;
  h.coll.cleanup();
  CHECK(entities_by_debug_name("row").empty());

  h.begin_frame();
  Entity &fresh = h.coll.createEntity();
  fresh.addComponent<UIComponent>(fresh.id);
  fresh.addComponent<UIComponentDebug>("row");
  h.coll.merge_entity_arrays();
  CHECK(entities_by_debug_name("row").size() == 1);
  CHECK(find_by_debug_name("row") == &fresh);
}

TEST(the_index_is_the_ui_collection) {
  ImmTestHarness h;
  Entity &outside = EntityHelper::createEntity();
  outside.addComponent<UIComponent>(outside.id);
  outside.addComponent<UIComponentDebug>("a_toast_by_any_other_name");
  EntityHelper::merge_entity_arrays();
  CHECK(find_by_debug_name("a_toast_by_any_other_name") == nullptr);
  outside.cleanup = true;
  EntityHelper::get_default_collection().cleanup();
}

TEST(e2e_resolution_reads_the_index) {
  ImmTestHarness h;
  h.begin_frame();
  auto left = div(h.context(), mk(h.root(), 0), named("left_pane"));
  auto right = div(h.context(), mk(h.root(), 1), named("right_pane"));
  auto in_left = div(h.context(), mk(left.ent(), 0), named("composer"));
  div(h.context(), mk(right.ent(), 0), named("composer"));
  h.layout_only();

  using namespace testing::ui_commands;
  const auto ambiguous = resolve_ui_single("composer", -1,
                                           UIMatchKind::DebugName,
                                           UIVisibility::Rendered);
  CHECK(!ambiguous.entity.valid());
  CHECK(ambiguous.ambiguous.find("2 elements match") != std::string::npos);

  const auto scoped = resolve_ui_single("composer", left.ent().id,
                                        UIMatchKind::DebugName,
                                        UIVisibility::Rendered);
  CHECK(scoped.entity.valid());
  if (scoped.entity.valid())
    CHECK(scoped.entity.asE().id == in_left.ent().id);

  const auto scope = resolve_scope_entity("left_pane");
  CHECK(scope.status == ScopeStatus::Ok);
  CHECK(scope.id == left.ent().id);
  CHECK(resolve_scope_entity("composer").status == ScopeStatus::Ambiguous);
  CHECK(resolve_scope_entity("nothing").status == ScopeStatus::NotFound);

  in_left.ent().get<UIComponent>().was_rendered_to_screen = false;
  const auto rendered = resolve_ui_candidates("composer", -1,
                                              UIMatchKind::DebugName,
                                              UIVisibility::Rendered);
  CHECK(rendered.size() == 1);
  CHECK(entities_by_debug_name("composer").size() == 2);
}

int main() { return ui_test::run_registered_tests("debug-name index"); }
