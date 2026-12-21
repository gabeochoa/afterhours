// debug_name_index_test.cpp
// hanabi #410: a soak driver's only handle on a widget was a walk of every
// entity with a string compare each, per call, per frame, inside the frame
// whose cost it was measuring. entity_by_debug_name existed and was that
// walk with a name.
//
// What can go wrong with an index is not the lookup, it is everything that
// changes a name afterwards, so that is what these pin.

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
  // Enough other widgets that a walk and a bucket are different things.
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
  // One call site: mk() hashes the location too, so a rename written on
  // another line is a different widget.
  auto emit = [&] {
    h.begin_frame();
    auto widget = div(h.context(), mk(h.root(), 0),
                      named(name).with_draw_only(draw_only));
    h.layout_only();
    return widget;
  };
  auto widget = emit();
  CHECK(find_by_debug_name("before") == &widget.ent());

  // The same call site, a different name next frame: a pane that changed
  // what it is showing.
  name = "after";
  emit();
  CHECK(find_by_debug_name("before") == nullptr);
  CHECK(find_by_debug_name("after") == &widget.ent());

  // Re-asserting the same name every frame neither duplicates nor drops it.
  for (int i = 0; i < 5; i++)
    emit();
  CHECK(entities_by_debug_name("after").size() == 1);

  // Draw-only takes the component away, and the name with it.
  draw_only = true;
  emit();
  CHECK(find_by_debug_name("after") == nullptr);

  Entity &raw = h.coll.createEntity();
  raw.addComponent<UIComponent>(raw.id);
  raw.addComponent<UIComponentDebug>("raw_widget");
  h.coll.merge_entity_arrays();
  // Attached outside the library's own creation sites, still indexed.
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
  // Whatever init derived from the label is the name it answers to.
  const std::string derived =
      labelled.ent().get<UIComponentDebug>().name();
  CHECK(derived.find("Save draft") != std::string::npos);
  CHECK(find_by_debug_name(derived) == &labelled.ent());

  const EntityID doomed_id = doomed.ent().id;
  doomed.ent().cleanup = true;
  h.coll.cleanup();
  CHECK(find_by_debug_name("doomed") == nullptr);

  // Ids are reused. Whatever inherits this one must not inherit its name.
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

// cleanup() pools an entity with its components on it and frees the id at
// once, so a pooled shell can still claim a name a live widget has. By id
// alone that widget is in its bucket twice, and e2e calls it ambiguous.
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
  // As the walk it replaces was. A toast is not a UI-collection widget.
  CHECK(find_by_debug_name("a_toast_by_any_other_name") == nullptr);
  outside.cleanup = true;
  EntityHelper::get_default_collection().cleanup();
}

// The e2e handlers read the same index, ambiguity and scopes included.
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

  // Visibility is still a filter on the bucket, not a property of it.
  in_left.ent().get<UIComponent>().was_rendered_to_screen = false;
  const auto rendered = resolve_ui_candidates("composer", -1,
                                              UIMatchKind::DebugName,
                                              UIVisibility::Rendered);
  CHECK(rendered.size() == 1);
  CHECK(entities_by_debug_name("composer").size() == 2);
}

int main() { return ui_test::run_registered_tests("debug-name index"); }
