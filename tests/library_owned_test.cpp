#include "ui_test_harness.h"

#include <afterhours/src/plugins/modal.h>
#include <afterhours/src/plugins/toast.h>
#include <afterhours/src/plugins/ui/utilities.h>

#include <set>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {
std::set<EntityID> owned_ids() {
  std::set<EntityID> ids;
  for (Entity &e : library_owned_entities())
    ids.insert(e.id);
  return ids;
}

int times_present(EntityID id) {
  int n = 0;
  for (Entity &e : library_owned_entities())
    if (e.id == id)
      n++;
  return n;
}

Entity &dropdown_holder(ImmTestHarness &h, EntityID slot,
                        std::vector<std::string> options) {
  auto holder = div(h.context(), mk(h.root(), slot),
                    ComponentConfig{}.with_size(
                        ComponentSize{pixels(160), pixels(30)}));
  auto &state = holder.ent().addComponent<HasDropdownState>(
      options, [](HasDropdownState &s) { return s.options; });
  state.changed_since = true;
  holder.ent().addComponent<HasChildrenComponent>();
  return holder.ent();
}

void update_dropdown(Entity &holder) {
  UpdateDropdownOptions<TestInputAction> system;
  system.for_each_with(holder, holder.get<UIComponent>(),
                       holder.get<HasDropdownState>(),
                       holder.get<HasChildrenComponent>(), 0.f);
}
} // namespace

TEST(library_owned_is_the_whole_remainder) {
  ImmTestHarness h;
  h.begin_frame();
  auto app_widget = div(h.context(), mk(h.root(), 0),
                        ComponentConfig{}.with_debug_name("app_widget"));
  Entity &app_raw = h.coll.createEntity();
  app_raw.addComponent<UIComponent>(app_raw.id);
  h.coll.merge_entity_arrays();
  CHECK(library_owned_entities().empty());

  Entity &ui_root = init_ui_plugin<TestInputAction>();
  SystemManager systems;
  register_post_layout_systems<TestInputAction>(systems);
  toast::enforce_singletons(systems);
  modal::enforce_singletons(systems);
  auto notice = toast::schedule(h.context(), toast::Level::Info, 2.0f);

  Entity &holder = dropdown_holder(h, 1, {"one", "two", "three"});
  update_dropdown(holder);
  const std::vector<EntityID> options =
      holder.get<HasChildrenComponent>().children;
  CHECK(options.size() == 3);

  Entity &outer = dropdown_holder(h, 2, {"outer"});
  auto inner = div(h.context(), mk(outer, 0),
                   ComponentConfig{}.with_size(
                       ComponentSize{pixels(120), pixels(30)}));
  auto &inner_state = inner.ent().addComponent<HasDropdownState>(
      HasDropdownState::Options{"a", "b"},
      [](HasDropdownState &s) { return s.options; });
  inner_state.changed_since = true;
  inner.ent().addComponent<HasChildrenComponent>();
  outer.get<HasChildrenComponent>().add_child(inner.ent());
  h.coll.merge_entity_arrays();
  update_dropdown(outer);
  const std::vector<EntityID> grandchildren =
      inner.ent().get<HasChildrenComponent>().children;
  CHECK(grandchildren.size() == 2);

  auto group = div(h.context(), mk(h.root(), 3),
                   ComponentConfig{}.with_size(
                       ComponentSize{pixels(200), pixels(200)}));
  auto item = div(h.context(), mk(group.ent(), 0),
                  ComponentConfig{}.with_size(
                      ComponentSize{pixels(80), pixels(24)}));
  group.ent().enableTag(DragTag::HoverGroup);
  item.ent().enableTag(DragTag::DraggedItem);
  h.coll.merge_entity_arrays();
  DragGroupState drag;
  drag.dragged_width = 80.f;
  drag.dragged_height = 24.f;
  create_or_update_drag_spacer(drag);
  create_or_update_drag_overlay(drag, 100.f, 100.f);
  h.coll.merge_entity_arrays();
  auto spacer = find_drag_tagged(DragTag::Spacer);
  auto overlay = find_drag_tagged(DragTag::Overlay);
  CHECK(spacer.valid());
  CHECK(overlay.valid());

  const std::set<EntityID> owned = owned_ids();
  CHECK(owned.contains(ui_root.id));
  CHECK(times_present(ui_root.id) == 1);
  CHECK(owned.contains(EntityHelper::get_singleton<TooltipState>().get().id));
  CHECK(owned.contains(EntityHelper::get_singleton<toast::ToastRoot>().get().id));
  CHECK(owned.contains(toast::get_root().id));
  CHECK(owned.contains(notice.ent().id));
  CHECK(owned.contains(EntityHelper::get_singleton<modal::ModalRoot>().get().id));
  for (EntityID id : options)
    CHECK(owned.contains(id));
  for (EntityID id : grandchildren)
    CHECK(owned.contains(id));
  CHECK(owned.contains(spacer.asE().id));
  CHECK(owned.contains(overlay.asE().id));

  CHECK(!owned.contains(app_widget.ent().id));
  CHECK(!owned.contains(app_raw.id));
  CHECK(!owned.contains(h.root().id));
  CHECK(!owned.contains(holder.id));
  CHECK(!owned.contains(item.ent().id));
  CHECK(owned.size() == 13);
  CHECK(library_owned_entities().size() == 13);

  std::set<EntityID> recorded;
  for (const auto &[hash, record] : existing_ui_elements)
    recorded.insert(record.id);
  size_t unexplained = 0;
  for (const auto &e : h.coll.get_entities())
    if (e && !recorded.contains(e->id) && !owned.contains(e->id))
      unexplained++;
  CHECK(unexplained == 3);
}

int main() { return ui_test::run_registered_tests("library-owned UI entities"); }
