#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using ui_test::ImmTestHarness;

static Entity &make_focusable(ImmTestHarness &h) {
  Entity &e = h.coll.createEntity();
  e.addComponent<UIComponent>(e.id);
  e.addComponent<HasClickListener>([](Entity &) {});
  return e;
}

static void delete_entity(ImmTestHarness &h, Entity &e) {
  e.cleanup = true;
  h.coll.cleanup();
}

static Entity &make_rendered(ImmTestHarness &h, Entity *parent = nullptr,
                             bool focusable = true) {
  Entity &e = focusable ? make_focusable(h) : h.coll.createEntity();
  if (!focusable)
    e.addComponent<UIComponent>(e.id);
  auto &component = e.get<UIComponent>();
  component.parent = parent ? parent->id : -1;
  component.computed[Axis::X] = 160.f;
  component.computed[Axis::Y] = 36.f;
  component.was_rendered_to_screen = true;
  return e;
}

static SemanticFocusIdentity code_row() {
  return {.scope = "repo-a/document-7",
          .region = "code",
          .item = "src/main.cpp@hunk-3",
          .control = "expand-context"};
}

static Entity &make_code_region(ImmTestHarness &h) {
  Entity &region = make_rendered(h);
  bind_semantic_focus_region(
      region, {.scope = "repo-a/document-7", .region = "code"});
  return region;
}

TEST(capture_move_restore_lands_on_the_captured_control) {
  ImmTestHarness h;
  Entity &a = make_focusable(h);
  Entity &b = make_focusable(h);
  h.begin_frame();

  h.context().set_focus(a.id);
  EntityHandle token = h.context().capture_focus();
  CHECK(token.is_valid());

  h.context().set_focus(b.id);
  CHECK(h.context().restore_focus(token));
  CHECK(h.context().focus_id == a.id);
}

TEST(restore_after_delete_is_a_safe_no_op) {
  ImmTestHarness h;
  Entity &a = make_focusable(h);
  Entity &b = make_focusable(h);
  h.begin_frame();

  h.context().set_focus(a.id);
  EntityHandle token = h.context().capture_focus();
  h.context().set_focus(b.id);
  delete_entity(h, a);

  CHECK(!h.context().restore_focus(token));
  CHECK(h.context().focus_id == b.id);
}

TEST(restore_does_not_follow_a_reused_id) {
  ImmTestHarness h;
  Entity &a = make_focusable(h);
  Entity &b = make_focusable(h);
  h.begin_frame();

  h.context().set_focus(a.id);
  const EntityID dead_id = a.id;
  EntityHandle token = h.context().capture_focus();
  h.context().set_focus(b.id);
  delete_entity(h, a);

  Entity &c = make_focusable(h);
  CHECK(c.id == dead_id);
  h.begin_frame();

  CHECK(!h.context().restore_focus(token));
  CHECK(h.context().focus_id == b.id);
}

TEST(restore_refuses_a_control_that_cannot_take_focus) {
  ImmTestHarness h;
  Entity &a = make_focusable(h);
  Entity &b = make_focusable(h);
  b.addComponent<DoesNotTakeFocus>();
  h.begin_frame();

  h.context().set_focus(b.id);
  EntityHandle token = h.context().capture_focus();
  h.context().set_focus(a.id);

  CHECK(!h.context().restore_focus(token));
  CHECK(h.context().focus_id == a.id);
}

TEST(capture_with_nothing_focused_is_an_empty_token) {
  ImmTestHarness h;
  EntityHandle token = h.context().capture_focus();
  Entity &b = make_focusable(h);
  h.begin_frame();
  h.context().set_focus(b.id);

  CHECK(token.is_invalid());
  CHECK(!h.context().restore_focus(token));
  CHECK(h.context().focus_id == b.id);
}

TEST(capture_before_merge_still_generation_checks) {
  ImmTestHarness h;
  Entity &a = make_focusable(h);

  h.context().set_focus(a.id);
  EntityHandle token = h.context().capture_focus();
  CHECK(token.is_valid());

  delete_entity(h, a);
  Entity &b = make_focusable(h);
  h.begin_frame();
  h.context().set_focus(b.id);

  CHECK(!h.context().restore_focus(token));
  CHECK(h.context().focus_id == b.id);
}


TEST(semantic_return_finds_a_control_rebuilt_under_a_new_entity) {
  ImmTestHarness h;
  Entity &region = make_code_region(h);
  Entity &old_row = make_rendered(h, &region);
  bind_semantic_focus(old_row, code_row());
  Entity &overlay = make_rendered(h);
  h.begin_frame();

  h.context().set_focus(old_row.id);
  const FocusReturnToken token = h.context().capture_focus_return();
  const EntityID old_id = old_row.id;
  h.context().set_focus(overlay.id);
  delete_entity(h, old_row);
  Entity &spacer = make_rendered(h);
  CHECK(spacer.id == old_id);
  Entity &new_row = make_rendered(h, &region);
  bind_semantic_focus(new_row, code_row());
  h.begin_frame();

  CHECK(h.context().restore_focus(token));
  CHECK(h.context().resolve_semantic_focus() == SemanticFocusResult::Exact);
  CHECK(h.context().focus_id == new_row.id);
  CHECK(new_row.id != old_id);
}

TEST(closed_or_ineligible_item_falls_back_to_its_region) {
  ImmTestHarness h;
  Entity &region = make_code_region(h);
  Entity &decorative = make_rendered(h, &region, false);
  bind_semantic_focus(decorative, code_row());
  Entity &disabled = make_rendered(h, &region);
  bind_semantic_focus(disabled, code_row());
  disabled.addComponent<IsDisabled>();
  Entity &other_scope = make_rendered(h);
  SemanticFocusIdentity elsewhere = code_row();
  elsewhere.scope = "repo-b/document-7";
  bind_semantic_focus(other_scope, elsewhere);
  h.begin_frame();

  h.context().request_semantic_focus(code_row());
  CHECK(h.context().resolve_semantic_focus() ==
        SemanticFocusResult::RegionFallback);
  CHECK(h.context().focus_id == region.id);
}

TEST(a_gate_defers_the_exact_control_instead_of_taking_the_region) {
  ImmTestHarness h;
  Entity &region = make_code_region(h);
  Entity &row = make_rendered(h, &region);
  bind_semantic_focus(row, code_row());
  Entity &overlay = make_rendered(h);
  h.begin_frame();
  h.context().set_focus(overlay.id);
  h.context().add_input_gate(
      "closing-picker",
      [id = row.id](EntityID candidate) { return candidate != id; });

  h.context().request_semantic_focus(code_row());
  ResolveSemanticFocus<ui_test::TestInputAction>{}.for_each_with(
      h.context_entity(), h.context(), .016f);
  CHECK(h.context().has_pending_semantic_focus());
  CHECK(h.context().focus_id == overlay.id);
  h.context().theme.highlight_mode = HighlightMode::FollowsMostRecentInput;
  h.context().focus_source = FocusSource::Grab;
  h.context().mouse.moved_this_frame = true;
  h.context().hot_id = region.id;
  ComputeVisualFocusId<ui_test::TestInputAction>{}.for_each_with(
      h.context_entity(), h.context(), .016f);
  CHECK(h.context().has_pending_semantic_focus());
  CHECK(h.context().focus_id == overlay.id);

  h.context().remove_input_gate("closing-picker");
  ResolveSemanticFocus<ui_test::TestInputAction>{}.for_each_with(
      h.context_entity(), h.context(), .016f);
  CHECK(!h.context().has_pending_semantic_focus());
  CHECK(h.context().focus_id == row.id);
}

TEST(a_request_can_precede_the_rebuild_and_a_dead_scope_drops_it) {
  ImmTestHarness h;
  h.begin_frame();
  h.context().request_semantic_focus(code_row());
  CHECK(h.context().resolve_semantic_focus() ==
        SemanticFocusResult::Pending);

  Entity &region = make_code_region(h);
  Entity &row = make_rendered(h, &region);
  bind_semantic_focus(row, code_row());
  h.begin_frame();
  CHECK(h.context().resolve_semantic_focus() == SemanticFocusResult::Exact);
  CHECK(h.context().focus_id == row.id);

  bool document_open = true;
  h.context().request_semantic_focus(
      {.scope = "repo-a/document-8", .region = "code", .item = "gone"},
      [&] { return document_open; });
  document_open = false;
  CHECK(h.context().resolve_semantic_focus() == SemanticFocusResult::None);
  CHECK(!h.context().has_pending_semantic_focus());
  CHECK(h.context().focus_id == row.id);
}

TEST(semantic_identity_follows_a_proxy_to_its_field) {
  ImmTestHarness h;
  const auto build_search = [&]() -> Entity & {
    Entity &wrapper = make_rendered(h, nullptr, false);
    wrapper.addComponent<UIComponentDebug>(std::string("search"));
    bind_semantic_focus(wrapper, {.scope = "repo-a", .region = "picker"});
    Entity &field = make_rendered(h, &wrapper);
    field.addComponent<UIComponentDebug>(std::string("text_input_field"));
    wrapper.addComponent<FocusProxy>().target = field.id;
    return field;
  };
  Entity &old_field = build_search();
  Entity &overlay = make_rendered(h);
  h.begin_frame();
  h.context().set_focus(old_field.id);
  const auto identity = h.context().capture_semantic_focus();
  CHECK(identity && identity->control == "search");

  h.context().set_focus(overlay.id);
  Entity &old_wrapper =
      UICollectionHolder::getEntityForIDEnforce(
          old_field.get<UIComponent>().parent);
  delete_entity(h, old_field);
  delete_entity(h, old_wrapper);
  make_rendered(h);
  make_rendered(h);
  Entity &new_field = build_search();
  h.begin_frame();

  h.context().request_semantic_focus(*identity);
  CHECK(h.context().resolve_semantic_focus() == SemanticFocusResult::Exact);
  CHECK(h.context().focus_id == new_field.id);
}

TEST(nested_returns_peel_one_overlay_at_a_time) {
  ImmTestHarness h;
  Entity &region = make_code_region(h);
  Entity &row = make_rendered(h, &region);
  bind_semantic_focus(row, code_row());
  Entity &picker = make_rendered(h);
  bind_semantic_focus(picker,
                      {.scope = "repo-a", .region = "picker", .control = "query"});
  Entity &dialog = make_rendered(h);
  bind_semantic_focus(dialog,
                      {.scope = "repo-a", .region = "dialog", .control = "name"});
  h.begin_frame();

  h.context().set_focus(row.id);
  h.context().push_focus_return("picker");
  h.context().set_focus(picker.id);
  h.context().push_focus_return("dialog");
  h.context().set_focus(dialog.id);
  CHECK(h.context().focus_return_depth() == 2);

  CHECK(h.context().pop_focus_return("picker"));
  CHECK(!h.context().has_pending_semantic_focus());
  CHECK(h.context().focus_id == dialog.id);
  CHECK(h.context().pop_focus_return("dialog"));
  CHECK(h.context().resolve_semantic_focus() == SemanticFocusResult::Exact);
  CHECK(h.context().focus_id == picker.id);
}

TEST(an_overlay_replacing_a_closing_one_inherits_its_return) {
  ImmTestHarness h;
  Entity &region = make_code_region(h);
  Entity &row = make_rendered(h, &region);
  bind_semantic_focus(row, code_row());
  Entity &menu = make_rendered(h);
  bind_semantic_focus(menu, {.scope = "repo-a", .region = "menu"});
  Entity &dialog = make_rendered(h);
  h.begin_frame();

  h.context().set_focus(row.id);
  h.context().push_focus_return("menu");
  h.context().set_focus(menu.id);
  CHECK(h.context().pop_focus_return("menu"));
  h.context().push_focus_return("dialog");
  CHECK(!h.context().has_pending_semantic_focus());
  h.context().set_focus(dialog.id);
  CHECK(h.context().pop_focus_return("dialog"));
  CHECK(h.context().resolve_semantic_focus() == SemanticFocusResult::Exact);
  CHECK(h.context().focus_id == row.id);
}

TEST(outside_press_and_new_pointer_focus_do_not_get_stolen_back) {
  ImmTestHarness h;
  Entity &region = make_code_region(h);
  Entity &row = make_rendered(h, &region);
  bind_semantic_focus(row, code_row());
  Entity &picker = make_rendered(h);
  Entity &clicked = make_rendered(h);
  h.begin_frame();

  h.context().set_focus(row.id);
  h.context().push_focus_return("picker");
  h.context().set_focus(picker.id);
  h.context().set_focus(clicked.id, FocusSource::Pointer);
  CHECK(h.context().pop_focus_return("picker",
                                      FocusReturnDismissal::OutsidePress));
  CHECK(h.context().resolve_semantic_focus() == SemanticFocusResult::None);
  CHECK(h.context().focus_id == clicked.id);

  h.context().request_semantic_focus(code_row());
  h.context().set_focus(picker.id, FocusSource::Pointer);
  CHECK(h.context().resolve_semantic_focus() == SemanticFocusResult::None);
  CHECK(h.context().focus_id == picker.id);
}

TEST(reset_clears_semantic_focus_state) {
  ImmTestHarness h;
  Entity &region = make_code_region(h);
  Entity &row = make_rendered(h, &region);
  bind_semantic_focus(row, code_row());
  h.begin_frame();
  h.context().set_focus(row.id);
  h.context().push_focus_return("picker");
  h.context().request_semantic_focus(code_row());
  h.context().reset();
  CHECK(!h.context().has_pending_semantic_focus());
  CHECK(h.context().focus_return_depth() == 0);
}

TEST(restore_waits_for_a_trigger_disabled_on_the_closing_frame) {
  ImmTestHarness h;
  Entity &trigger = make_rendered(h);
  Entity &panel = make_rendered(h, nullptr, false);
  Entity &inside = make_rendered(h, &panel);
  h.begin_frame();
  h.context().set_focus(trigger.id);
  const FocusReturnToken modal_token = h.context().capture_focus_return();
  CHECK(!modal_token.identity);
  h.context().push_dismissal_layer(panel.id, panel.id,
                                   UIContext<ui_test::TestInputAction>::DismissalKind::Modal);
  h.context().set_focus(inside.id);
  trigger.addComponent<IsDisabled>();
  CHECK(h.context().restore_focus(modal_token));
  CHECK(h.context().focus_id == inside.id);
  // The layer sees the modal's pending restore and doesn't restore again.
  h.context().remove_dismissal_layer(panel.id);
  CHECK(!h.context().pending_focus_restore.is_invalid());
  CHECK(!h.context().resolve_pending_focus_restore());
  trigger.removeComponentIfExists<IsDisabled>();
  CHECK(h.context().resolve_pending_focus_restore());
  CHECK(h.context().focus_id == trigger.id);
}

int main() { return ui_test::run_registered_tests("focus_return"); }
