#include "ui_test_harness.h"

#include <afterhours/src/plugins/modal.h>
#include <afterhours/src/plugins/ui/menu.h>

#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

struct Fixture {
  ImmTestHarness h;
  modal::ModalCloseWatcherSystem<ui_test::TestInputAction> watcher;
  bool modal_open = true;
  bool menu_open = true;
  bool picker_open = true;
  bool picker_was_open = false;
  EntityHandle picker_restore = EntityHandle::invalid();
  EntityID menu_panel = -1;

  Fixture() {
    if (!EntityHelper::has_singleton<modal::ModalRoot>()) {
      Entity &e = EntityHelper::createPermanentEntity();
      modal::detail::init_singleton(e);
    }
    modal::detail::get_modal_root().modal_stack.clear();
    EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
        h.context_entity());
  }

  ~Fixture() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<ui_test::TestInputAction>>());
  }

  void emit() {
    auto panel = afterhours::modal(
        h.context(), mk(h.root(), 0), modal_open,
        ModalConfig{}.with_size(pixels(520), pixels(360))
            .with_show_close_button(false));
    if (!modal_open)
      return;
    const std::vector<MenuItem> items = {MenuItem{.label = "Open"}, MenuItem{.label = "Save"}};
    context_menu(h.context(), mk(panel.ent(), 1), items, Vector2Type{100, 160},
                 menu_open,
                 ComponentConfig{}.with_size(
                     ComponentSize{pixels(180), pixels(28)}));
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<HasMenuState>())
        menu_panel = e->get<HasMenuState>().panel;

    auto holder = div(h.context(), mk(panel.ent(), 2),
                      ComponentConfig{}.with_size({pixels(0), pixels(0)}));
    if (picker_open) {
      auto picker = div(h.context(), mk(holder.ent(), 0),
                        ComponentConfig{}
                            .with_size({pixels(190), pixels(120)})
                            .with_absolute_position(290, 70)
                            .with_label("Branch picker")
                            .with_debug_name("picker"));
      h.context().push_dismissal_layer(holder.ent().id, picker.ent().id);
      if (!picker_was_open) {
        picker_restore = h.context().capture_focus();
        h.context().set_focus(picker.ent().id);
      } else if (h.context().dismissal_escape(holder.ent().id)) {
        picker_open = false;
        h.context().remove_dismissal_layer(holder.ent().id);
        h.context().restore_focus(picker_restore);
      } else if (h.context().dismissal_outside_press(
                     holder.ent().id,
                     is_point_inside_entity_tree(picker.ent().id,
                                                 h.context().mouse.pos))) {
        picker_open = false;
        h.context().remove_dismissal_layer(holder.ent().id);
      }
    }
    picker_was_open = picker_open;
  }

  void frame() {
    h.begin_frame();
    h.context().begin_dismissal_frame();
    watcher.once(0);
    emit();
    h.layout_only();
    h.context().mouse.just_pressed = false;
    h.context().mouse.just_released = false;
  }

  void escape() {
    h.context().last_action = ui_test::TestInputAction::MenuBack;
    frame();
  }
};

} // namespace

TEST(escape_peels_app_picker_then_menu_then_modal) {
  Fixture f;
  f.frame();
  f.frame();
  CHECK(f.modal_open && f.menu_open && f.picker_open);
  CHECK(f.h.context().dismissal_layers.size() == 3);

  f.escape();
  CHECK(!f.picker_open);
  CHECK(f.menu_open);
  CHECK(f.modal_open);
  CHECK(f.h.context().focus_id == f.menu_panel);

  f.escape();
  CHECK(!f.menu_open);
  CHECK(f.modal_open);

  f.h.context().set_focus(f.h.root().id);
  f.escape();
  CHECK(!f.modal_open);
  CHECK(f.h.context().dismissal_layers.empty());
}

TEST(one_outside_press_dismisses_one_layer) {
  Fixture f;
  f.frame();
  f.frame();
  f.h.context().mouse.pos = {8.f, 8.f};
  f.h.context().mouse.just_pressed = true;
  f.frame();
  CHECK(!f.picker_open);
  CHECK(f.menu_open);
  CHECK(f.modal_open);
  // The rest of the click. The picker gave focus back to the menu, so the
  // menu doesn't close on focus loss, and the release can't light-dismiss
  // the dialog because the press was already claimed above it.
  f.frame();
  f.h.context().mouse.just_released = true;
  f.frame();
  f.frame();
  CHECK(f.menu_open);
  CHECK(f.modal_open);
  CHECK(f.h.context().focus_id == f.menu_panel);

  // A second click takes the menu, and still only the menu.
  f.h.context().mouse.just_pressed = true;
  f.frame();
  f.h.context().mouse.just_released = true;
  f.frame();
  f.frame();
  CHECK(!f.menu_open);
  CHECK(f.modal_open);
}

TEST(stack_order_is_opening_order_not_build_order) {
  ImmTestHarness h;
  h.begin_frame();
  auto a = div(h.context(), mk(h.root(), 0),
               ComponentConfig{}.with_size({pixels(10), pixels(10)}));
  auto b = div(h.context(), mk(h.root(), 1),
               ComponentConfig{}.with_size({pixels(10), pixels(10)}));
  h.coll.merge_entity_arrays();
  h.context().push_dismissal_layer(b.ent().id, b.ent().id);
  h.context().push_dismissal_layer(a.ent().id, a.ent().id);
  h.context().push_dismissal_layer(b.ent().id, b.ent().id);
  CHECK(h.context().dismissal_top()->owner == a.ent().id);
  h.context().last_action = ui_test::TestInputAction::MenuBack;
  CHECK(!h.context().dismissal_escape(b.ent().id));
  CHECK(h.context().last_action == ui_test::TestInputAction::MenuBack);
  CHECK(h.context().dismissal_escape(a.ent().id));
  CHECK(h.context().last_action == ui_test::TestInputAction::None);
}

int main() { return ui_test::run_registered_tests("dismissal stack"); }
